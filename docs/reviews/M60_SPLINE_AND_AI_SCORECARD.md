# Milestone 60 Scorecard — Spline 2.5 Viewport Authoring UX & SDK-Native `Plugins/AI`

- **Status:** Complete (`16/16` checkpoints — Waves 1–4; Phase `89.0`–`89.3`).
- **Branch:** `main` (local commits only; not pushed).
- **Date:** 2026-12-24
- **Interactive Desktop GUI Walkthrough:** `NOT RUN` (manual drag-snapping, Width/Roll/Junction handles, and `"kite.ai/DebugPanel"` rendering inside interactive `KiteEditor.exe` were not executed in this headless run).

---

## 1. Automated Test Matrix (Debug & Release, `-L cpu -j 8`)

| Test Suite | Debug Duration | Release Duration | Key Coverage | Status |
| :--- | :---: | :---: | :--- | :---: |
| `SplinePluginTests` | `0.18 s` | `0.15 s` | Core Spline plugin load/runtime regression | PASS |
| `M42SplineMathAndCacheTests` | `2.14 s` | `0.30 s` | Spline math, curvature & cache invariants | PASS |
| `M42SplineEditorAuthoringTests` | `0.14 s` | `0.16 s` | Spline editor inspector, mode panel & tool hooks | PASS |
| `KiteM60SplineUxAndNetworkTests` | `0.30 s` | `0.22 s` | `GetEntityDisplayName`, magnetic snap/junction, `kite.spline.network/v1`, `spline-inspect` CLI | PASS |
| `KiteM60BehaviorTreeAndPatrolTests` | `0.09 s` | `0.07 s` | `.kiteasset` + `KTDC BHTR` round-trip, VM semantics, `0` allocs/1,000 ticks, Spline A→Junction→Spline B patrol | PASS |
| `KiteM60PerceptionAndEqsTests` | `0.44 s` | `0.05 s` | Sight cone + Jolt wall occlusion, Hearing/Damage memory decay, PluginBus events, EQS cover scoring, `WorldQueryRegistry` AI bridge, `100`/`500`-agent CPU budgets | PASS |
| `KiteM60AICookerAndEditorTests` | `0.31 s` | `0.29 s` | `AICooker` `BHTR` ↔ `AIRuntime` parity, `AssetLinter` `I001`–`I004`, `ai-inspect` text/JSON, `AIEditor` panel registration & headless draw | PASS |
| `KiteM59AnimatorArchitectureTests` | `5.39 s` | `0.97 s` | Non-regression of M59 Animator Architecture 3.5 | PASS |
| **Total (`8` suites)** | **`5.44 s` real** (`8/8`) | **`1.02 s` real** (`8/8`) | **`100%` passed, `0` failed** | **PASS** |

---

## 2. Performance & Allocation Gates

| Metric | Budget | Measured (Debug) | Measured (Release) | Status |
| :--- | :---: | :---: | :---: | :---: |
| `BehaviorTreeVM::Tick()` steady-state allocations (`1,000` ticks) | `0` allocs | `0` allocs | — (verified in Debug) | PASS |
| `100` active AI agents (`60` frames) | `<= 1.5 ms/frame` (Release) | `0.205842 ms/frame` | **`0.01188 ms/frame`** | PASS (`126×` headroom) |
| `500` M22-staggered/dormant AI agents (`60` frames) | `<= 2.5 ms/frame` (Release) | `0.303747 ms/frame` | **`0.0204133 ms/frame`** | PASS (`122×` headroom) |
| `EQS RunEQS` cover selection behind `CoverWall` (`z = -3.0`, threat `z = -12.0`) | Occluded (`z > -3.0`) | `(4.24264, 0, 4.24264)` | `(4.24264, 0, 4.24264)` | PASS |

*(Note: Debug/Release standalone runs of `KiteM60PerceptionAndEqsTests` recorded `0.36 s` Debug / `0.15 s` Release individually, and `0.44 s` Debug / `0.05 s` Release inside parallel `-j 8` CTest.)*

---

## 3. CLI, Linter & Sample Verification

| Check | Command | Result | Status |
| :--- | :--- | :--- | :---: |
| Release `ai-inspect` (`BT_LyraPatrolBot.kiteasset`) | `KiteCooker.exe ai-inspect Samples/LyraAniGym/Content/ai/BT_LyraPatrolBot.kiteasset --format json` | `exit=0`, `0.02 s`, `"ok":true`, `1820` BHTR bytes, `7` BB keys, `20` nodes | PASS |
| Debug `ai-inspect` (`BT_LyraPatrolBot.kiteasset`) | `KiteCooker.exe ai-inspect Samples/LyraAniGym/Content/ai/BT_LyraPatrolBot.kiteasset --format json` | `exit=0`, `0.06 s`, `"ok":true`, `1820` BHTR bytes, `7` BB keys, `20` nodes | PASS |
| `LyraAniGym` Project Lint | `KiteCooker.exe lint --project Samples/LyraAniGym/LyraAniGym.kiteproj` | `PASS [Development]: 0 errors, 2 warnings` (2 pre-existing `A008` warnings; `0` `I001`–`I004`) | PASS |
| `AssetLinter` AI Rules | `KiteM60AICookerAndEditorTests` crafted fixtures | `I001`, `I002`, `I003`, `I004` all emitted accurately | PASS |

---

## 4. Architecture & Translation Unit Line-Count Audit

- **`python scripts/check_architecture.py`:** `Files scanned: 1560; CMake files: 38` → **`KITE_ARCH_CHECK PASS` (`0` violations)**.
- **`Plugins/Spline` & `Plugins/AI` SDK Isolation:** `0` `<imgui.h>`, `<Jolt/...>`, `<entt/...>`, or private `Engine/*` includes.
- **`Engine/Scene` ABI Stability:** `KITE_SCRIPT_ABI_VERSION == 5` preserved (non-virtual helpers routed via `WorldQueryRegistry::RegisterAIPluginBridge`).
- **TU Line-Count Audit (`<= 1,000` lines/TU, `TU_OVER_1000=0`):**

| Translation Unit | Lines | Status |
| :--- | :---: | :---: |
| `Plugins/Spline/Editor/src/SplineEditorViewportTool.cpp` | 646 | OK |
| `Plugins/Spline/Editor/src/SplineEditorSnapAndHandles.cpp` | 663 | OK |
| `Plugins/Spline/Editor/src/SplineEditorJunctionTool.cpp` | 217 | OK |
| `Plugins/Spline/Runtime/src/SplineRuntimeExportsV2.cpp` | 131 | OK |
| `Plugins/Spline/Runtime/src/SplineRuntimeBusAndQueries.cpp` | 816 | OK |
| `Tools/KiteCooker/src/SplineCli.cpp` | 347 | OK |
| `Plugins/AI/Runtime/src/AIPluginRuntime.cpp` | 86 | OK |
| `Plugins/AI/Runtime/src/BehaviorTreeAsset.cpp` | 566 | OK |
| `Plugins/AI/Runtime/src/BehaviorTreeVM.cpp` | 339 | OK |
| `Plugins/AI/Runtime/src/AIPatrolNavigation.cpp` | 543 | OK |
| `Plugins/AI/Runtime/src/AIPerceptionSystem.cpp` | 423 | OK |
| `Plugins/AI/Runtime/src/AIEnvironmentQuery.cpp` | 244 | OK |
| `Plugins/AI/Runtime/src/AIRuntimeExports.cpp` | 252 | OK |
| `Plugins/AI/Editor/src/AIPluginEditor.cpp` | 118 | OK |
| `Plugins/AI/Editor/src/AIDebugPanel.cpp` | 263 | OK |
| `Plugins/AI/Editor/src/AIDebugOverlay.cpp` | 153 | OK |
| `Engine/Cooker/src/AICooker.cpp` | 509 | OK |
| `Engine/Cooker/src/AssetLinter_AI.cpp` | 219 | OK |
| `Tools/KiteCooker/src/AICli.cpp` | 213 | OK |
| `Samples/LyraAniGym/Source/LyraAIBotScript.cpp` | 63 | OK |
