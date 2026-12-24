# Milestone 61 — Audio System 2.0 Architecture

- **Milestone:** `M61` (`Phase 90.0`–`90.3`)
- **Status:** Proposed (`0/16` checkpoints — scheduled after `M60`)
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M21` (`Engine/Cooker`, `KTDC`, `KTPK` v2 strict VFS packaging)
  - `M27` (Physics `SurfaceTagId` + Jolt raycasts)
  - `M55` (`AnimationEvent` / `NotifyState` runtime dispatch)
  - Optional `M60` (`kAIPerceptionInterfaceV1` noise stimulus bridge for footsteps/gunfire)

---

## 1. Current Baseline

`Engine/Audio` currently wraps `miniaudio` across four minimal headers (`AudioClip`, `AudioEngine`, `AudioListener`, `AudioSource`; see [`AudioEngine.hpp`](../../../Engine/Audio/include/Kite/AudioEngine.hpp)) supporting basic master volume, headless-safe PCM readback, and fire-and-forget `PlayOneShot` / `PlayOneShot3D`.

It lacks:
- Multi-variation `SoundCue` assets (randomization, pitch/volume jitter, distance curves, concurrency limits).
- Hierarchical bus routing (`SFX`/`Music`/`Voice`/`Ambience`), DSP effects, mixer snapshots, and sidechain ducking.
- Spatial acoustics (Reverb zones, Jolt raycast occlusion/obstruction, Doppler, voice virtualization).
- Unified `SurfaceTagId`-mapped Footstep/Weapon/Impact audio playback and Editor audition/mixer tooling.

---

## 2. Target Architecture & Data Flow

```mermaid
flowchart TD
    AN["AnimationEvent (M55) / Physics Impact (M27)"] --> SAT["SurfaceAudioTable (SurfaceTagId -> SoundCue)"]
    SCR["ScriptableEntity (ABI v5)"] --> SC["SoundCueEvaluator (AssetKind::SoundCue)"]
    SAT --> SC
    SC --> VP["VoicePool (Concurrency & Priority Stealing)"]
    VP --> OCC["Spatial Acoustics (Occlusion Rays, Doppler, ReverbZone)"]
    OCC --> BUS["AudioBusGraph (miniaudio ma_sound_group + DSP)"]
    SNAP["AudioMixerSnapshot (Crossfade & Sidechain Ducking)"] --> BUS
    BUS --> OUT["Master Output / Headless PCM Readback"]
    SC -.->|"Optional Noise Stimulus"| AIP["M60 kAIPerceptionInterfaceV1"]
```

### Hard Architecture Constraints
1. **Zero Regressions to Existing Audio API:** `AudioEngine::PlayOneShot`, `PlayOneShot3D`, `IsHeadless()`, and `ReadPCMFrames()` continue working unchanged.
2. **ABI Stability:** `KITE_SCRIPT_ABI_VERSION == 5` is preserved (additive helpers only).
3. **Headless-Safe Determinism:** All `SoundCue`, `VoicePool`, `AudioBusGraph`, and acoustic attenuation/occlusion logic operates identically when `NoDevice = true` / `HeadlessSafe = true`, enabling deterministic pure-CPU CTest verification.
4. **TU Modularity:** Every new `.cpp` TU stays `<= 1,000` lines; zero `<imgui.h>` leakage into `Engine/Audio`.

---

## 3. Core Subsystems

### 3.1 `AssetKind::SoundCue` (`.kiteasset` -> `KTDC SCUE`)
Add `AssetType::SoundCue` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::SoundCue` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)).

- **Node Graph (Text-First DSL):**
  - `WavePlayer` (references cooked audio clip).
  - `Random` (weighted non-repeating variation selection).
  - `Sequence` (round-robin ordered playback).
  - `Mixer` (layered simultaneous sub-nodes with per-layer gain).
  - `Switch` (parameter/surface-driven branch selection).
  - `Modulator` (per-play random pitch/volume jitter).
- **Attenuation Curves:** Configurable `Linear`, `Logarithmic`, `InverseSquare`, or custom keyframed gain & LPF rolloff curves over `[InnerRadius, MaxRadius]`.
- **Voice Concurrency & Priority Stealing:** `ConcurrencyGroup` rules (`MaxVoices`, `StealPolicy`: `Quietest`, `Oldest`, `Furthest`, `RejectNew`) enforced in `VoicePool` with zero steady-state allocations.

### 3.2 Hierarchical `AudioBusGraph`, DSP & `AudioMixerSnapshot`
- **Bus Hierarchy:** `Master` <- `SFX`, `Music`, `Voice`, `Ambience` (plus user-defined sub-buses), mapped directly to `miniaudio` `ma_sound_group` nodes.
- **Per-Bus DSP:** Real-time `miniaudio` biquad low-pass, high-pass, and reverb/delay effect chain with safe bypass.
- **`AudioMixerSnapshot`:** Named mixer state presets (e.g., `Gameplay`, `Paused`, `Underwater`, `Cutscene`) supporting smooth timed crossfades of bus gain/filter cutoffs.
- **Sidechain Ducking:** Envelope follower on a trigger bus (e.g., `Voice`) smoothly ducks a target bus (e.g., `Music` / `Ambience`) with configurable attack/hold/release.
- **Persistence:** `ProjectAudioSettings` stored alongside project config (`DefaultSampleRate`, `MaxActiveVoices`, `BusDefaults`, `SurfaceAudioTablePath`).

### 3.3 Spatial Acoustics & M22 Virtualization
- **`ReverbZoneComponent`:** Box/sphere acoustic volumes with priority blending, fade distance, wet mix, decay time, and high-frequency damping.
- **Budgeted Amortized Occlusion & Obstruction:** Per-frame raycast budget over Jolt (`Engine/Physics`) traces between `AudioListener` and active 3D voices, smoothing LPF cutoff and gain to avoid zipper noise.
- **Doppler Shift:** Configurable per-cue / global Doppler factor computed from listener and source velocities.
- **M22 Voice Virtualization:** Out-of-range or culled voices drop to lightweight virtual playhead tracking (consuming zero `miniaudio` voices) and smoothly resume if the listener approaches before completion.

### 3.4 `SurfaceAudioTable`, Gameplay Bridge, Editor & Cooking
- **`SurfaceAudioTable`:** Maps M27 `SurfaceTagId` values to `SoundCue` references for `AnimationEvent` (`Footstep`, `Land`, `WeaponFire`, `Reload`) and Physics impact contacts, with optional **M60 `kAIPerceptionInterfaceV1`** noise stimulus emission.
- **Editor Tooling (`Editor/UI`):**
  - `AudioMixerPanel` (live bus faders, mute/solo, peak meters, snapshot selector/crossfade tester).
  - `SoundCue` Inspector & inline audition preview button (no Play Mode required).
- **Cooker & `AssetLinter`:** `AudioCooker` packs `SoundCue` graphs into `KTDC SCUE` chunks inside `KTPK` v2; `AssetLinter` emits:
  - `S001` — `SoundCue` referencing missing audio clip or invalid bus name.
  - `S002` — Cyclic or empty `SoundCue` node graph.
  - `S003` — `ReverbZone` / `SurfaceAudioTable` referencing unknown `SurfaceTagId` or missing `SoundCue`.
