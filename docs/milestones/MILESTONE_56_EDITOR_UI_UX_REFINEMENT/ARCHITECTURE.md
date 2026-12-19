# Milestone 56 — Editor UI & UX Refinement

- **Status:** Proposed (`Phase 85.0`–`85.3` — 4 release waves, 8 batches, 16 checkpoints `M56-A0.1` → `M56-D1.2`, covering 10 canonical requirements `C56-01`–`C56-10`).
- **Baseline:** Post-M40 Editor UI architecture, M41 plugin activity rail and tool modes, M55 Animation Studio 3.0, and the current `KiteEditorUI` graphite/amber theme.
- **Primary outcome:** Give KiteEditor a coherent, tool-grade visual identity and a calmer workflow across the main editor, core panels, and Animation Studio. Reduce visual noise, remove leftover hardcoded styling, and make common actions discoverable without changing engine or runtime behavior.
- **Execution plan:** [`PLAN.md`](PLAN.md).

## 1. Product intent

KiteEditor should feel like a focused creative tool. The interface will use a neutral matte graphite surface hierarchy, a restrained warm amber active accent, semantic colors for diagnostics, consistent SVG iconography, and clear information density. Visual hierarchy will come from layout, spacing, typography, and selection state.

The milestone keeps the existing dockable editor model and panel business logic. It concentrates on presentation contracts, workspace chrome, panel composition, interaction feedback, and animation authoring ergonomics.

## 2. Five resolved UX problems

### 2.1 Split visual language

`EditorTheme` already defines the desired graphite and amber palette. Several panels still use inline `ImVec4` values and direct `PushStyleColor` calls. M56 centralizes those values into theme tokens and shared widgets.

### 2.2 Excessive emphasis

Buttons, badges, selected cards, category labels, and status messages currently compete for attention. M56 assigns one visual weight to each interaction level. Primary actions use amber, diagnostics use semantic colors, and secondary actions use neutral surfaces.

### 2.3 Fragmented workspace chrome

The application bar, workspace tabs, viewport header, activity rail, and bottom dock each expose their own control patterns. M56 defines a single workspace shell with consistent height, spacing, icon size, tooltip behavior, and keyboard focus rules.

### 2.4 Weak contextual guidance

Empty panels, invalid asset states, and compile failures often expose technical messages without a next action. M56 adds centered empty states, inline validation, contextual action links, and a command palette.

### 2.5 Animation authoring friction

Animation Studio has strong underlying functionality, while its layout presents document commands, rig context, mode switching, preview controls, and timeline tools on the same visual plane. M56 introduces a context-aware studio shell and prioritizes the Clip workflow first.

## 3. Visual system contract

### 3.1 Surface hierarchy

| Token | Role | Value |
| --- | --- | --- |
| `BgVoid` | Outer frame and dock gaps | `#0C0C0C` |
| `BgInput` | Search fields and recessed wells | `#111111` |
| `BgPanel` | Panel bodies | `#181818` |
| `BgElevated` | Toolbars, cards, menus | `#202020` |
| `BgHeader` | Section and table headers | `#262626` |
| `BgHover` | Hover state | `#2E2E2E` |
| `BgActive` | Pressed and active neutral state | `#363636` |

### 3.2 Accent policy

- `AccentPrimary` is reserved for active tools, selection outlines, focus rings, and primary actions.
- `PlayGreen`, `WarningAmber`, `ErrorRed`, and `InfoBlue` represent state and diagnostics only.
- Category colors identify assets and components in small icon or footer areas.
- Saturated inline button colors and panel-specific blue/teal/green fills are removed.

### 3.3 Component primitives

`EditorWidgets` will provide the shared primitives below.

- `BeginWorkspaceBar`
- `BeginSegmentedGroup`
- `IconButton`
- `SectionHeader`
- `PropertyRow`
- `BeginComponentCard`
- `DrawRecessedWell`
- `DrawEmptyState`
- `DrawValidationBadge`
- `TooltipIfHovered`

Each primitive owns padding, rounding, border, hover, active, disabled, and DPI behavior. Panels supply content and semantic intent.

## 4. Workspace composition

```text
┌─────────────────────────────────────────────────────────────┐
│ Project breadcrumb | workspace tabs | search | play | build  │
├───────┬───────────────────────────────────────────┬───────────┤
│ Rail  │                                           │ Inspector │
│       │              primary viewport             │           │
│       │                                           │           │
│       ├───────────────────────────────────────────┤           │
│       │       context toolbar / transport        │           │
├───────┴───────────────────────────────────────────┴───────────┤
│ Content browser, timeline, console, or profiler bottom dock   │
└─────────────────────────────────────────────────────────────┘
```

- The top bar contains project-level actions and workspace navigation.
- The activity rail contains editor domains and plugin tools.
- The viewport header contains only viewport actions.
- The inspector responds to the current selection.
- The bottom dock hosts timeline, console, profiler, and asset views.
- Dock layout, active workspace, panel visibility, and splitter positions persist per project.

## 5. Animation Studio UX contract

### 5.1 Shared shell

`AnimationStudioPanel` keeps its existing documents and preview pipelines. The new shell separates the following regions.

- Asset breadcrumb and document status
- Activity rail for Rig, Clip, Controller, Retarget, Montage, and Rig Graph
- Preview viewport with compact overlay toolbar
- Context inspector
- Collapsible outliner
- Bottom timeline or graph drawer

### 5.2 Clip-first workflow

The Clip workflow receives the first visual pass. The timeline exposes Dope Sheet, Curves, Events, Markers, and Motion Warp views. Track groups support pin, mute, lock, isolate, search, snapping, and selection. Transport shows frame, timecode, FPS, speed, loop state, and playback controls in one compact group.

### 5.3 Other authoring modes

- Controller uses a state list, graph canvas, context inspector, and telemetry drawer.
- Retarget uses source and target previews, a mapping table, and diagnostics grouped by chain.
- Montage uses section flow, interval tracks, and notify state editing.
- Rig Graph uses a node canvas, node inspector, and viewport constraint gizmos.
- Rig uses a bone outliner, preview viewport, and bone property inspector.

## 6. Scope boundaries

### Included

- `EditorTheme`, `EditorWidgets`, `EditorIconAtlas`, and shared editor chrome.
- `EditorMenuBar`, `EditorWorkspaceTabs`, activity rail integration, viewport header, dock persistence, and command palette.
- `SceneHierarchyPanel`, `AssetInspector`, `ContentBrowserPanel`, `ConsolePanel`, `AssetPreviewPanel`, and Animation Studio presentation layers.
- UI state, keyboard navigation, tooltips, empty states, validation presentation, and visual regression captures.

### Excluded

- Runtime rendering and gameplay behavior.
- Animation evaluation, PoseVM bytecode, asset serialization formats, and cooker output.
- New scene, material, VFX, physics, or animation runtime capabilities.
- A frameless custom operating-system window or a replacement for Dear ImGui.

## 7. Layer ownership

| Layer | Ownership in M56 | Boundary |
| --- | --- | --- |
| `Editor/UI` | Theme tokens, widgets, icon atlas usage, workspace shell, panel presentation, visual regression helpers | No runtime behavior or engine domain state |
| `Editor` | Menu bar, workspace tabs, dock layout persistence, command routing, shortcut registration | Calls `KiteEditorUI` contracts |
| `Engine/Animation` | Unchanged | No UI dependency |
| `Runtime` | Unchanged | No `imgui.h`, editor fonts, or editor icons |
| `Tests` | Theme, layout, icon DPI, shortcut, and visual scorecard tests | No shipping runtime dependency |

## 8. Quality bar

- One active accent across all core editor panels.
- Zero unexplained hardcoded colors in `Editor/UI/src` after the audit.
- Every icon-only control has a tooltip and keyboard focus label.
- All core panels have a useful empty state and a visible error recovery action.
- Layout remains usable from 1280×720 through 4K at 100%, 125%, 150%, and 200% DPI.
- Animation Clip authoring keeps the preview, timeline, and inspector readable at 1280×720.
- No new per-frame allocations in steady-state panel rendering.
- Existing editor and animation behavior remains compatible.
