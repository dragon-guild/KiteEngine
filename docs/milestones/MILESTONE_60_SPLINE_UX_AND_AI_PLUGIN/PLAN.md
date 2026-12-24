# Milestone 60 — Spline 2.5 Viewport Authoring UX & SDK-Native `Plugins/AI` Plan

- **Status:** Complete (`16/16` checkpoints — Waves 1–4; `Phase 89.0`–`89.3`, `4` Release Waves / `8` Batches `M60-A0`..`M60-D1` / `16` Atomic Checkpoints `M60-A0.1`..`M60-D1.2`).
- **Scorecard & Closure:** [`M60_SPLINE_AND_AI_SCORECARD.md`](../../reviews/M60_SPLINE_AND_AI_SCORECARD.md) · [`M60_CLOSURE_REPORT.md`](../../reviews/M60_CLOSURE_REPORT.md).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, upgrading `Plugins/Spline` viewport authoring UX and patrol/network contracts (Wave 1), building SDK-native `Plugins/AI` with text-first `BehaviorTree` assets and NavMesh/Spline patrol execution (Wave 2), adding Perception and Tactical EQS-lite (Wave 3), and shipping Editor debug tooling, `AICooker`, `AssetLinter` `I001`–`I004`, `LyraAniGym` AI Bot Showcase, and full verification (Wave 4).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests (`-L gpu -j 1`).

---

## Wave 1 — Spline 2.5 Viewport Authoring UX & Network Contract (`M60-A0.1`..`M60-A1.2`)

- [x] **M60-A0.1 (`C60-01`)** — Add `StructSize`-tiered `GetEntityDisplayName` to `SDK::EditorPanelService` ([`EditorPanel.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/EditorPanel.hpp) + host implementation), update `DrawTargetSplinePicker` in [`SplineEditorInspectors.cpp`](../../../Plugins/Spline/Editor/src/SplineEditorInspectors.cpp) to show readable entity names, decompose [`SplineEditorViewportTool.cpp`](../../../Plugins/Spline/Editor/src/SplineEditorViewportTool.cpp) into `SplineEditorViewportTool.cpp` / `SplineEditorSnapAndHandles.cpp` / `SplineEditorJunctionTool.cpp` (`<= 1,000`L/TU), and add live hover highlights, screen-space pick rings, and surface snap preview ray.
- [x] **M60-A0.2 (`C60-02`)** — Implement **magnetic endpoint-to-endpoint and endpoint-to-junction drag snapping** with Amber/Cyan visual snap rings, dashed tangent alignment guide, and Undo-wrapped auto-binding to existing `kite.spline/Junction` entities (or 1-click/auto `Junction` creation on endpoint merge).
- [x] **M60-A1.1 (`C60-03`)** — Add direct in-viewport **Width handles**, **Bank/Roll arc handle**, interactive **`kite.spline/Junction` viewport tool** (radius ring, arm length/angle, curb fillet handles), optional **Proportional Soft-Selection Falloff** (`Smoothstep`/`Gaussian`), and **fast drag-preview LOD** (`StepMultiplier = 2.0`) deferring Jolt/Terrain/NavMesh commits until mouse release with single coalesced Undo entries.
- [x] **M60-A1.2 (`C60-04`)** — Add `kSplineNetworkInterfaceV1 = "kite.spline.network/v1"` to [`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp) (multi-spline junction adjacency, branch routing, and per-knot patrol metadata mapped to `spline-native-v3` `CustomAttributes`), implement `KiteCooker spline-inspect`, and add `KiteM60SplineUxAndNetworkTests` (`-L cpu`).

## Wave 2 — `Plugins/AI` SDK-Native Foundation, Behavior Tree VM & Patrol (`M60-B0.1`..`M60-B1.2`)

- [x] **M60-B0.1 (`C60-05`)** — Add `AssetType::BehaviorTree` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::BehaviorTree` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)), author `Engine/PluginSDK/include/Kite/Contracts/AIPluginContracts.hpp` (`kAIPerceptionInterfaceV1`, `kAIAgentInterfaceV1`, Pub/Sub topics), and scaffold 100% SDK-native `Plugins/AI/AI.kiteplugin` (runtime + editor CMake targets).
- [x] **M60-B0.2 (`C60-06`)** — Implement the text `.kiteasset` `BehaviorTree` parser, validator, flat compiler (`BTNodePOD`), `BlackboardState`, and **zero-alloc steady-state `BehaviorTreeVM`** supporting `Selector`/`Sequence`/`Parallel`, Decorators (`BlackboardCondition`, `Cooldown`, `Inverter`, `TimeLimit`, `Loop`), Services, and Leaf Tasks (`MoveTo`, `FollowSplinePatrol`, `Wait`, `FaceTarget`, `Investigate`, `EmitAction`).
- [x] **M60-B1.1 (`C60-07`)** — Register M25-reflected `kite.ai/AIAgent` component, bind `MoveTo` and `FollowSplinePatrol` execution to `SDK::NavigationServiceId = 5` and `"kite.spline.network/v1"` (supporting `Loop`, `PingPong`, and `NetworkRandom` junction routing with dwell times and speed hints), and wire **M22 `SimulationScaleService` dormancy & significance tiering**.
- [x] **M60-B1.2 (`C60-08`)** — Add `KiteM60BehaviorTreeAndPatrolTests` (`-L cpu`) covering `.kiteasset` round-trip, composite/decorator semantics, zero-alloc VM tick verification, multi-spline junction patrol routing, and M22 dormancy suspension/resume.

## Wave 3 — AI Perception, Tactical EQS-lite & Gameplay Bridge (`M60-C0.1`..`M60-C1.2`)

- [x] **M60-C0.1 (`C60-09`)** — Implement `kite.ai/AIPerception` and `kite.ai/AIStimulusSource` with Sight cone (distance, horizontal FOV, peripheral range, team filter), budgeted Jolt LOS occlusion raycasts via `SDK::PhysicsServiceId = 4`, continuous `Awareness [0..1]` buildup/decay, and threat memory decay.
- [x] **M60-C0.2 (`C60-10`)** — Implement Hearing and Damage stimulus ingestion via `kAIPerceptionInterfaceV1`, emit `"ai.perception.target_spotted"` / `"ai.perception.target_lost"` / `"ai.agent.action_triggered"` on `SDK::PluginBusServiceId = 10`, and wire `UpdatePerception`, `Investigate`, `FaceTarget`, and `EmitAction` BT nodes.
- [x] **M60-C1.1 (`C60-11`)** — Implement `kite.ai/AIEnvironmentQuery` (Tactical EQS-lite): NavMesh-projected `Ring`/`Grid`/`Cover`/`Spline` candidate generators (`<= 64` candidates), weighted scorers (`DistanceToTarget`, `LineOfSight`, `CoverFromThreat`, `NavPathCost`, `SplineProximity`), `RunEQS` service, and M22-staggered throttling.
- [x] **M60-C1.2 (`C60-12`)** — Expose clean ABI-v5-safe `ScriptableEntity` / `PluginBus` helpers (`ReportNoiseStimulus`, `ReportDamageStimulus`, blackboard accessors) and add `KiteM60PerceptionAndEqsTests` (`-L cpu`) covering Sight occlusion, Hearing/Damage memory, EQS cover scoring, and `100`/`500`-agent CPU budgets.

## Wave 4 — Editor Debug Panel, `AICooker`, `AssetLinter`, Showcase & Closure (`M60-D0.1`..`M60-D1.2`)

- [x] **M60-D0.1 (`C60-13`)** — Build Activity Rail Utility Panel `"kite.ai/DebugPanel"` (`SDK::EditorPanelServiceId = 12`, Matte Graphite/Amber styling) showing live active BT node path, `Blackboard` inspector, awareness readout, and default-off Viewport Debug Overlays (Sight cones, Hearing rings, Nav/Patrol path, EQS candidate score dots).
- [x] **M60-D0.2 (`C60-14`)** — Implement `AICooker` (`KTDC BHTR` payload inside `KTPK` v2), `AssetLinter` diagnostics `I001`–`I004`, `KiteCooker ai-inspect` CLI, and strict VFS runtime loading parity verified via `verify_runtime_export.py`.
- [x] **M60-D1.1 (`C60-15`)** — Author the **`LyraAniGym` AI Patrol & Combat Bot Showcase** (reusing `Lyra_Manny_Controller` from M59) demonstrating spline-network patrol with a junction, Sight/Hearing detection, cover EQS selection, and combat action triggers.
- [x] **M60-D1.2 (`C60-16`)** — Run Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), relevant GPU tests (`-j 1`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M60_SPLINE_AND_AI_SCORECARD.md` and `docs/reviews/M60_CLOSURE_REPORT.md` (labeling manual interactive UI walkthroughs honestly if `NOT RUN`).

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| Spline 2.5 UX & Network CPU Tests | `KiteM60SplineUxAndNetworkTests` + `SplinePluginTests` + `M42Spline*` (Debug & Release, `-L cpu`, `4/4` PASS) | PASS |
| Behavior Tree & Patrol CPU Tests | `KiteM60BehaviorTreeAndPatrolTests` (Debug `0.09 s`, Release `0.07 s` — `0` allocs/1,000 ticks, junction patrol) | PASS |
| Perception, EQS & Budget CPU Tests | `KiteM60PerceptionAndEqsTests` (Debug `0.44 s`, Release `0.05 s` — `100` active `0.01188 ms/frame`, `500` staggered `0.0204133 ms/frame`) | PASS |
| Cooker, Linter (`I001`–`I004`) & Export | `KiteM60AICookerAndEditorTests` (Debug `0.31 s`, Release `0.29 s`), `KiteCooker ai-inspect` (`exit=0`, `0.02 s`), `LyraAniGym` `lint` (`0` errors) | PASS |
| Architecture & TU Audit | `python scripts/check_architecture.py` (`1560` files, `38` CMake, `0` violations) & `20/20` `.cpp` TUs `<= 816L` (`TU_OVER_1000=0`) | PASS |
| Interactive Viewport UX Walkthrough | Manual drag-snap, Width/Roll/Junction handles & `"kite.ai/DebugPanel"` in `KiteEditor` | NOT RUN |
