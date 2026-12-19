# Milestone 56 — Editor UI & UX Refinement Plan

- **Status:** Completed & Verified (`16/16` checkpoints across Waves A–D; [`Scorecard`](../../reviews/M56_UI_UX_SCORECARD.md) · [`Closure Report`](../../reviews/M56_CLOSURE_REPORT.md)).
- **Architecture:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Verification policy:** Use the repository watchdog for multi-second builds, tests, and visual capture scripts. Keep GPU visual tests sequential.

## 1. Release waves

1. **Wave A, Visual foundation** in Phase `85.0` consolidates theme tokens, shared widgets, icon usage, and hardcoded color cleanup.
2. **Wave B, Workspace chrome** in Phase `85.1` establishes the application bar, workspace tabs, activity rail integration, viewport header, command palette, and persistent dock layout.
3. **Wave C, Panel and Animation Studio workflows** in Phase `85.2` updates core panels and introduces the context-aware Animation Studio shell with a Clip-first timeline workflow.
4. **Wave D, Accessibility and verification** in Phase `85.3` validates DPI, keyboard navigation, visual consistency, rendering cost, and regression behavior.

## 2. Atomic checkpoint schedule

### Wave A — Visual foundation

| Checkpoint | Req IDs | Primary files and targets | Deliverable and gate |
| --- | --- | --- | --- |
| `M56-A0.1` | `C56-01` | `Editor/UI/include/Kite/EditorTheme.hpp`, `Editor/UI/src/EditorTheme.cpp` | Add the complete surface, typography, spacing, focus, disabled, semantic, and status token set. Add a token validation test that rejects undefined panel colors. |
| `M56-A0.2` | `C56-01`, `C56-02` | `Editor/UI/include/Kite/EditorWidgets.hpp`, `Editor/UI/src/EditorWidgets.cpp` | Implement shared workspace bar, segmented group, icon button, section header, property row, component card, empty state, and validation badge primitives. |
| `M56-A1.1` | `C56-02` | `Editor/UI/src`, `Editor/src`, `scripts` | Audit and replace inline UI colors, inconsistent rounding, oversized accent fills, and duplicate icon drawing. Record zero unexplained hardcoded visual literals. |
| `M56-A1.2` | `C56-03` | `Editor/UI/src/EditorIconAtlas.cpp`, `Editor/UI/include/Kite/EditorIconAtlas.hpp`, `Tests` | Normalize icon size, tint, tooltip metadata, disabled state, and DPI atlas buckets at 100%–200% scale. |

### Wave B — Workspace chrome

| Checkpoint | Req IDs | Primary files and targets | Deliverable and gate |
| --- | --- | --- | --- |
| `M56-B0.1` | `C56-04` | `Editor/src/Services/EditorMenuBar.cpp`, `Editor/src/Services/EditorWorkspaceTabs.cpp`, `Editor/UI/src` | Build the calm top application bar with project breadcrumb, workspace tabs, save state, command search, play controls, compile state, and settings. |
| `M56-B0.2` | `C56-04`, `C56-05` | `Editor/src/Services/EditorWorkspaceTabs.cpp`, `Editor/src/EditorLayer.cpp`, `Editor/UI/src` | Integrate activity rail domains and plugin entries with consistent selected, hover, disabled, and tooltip states. |
| `M56-B1.1` | `C56-05` | `Editor/src/Services/ViewportController.cpp`, `Editor/UI/src/EditorWidgets.cpp` | Replace the viewport header with segmented tool, space, snap, grid, layout, and overlay controls. |
| `M56-B1.2` | `C56-06` | `Editor/src`, `Editor/UI/src`, `Editor/UI/include/Kite` | Persist dock layout, splitter positions, active workspace, panel visibility, and compact/comfortable density per project. Add `Ctrl+K` command palette routing. |

### Wave C — Core panels and Animation Studio

| Checkpoint | Req IDs | Primary files and targets | Deliverable and gate |
| --- | --- | --- | --- |
| `M56-C0.1` | `C56-07` | `Editor/UI/src/SceneHierarchyPanel.cpp`, `Editor/UI/src/AssetInspector.cpp` | Update hierarchy and inspector with three-column hierarchy rows, component icon badges, centered empty states, compact property rows, and context-aware actions. |
| `M56-C0.2` | `C56-07` | `Editor/UI/src/ContentBrowserPanel.cpp`, `Editor/UI/src/ContentBrowserCards.cpp`, `Editor/UI/src/ConsolePanel.cpp` | Apply shared cards, search wells, filter pills, folder treatment, console severity controls, and status messaging. |
| `M56-C1.1` | `C56-08`, `C56-09` | `Editor/UI/src/AnimationStudioPanel.cpp`, `Editor/UI/src/AnimationRigView.cpp`, `Editor/UI/include/Kite/AnimationStudioPanel.hpp` | Add the Animation Studio shell with asset breadcrumb, activity mode rail, preview overlay, context inspector, outliner, transport group, and collapsible bottom drawer. |
| `M56-C1.2` | `C56-09` | `Editor/UI/src/AnimationClipTimeline.cpp`, `Editor/UI/src/AnimationControllerGraphView.cpp`, `Editor/UI/src/AnimationRetargetView.cpp`, `Editor/UI/src/AnimationMontageView.cpp` | Deliver Clip-first timeline grouping, event/marker/motion-warp tracks, state graph inspector, retarget mapping presentation, and montage interval presentation using shared widgets. |

### Wave D — Accessibility and verification

| Checkpoint | Req IDs | Primary files and targets | Deliverable and gate |
| --- | --- | --- | --- |
| `M56-D0.1` | `C56-10` | `Editor/UI/src`, `Editor/src`, `Tests` | Add keyboard focus order, tooltip coverage, shortcut help overlay, text scaling checks, and high-contrast semantic status checks. |
| `M56-D0.2` | `C56-10` | `Tests`, `scripts` | Add layout contract tests for 1280×720, 1920×1080, 4K, and 100%–200% DPI. Verify no panel enters an unusable minimum-size state. |
| `M56-D1.1` | `C56-01`–`C56-09` | `Tests`, visual capture helpers, `docs/reviews` | Capture visual scorecards for core editor, Content Browser, Inspector, Console, Viewport, and all Animation Studio modes. Compare against approved baselines. |
| `M56-D1.2` | `C56-01`–`C56-10` | `Editor`, `Editor/UI`, `Tests`, `scripts/check_architecture.py` | Run Debug and Release builds, UI tests, animation regression tests, render smoke tests, architecture checks, and a frame-time audit. Publish `M56_UI_UX_SCORECARD.md` and `M56_CLOSURE_REPORT.md` when all gates pass. |

## 3. Requirement traceability

| Req ID | Requirement | Verification |
| --- | --- | --- |
| `C56-01` | Centralized visual tokens cover surfaces, typography, spacing, focus, disabled, semantic, and status states | Theme token tests and visual scorecard |
| `C56-02` | Shared widgets remove panel-specific chrome and repeated style code | Source audit and widget coverage tests |
| `C56-03` | Icon atlas provides consistent tint, size, tooltip metadata, and DPI behavior | Icon raster and DPI tests |
| `C56-04` | Top application bar presents project, workspace, save, play, build, search, and settings coherently | Layout contract and GUI capture |
| `C56-05` | Activity rail and viewport header share one interaction language | Shortcut, tooltip, and visual tests |
| `C56-06` | Workspace layout and command palette persist and route reliably | State persistence and command routing tests |
| `C56-07` | Hierarchy, Inspector, Content Browser, and Console use consistent panel composition | Core panel visual scorecard |
| `C56-08` | Animation Studio exposes context-aware shell regions without changing animation data behavior | Animation Studio GUI smoke tests |
| `C56-09` | Clip, Controller, Retarget, Montage, and Rig Graph authoring surfaces share the visual system | Per-mode visual scorecard |
| `C56-10` | UI remains accessible, DPI-safe, performant, and regression-tested | DPI, keyboard, frame-time, Debug, Release, and architecture gates |

## 4. Definition of done

- `16/16` checkpoints are complete.
- Core editor and Animation Studio use the shared visual primitives.
- The hardcoded color audit has no unexplained exceptions.
- Visual scorecards pass at the supported resolutions and DPI scales.
- Keyboard navigation and command palette cover the documented actions.
- Steady-state UI rendering introduces no measurable allocation regression.
- Existing scene, asset, animation, and runtime behavior passes regression suites.
- Architecture checks report zero new violations.
- The scorecard and closure report document any approved visual exceptions.
