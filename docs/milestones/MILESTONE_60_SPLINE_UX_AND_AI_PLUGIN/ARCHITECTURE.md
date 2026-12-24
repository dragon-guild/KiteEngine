# Milestone 60 — Spline 2.5 Viewport Authoring UX & SDK-Native `Plugins/AI` Architecture

- **Milestone:** `M60` (`Phase 89.0`–`89.3`)
- **Status:** Proposed (`0/16` checkpoints)
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M31` (`Engine/Navigation` + `SDK::NavigationServiceId = 5`)
  - `M41` (`SDK::EditorPanelServiceId = 12` Activity Rail & exclusive `ViewportMode` drawers)
  - `M42` (`Plugins/Spline` v2.0.0 — `spline-native-v3`, cached LUT/BVH, 5 components)
  - `M56` (Editor Matte Graphite & Warm Amber UI tokens)
  - `M59` (`LyraAniGym` Animator 3.5 showcase character & controller)

---

## 1. System Data Flow & Architectural Boundaries

```mermaid
flowchart TD
    VP["Editor Viewport (KiteEditor)"] <--> VT["SDK::EditorViewportToolService (8)"]
    VP <--> EP["SDK::EditorPanelService (12)"]
    VT <--> SP["Plugins/Spline v2.5 (Edit & Junction UX)"]
    EP <--> SP
    SP -->|"kSplineNetworkInterfaceV1"| BUS["SDK::PluginBusService (10)"]
    BUS -->|"kite.spline.network/v1"| AI["Plugins/AI v1.0 (AI.kiteplugin)"]
    EP <--> AI
    AI <--> NAV["SDK::NavigationService (5) (Recast/Detour/Crowd)"]
    AI <--> PHY["SDK::PhysicsService (4) (Jolt LOS & Cover Rays)"]
    AI <--> SIM["SDK::SimulationScaleService (M22 Dormancy/Tiers)"]
    AI <-->|"kAIPerceptionInterfaceV1 / kAIAgentInterfaceV1"| SCR["ScriptableEntity (ABI v5)"]
    SCR --> LYRA["LyraAniGym AI Bot (Lyra_Manny_Controller)"]
```

### Hard Architecture Constraints
1. **Zero Private Leakage into Plugins:** Both `Plugins/Spline` and `Plugins/AI` remain **100% SDK-native** — zero `<imgui.h>`, `<Jolt/...>`, `<entt/...>`, or private `Engine/*` header includes (`python scripts/check_architecture.py` `0` violations).
2. **ABI Stability:** `KITE_SCRIPT_ABI_VERSION == 5` is preserved. All new `PluginSDK` service functions use additive `StructSize`-tiered appends.
3. **TU Modularity:** Every new or refactored `.cpp` translation unit stays `<= 1,000` lines.
4. **Text-First Assets:** AI Behavior Trees use human- and AI-editable `.kiteasset` text definitions (`AssetKind::BehaviorTree`), compiled to compact binary `KTDC BHTR` payloads strictly for cooked/runtime `KTPK` v2 packages.
5. **Default-Off Debug Overlays:** All new AI and Spline diagnostic overlays default to `false` in shipped/runtime scenes.

---

## 2. Part A — Spline 2.5 Viewport Authoring UX (`Plugins/Spline` v2.5.0)

### 2.1 Additive Host Service: Entity Display Names
Currently `DrawTargetSplinePicker` in [`SplineEditorInspectors.cpp`](../../../Plugins/Spline/Editor/src/SplineEditorInspectors.cpp) formats entries as `"Spline #<UUID>"`. `SDK::EditorPanelService` ([`EditorPanel.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/EditorPanel.hpp)) receives a `StructSize`-tiered additive function:

- `GetEntityDisplayName(user, owner, sceneId, entityUUID, outBuf, bufBytes)` — returns the entity's human-readable `TagComponent` name (falling back to `"Entity #<UUID>"` only when unnamed). Shared by both `Plugins/Spline` target pickers and `Plugins/AI` patrol/target pickers.

### 2.2 Modular Viewport Tool Split (`<= 1,000` Lines/TU)
[`SplineEditorViewportTool.cpp`](../../../Plugins/Spline/Editor/src/SplineEditorViewportTool.cpp) (`630` lines) is decomposed before adding new UX features:
- `SplineEditorViewportTool.cpp` — mode lifecycle, dispatch, curve/corridor rendering, primary knot picking, coalesced Undo commits.
- `SplineEditorSnapAndHandles.cpp` — hover state tracking, screen-space pick rings, live ground/surface snap preview ray, magnetic endpoint/junction snapping, per-knot Width & Bank/Roll handles, and proportional soft-selection falloff.
- `SplineEditorJunctionTool.cpp` — direct in-viewport `kite.spline/Junction` editing (radius ring, arm length/angle handles, curb fillet drag, arm binding/unbinding).

### 2.3 Interactive Authoring Upgrades
1. **Hover & Pick Feedback:** Track `HoveredPoint`, `HoveredHandle`, and `HoveredSegment` every frame with subtle highlight rings, screen-space pick radius scaling, and a live surface/ground snap preview ray when `Shift+Click` adding points or dragging knots.
2. **Magnetic Endpoint-to-Endpoint & Endpoint-to-Junction Drag Snapping:**
   - Queries scene `kite.spline/Spline` endpoints and `kite.spline/Junction` anchors within a configurable screen/world snap radius.
   - Renders an **Amber/Cyan magnetic snap ring** and a dashed tangent-alignment guide showing snapped direction continuity.
   - On mouse release over an existing `Junction`, atomically binds the spline arm (single coalesced Undo command). On release over another spline's free endpoint, offers 1-click/auto `Junction` creation or endpoint-merge binding (configurable toggle in the Edit Mode bar).
3. **Direct In-Viewport Manipulation Handles:**
   - **Width Handles:** left/right road-edge drag handles on the selected knot perpendicular to the curve tangent.
   - **Bank/Roll Arc Handle:** visual arc handle around the tangent axis with a horizontal reference line and live degree readout cue.
   - **Junction Viewport Tool:** when a `kite.spline/Junction` entity is selected, render interactive radius ring, per-arm length/angle handles, and curb fillet handle directly in the viewport.
   - **Proportional Soft-Selection Falloff:** optional toggle (`Smoothstep` / `Gaussian` over arc-length radius) so dragging one knot smoothly bends neighbors.
4. **Fast Drag-Preview LOD vs. Mouse-Up Commit:**
   - During active drag (`LeftDown` or `GizmoActive`), rebuild only a low-density visual preview (`StepMultiplier = 2.0`) for extruded road/curb/junction geometry.
   - Defer Jolt physics collider cooking, `TerrainSplineCarver` recomposition, and `NavMesh` bound invalidation until `LeftReleased` / `GizmoFinished`, emitting a single coalesced Undo entry.

### 2.4 Multi-Spline Network & Patrol Contract (`"kite.spline.network/v1"`)
Add `kSplineNetworkInterfaceV1 = "kite.spline.network/v1"` to [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp):

- **Zero Breaking Schema Change:** Per-knot patrol metadata (`dwellTimeSec`, `speedHintMps`, `oneWayFlag`) maps cleanly onto existing `spline-native-v3` `CustomAttributes[8]` slots with helper constants.
- **Graph Queries:**
  - `GetSplineEndpoints(sceneId, splineUuid, outStartUuidOrZero, outEndUuidOrZero)` — adjacent `Junction` entities.
  - `GetJunctionArms(sceneId, junctionUuid, outArms, maxArms, outCount)` — connected splines, arm index, tangent polarity, and turn legality flags.
  - `GetNextPatrolSegment(sceneId, currentSplineUuid, atEnd, selectionMode, seed, outNextSplineUuid, outNextAtEnd)` — supports `RoundRobin`, `Random`, and `ClosestHeading` branch selection.
  - `GetKnotPatrolMeta(sceneId, splineUuid, knotIdx, outDwellSec, outSpeedHintMps, outOneWay)`.
- **Headless CLI:** `KiteCooker spline-inspect <scene_or_asset>` prints spline topology, knot counts, junction adjacency, and patrol hints for automated checks and AI tooling.

---

## 3. Part B — SDK-Native `Plugins/AI` (`Plugins/AI/AI.kiteplugin`, `v1.0.0`)

### 3.1 Plugin Module Layout
```text
Plugins/AI/
├── AI.kiteplugin
├── CMakeLists.txt
├── Runtime/
│   ├── include/
│   └── src/
│       ├── AIPluginRuntime.cpp
│       ├── BehaviorTreeAsset.cpp
│       ├── BehaviorTreeVM.cpp
│       ├── AIPerceptionSystem.cpp
│       ├── AIEnvironmentQuery.cpp
│       └── AIPatrolNavigation.cpp
└── Editor/
    ├── include/
    └── src/
        ├── AIPluginEditor.cpp
        ├── AIDebugPanel.cpp
        └── AIDebugOverlay.cpp
```

### 3.2 PluginBus Contracts (`Engine/PluginSDK/include/Kite/Contracts/AIPluginContracts.hpp`)
- `kAIPerceptionInterfaceV1 = "kite.ai.perception/v1"` — `ReportNoiseStimulus(sceneId, sourceEntity, pos3, loudness, tagHash)`, `ReportDamageStimulus(sceneId, victimEntity, instigatorEntity, pos3, amount)`, `QueryThreatState(sceneId, agentEntity, outThreatState)`.
- `kAIAgentInterfaceV1 = "kite.ai.agent/v1"` — `GetBlackboardFloat/Bool/Vec3/Entity`, `SetBlackboardFloat/Bool/Vec3/Entity`, `RequestGoalMove(sceneId, agentEntity, targetPos3)`, `PauseBehaviorTree(sceneId, agentEntity, paused)`.
- **Pub/Sub Topics:**
  - `"ai.perception.target_spotted"`
  - `"ai.perception.target_lost"`
  - `"ai.agent.action_triggered"`

### 3.3 ECS Components (Registered via M25 Reflection)
| Component TypeId | Purpose |
| :--- | :--- |
| `kite.ai/AIAgent` | References `BehaviorTree` `.kiteasset`, `NavAgentTypeId`, optional `PatrolSplineUUID`, patrol mode (`Loop`/`PingPong`/`NetworkRandom`), speed scale, and runtime enable flag. |
| `kite.ai/AIPerception` | Sight range, peripheral range, horizontal FOV degrees, eye height offset, awareness buildup/decay rates, hearing sensitivity, threat memory duration. |
| `kite.ai/AIStimulusSource` | Marks entities (player, bots, props) as detectable by Sight/Hearing teams (`TeamId`, `VisibilityScale`, `DefaultNoiseRadius`). |
| `kite.ai/AIEnvironmentQuery` | Configures default EQS-lite profile (`Ring`/`Grid`/`Cover`/`Spline` generator, radius, sample count `<= 64`, test weights). |

### 3.4 Text-First `AssetKind::BehaviorTree` (`.kiteasset` -> `KTDC BHTR`)
Add `AssetType::BehaviorTree` to [`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp) and `AssetKind::BehaviorTree` to [`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp). Example `.kiteasset` layout:

```text
Asset {
    Kind: BehaviorTree
    Version: 1
    Name: "BT_LyraBot"
}
Blackboard {
    Key TargetEntity : Entity = 0
    Key LastKnownPos : Vec3 = (0, 0, 0)
    Key AlertLevel : Float = 0.0
    Key HasLOS : Bool = false
    Key CoverPos : Vec3 = (0, 0, 0)
}
Tree {
    Selector "Root" {
        Service UpdatePerception { Interval: 0.15 }
        Sequence "Combat" {
            Decorator BlackboardCondition { Key: HasLOS, Op: IsTrue }
            Service RunEQS { Query: "TakeCover", Interval: 0.8, OutKey: CoverPos }
            Parallel "EngageAndMove" {
                Leaf MoveTo { TargetKey: CoverPos, AcceptanceRadius: 0.8 }
                Leaf FaceTarget { TargetKey: TargetEntity }
                Leaf EmitAction { Action: "FireBurst" }
            }
        }
        Sequence "Investigate" {
            Decorator BlackboardCondition { Key: AlertLevel, Op: GreaterThan, Value: 0.25 }
            Leaf Investigate { TargetKey: LastKnownPos, Timeout: 4.0 }
        }
        Leaf FollowSplinePatrol { SplineSource: AgentPatrolSpline, UseNetwork: true }
    }
}
```

- **Supported Node Set:**
  - *Composites:* `Selector`, `Sequence`, `Parallel`.
  - *Decorators:* `BlackboardCondition`, `Cooldown`, `Inverter`, `TimeLimit`, `Loop`.
  - *Services:* `UpdatePerception`, `RunEQS`.
  - *Leaf Tasks:* `MoveTo`, `FollowSplinePatrol`, `Wait`, `FaceTarget`, `Investigate`, `EmitAction`.
- **Zero-Alloc Runtime VM:** Parsed text or cooked `KTDC BHTR` compiles into a flat array of `BTNodePOD` + compact `BlackboardState` slots per agent. Steady-state ticking allocates **0 bytes** on the heap.

### 3.5 Perception Pipeline & Tactical EQS-lite
1. **Sight:** Checks distance, horizontal FOV / peripheral cone, and team filter first; only passing candidates consume the per-frame **LOS raycast budget** via `SDK::PhysicsServiceId = 4`. Updates continuous `Awareness [0..1]` with buildup/decay and stores `LastKnownPos` + memory expiry timer.
2. **Hearing & Damage:** Instant event ingestion via `kAIPerceptionInterfaceV1` (`ReportNoiseStimulus`, `ReportDamageStimulus`), boosting `AlertLevel` and writing `LastKnownPos`.
3. **Tactical EQS-lite:**
   - Generates up to `64` candidate positions (`Ring`, `Grid`, `Cover`, or `Spline`) and projects each onto NavMesh via `SDK::NavigationServiceId = 5`.
   - Applies weighted scorers: `DistanceToTarget` (sweet-spot curve), `LineOfSight`, `CoverFromThreat` (physics ray occlusion), `NavPathCost`, and `SplineProximity`.
   - Execution is staggered by M22 `SimulationScaleService` significance tiers so distant agents evaluate infrequently and dormant agents suspend cleanly.

### 3.6 Editor Debug UX, Cooking & Linting
- **Activity Rail Panel:** `"kite.ai/DebugPanel"` (`EditorPanelKind::UtilityPanel` via `SDK::EditorPanelServiceId = 12`), listing agents with active BT node path, live `Blackboard` readout, awareness meter, and toggle switches for overlays.
- **Viewport Debug Overlays (Default Off):** Sight cones (green/amber/red by awareness), Hearing rings, Nav/Patrol path lines, and EQS scored candidate dots (heatmap color ramp).
- **Cooker & Linter:** `AICooker` compiles `.kiteasset` `BehaviorTree` assets into `KTDC BHTR` chunks inside `KTPK` v2; `AssetLinter` emits:
  - `I001` — Unreferenced or undeclared `Blackboard` key in BT node.
  - `I002` — Empty composite or unreachable/orphaned BT node.
  - `I003` — `AIAgent` missing `BehaviorTree` asset or dangling `PatrolSplineUUID`.
  - `I004` — Invalid `AIPerception` FOV/range or `AIEnvironmentQuery` zero-weight/unbounded generator.
- **Headless CLI:** `KiteCooker ai-inspect <behavior_tree_or_scene>` validates and prints compiled BT node topology, blackboard slots, and agent bindings.

---

## 4. Performance Budgets & Verification Targets

| Metric | Target |
| :--- | :--- |
| Steady-state BT VM heap allocations per tick | `0` bytes |
| `100` active AI agents (BT + Navigation + budgeted Perception) | `<= 1.5 ms/frame` (Release CPU) |
| `500` staggered/dormant AI agents (M22 significance tiers) | `<= 2.5 ms/frame` (Release CPU) |
| Architecture rule check (`scripts/check_architecture.py`) | `0` violations |
| New/refactored `.cpp` TUs | `<= 1,000` lines/TU |
| `KITE_SCRIPT_ABI_VERSION` | `5` (unchanged) |
