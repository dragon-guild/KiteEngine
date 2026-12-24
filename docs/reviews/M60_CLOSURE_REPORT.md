# Milestone 60 Closure Report — Spline 2.5 Viewport Authoring UX & SDK-Native `Plugins/AI`

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4; Phase `89.0`–`89.3`).
- **Date:** 2026-12-24
- **Scorecard:** [`M60_SPLINE_AND_AI_SCORECARD.md`](M60_SPLINE_AND_AI_SCORECARD.md)
- **Plan / Architecture:** [`PLAN.md`](../milestones/MILESTONE_60_SPLINE_UX_AND_AI_PLUGIN/PLAN.md) · [`ARCHITECTURE.md`](../milestones/MILESTONE_60_SPLINE_UX_AND_AI_PLUGIN/ARCHITECTURE.md)
- **Manual Interactive GUI Walkthrough:** `NOT RUN` (all automated CPU CTest suites, Cooker/Linter checks, and headless `AIEditor` panel draw checks passed in both Debug and Release).

---

## Executive Summary

Milestone 60 delivered both major pillars cleanly within strict SDK-native plugin boundaries (`0` architecture violations across `1,560` files, all `20` new/refactored `.cpp` TUs `<= 816` lines, and `KITE_SCRIPT_ABI_VERSION == 5` preserved):

1. **Wave 1 — Spline 2.5 Viewport Authoring UX & Network Contract:** Added `SDK::EditorPanelService::GetEntityDisplayName`, decomposed `SplineEditorViewportTool.cpp` into 3 focused TUs, implemented magnetic endpoint/junction drag snapping with auto-junction binding, direct Width/Roll/Junction viewport handles, proportional soft-selection, fast drag-preview LOD, `"kite.spline.network/v1"` multi-spline junction routing with patrol metadata, and `KiteCooker spline-inspect`.
2. **Wave 2 — `Plugins/AI` Foundation, `BehaviorTreeVM` & Patrol:** Added `AssetType::BehaviorTree` / `AssetKind::BehaviorTree`, `AIPluginContracts.hpp`, 100% SDK-native `Plugins/AI/AI.kiteplugin`, text `.kiteasset` + binary `KTDC BHTR` codec, zero-allocation steady-state `BehaviorTreeVM` (`0` heap allocs across `1,000` ticks), `kite.ai/AIAgent`, `NavigationService` `MoveTo` + multi-spline junction patrol, and M22 dormancy/staggering.
3. **Wave 3 — Perception, Tactical EQS-lite & Gameplay Bridge:** Implemented `kite.ai/AIPerception` & `kite.ai/AIStimulusSource` (Sight cone + budgeted Jolt `CastRay` LOS, Hearing, Damage, threat memory decay, PluginBus topics), `kite.ai/AIEnvironmentQuery` (`Ring`/`Grid`/`Cover`/`Spline` generators, weighted scorers including `CoverFromThreat`), ABI-v5-safe `ScriptableEntity` AI helpers via `WorldQueryRegistry` + `PluginBusService`, and verified Release CPU budgets (`100` active: `0.01188 ms/frame`, `500` staggered: `0.0204133 ms/frame`).
4. **Wave 4 — Editor Debug Panel, `AICooker`, `AssetLinter`, Showcase & Closure:** Shipped `ai_brain.svg`, Activity Rail Utility Panel `"kite.ai/DebugPanel"`, 4 component inspectors, default-off viewport debug overlays, pure Level-5 `AICooker` (`KTDC BHTR` in `KTPK` v2), `AssetLinter` `I001`–`I004`, `KiteCooker ai-inspect` CLI, and the `LyraAniGym` AI patrol/combat bot showcase (`BT_LyraPatrolBot.kiteasset` + `LyraAIBotScript`).

---

## Checkpoint & Commit Ledger

| Wave | Checkpoint | Commit | Summary |
| :---: | :--- | :---: | :--- |
| Plan | Docs | `26ae5acf` | Plan M60 (Spline 2.5 UX & `Plugins/AI`) and M61 (Audio 2.0) |
| 1 | `M60-A0.1` (`C60-01`) | `d4bb025a` | `GetEntityDisplayName`, split viewport tool, hover/pick rings & snap ray UX |
| 1 | `M60-A0.2` (`C60-02`) | `b305de6a` | Magnetic endpoint/junction drag snapping and auto-junction binding |
| 1 | `M60-A1.1` (`C60-03`) | `4b3226bc` | In-viewport Width/Roll/Junction handles, proportional edit, drag-preview LOD |
| 1 | `M60-A1.2` (`C60-04`) | `34e5275b` | `kite.spline.network/v1`, patrol metadata, `spline-inspect` CLI, Wave 1 tests |
| 2 | `M60-B0.1` (`C60-05`) | `00495ecf` | `AssetKind::BehaviorTree`, `AIPluginContracts.hpp`, SDK-native `Plugins/AI` scaffold |
| 2 | `M60-B0.2` (`C60-06`) | `80b31677` | `BehaviorTree` text/binary (`KTDC BHTR`) codec & zero-alloc `BehaviorTreeVM` |
| 2 | `M60-B1.1` (`C60-07`) | `ca7a6bfc` | `AIAgent` wired to `NavigationService`, spline-network patrol, M22 dormancy |
| 2 | `M60-B1.2` (`C60-08`) | `215c04e8` | `KiteM60BehaviorTreeAndPatrolTests` (zero-alloc + junction patrol) |
| 3 | `M60-C0.1` & `M60-C0.2` | `cfde718d` | `AIPerception` (Sight/Jolt LOS, Hearing/Damage, memory decay, PluginBus events) |
| 3 | `M60-C1.1` (`C60-11`) | `e4e19418` | `AIEnvironmentQuery` tactical EQS-lite generators, weighted scorers & `RunEQS` |
| 3 | `M60-C1.2` (`C60-12`) | `191e5438` | ABI-v5 `ScriptableEntity` AI bridge via `WorldQueryRegistry` + Wave 3 tests |
| 4 | `M60-D0.1` (`C60-13`) | `e49eb552` | `ai_brain.svg`, C-ABI getters, `AIDebugPanel`, 4 inspectors & default-off overlays |
| 4 | `M60-D0.2` (`C60-14`) | `db06b113` | `AICooker` (`KTDC BHTR`), `AssetLinter` `I001`–`I004`, `ai-inspect` CLI & tests |
| 4 | `M60-D1.1` (`C60-15`) | `f64191b7` | `LyraAniGym` AI patrol & combat bot showcase (`BT_LyraPatrolBot.kiteasset`) |
| 4 | `M60-D1.2` (`C60-16`) | *(this commit)* | Full Debug/Release verification (`8/8` each), arch/TU audit, Scorecard & Closure |

---

## Verification Evidence

- **Release CTest (`-L cpu -j 8`):** `8/8` passed (`1.02 s` real).
- **Debug CTest (`-L cpu -j 8`):** `8/8` passed (`5.44 s` real).
- **Release `KiteCooker ai-inspect`:** `exit=0` (`0.02 s`, `1820` BHTR bytes, `7` BB keys, `20` nodes).
- **`KiteCooker lint --project Samples/LyraAniGym/LyraAniGym.kiteproj`:** `0 errors, 2 warnings` (pre-existing `A008`).
- **`python scripts/check_architecture.py`:** `1560` files, `38` CMake files, `KITE_ARCH_CHECK PASS` (`0` violations).
- **TU Line Audit:** `20/20` M60 `.cpp` TUs `<= 816` lines (`TU_OVER_1000=0`).

## Known Follow-Ups / Deferred

- **Interactive Editor Viewport Walkthrough (`NOT RUN`):** Visually exercising magnetic snap rings, Width/Roll/Junction handles, proportional edit falloff, and live `"kite.ai/DebugPanel"` rendering inside interactive `KiteEditor.exe`.
- **Pre-existing `LyraAniGym` `A008` Warnings:** Unrelated to M60; `CrouchCycle` and `Cycle` BlendSpaces retain pre-existing SyncMarker warnings.
- **Full `verify_runtime_export.py` Package Audit:** Standalone `AICooker` `KTDC BHTR` emission and `ProjectCooker` integration are wired and unit-tested (`KiteM60AICookerAndEditorTests`), while an end-to-end packaged `.kitepak` boot of `LyraAniGym` with an active AI bot entity can be performed when wiring AI bots into the sample scene.
- **Next Milestone:** [`M61` — Audio System 2.0](../milestones/MILESTONE_61_AUDIO_SYSTEM_2_0/PLAN.md) (`SoundCue`, Bus Mixer, Spatial Acoustics & Surface SFX, optionally emitting M60 AI noise stimuli).
