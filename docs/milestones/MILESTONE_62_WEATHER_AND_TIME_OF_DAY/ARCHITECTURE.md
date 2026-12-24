# Milestone 62 — Dynamic Weather & Time-of-Day Architecture

- **Milestone:** `M62` (`Phase 91.0`–`91.3`)
- **Status:** Proposed (`0/16` checkpoints — scheduled after `M61`)
- **Plan:** [`PLAN.md`](PLAN.md)
- **Prerequisites:**
  - `M32` (`WindField` + `SDK::EnvironmentServiceId = 6` in [`Environment.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Environment.hpp))
  - `M36` / `M51` (`builtin://functions/MF_WetnessPuddle`, `builtin://functions/MF_WeatherSnow`, `MaterialParameterCollectionRegistry` 4-slot GPU `MPC` in [`MaterialParameterCollection.hpp`](../../../Engine/Asset/include/Kite/MaterialParameterCollection.hpp))
  - `M37` / `M46` (`PhysicalAtmosphere`, `SkyboxComponent::AtmosphericWeatherTurbidity`, `VolumetricCloudComponent`, `DirectionalLightComponent`, `FroxelFog`)
  - `M39` (GPU VFX `FollowSceneWind`, Reversed-Z Scene Depth Collision)
  - `M41` (`SDK::EditorPanelServiceId = 12` Activity Rail & tool drawers)
  - `M48` (`Plugins/Water` + `kWaterSurfaceInterfaceV1` / `PluginBusService`)
  - `M61` (`SoundCue`, `AudioBusGraph`, `AudioMixerSnapshot` for rain/wind/thunder ambience)

---

## 1. System Data Flow & Architectural Boundaries

```mermaid
flowchart TD
    WP["AssetKind::WeatherProfile (.kiteasset / KTDC WTHR)"] --> PW["Plugins/Weather (Weather.kiteplugin)"]
    EP["SDK::EditorPanelService (12) — StudioPanel"] <--> PW
    PW -->|"StructSize-tiered C-ABI"| ENV["SDK::EnvironmentService (6) v2"]
    ENV --> WIND["M32 WindField (WeatherWindOverride)"]
    ENV --> SKY["DirectionalLight + PhysicalAtmosphere + VolumetricClouds + Fog"]
    ENV --> MPC["MPC_Weather (MF_WetnessPuddle / MF_WeatherSnow)"]
    ENV --> VFX["M39 GPU Rain/Snow VFX (FollowSceneWind + Depth Collision)"]
    ENV --> AUD["M61 Audio (Ambience Bus / Snapshot / Thunder SoundCue)"]
    PW -->|"kWeatherStateInterfaceV1"| BUS["SDK::PluginBusService (10)"]
    BUS -->|"kite.weather.state/v1"| WAT["M48 Plugins/Water (Wave Chop / Wind Coupling)"]
    ENV --> SCR["ScriptableEntity (ABI v5 Weather Helpers)"]
```

### Hard Architecture Constraints
1. **`100%` SDK-Native Plugin (`Level4_Plugins`):** `Plugins/Weather/Weather.kiteplugin` uses only public `PluginSDK` headers — zero `<imgui.h>`, zero `<entt/...>`, and zero private `Engine/*` header inclusions (`python scripts/check_architecture.py` `0` violations).
2. **Script ABI Stability:** `KITE_SCRIPT_ABI_VERSION == 5` is preserved; all new `ScriptableEntity` weather helpers are additive non-virtual `KITE_API` methods.
3. **Plugin SDK Stability:** `SDK::Version == 1` is preserved via additive `StructSize`-tiered appends to `SDK::EnvironmentService`.
4. **Zero Extra Graphics Root DWORDs:** Global material wetness, puddles, snow coverage, rain ripples, and lightning flash parameters flow strictly through the existing 4-slot `MaterialParameterCollectionRegistry` (`builtin://collections/MPC_Weather`) driving `MF_WetnessPuddle` and `MF_WeatherSnow`.
5. **Fixed-Tick Determinism (M63 Network-Ready):** Time-of-Day progression, forecast transitions, and lightning bolt/thunder RNG run strictly on fixed-tick simulation time (`TickIndex * FixedDt`) with explicit integer seeds so future M63 Networking can replicate global weather state in ~32 bytes/s.
6. **TU Modularity & Default-Off Overlays:** Every new `.cpp` translation unit stays `<= 1,000` lines, and all diagnostic overlays default to `false` in shipped/runtime scenes.

---

## 2. Core Subsystems

### 2.1 `AssetKind::WeatherProfile` (`.kiteasset` -> `KTDC WTHR`)
Add `AssetType::WeatherProfile` ([`AssetTypes.hpp`](../../../Engine/Asset/include/Kite/AssetTypes.hpp)) and `AssetKind::WeatherProfile` ([`AssetDSL.hpp`](../../../Engine/Asset/include/Kite/AssetDSL.hpp)):

- **Text-First Schema & Binary Cook:** Human- and AI-editable `.kiteasset` format via `Kite::BlockText`, compiled into compact binary `KTDC WTHR` payloads via `SectionedBinaryWriter`/`Reader` for `KTPK` v2 strict VFS packages.
- **8 Canonical Presets:** `Clear`, `PartlyCloudy`, `Overcast`, `LightRain`, `Storm`, `Snow`, `Blizzard`, and `DenseFog`.
- **Astronomical Sun/Moon Solver:** Pure-CPU solar/lunar elevation and azimuth calculation from `(TimeOfDay [0..24], LatitudeDeg, DayOfYear)` yielding smooth dusk/dawn/night direction, Kelvin temperature, and intensity crossfades without ad-hoc curves.
- **Deterministic Forecast & Crossfade:** Seeded weather transition scheduler with smoothstep interpolation across atmosphere turbidity, cloud coverage/density, fog density, wind override, precipitation intensity, surface wetness/snow accumulation & drying rates, and thunder probability.

### 2.2 `SDK::EnvironmentService` v2 & Global `MPC_Weather`
Extend [`Environment.hpp`](../../../Engine/PluginSDK/include/Kite/SDK/Environment.hpp) additively via `StructSize`-tiered POD structs and function pointers:

- `SetSkyAndSunOverride` — sun/moon direction, Kelvin color temperature, intensity scale, and `SkyboxComponent::AtmosphericWeatherTurbidity`.
- `SetCloudOverride` — `VolumetricCloudComponent` coverage, density, detail erosion, and wind speed scale.
- `SetFogOverride` — volumetric/height fog density, scattering tint, and distance attenuation.
- `SetWeatherMaterialParams` — writes `builtin://collections/MPC_Weather` (`Wetness`, `PuddleAmount`, `SnowCoverage`, `RainRippleStrength`, `LightningFlash`, `RainIntensity`, `WindSpeed`, `WeatherTint`) consumed by `MF_WetnessPuddle` and `MF_WeatherSnow`.
- `TriggerLightningFlash` — transient flash intensity/direction pulse with automatic exponential decay.
- `SetPrecipitationState` — active rain/snow rates, droplet/flake scale, and camera-local shelter attenuation factor.
- `PlayWeatherSoundCue` / `SetWeatherAmbienceSnapshot` — forwards ambience gains, indoor shelter LPF/snapshot transitions, and delayed thunder `SoundCue` playback to M61 `AudioEngine`.
- **Scoped Teardown Safety:** All overrides are scoped per `(owner, sceneId)` and automatically cleared via `ClearAllWeatherOverrides` on `PluginServiceSession::State::StopOwner` and `Scene::OnRuntimeStop` (never leaking across Edit <-> Play snapshots).

### 2.3 `Plugins/Weather` Runtime Components & `PluginBus` Contract
Register `Plugins/Weather` under `Level4_Plugins` in [`scripts/architecture_rules.json`](../../../scripts/architecture_rules.json) with three M25-reflected components:

| Component TypeId | Purpose |
| :--- | :--- |
| `kite.weather/WeatherController` | Global 24h Time-of-Day clock, `TimeScale`, `LatitudeDeg`, `DayOfYear`, active/target `WeatherProfile` asset refs, blend alpha, deterministic `ForecastSeed`, and forecast mode (`Locked` / `Cycle` / `SeededRandom`). |
| `kite.weather/WeatherVolume` | Box/Sphere spatial volumes with `Priority`, `FadeDistance`, optional local `WeatherProfile` override (biomes), and `ShelterMode` / `OcclusionFactor` for indoor/cave rain, snow, and wetness masking (mirroring M61 `ReverbZoneComponent`). |
| `kite.weather/LightningEmitter` | Storm strike interval bounds, camera-relative strike radius ring, flash intensity/duration, and speed-of-sound (`343 m/s`) delayed thunder `SoundCue` emission. |

**`PluginBus` Contract ([`WorldPluginContracts.hpp`](../../../Engine/PluginSDK/include/Kite/Contracts/WorldPluginContracts.hpp)):**
- `kWeatherStateInterfaceV1 = "kite.weather.state/v1"` — POD snapshot query (`TimeOfDay`, `RainIntensity`, `SnowIntensity`, `WindSpeed`, `Wetness`, `SnowCoverage`, `LightningFlash`, `IsShelteredAtPosition`).
- `kWeatherStateChangedTopic = "world.weather.changed"` — pub/sub notification emitted on preset transitions and lightning strikes (consumed by `Plugins/Water` wave chop/wind coupling and gameplay systems).

### 2.4 Precipitation VFX, Audio Coupling & Scripting (`ABI v5`)
- **Precipitation GPU VFX:** Camera-attached rain/snow emitter presets reusing M39 `FollowSceneWind = true` and Reversed-Z Scene Depth Collision so falling drops/flakes stop naturally against roofs, overhangs, and terrain, combined with `WeatherVolume` shelter fade for fully enclosed interiors.
- **Audio Coupling (M61):** Continuous rain and wind beds routed through the `Ambience` bus with smooth crossfade based on precipitation intensity and shelter occlusion; indoor shelter optionally pushes a muffled `AudioMixerSnapshot` / LPF cutoff; lightning triggers spatially positioned thunder `SoundCue`s delayed by `distance / 343.0f` seconds.
- **Non-Virtual `ScriptableEntity` Helpers (`ABI v5`):**
  - `GetTimeOfDay()`, `SetTimeOfDay(float hours)`
  - `SetWeatherPreset(std::string_view profilePath, float transitionSeconds)`
  - `GetWeatherWetness()`, `GetWeatherSnow()`
  - `IsPositionSheltered(const glm::vec3& worldPos)`

### 2.5 Editor Tooling, Cooker, `AssetLinter` (`E001`–`E004`) & CLI
- **Activity Rail Drawer (`"kite.weather/StudioPanel"`):** Built via `SDK::EditorPanelServiceId = 12` with 24h Time-of-Day scrubber, preset selector & live crossfade slider, forecast schedule preview, live `Wetness`/`Snow`/`Wind`/`Shelter` telemetry, and one-click **Trigger Lightning** button.
- **Default-Off Debug Overlay:** Draws `WeatherVolume` / `ShelterMode` bounds and active precipitation/wind indicators when toggled on (default `false`).
- **`WeatherCooker` & Headless CLI:** Cooks `WeatherProfile` `.kiteasset` into `KTDC WTHR` chunks inside `KTPK` v2; adds `KiteCooker weather-inspect <scene_or_asset>` and `scripts/verify_runtime_export.py --cases weather` (DX12 + Vulkan).
- **`AssetLinter` Rules (`E001`–`E004`):**
  - `E001` *(Error)*: `WeatherController` or `WeatherVolume` referencing a missing or invalid `WeatherProfile`, VFX preset, or thunder `SoundCue` asset.
  - `E002` *(Error)*: `WeatherProfile` containing out-of-range physical parameters (negative cloud density, invalid transition duration, or `NaN`/`Inf` values).
  - `E003` *(Warning)*: Multiple active global `WeatherController` entities in the same scene without explicit priority disambiguation.
  - `E004` *(Warning)*: `WeatherVolume` with `ShelterMode` enabled but zero extents/radius, or overlapping identical-priority volumes.
