# Default Outdoor Daylight Lighting Configuration

This document records the calibrated outdoor daylight lighting and render configuration approved from `Samples/ControlRig/Content/scenes/ControlRigGym.kitescene` and `Samples/ControlRig/ControlRig.kiteproj`, now used as the default authoring preset for new scenes and projects in KiteEngine.

> [!NOTE]
> Raw C++ struct member initializers in `LightingComponents.hpp`, `SceneRenderSettings.hpp`, and `Project.hpp` intentionally keep their `RenderQualityPreset::High` / background-only defaults to preserve M30 quality-preset and runtime contract tests.

## Single Source of Truth & Entry Points

The preset is implemented in [`Engine/Scene/include/Kite/DefaultLightingPreset.hpp`](../../Engine/Scene/include/Kite/DefaultLightingPreset.hpp) under `namespace Kite::DefaultDaylightLighting` and applied automatically by:

- `EditorLayer::NewScene()` in [`Editor/src/Services/EditorSession.cpp`](../../Editor/src/Services/EditorSession.cpp) — populates `MainCamera`, `SunLight`, `Atmospheric Skybox`, and `VolumetricFog` (no physics bodies added).
- `EditorLayer::NewProject()` in [`Editor/src/Services/EditorSession.cpp`](../../Editor/src/Services/EditorSession.cpp) — applies `ApplyProjectRenderSettingsDefaults(...)` and marks `HasAuthoredRenderSettings = true`.
- `ContentBrowserPanel::CreateNewScene()` in [`Editor/UI/src/ContentBrowserActions.cpp`](../../Editor/UI/src/ContentBrowserActions.cpp) — serializes a new scene pre-populated with the default daylight rig.
- `CreatePhysicalSkyAndSunRig()` in [`Editor/UI/src/CustomComponentInspectors_Atmosphere.cpp`](../../Editor/UI/src/CustomComponentInspectors_Atmosphere.cpp) — applies the calibrated sky, sun, and fog defaults without auto-adding volumetric clouds (keeping a secondary non-shadow-casting moon light).
- Scene Hierarchy creation menu in [`Editor/UI/src/SceneHierarchyPanel.cpp`](../../Editor/UI/src/SceneHierarchyPanel.cpp) — applies matching defaults when creating `Directional Light`, `Atmospheric Skybox`, or `Main Camera`.

## Project `RenderSettings` Reference (`.kiteproj`)

```yaml
  RenderSettings:
    EnableShadows: true
    EnableVirtualShadowMaps: true
    VSMFilterMode: 2
    VSMDirectionalClipmapCount: 6
    VSMPhysicalPoolBudgetMB: 64
    EnableSkybox: true
    EnableGTAO: true
    EnableContactShadows: true
    EnableSSR: false
    EnableBloom: false
    EnableVolumetricFog: true
    FogQuality: 2
    EnableToneMapping: true
    ToneMappingMode: 0
    Exposure: 0.18
    Gamma: 2.2
    UseExactSRGBOETF: true
    ColorContrast: 1.0
    ColorSaturation: 1.08
    VignetteIntensity: 0.0
    WhiteBalanceTemperature: 6500.0
    EnableAutoExposure: false
    EnableTAA: true
    EnableGGXEnergyCompensation: true
    QualityPreset: 2
```

## Scene Entities Reference (`.kitescene`)

### `MainCamera` (`CameraComponent` Post-Process Overrides)

```yaml
    CameraComponent:
      FOV: 50.0
      NearClip: 0.1
      FarClip: 2400.0
      Primary: true
      OverridePostProcess: true
      OverrideExposure: true
      Exposure: 0.18
      OverrideToneMappingMode: true
      ToneMappingMode: 0
      OverrideBloomIntensity: true
      BloomIntensity: 0.06
      OverrideBloomThreshold: true
      BloomThreshold: 2.2
      OverrideGamma: true
      Gamma: 2.2
```

### `SunLight` (`DirectionalLightComponent`)

```yaml
    DirectionalLightComponent:
      Color: [ 1.000000 , 0.945000 , 0.875000 ]
      Intensity: 11.000000
      AmbientIntensity: 0.240000
      SourceAngleDeg: 0.800000
      AtmosphereSunLight: true
      AtmosphereSunIndex: 0
      DirectionMode: 0
      Azimuth: 205.000000
      Elevation: 26.000000
      CastShadows: true
      ShadowOrthoSize: 48.000000
      ShadowBias: 0.000500
      ShadowSlopeBias: 0.001000
      ShadowNormalBias: 0.006000
      ShadowFilterRadius: 2.000000
      MaxShadowDistance: 160.000000
      ShadowQuality: 2
      Exposure: 0.180000
      ToneMappingMode: 0
```

### `Atmospheric Skybox` (`SkyboxComponent`)

```yaml
    SkyboxComponent:
      Enabled: true
      EnvironmentLighting: true
      SkyboxType: 2
      Intensity: 0.850000
      Exposure: 0.950000
      ZenithColor: [ 0.180000 , 0.360000 , 0.720000 ]
      HorizonColor: [ 0.860000 , 0.850000 , 0.830000 ]
      GroundColor: [ 0.420000 , 0.400000 , 0.380000 ]
      Turbidity: 1.850000
      RayleighScattering: [ 0.005800 , 0.013500 , 0.031000 ]
      SyncWithSun: true
      HemisphereAmbient: true
      GroundAlbedo: [ 0.500000 , 0.440000 , 0.380000 ]
      LowerHemisphereColor: [ 0.560000 , 0.500000 , 0.430000 ]
      AerialPerspectiveDistanceKm: 5.500000
      AerialPerspectiveIntensity: 0.450000
```

### `VolumetricFog` (`VolumetricFogComponent`)

```yaml
    VolumetricFogComponent:
      Enabled: true
      Density: 0.000320
      HeightFalloff: 0.110000
      ScatteringAsymmetry: 0.620000
      Color: [ 0.820000 , 0.870000 , 0.940000 ]
      MaxDistance: 1600.000000
      Intensity: 0.250000
```

## Calibration Rationale

- **UE-matched shadow fill:** Warm directional sun (`Intensity: 11.0`, `Elevation: 26°`, `Azimuth: 205°`) balanced against `PhysicalAtmosphere` hemisphere IBL (`GroundAlbedo`, `LowerHemisphereColor`, `AmbientIntensity: 0.24`) yields a natural `Shadow/Sunlit` luminance ratio (`~0.717` vs UE reference `0.726`) without crushed blacks.
- **Stable exposure:** Fixed `Exposure: 0.18` with `EnableAutoExposure: false` and ACES Filmic (`ToneMappingMode: 0`) prevents brightness pumping during camera turns or FX flashes.
- **Crisp wide-range shadows:** `VSMFilterMode: 2` (PCSS) with `VSMDirectionalClipmapCount: 6` and `VSMPhysicalPoolBudgetMB: 64`, paired with tuned `ShadowBias` / `ShadowSlopeBias` / `ShadowNormalBias`, keeps shadows soft and acne-free across wide gyms.
- **Clean matte response:** `EnableSSR: false` avoids noisy screen-space reflection artifacts on matte/rough test floors and mechanical surfaces, and `EnableBloom: false` keeps highlights crisp at project level while allowing optional per-camera bloom overrides.
- **No default volumetric clouds:** `CreatePhysicalSkyAndSunRig()` omits `VolumetricCloudComponent` by default to prevent volumetric cloud flicker; authors can add it explicitly when needed.
