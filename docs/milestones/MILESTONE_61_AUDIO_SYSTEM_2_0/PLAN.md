# Milestone 61 — Audio System 2.0 Plan

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4; `Phase 90.0`–`90.3`; interactive Editor GUI audition `NOT RUN`; see [`M61_AUDIO_SCORECARD.md`](../../reviews/M61_AUDIO_SCORECARD.md) & [`M61_CLOSURE_REPORT.md`](../../reviews/M61_CLOSURE_REPORT.md)).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, delivering `SoundCue` assets & `VoicePool` concurrency (Wave 1), hierarchical `AudioBusGraph` DSP & `AudioMixerSnapshot` ducking (Wave 2), `ReverbZone` spatial acoustics & budgeted Jolt raycast occlusion (Wave 3), and `SurfaceAudioTable`, `AnimationEvent`/Physics SFX bridging, Editor `AudioMixerPanel`, `AudioCooker`, `AssetLinter` `S001`–`S003`, and verification (Wave 4).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`).

---

## Wave 1 — `SoundCue` Asset Schema, Evaluator & `VoicePool` Concurrency (`M61-A0.1`..`M61-A1.2`)

- [x] **M61-A0.1 (`C61-01`)** — Add `AssetType::SoundCue` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::SoundCue` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)), plus `.kiteasset` text codec and validator for `WavePlayer`, `Random`, `Sequence`, `Mixer`, `Switch`, and `Modulator` nodes.
- [x] **M61-A0.2 (`C61-02`)** — Implement pure-CPU `SoundCueEvaluator` supporting weighted non-repeating `Random`, round-robin `Sequence`, parameter `Switch`, layered `Mixer`, pitch/volume jitter, and `Linear`/`Logarithmic`/`InverseSquare`/custom distance attenuation curves.
- [x] **M61-A1.1 (`C61-03`)** — Implement zero-steady-state-alloc `VoicePool` enforcing `ConcurrencyGroup` `MaxVoices` and priority stealing (`Quietest`, `Oldest`, `Furthest`, `RejectNew`) with headless-safe playback parity.
- [x] **M61-A1.2 (`C61-04`)** — Add `KiteM61SoundCueAndVoiceTests` (`-L cpu`) covering `.kiteasset` round-trip, evaluator determinism, attenuation curve sampling, and concurrency voice-stealing policies.

## Wave 2 — `AudioBusGraph`, DSP, Snapshots & Sidechain Ducking (`M61-B0.1`..`M61-B1.2`)

- [x] **M61-B0.1 (`C61-05`)** — Implement hierarchical `AudioBusGraph` (`Master` <- `SFX`, `Music`, `Voice`, `Ambience`, plus custom sub-buses) backed by `miniaudio` `ma_sound_group` nodes with per-bus biquad LPF/HPF and reverb/delay DSP slots.
- [x] **M61-B0.2 (`C61-06`)** — Implement `AudioMixerSnapshot` timed crossfades (gain + filter cutoffs) and envelope-follower sidechain ducking (e.g., `Voice` ducking `Music`/`Ambience`) with smooth zipper-free interpolation.
- [x] **M61-B1.1 (`C61-07`)** — Add `ProjectAudioSettings` persistence (sample rate, voice cap, default bus graph, default `SurfaceAudioTable`) and wire live bus loading into `AudioEngine::Init`.
- [x] **M61-B1.2 (`C61-08`)** — Expose additive ABI-v5-safe `ScriptableEntity` audio helpers (`PlaySoundCue`, `SetBusVolume`, `PushMixerSnapshot`, `SetAudioSwitch`) and headless DSP/snapshot unit checks.

## Wave 3 — Spatial Acoustics, Occlusion & Voice Virtualization (`M61-C0.1`..`M61-C1.2`)

- [x] **M61-C0.1 (`C61-09`)** — Add M25-reflected `ReverbZoneComponent` (box/sphere volumes, priority, fade distance, wet mix, decay, HF damping) with smooth listener-position zone blending.
- [x] **M61-C0.2 (`C61-10`)** — Implement budgeted, amortized Jolt Physics raycast Occlusion & Obstruction between `AudioListener` and active 3D voices, smoothly interpolating LPF cutoff and attenuation gain.
- [x] **M61-C1.1 (`C61-11`)** — Implement velocity-based Doppler pitch shifting and **M22 voice virtualization** (out-of-range voices maintain virtual playheads and seamlessly restore when re-entering audible radius).
- [x] **M61-C1.2 (`C61-12`)** — Add `KiteM61AcousticsAndOcclusionTests` (`-L cpu`) verifying reverb zone blending, raycast occlusion damping, Doppler calculation, and virtualized voice resume timing.

## Wave 4 — Surface SFX Bridge, Editor Mixer, Cooker & Closure (`M61-D0.1`..`M61-D1.2`)

- [x] **M61-D0.1 (`C61-13`)** — Implement `SurfaceAudioTable` mapping M27 `SurfaceTagId` to `SoundCue`, bridge M55 `AnimationEvent` (`Footstep`, `Land`, `WeaponFire`, `Reload`) and Physics contact events to SFX playback, and optionally emit M60 `kAIPerceptionInterfaceV1` noise stimuli.
- [x] **M61-D0.2 (`C61-14`)** — Build Editor `AudioMixerPanel` (live bus faders, mute/solo, peak meters, snapshot switcher) and inline `SoundCue` Inspector/audition preview button in `Editor/UI`.
- [x] **M61-D1.1 (`C61-15`)** — Implement `AudioCooker` (`KTDC SCUE` inside `KTPK` v2), `AssetLinter` diagnostics `S001`–`S003`, Strict VFS runtime loading, and `verify_runtime_export.py` audio case parity.
- [x] **M61-D1.2 (`C61-16`)** — Wire `LyraAniGym` Footstep/Weapon SFX showcase, run Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M61_AUDIO_SCORECARD.md` and `docs/reviews/M61_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| `SoundCue` & `VoicePool` CPU Tests | `KiteM61SoundCueAndVoiceTests` (Debug & Release, `-L cpu`) | **PASS** (`0.08s` Debug / `0.08s` Release) |
| Acoustics, Occlusion & Virtualization Tests | `KiteM61AcousticsAndOcclusionTests` (Debug & Release, `-L cpu`) | **PASS** (`0.12s` Debug / `0.10s` Release) |
| Cooker, Linter (`S001`–`S003`) & Export | `KiteM61AudioCookerAndBridgeTests`, `KiteCooker lint`, `verify_runtime_export.py` | **PASS** (`0.45s` Debug / `0.25s` Release; `LyraAniGym` `0 errors, 0 warnings`; `Data.kitepak` `KTDC SCUE` verified; `audio-dx12` & `audio-vulkan` PASS after `VSMSkinnedShadow` prewarm fix) |
| Architecture & TU Audit | `python scripts/check_architecture.py` (`0` violations) & all new TUs `<= 1,000` lines | **PASS** (`1,581` files, `max = 769` lines) |
| Interactive Audition & Mixer Walkthrough | Manual `AudioMixerPanel` & `SoundCue` preview in `KiteEditor` | **NOT RUN** |
