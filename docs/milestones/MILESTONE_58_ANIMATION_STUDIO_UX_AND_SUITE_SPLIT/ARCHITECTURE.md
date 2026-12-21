# Milestone 58 — Animation Studio UX Overhaul, Control Rig Studio & Retarget Tool

- **Status:** Completed & Verified (`16/16` checkpoints — `Phase 87.0`–`87.3`, `4` Release Waves / `8` Batches `M58-A0`..`M58-D1` / `16` Atomic Checkpoints `M58-A0.1`..`M58-D1.2`, covering `16` Canonical Requirements `C58-01`..`C58-16`; interactive desktop GUI walkthrough `NOT RUN`; see [`M58_CLOSURE_REPORT.md`](../../reviews/M58_CLOSURE_REPORT.md)).
- **Baseline:** Post-M55 (`PoseVM`, `AnimationMontage`, `RigGraphVM`), M56 (`EditorTheme` Matte Graphite & Warm Amber, `EditorWidgets_Chrome`, workspace shell), and M57 (Control Rig 2.0 `RigGraphEditorDocument`, `RigGraphSequence`, `RigGraphBackwardSolver`, `RigGraphClipBaker`).
- **Primary Outcome:** Eliminate beginner friction and god-class bloat in `AnimationStudioPanel` by decomposing animation authoring into three focused, approachable studios backed by one reusable `SkeletalPreviewViewport` host:
  1. A streamlined 3-mode **Animation Studio** (`Skeleton | Animations | Animator`) with an inline Character Asset Browser and direct 3D manipulation.
  2. A dedicated **Control Rig Studio** (`WorkspaceTabKind::ControlRig`).
  3. A guided 3-step **Retarget Tool** (`WorkspaceTabKind::Retarget`).
- **Scope Boundary:** Pure Editor UI/UX & workspace architecture refactor (`Editor/UI` + `Editor/src` + `Tests`). Zero runtime rendering, `PoseVM`, `RigGraphVM`, `.kiteasset` schema, `KTDC`, or `KiteRuntime` binary changes. Zero `RHI`, `Engine/Scene`, or `<imgui.h>` leakage into `Engine/Animation`.
- **Execution Plan:** [`PLAN.md`](PLAN.md).

---

## 1. UX Problems Resolved & Progressive Disclosure Strategy

The current 6-mode `AnimationStudioPanel` (`Rig | Clip | Controller | Retarget | Montage | RigGraph`) groups every animation capability under one skeleton-centric tab. While structurally similar to Unreal's Persona, the current implementation introduces four concrete usability problems:

1. **No Inline Asset Discovery ("Dead-End" Mode Switching):**
   - `AnimationStudioState.cpp` already scans compatible meshes and clips via `DiscoverCompatiblePreviewMeshes()` and `DiscoverCompatibleClipPaths()`, yet never surfaces them in the UI. Switching to `Clip` or `Controller` opens an empty `NewClip` / `NewController` document, forcing users back to the Scene tab's Content Browser to open existing assets.
2. **Mixed Single-File vs. Hidden Multi-Document Mental Model:**
   - The workspace tab displays the skeleton name (e.g., `Lyra_Manny_Skeleton`), while the toolbar exposes `Undo / Redo / Save / Save As` for whichever hidden sub-document (`m_ClipDoc`, `m_ControllerDoc`, `m_RetargetDoc`, `m_MontageDef`, `m_RigGraphDoc`) happens to match the active mode. Users cannot immediately tell which asset `Save` writes, or why `Save` appears when inspecting an immutable Skeleton.
3. **Six-Mode Cognitive Overload:**
   - Everyday 1-rig workflows (`Rig`, `Clip`, `Controller`, `Montage`) sit on the same toolbar plane as two fundamentally different specialist workflows: **Retarget** (operates symmetrically on *two* distinct skeletons) and **RigGraph** (visual Control Rig programming with Forward/Backward Solve graphs).
4. **Read-Only Viewport & Bone-Tree Friction:**
   - Selecting a bone in `Rig` mode only displays static bind/posed coordinates with no interactive FK pose gizmo. The joint tree renders every auxiliary bone (`ik_*`, `vb_*`, `twist_*`, `FBX_Node_0`) alongside core anatomy, overwhelming newcomers. In `Clip` mode, inserting a keyframe requires picking bone names from a dropdown rather than posing directly on the character.

**Design Principle — Progressive Disclosure:** Show the 80% daily character workflow cleanly upfront inside **Animation Studio**, keep specialist workflows (**Control Rig Studio**, **Retarget Tool**) one click away as dedicated workspaces, never silently spawn empty documents, and replace dropdown-heavy authoring with direct 3D manipulation.

---

## 2. Shared Preview Foundation (`SkeletalPreviewViewport`)

The existing 1,831-line `Editor/UI/src/AnimationStudioPreview.cpp` is extracted into a reusable, self-contained viewport host shared by all three studios:

- `Editor/UI/include/Kite/SkeletalPreviewViewport.hpp`
- `Editor/UI/src/SkeletalPreviewViewport.cpp` (`<= 1,000` lines)
- `Editor/UI/src/SkeletalPreviewOverlay.cpp` (`<= 1,000` lines)

### Responsibilities & Public Contract

- **Isolated 3D Scene & Targets:** Owns a private preview `Scene`, `RHIViewportDescriptor`, headless `RHIViewTargets`, key/fill lights, pedestal, and lighting sync against `SceneRenderSettings`. Exposes `ReleaseSecondaryTargets()` / `ReleaseResources()` so inactive tabs do not hold offscreen GPU memory.
- **Camera & Dual-Viewport Sync:** Orbit/pan/zoom/focus camera (`SetCameraOrbit`, `GetCameraState`, `FocusBounds`, `ResetCamera`) with explicit camera-sync callbacks so `RetargetToolPanel` can mirror Source ↔ Target framing without duplicating scene logic.
- **Rig, Mesh, Morph & Socket Binding:** Binds a `Skeleton`, compatible `SkeletalMeshDefinition`, preview morph target weights (`SetMorphWeight`), and socket preview prop attachment (`SetSocketPreview`).
- **Bone Overlay & CPU Picking:** Draws `Octahedral`, `Stick`, or `Wire` bone overlays, highlights hovered/selected joints, supports external highlight sync (for dual-viewport Retarget hover), and performs CPU bone picking (`ProjectBoneToNormalized`, `PickBoneAtNormalized`).
- **Interactive FK Bone Pose Override Buffer & `ImGuizmo` Hook:** Stores temporary local bone overrides (`glm::vec3`/`glm::quat`) applied atop either bind pose or sampled clip pose. Renders an `ImGuizmo` Rotate/Translate gizmo (`W`/`E`) for the selected bone, suppresses camera orbit while dragging, and provides `ResetBoneOverride`, `ResetAllBoneOverrides`, and an edit-commit callback so `Skeleton` mode can test skinning deformation and `Animations` mode can keyframe directly via `K` or `Auto-Key`.
- **Extensible Debug-Line Callback:** Accepts a callback appending `RenderDebugLine` entries per frame (used by `AnimationStudioPanel` for IK/Spring gizmos, `ControlRigStudioPanel` for wireframe control shapes/constraints, and `RetargetToolPanel` for alignment indicators).

---

## 3. Workspace Tab Routing & Document Guard Contract

`EditorLayer::WorkspaceTabKind` (`Editor/src/EditorLayer.hpp`) is expanded from one animation tab kind to three distinct studio tab kinds:

| `AssetKind` | Target `WorkspaceTabKind` | Owning Panel | Tab Reuse / Matching Rule |
| :--- | :--- | :--- | :--- |
| `Skeleton` | `WorkspaceTabKind::Animation` | `AnimationStudioPanel` | Reuse tab matching Skeleton path or `CompatibilitySignature`. |
| `SkeletalMesh` | `WorkspaceTabKind::Animation` | `AnimationStudioPanel` | Reuse tab matching referenced Skeleton. |
| `AnimationClip` | `WorkspaceTabKind::Animation` | `AnimationStudioPanel` | Reuse tab matching referenced Skeleton / signature; open in `Animations` mode. |
| `AnimationMontage` | `WorkspaceTabKind::Animation` | `AnimationStudioPanel` | Reuse tab matching referenced Skeleton / signature; open in `Animations` mode. *(Fixes existing `AnimationMontage` omission in `FindCompatibleAnimationTab` and `HasOpenAssetPath()`.)* |
| `AnimatorController` | `WorkspaceTabKind::Animation` | `AnimationStudioPanel` | Reuse tab matching referenced Skeleton / signature; open in `Animator` mode. |
| `AnimationRigGraph` | `WorkspaceTabKind::ControlRig` | `ControlRigStudioPanel` | Keyed by `.riggraph` asset path (one tab per rig graph document). |
| `AnimationRetargetProfile` | `WorkspaceTabKind::Retarget` | `RetargetToolPanel` | Keyed by `.retarget` asset path (one tab per retarget profile). |

All dirty-state prompts route through `EditorLayer::m_DocumentGuard` (`CheckDocuments` in `PluginWorkflow.cpp`) with distinct document key prefixes: `animation-studio/<tabID>/<clip|montage|controller>`, `control-rig/<tabID>`, and `retarget-tool/<tabID>`.

```mermaid
flowchart LR
    subgraph Entry ["Entrypoints"]
        CB["Content Browser / Asset Inspector"]
        Menu["Window & Tools Menu / Command Palette"]
        Ctx["Context Menu: Retarget Animations..."]
        Shelf["Asset Shelf: Related Tools Links"]
    end

    subgraph Router ["EditorWorkspaceTabs & PluginWorkflow"]
        Route{"AssetKind / Action"}
    end

    subgraph Studios ["Focused Studio Workspaces"]
        Anim["Animation Studio (TabKind::Animation)\nSkeleton | Animations | Animator"]
        CRig["Control Rig Studio (TabKind::ControlRig)\n4-Pane RigGraph & Sequence Authoring"]
        Ret["Retarget Tool (TabKind::Retarget)\n3-Step Source/Target Wizard"]
    end

    subgraph Shared ["Shared Viewport Host (Editor/UI)"]
        VP["SkeletalPreviewViewport\n(Scene, RHI Targets, Picking, FK Gizmo)"]
    end

    subgraph Core ["Pure CPU Core (Level 2 - Engine/Animation)"]
        Docs["AnimationEditorDocument / AnimatorEditorDocument\nRigGraphEditorDocument / RetargetEditorDocument\nAnimationMontageDefinition / RigGraphSequence"]
    end

    CB --> Route
    Menu --> Route
    Ctx --> Route
    Shelf --> Route
    Route -->|"Skeleton / Mesh / Clip / Montage / Controller"| Anim
    Route -->|"AnimationRigGraph"| CRig
    Route -->|"AnimationRetargetProfile"| Ret
    Anim --> VP
    CRig --> VP
    Ret -->|"2x Synced Viewports"| VP
    Anim --> Docs
    CRig --> Docs
    Ret --> Docs
```

---

## 4. Studio 1 — Animation Studio (`AnimationStudioPanel`) Detailed UX & Layout

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ [Icon] Lyra_Manny_Skeleton / Walk_Fwd.kiteasset [Clip] | Undo Redo Save |    │
│                              [ Skeleton | Animations | Animator ] [Shelf][I] │
├──────────────────┬──────────────────────────────────────┬────────────────────┤
│ Character Assets │                                      │ Context Inspector  │
│ [Search...]      │                                      │                    │
│ ▾ Meshes (2)     │         SkeletalPreviewViewport      │  Mode-specific     │
│   Manny_Mesh     │                                      │  properties,       │
│ ▾ Clips (8)   [+]│    (Direct FK Gizmo, Bone Picking,   │  morphs, sockets,  │
│   Idle           │     Morph Preview, Bone Overlay)     │  selected key,     │
│ ● Walk_Fwd       │                                      │  or FSM node/edge  │
│ ▾ Montages (2)[+]│                                      │                    │
│   Attack_Combo   │──────────────────────────────────────│                    │
│ ▾ Controllers [+]│ |< < [Play] > [Loop] 1.0x | Walk_Fwd │                    │
│   Locomotion     ├──────────────────────────────────────┴────────────────────┤
│ ──────────────── │  Bottom Drawer (Animations mode: collapsible)             │
│ Related Tools:   │  Clip: Dope Sheet / Curves / Events / Sync / Motion Warp  │
│ [Control Rig]    │  Montage: Slot / Sections / NotifyStates / Motion Warp    │
│ [Retarget Tool]  │                                                           │
└──────────────────┴───────────────────────────────────────────────────────────┘
```

### Top Toolbar & Honest Document Status
- Left cluster displays `<Skeleton> / <ActiveFile>` plus an explicit asset-type pill (`Read-Only`, `Clip`, `Montage`, or `Controller`).
- `Undo`, `Redo`, `Save`, and `Save As...` only activate when an editable document is open and clearly identify which asset is being saved (eliminating ambiguity when inspecting a Skeleton).
- Right cluster houses the calm 3-mode switcher (`Skeleton | Animations | Animator`) plus `Shelf` (Asset Browser toggle) and `Inspector` toggles.

### Collapsible Left Character Asset Browser (`AnimationAssetShelfView.cpp`)
- Groups all assets compatible with the current Skeleton / `CompatibilitySignature`: **Meshes**, **Clips**, **Montages**, and **Controllers**.
- Provides live search filtering, `+ New` buttons per editable group, and a clean empty indicator when a group has no assets.
- **Single-click** on any Clip or Montage immediately previews it on the 3D viewport—even while staying in `Skeleton` mode to verify skinning and deformation.
- **Double-click** (or Edit button) switches to `Animations` or `Animator` mode with that asset open.
- **Drag-and-drop** Clips from the Asset Shelf straight onto the `Animator` FSM graph canvas to create states.
- Bottom **Related Tools** footer launches **Control Rig Studio** or **Retarget Tool** pre-populated with the current Skeleton.

### Mode 1: `Skeleton` (`Skeleton` / `SkeletalMesh`)
- **Smart Bone Tree Filter:** Defaults to **`Main Bones`** (hides auxiliary `ik_*`, `vb_*`, `twist_*`, `FBX_Node_*` nodes so beginners see ~20–30 anatomical joints) with a 1-click toggle to **`All (N)`**.
- **Interactive FK Pose Test:** Clicking a bone spawns the `ImGuizmo` Rotate/Translate gizmo in the viewport so artists can test skinning deformation directly, with `Reset Bone` and `Reset All`.
- **Preview & Inspection:** Morph Target sliders, Socket Preview attachment, Mesh & Material slot table, and Pose Search Debugger.
- **Read-Only Clarity:** Skeleton assets show a subtle `Read-Only` badge with `Save` disabled unless editing a dedicated document.

### Mode 2: `Animations` (Unifies `AnimationClip` + `AnimationMontage`)
- **Guided Empty State:** Opening `Animations` mode without an active Clip or Montage never silently creates `NewClip`. Instead, it presents a centered **Start Card** listing compatible Clips/Montages alongside **`+ New Clip`**, **`+ New Montage`**, and **`Import Motion`**.
- **Clip Authoring:** Reuses M56's collapsible Timeline Drawer (`Split`, `Dope Sheet`, `Curves`, Events, Sync Markers, Motion Warp windows, track search, filter pills, pin/mute/lock/isolate). Direct viewport FK gizmo edits can insert keyframes immediately via **`K`** or **`Auto-Key`** toggle—removing the mandatory bone-picker dropdown workflow.
- **Montage Authoring:** Uses the same unified preview & timeline framing with Slot selector, visual Section blocks, draggable NotifyState interval bars, and Motion Warp windows.

### Mode 3: `Animator` (`AnimatorController`)
- **Guided Empty State with Starter Templates:** Presents compatible Controllers plus **`+ Blank Controller`** and **`+ Locomotion Starter (Idle ↔ Walk ↔ Run)`** (pre-wired with a `Speed` float parameter and threshold transitions).
- **3-Column Layout:**
  - *Left:* 3D Preview + **Live Interactive Parameter Controls** (sliders/toggles/trigger buttons) + Pose VM Telemetry.
  - *Center:* FSM Node Graph & BlendSpace 1D/2D canvas accepting drag-and-drop Clips from the Asset Shelf.
  - *Right:* Tabbed authoring inspector (`Inspector`, `Parameters`, `Masks`, `Layers`, `Actions`).

---

## 5. Studio 2 — Control Rig Studio (`ControlRigStudioPanel`) Detailed UX & Layout

Control Rig programming (`AnimationRigGraph`) gets a dedicated workspace (`WorkspaceTabKind::ControlRig`) with all M57 Control Rig 2.0 features intact:

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ [Icon] Manny_ControlRig.riggraph | Fwd/Bwd | Compiled OK | Undo Redo Save |  │
│                                            [Bake & Open in Animation Studio] │
├──────────────────┬──────────────────────────────────────┬────────────────────┤
│ Rig Hierarchy    │                                      │ Context Inspector  │
│ [Search...]      │        SkeletalPreviewViewport       │                    │
│ ▾ Controls       │    + 3D Wireframe Control Shapes     │ Control properties │
│ ▾ Null Spaces    │    + CPU Pick + ImGuizmo (W/E/R/X)   │ (Limits, Space,    │
│ ▾ Bones          │    + Pose Bar: Reset | Mirror |      │  live test sliders)│
│                  │      Copy/Paste | Pose Presets       │        OR          │
│ [+ Control]      ├──────────────────────────────────────┤ Node opcode fields │
│ [+ Two-Bone IK]  │ [ Rig Graph ] [ Control Timeline ]   │        OR          │
│ [+ Aim/Look-At]  │ Switchable bottom drawer:            │ Compile diagnostic │
│ [+ Null]         │  - NodeCanvasWidget (Fwd / Bwd)      │ error badges       │
│ [Mirror L<->R]   │  - RigGraphSequence + Auto-Key       │                    │
│                  │  - Import Clip (Bwd) / Bake to Clip  │                    │
└──────────────────┴──────────────────────────────────────┴────────────────────┘
```

- **Guided Empty State:** When opened without a `.riggraph` file, displays a Target Skeleton picker, list of existing `.riggraph` assets, **`+ Blank Control Rig`**, and **`+ Starter Humanoid IK Rig`**.
- **Rig Hierarchy Wizards (`ControlRigHierarchyView.cpp`):** Preserves M57 Controls / Null Spaces / Bones tree, search, `+ Control from Bone`, `+ Null`, `Mirror L↔R`, and Delete, plus quick **`+ Two-Bone IK Chain`** and **`+ Aim/Look-At`** node wizards that wire common constraints without manual graph boilerplate.
- **Interactive 3D Control Viewport (`ControlRigViewportGizmos.cpp`):** Hosts `SkeletalPreviewViewport` with M57 wireframe shapes (`Circle`, `Box`, `Sphere`, `Diamond`, `Arrow`), CPU ray-picking, `ImGuizmo` (`W`/`E`/`R`, `X` Local/World) with limit clamping and coalesced Control Pose Undo/Redo, plus the compact Pose Tools bar (`Reset`, `Mirror L↔R`, `Copy/Paste`, named `PosePresets`).
- **Switchable Graph / Control Timeline Drawer (`ControlRigGraphCanvas.cpp` + `ControlRigSequenceTimeline.cpp`):** Switches cleanly between the 2D `NodeCanvasWidget` (Forward/Backward Solve tabs, typed pins, cycle rejection, wire-drop popup, error badges) and the **`RigGraphSequence` Timeline** (Auto-Key, `Import Clip via Backward Solve`, and 1-click **`Bake to Clip & Open in Animation Studio`**).
- **Context Inspector (`ControlRigInspectorView.cpp`):** Displays selected Control properties/limits/live test sliders, Node opcode parameters, or compile error details in one focused right pane.

---

## 6. Studio 3 — Retarget Tool (`RetargetToolPanel`) Detailed UX & Layout

Retargeting operates symmetrically on **two different skeletons** and therefore lives in a dedicated 3-step wizard (`WorkspaceTabKind::Retarget`):

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ [Icon] Mixamo_To_Manny.retarget  |  Undo Redo Save                           │
│  (1) Source & Target [2 Skels]  -->  (2) Map & Align [24/28]  -->  (3) Bake  │
├─────────────────────────────────────────────────────────┬────────────────────┤
│ [ Source Viewport ]          | [ Target Viewport ]      │   Step Panel       │
│  SkeletalPreviewViewport     |  SkeletalPreviewViewport │                    │
│  (Mixamo T-Pose)             |  (Manny A-Pose)          │  Step 1: Setup     │
│                              |                          │  Step 2: Map/Align │
│──────────────────────────────┴──────────────────────────│  Step 3: Diagnostics│
│ [Sync Cam] [Sync Play] [Live Runtime] | [Play] 0.4s/1.2s│   & Batch Bake     │
└─────────────────────────────────────────────────────────┴────────────────────┘
```

- **Step 1 — `Source & Target` (`RetargetStepSetupView.cpp`):** Symmetric Source and Target cards allowing independent Skeleton, Preview Mesh, and Source Clip selection (neither skeleton is hidden behind another tab's rig context). Shows compatibility summary and joint counts.
- **Step 2 — `Map Bones & Align Pose` (`RetargetStepMappingView.cpp`):**
  - 1-click **`Auto-Map Bones`** populates normalized joint matches across conventions (`mixamorig:*`, UE/Lyra, generic humanoid).
  - Chain-grouped mapping table (`Root`, `Spine`, `Head`, `Arms`, `Legs`, `Auxiliary`) with **Green / Amber / Red** coverage status badges using semantic `EditorTheme` tokens.
  - Hovering any mapping row or bone highlights the corresponding joint in **both** 3D viewports simultaneously.
  - Interactive **Reference Pose Alignment** lets users select a bone in either viewport and adjust its T-Pose ↔ A-Pose reference override with the `SkeletalPreviewViewport` FK gizmo, plus `Reset Reference Pose`.
- **Step 3 — `Preview & Bake` (`RetargetStepBakeView.cpp`):**
  - Controls `RootTranslationPolicy`, `TransformStrictness`, `SampleRate`, and live runtime vs. baked preview toggle.
  - Grouped Diagnostics checklist highlighting unmapped chains or scale anomalies.
  - Supports **Single Clip Bake** and **Batch Bake Multiple Clips** (multi-select compatible source clips → target output folder with per-clip pass/fail status summary).
  - Includes a 1-click **`Open Baked Clip in Animation Studio`** button routing straight into `WorkspaceTabKind::Animation` (`Animations` mode).
- **Entrypoints:** Double-clicking a `.retarget` asset, right-clicking a Skeleton or Clip in Content Browser → **`Retarget Animations...`**, the Animation Studio Asset Shelf **`Retarget Tool`** footer button, and the Editor `Window` / `Command Palette`.

---

## 7. Layered Module Ownership, TU Budgets & Non-Goals

| Layer | Module(s) | Owns in M58 | Must Exclude |
| :--- | :--- | :--- | :--- |
| **Level 2** | `Engine/Animation` | Unchanged pure-CPU documents, `Skeleton`, `PoseVM`, `RigGraphVM`, `RetargetEditorDocument`, `RigGraphSequence`, `RigGraphBackwardSolver`, `RigGraphClipBaker`. | All Editor UI, `RHI`, `Scene`, `<imgui.h>` |
| **Level 5** | `Editor/UI` (`KiteEditorUI`) | `SkeletalPreviewViewport*`, streamlined `AnimationStudioPanel` + `AnimationAssetShelfView.cpp`, `ControlRigStudioPanel` + `ControlRig*`, `RetargetToolPanel` + `RetargetStep*`. | Direct bypass of transactional editor documents |
| **Level 5** | `Editor/src` | `WorkspaceTabKind::{Animation, ControlRig, Retarget}`, `EditorWorkspaceTabs.cpp`, `PluginWorkflow.cpp` routing & document guards, `EditorMenuBar.cpp`, `ContentBrowserActions.cpp`, `AssetInspector.cpp`, `VisualCapture.cpp`. | Runtime gameplay / rendering changes |
| **Level 5** | `Tests` | Migrated `KiteM57ControlRigUITests` targeting `ControlRigStudioPanel` + new `KiteM58AnimationStudioSuiteTests`. | — |

### TU Size & Quality Contracts
- Every new or migrated `.cpp` file under `Editor/UI/src/` for `SkeletalPreviewViewport`, `AnimationStudio`, `ControlRigStudio`, and `RetargetTool` stays `<= 1,000` lines.
- All colors and chrome use `EditorTheme` tokens and `EditorWidgets_Chrome` primitives (`scripts/audit_editor_ui_colors.py` reports `0` unexplained literals).
- Zero `Engine/Animation`, `Engine/Scene`, `Engine/Cooker`, `.kiteasset` schema, `KTDC`, or `KiteRuntime` changes.
- Retired 6-mode code paths (`RigGraph` and `Retarget` state, separate `Montage` mode) are cleanly removed from `AnimationStudioPanel` once migrated.

### Explicit Non-Goals
- Changing runtime animation evaluation, `PoseVM` / `RigGraphVM` opcodes, or `KTDC` binary layouts.
- Replacing Dear ImGui or introducing a new windowing framework.
- Adding multi-track Sequencer cutscenes, facial RigLogic/LiveLink, or automatic mesh skin-weight binding inside the Engine (bare unrigged meshes remain rigged in external DCC tools such as Blender).
