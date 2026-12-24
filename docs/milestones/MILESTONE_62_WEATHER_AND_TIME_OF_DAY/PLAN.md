# Milestone 62 — Dynamic Weather & Time-of-Day Plan

- **Status:** Completed & Verified (`16/16` checkpoints — Waves 1–4; `Phase 91.0`–`91.3`; `weather` Shipping export `dx12`/`vulkan` PASS; interactive GUI walkthrough `NOT RUN`).
- **Reviews:** [`M62_WEATHER_SCORECARD.md`](../../reviews/M62_WEATHER_SCORECARD.md) · [`M62_CLOSURE_REPORT.md`](../../reviews/M62_CLOSURE_REPORT.md).
- **Architecture Specification:** [`ARCHITECTURE.md`](ARCHITECTURE.md).
- **Execution Structure:** **4 Release Waves / 8 Batches / 16 Atomic Checkpoints**, delivering `WeatherProfile` schema, astronomical Sun/Moon solver & `SDK::EnvironmentService` v2 (Wave 1), `Plugins/Weather` runtime, `WeatherVolume` shelter occlusion & `Plugins/Water` coupling (Wave 2), M39 GPU Rain/Snow VFX, M61 `343 m/s` thunder audio & ABI-v5 scripting helpers (Wave 3), and Activity Rail `"kite.weather/StudioPanel"`, `WeatherCooker`, `AssetLinter` `E001`–`E004`, `verify_runtime_export.py --cases weather`, and showcase/closure (Wave 4).
- **Watchdog Governance:** Wrap every multi-second build/test/cooker command with `python scripts/run_with_watchdog.py --inactivity-timeout 120 -- ...`; use `-j 8` for builds and pure-CPU CTest (`-L cpu -j 8`), and `-j 1` for GPU tests.

---

## Wave 1 — `WeatherProfile` Schema, Astronomical Time-of-Day & `EnvironmentService` v2 (`M62-A0.1`..`M62-A1.2`)

- [x] **M62-A0.1 (`C62-01`)** — Add `AssetType::WeatherProfile` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::WeatherProfile` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)), plus `BlockText` text codec, validator, and `KTDC WTHR` binary codec via `SectionedBinaryWriter`/`Reader`.
- [x] **M62-A0.2 (`C62-02`)** — Implement pure-CPU astronomical Sun/Moon solver `(TimeOfDay, LatitudeDeg, DayOfYear)` and 8 canonical weather presets (`Clear`, `PartlyCloudy`, `Overcast`, `LightRain`, `Storm`, `Snow`, `Blizzard`, `DenseFog`) with deterministic smoothstep blending.
- [x] **M62-A1.1 (`C62-03`)** — Extend `SDK::EnvironmentService` v2 (`StructSize`-tiered POD calls in [`Environment.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Environment.hpp)) covering Sky/Sun, Clouds, Fog, `builtin://collections/MPC_Weather` (`MF_WetnessPuddle`/`MF_WeatherSnow`), lightning pulses, precipitation state, audio hooks, and scoped `StopOwner`/`OnRuntimeStop` cleanup.
- [x] **M62-A1.2 (`C62-04`)** — Add `KiteM62WeatherCoreTests` (`-L cpu`) verifying `.kiteasset`/`KTDC WTHR` round-trips, astronomical Sun/Moon continuity across 24h, preset blending determinism, `MPC_Weather` packing, and teardown isolation.

## Wave 2 — `Plugins/Weather` Runtime, Shelter Volumes & Cross-System Coupling (`M62-B0.1`..`M62-B1.2`)

- [x] **M62-B0.1 (`C62-05`)** — Scaffold `100%` SDK-native `Plugins/Weather` (`Weather.kiteplugin`, registered in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json) under `Level4_Plugins`) and implement M25-reflected `kite.weather/WeatherController` with deterministic fixed-tick Time-of-Day clock, forecast schedule, and seeded RNG.
- [x] **M62-B0.2 (`C62-06`)** — Implement M25-reflected `kite.weather/WeatherVolume` (Box/Sphere, `Priority`, `FadeDistance`, local biome preset overrides, and `ShelterMode` / `OcclusionFactor` indoor masking).
- [x] **M62-B1.1 (`C62-07`)** — Wire live weather driving across `WindField` (M32 `SetWeatherWindOverride`), `DirectionalLight`/`PhysicalAtmosphere`/`VolumetricCloudComponent`/Fog (M37/M46), `MPC_Weather` wetness/snow accumulation & drying, and `kWeatherStateInterfaceV1` / `kWeatherStateChangedTopic` `PluginBus` sync to `Plugins/Water` (M48).
- [x] **M62-B1.2 (`C62-08`)** — Add `KiteM62WeatherPluginTests` (`-L cpu`) verifying forecast determinism, biome volume priority blending, indoor shelter occlusion, `PluginBus` contract queries, and zero private header leakage.

## Wave 3 — Precipitation VFX, Thunder Audio & Scripting (`M62-C0.1`..`M62-C1.2`)

- [x] **M62-C0.1 (`C62-09`)** — Author camera-attached GPU Rain and Snow VFX precipitation presets reusing M39 `FollowSceneWind = true` and Reversed-Z Scene Depth Collision, faded smoothly by precipitation intensity and `WeatherVolume` shelter factor.
- [x] **M62-C0.2 (`C62-10`)** — Implement `kite.weather/LightningEmitter` (storm intervals, flash pulse decay, camera-relative strike ring, speed-of-sound `343 m/s` delayed thunder `SoundCue` playback) and M61 `Ambience` bus / indoor shelter `AudioMixerSnapshot` coupling.
- [x] **M62-C1.1 (`C62-11`)** — Expose additive non-virtual ABI-v5 `ScriptableEntity` helpers (`GetTimeOfDay`, `SetTimeOfDay`, `SetWeatherPreset`, `GetWeatherWetness`, `GetWeatherSnow`, `IsPositionSheltered`).
- [x] **M62-C1.2 (`C62-12`)** — Add `KiteM62WeatherCouplingTests` (`-L cpu`, optional GPU parity check) verifying `343 m/s` thunder delay accuracy, headless M61 ambience/snapshot modulation, shelter attenuation, and ABI-v5 script helper behavior.

## Wave 4 — Weather Studio UI, Cooker, Linter & Showcase (`M62-D0.1`..`M62-D1.2`)

- [x] **M62-D0.1 (`C62-13`)** — Build Activity Rail drawer `"kite.weather/StudioPanel"` via `SDK::EditorPanelServiceId = 12` (24h scrubber, preset selector & crossfade slider, forecast timeline, live telemetry, **Trigger Lightning** button) and default-off `WeatherVolume` / `ShelterMode` debug overlay.
- [x] **M62-D0.2 (`C62-14`)** — Implement `WeatherCooker` (`KTDC WTHR` inside `KTPK` v2), `AssetLinter` rules `E001`–`E004`, `KiteCooker weather-inspect`, and strict VFS runtime loading.
- [x] **M62-D1.1 (`C62-15`)** — Add `weather` case to [`scripts/verify_runtime_export.py`](../../../scripts/verify_runtime_export.py) verifying packaged `KTDC WTHR` assets and detached Shipping DX12 + Vulkan startup.
- [x] **M62-D1.2 (`C62-16`)** — Wire dynamic weather & Time-of-Day showcase into `LyraAniGym` / `Island_Map`, run Debug & Release builds (`-j 8`), pure-CPU CTest (`-L cpu -j 8`), `python scripts/check_architecture.py` (`0` violations), TU line-count audit (`<= 1,000`L/TU), and publish `docs/reviews/M62_WEATHER_SCORECARD.md` and `docs/reviews/M62_CLOSURE_REPORT.md`.

---

## Verification Matrix

| Gate | Command / Evidence | Status |
| :--- | :--- | :---: |
| `WeatherProfile`, Sun/Moon & `EnvironmentService` v2 | `KiteM62WeatherCoreTests` (Debug & Release, `-L cpu`) | **PASS** (`0.17s` Release / `0.17s` Debug) |
| `Plugins/Weather`, Shelter & `PluginBus` Coupling | `KiteM62WeatherPluginTests` (Debug & Release, `-L cpu`) | **PASS** (`0.13s` Release / `0.15s` Debug) |
| Precipitation VFX, Thunder Delay & ABI-v5 Helpers | `KiteM62WeatherCouplingTests` (Debug & Release, `-L cpu`) | **PASS** (`0.14s` Release / `0.15s` Debug) |
| Cooker, Linter (`E001`–`E004`) & Export | `KiteM62WeatherCookerAndEditorTests`, `KiteCooker weather-inspect`, `KiteCooker lint`, `verify_runtime_export.py --cases weather` (DX12 + Vulkan) | **PASS** (`0 errors, 0 warnings`; `328 WTHR bytes`; `weather-dx12 0` / `weather-vulkan 0`, `434.16s`) |
| Architecture & TU Audit | `python scripts/check_architecture.py` (`0` violations) & all new TUs `<= 1,000` lines | **PASS** (`1605` files, `39` CMake files; `19/19` TUs `<= 565` lines) |
| Interactive Weather Studio Walkthrough | Manual `"kite.weather/StudioPanel"` & shelter preview in `KiteEditor` | **`NOT RUN`** |
