# Milestone 61 — Audio System 2.0 Scorecard

- **Milestone:** `M61` (`Phase 90.0`–`90.3`)
- **Date:** `2026-12-24`
- **Status:** Automated Core/Cooker/Editor/Export Build & Test Gates **PASS** (`16/16` checkpoints; `verify_runtime_export.py --cases audio` `dx12`/`vulkan` PASS after `VSMSkinnedShadow` prewarm fix; `LyraAniGym` lint `0 errors, 0 warnings` after `A008` SyncMarker cleanup); Interactive Desktop GUI Audition Walkthrough **`NOT RUN`**.

## 1. Automated Test & Build Results

| Gate | Command / Target | Config | Result | Observed Evidence |
| :--- | :--- | :---: | :---: | :--- |
| Wave 1–2 `SoundCue`, `VoicePool`, Bus DSP, Snapshots, Settings | `KiteM61SoundCueAndVoiceTests` | Debug | **PASS** | `0.07s`–`0.08s` (`-L cpu`, `NoDevice = true` + `ReadPCMFrames`) |
| Wave 1–2 `SoundCue`, `VoicePool`, Bus DSP, Snapshots, Settings | `KiteM61SoundCueAndVoiceTests` | Release | **PASS** | `0.08s` (`-L cpu`, `NoDevice = true` + `ReadPCMFrames`) |
| Wave 3 ReverbZone, Occlusion, Doppler, Virtualization | `KiteM61AcousticsAndOcclusionTests` | Debug | **PASS** | `0.09s`–`0.17s` (`-L cpu`, real Jolt wall raycast budget) |
| Wave 3 ReverbZone, Occlusion, Doppler, Virtualization | `KiteM61AcousticsAndOcclusionTests` | Release | **PASS** | `0.10s` (`-L cpu`) |
| Wave 4 `SurfaceAudioTable`, `AnimationEvent`/AI Noise, Cooker, Strict VFS, Linter `S001`–`S003` | `KiteM61AudioCookerAndBridgeTests` | Debug | **PASS** | `0.45s`–`0.50s` (`-L cpu`) |
| Wave 4 `SurfaceAudioTable`, `AnimationEvent`/AI Noise, Cooker, Strict VFS, Linter `S001`–`S003` | `KiteM61AudioCookerAndBridgeTests` | Release | **PASS** | `0.25s` (`-L cpu`) |
| M60 Regression Check (`^KiteM6[01].*$`) | `KiteM60*` (4 tests) + `KiteM61*` (3 tests) | Debug | **PASS (7/7)** | `KiteM60AICookerAndEditorTests` rebuilt against updated `KiteCookerLib.lib`/`KiteEngine.dll` -> `0.29s` PASS |
| Full Release Build | `KiteEditor`, `KiteRuntime`, `KiteCooker`, 3 `KiteM61*` tests | Release | **PASS** | `410/410` Ninja targets built & linked (`exit=0`) |
| `KiteCooker lint` (`LyraAniGym`) | `KiteCooker.exe lint --project Samples\LyraAniGym\LyraAniGym.kiteproj` | Release | **PASS** | `0 errors, 0 warnings` (`100 reachable`, `0` `S001`–`S003`; pre-existing `A008` SyncGroup warnings cleared) |
| Export Packaging (`verify_runtime_export.py --cases audio`) | `audio-export`, `audio-packaged-preflight`, `audio-imports` | Release | **PASS** | `Data.kitepak` verified (`audio/SC_ExportTest.kiteasset` `KTDC` `SCUE` packaged; `audio-missing-package` exit `1`) |
| Packaged Runtime Boot (`verify_runtime_export.py --cases audio`) | `audio-dx12` / `audio-vulkan` | Release | **PASS** | Both `audio-dx12` (`exit=0`) and `audio-vulkan` (`exit=0`) booted cleanly after adding `VSMSkinnedShadow.hlsl` to `ShaderPrewarmer.cpp` |
| Architecture Boundary Check | `python scripts/check_architecture.py` | — | **PASS** | `Files scanned: 1581; CMake files: 38; KITE_ARCH_CHECK PASS` (`0` violations) |
| Interactive `AudioMixerPanel` & `SoundCue` Audition Walkthrough | Manual `KiteEditor` GUI | — | **`NOT RUN`** | Requires live interactive desktop audio device & GUI session |

## 2. TU Line-Count Audit (`<= 1,000` lines/TU)

| File | Lines | Status |
| :--- | :---: | :---: |
| `Engine/Audio/src/SoundCue.cpp` | `769` | PASS |
| `Editor/UI/src/CustomComponentInspectors_PhysicsAudio.cpp` | `517` | PASS |
| `Engine/Scene/src/SceneAudioBridge.cpp` | `505` | PASS |
| `Engine/Audio/src/AudioEngine.cpp` | `399` | PASS |
| `Engine/Audio/src/AudioBusGraph.cpp` | `346` | PASS |
| `Engine/Audio/src/AudioSource.cpp` | `343` | PASS |
| `Engine/Audio/src/SoundCueEvaluator.cpp` | `301` | PASS |
| `Engine/Audio/src/VoicePool.cpp` | `274` | PASS |
| `Engine/Cooker/src/AssetLinter_Audio.cpp` | `252` | PASS |
| `Engine/Scene/src/SceneAudioAcoustics.cpp` | `242` | PASS |
| `Engine/Audio/src/AudioMixerSnapshot.cpp` | `214` | PASS |
| `Engine/Audio/src/SurfaceAudioTable.cpp` | `177` | PASS |
| `Engine/Scene/src/SceneAudioEvents.cpp` | `161` | PASS |
| `Editor/UI/src/AudioMixerPanel.cpp` | `149` | PASS |
| `Engine/Audio/src/AudioAcoustics.cpp` | `140` | PASS |
| `Engine/Cooker/src/AudioCooker.cpp` | `68` | PASS |
