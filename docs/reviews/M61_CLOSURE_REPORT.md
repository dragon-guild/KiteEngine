# Milestone 61 — Audio System 2.0 Closure Report

- **Milestone:** `M61` (`Phase 90.0`–`90.3`)
- **Date:** `2026-12-24`
- **Plan:** [`docs/milestones/MILESTONE_61_AUDIO_SYSTEM_2_0/PLAN.md`](../milestones/MILESTONE_61_AUDIO_SYSTEM_2_0/PLAN.md)
- **Architecture:** [`docs/milestones/MILESTONE_61_AUDIO_SYSTEM_2_0/ARCHITECTURE.md`](../milestones/MILESTONE_61_AUDIO_SYSTEM_2_0/ARCHITECTURE.md)
- **Scorecard:** [`docs/reviews/M61_AUDIO_SCORECARD.md`](M61_AUDIO_SCORECARD.md)

## 1. Delivered Scope (4 Waves / 16 Checkpoints)

### Wave 1 — `SoundCue` Schema, Evaluator & `VoicePool` (`f19ca71e`)
- Added `AssetType::SoundCue` (`Engine/Asset/include/Kite/AssetTypes.hpp`) and `AssetKind::SoundCue` (`Engine/Asset/include/Kite/AssetDSL.hpp`).
- Added `SoundCueCodec` (`Engine/Audio/include/Kite/SoundCue.hpp`, `src/SoundCue.cpp`) supporting `.kiteasset` text parsing/serialization via `Kite::BlockText`, DFS 3-color cycle/dangling validator, `KTDC SCUE` binary format via `SectionedBinaryWriter`/`Reader`, and transparent VFS/loose loading (`LoadFromVFS`).
- Implemented pure-CPU deterministic `SoundCueEvaluator` (`WavePlayer`, weighted non-repeating `Random`, round-robin `Sequence`, parameter `Switch`, layered `Mixer`, `Modulator` jitter, and `Linear`/`Logarithmic`/`InverseSquare`/`Custom` distance attenuation & LPF curves).
- Implemented zero-steady-state-allocation `VoicePool` enforcing per-`ConcurrencyGroup` `MaxVoices` and priority stealing (`Quietest`, `Oldest`, `Furthest`, `RejectNew`).

### Wave 2 — `AudioBusGraph`, DSP, Snapshots & Persistence (`85305b78`)
- Implemented hierarchical `AudioBusGraph` (`Master` <- `SFX`, `Music`, `Voice`, `Ambience`, plus custom sub-buses) backed by `miniaudio` `ma_sound_group` nodes with per-bus `ma_lpf_node`, `ma_hpf_node`, and `ma_delay_node` DSP slots and mute/solo/peak-meter tracking.
- Implemented `AudioMixerController` with named presets (`Gameplay`, `Paused`, `Underwater`, `Cutscene`), smoothstep gain + log-frequency cutoff crossfades, and attack/hold/release envelope-follower sidechain ducking.
- Added `ProjectAudioSettings` persistence (`Config/Audio.yaml`) in `Project`/`ProjectSerializer` and wired live settings into `AudioEngine::Init`, `EditorLayer`, and `RuntimeLayer`.
- Added 7 non-virtual ABI-v5-safe `ScriptableEntity` audio helpers (`PlaySoundCue`, `PlaySoundCue2D`, `SetBusVolume`, `GetBusVolume`, `PushMixerSnapshot`, `PopMixerSnapshot`, `SetAudioSwitch`).

### Wave 3 — Spatial Acoustics, Occlusion & Virtualization (`1d7d90b2`)
- Added pure-CPU `AudioAcoustics` helpers and M25-reflected `ReverbZoneComponent` (box/sphere volumes, priority & smoothstep fade blending, `TargetBus`).
- Split `SceneAudioAcoustics.cpp` out of `SceneAudioBridge.cpp` to keep all TUs well under `1,000` lines; upgraded budgeted round-robin Jolt raycast occlusion with optional lateral obstruction offset rays and smooth gain/LPF interpolation.
- Added velocity-based Doppler pitch shifting (`[0.5, 2.0]` clamped) and **M22 voice virtualization** hooked into `Scene::OnEntityDormancyChanged` with looping playhead tracking and hysteresis resume.

### Wave 4 — Surface SFX Bridge, Editor Mixer, Cooker & `LyraAniGym` Showcase (`1a430216`, `c2ede350`, `M61-D1.2`)
- Added `SurfaceAudioTable` (`BlockText` codec, FNV-1a tag ID matching `SurfaceTagRegistry::ComputeTagId`) and `SceneAudioEvents.cpp` bridging M55 `AnimationEvent` (`Footstep`, `Land`, `WeaponFire`, `Reload`) & M27 Physics impacts to `SoundCue` playback and optional M60 `WorldQueryRegistry::ReportAINoiseStimulus`.
- Added Editor `AudioMixerPanel` (live bus faders, dB readout, mute/solo pills, peak meters, LPF/HPF controls, snapshot switcher, voice pool stats), workspace persistence (`ShowAudioMixer`), command palette entry `view.audio_mixer`, `ReverbZoneComponent` icon/category, and upgraded `DrawAudioSourceInspector` with `SoundCue` drag-drop, bus selector, inline summary card, and **Audition Cue** preview button.
- Added `AudioCooker` (`KTDC SCUE` in `KTPK` v2), `AssetLinter_Audio` diagnostics `S001`–`S003`, `CookGraphBuilder` transitive audio clip edge extraction, `ProjectCooker` cooking via `DerivedCacheStore` domain `"SCUE"`, and `audio` case in `scripts/verify_runtime_export.py` (fixed `verify_audio_ktdc_archive` to handle LZ4 `codec == 1` header prefix without invoking `zlib.decompress`).
- Added synthesized 48 kHz mono PCM transients (`SFX_Footstep_Concrete.wav`, `SFX_Footstep_Grass.wav`, `SFX_Weapon_Fire.wav`, `SFX_Weapon_Reload.wav`), `SC_Lyra_Footstep.kiteasset`, `SC_Lyra_WeaponFire.kiteasset`, `SC_Lyra_Reload.kiteasset`, `Lyra_SurfaceAudioTable.kiteasset`, and `Config/Audio.yaml` under `Samples/LyraAniGym/`.

## 2. Architecture Invariants Verified
- **`Engine/Audio` Level-1 purity:** Links only `Kite::Core` (no `Asset`/`Physics`/`Scene`/`imgui.h` leakage).
- **`KITE_SCRIPT_ABI_VERSION == 5`:** Verified via `static_assert(Kite::KITE_SCRIPT_ABI_VERSION == 5)`.
- **`check_architecture.py`:** `KITE_ARCH_CHECK PASS` (`1,581` files, `38` CMake files, `0` violations).
- **TU line-count limit:** All 16 M61 `.cpp` files are `<= 769` lines (limit `1,000`).
- **Headless / `NoDevice = true` parity:** All 3 M61 test suites run deterministically without audio hardware.

## 3. Open Notes & `NOT RUN` Items
- **Interactive Editor GUI Audition Walkthrough (`NOT RUN`):** Manual live listening of `AudioMixerPanel` faders/snapshots and `SoundCue` audition button in `KiteEditor` requires an interactive desktop session with an audio output device.
- **Pre-existing Packaging Boot Blocker (Resolved Post-M61):** Originally `verify_runtime_export.py --cases audio` failed at `audio-dx12` because `VSMSkinnedShadow VSMain` was absent from `Engine/Cooker/src/ShaderPrewarmer.cpp`. After adding `VSMSkinnedShadow.hlsl` (`VSMain`/`PSMain`) to `ShaderPrewarmer.cpp` and removing a duplicate dead fixture block in `scripts/verify_runtime_export.py`, `verify_runtime_export.py --cases audio` (Release) passed end-to-end (`audio-export`, `audio-packaged-preflight`, `audio-imports`, `audio-dx12`, `audio-vulkan`, `audio-missing-package`, and `audio/SC_ExportTest.kiteasset` `KTDC SCUE` archive verification). `KiteCooker lint` on `Samples/LyraAniGym/LyraAniGym.kiteproj` also passes with `0 errors, 0 warnings` after clearing the 2 pre-existing `A008` SyncGroup warnings on the Idle clips.
