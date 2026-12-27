// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

#include <Kite/CameraComponents.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/Scene.hpp>

#include <glm/glm.hpp>

namespace Kite::DefaultDaylightLighting {

    inline void ApplySunDefaults(DirectionalLightComponent& sun,
                                 SunDirectionMode directionMode = SunDirectionMode::AzimuthElevation) {
        sun.Color = glm::vec3(1.0f, 0.945f, 0.875f);
        sun.Intensity = 11.0f;
        sun.AmbientIntensity = 0.24f;
        sun.UseTemperature = false;
        sun.SourceAngleDeg = 0.80f;
        sun.AtmosphereSunLight = true;
        sun.AtmosphereSunIndex = 0;
        sun.DirectionMode = directionMode;
        sun.Azimuth = 205.0f;
        sun.Elevation = 26.0f;
        sun.CastShadows = true;
        sun.ShadowOrthoSize = 48.0f;
        sun.ShadowBias = 0.0005f;
        sun.ShadowSlopeBias = 0.001f;
        sun.ShadowNormalBias = 0.006f;
        sun.ShadowFilterRadius = 2.0f;
        sun.MaxShadowDistance = 160.0f;
        sun.ShadowQuality = 2;
        sun.Exposure = 0.18f;
        sun.ToneMappingMode = 0;
        sun.Gamma = 2.2f;
    }

    inline void ApplySkyDefaults(SkyboxComponent& sky) {
        sky.Enabled = true;
        sky.EnvironmentLighting = true;
        sky.Type = SkyboxType::PhysicalAtmosphere;
        sky.Intensity = 0.85f;
        sky.Exposure = 0.95f;
        sky.ZenithColor = glm::vec3(0.18f, 0.36f, 0.72f);
        sky.HorizonColor = glm::vec3(0.86f, 0.85f, 0.83f);
        sky.GroundColor = glm::vec3(0.42f, 0.40f, 0.38f);
        sky.Turbidity = 1.85f;
        sky.RayleighScattering = glm::vec3(0.0058f, 0.0135f, 0.0310f);
        sky.SyncWithSun = true;
        sky.HemisphereAmbient = true;
        sky.GroundAlbedo = glm::vec3(0.50f, 0.44f, 0.38f);
        sky.LowerHemisphereColor = glm::vec3(0.56f, 0.50f, 0.43f);
        sky.AerialPerspectiveDistanceKm = 5.5f;
        sky.AerialPerspectiveIntensity = 0.45f;
    }

    inline void ApplyVolumetricFogDefaults(VolumetricFogComponent& fog) {
        fog.Enabled = true;
        fog.Density = 0.00032f;
        fog.HeightFalloff = 0.11f;
        fog.ScatteringAsymmetry = 0.62f;
        fog.Color = glm::vec3(0.82f, 0.87f, 0.94f);
        fog.MaxDistance = 1600.0f;
        fog.Intensity = 0.25f;
    }

    inline void ApplyCameraPostProcessDefaults(CameraComponent& cam) {
        cam.OverridePostProcess = true;
        cam.PostProcess.OverrideExposure = true;
        cam.PostProcess.Exposure = 0.18f;
        cam.PostProcess.OverrideToneMappingMode = true;
        cam.PostProcess.ToneMappingMode = 0;
        cam.PostProcess.OverrideBloomIntensity = true;
        cam.PostProcess.BloomIntensity = 0.06f;
        cam.PostProcess.OverrideBloomThreshold = true;
        cam.PostProcess.BloomThreshold = 2.2f;
        cam.PostProcess.OverrideGamma = true;
        cam.PostProcess.Gamma = 2.2f;
    }

    template<typename TProjectRenderSettings>
    inline void ApplyProjectRenderSettingsDefaults(TProjectRenderSettings& rs) {
        rs.EnableShadows = true;
        rs.EnableVirtualShadowMaps = true;
        rs.VSMFilterMode = 2;
        rs.VSMDirectionalClipmapCount = 6;
        rs.VSMPhysicalPoolBudgetMB = 64;
        rs.EnableSkybox = true;
        rs.EnableGTAO = true;
        rs.EnableContactShadows = true;
        rs.EnableSSR = false;
        rs.EnableBloom = false;
        rs.EnableVolumetricFog = true;
        rs.FogQuality = 2;
        rs.EnableToneMapping = true;
        rs.ToneMappingMode = 0;
        rs.Exposure = 0.18f;
        rs.Gamma = 2.2f;
        rs.UseExactSRGBOETF = true;
        rs.ColorContrast = 1.0f;
        rs.ColorSaturation = 1.08f;
        rs.VignetteIntensity = 0.0f;
        rs.WhiteBalanceTemperature = 6500.0f;
        rs.EnableAutoExposure = false;
        rs.EnableTAA = true;
        rs.EnableGGXEnergyCompensation = true;
        rs.QualityPreset = 2;
    }

    inline void PopulateDefaultDaylightScene(Scene& scene,
                                             bool includeMainCamera = true,
                                             Entity* outSelectedSky = nullptr) {
        if (includeMainCamera) {
            Entity camEnt = scene.CreateEntity("MainCamera");
            auto& camTc = camEnt.GetComponent<TransformComponent>();
            camTc.Translation = glm::vec3(0.0f, 2.5f, 8.0f);
            auto& cam = camEnt.AddComponent<CameraComponent>(50.0f, 0.1f, 2400.0f, true);
            ApplyCameraPostProcessDefaults(cam);
            camEnt.RecomputeWorldTransform();
        }

        Entity sunEnt = scene.CreateEntity("SunLight");
        auto& sunTc = sunEnt.GetComponent<TransformComponent>();
        sunTc.Translation = glm::vec3(0.0f, 16.0f, 0.0f);
        auto& sun = sunEnt.AddComponent<DirectionalLightComponent>();
        ApplySunDefaults(sun, SunDirectionMode::AzimuthElevation);
        sunTc.Rotation = sun.GetRotationFromAngles();
        sunEnt.RecomputeWorldTransform();

        Entity skyEnt = scene.CreateEntity("Atmospheric Skybox");
        auto& sky = skyEnt.AddComponent<SkyboxComponent>();
        ApplySkyDefaults(sky);
        skyEnt.RecomputeWorldTransform();

        Entity fogEnt = scene.CreateEntity("VolumetricFog");
        auto& fog = fogEnt.AddComponent<VolumetricFogComponent>();
        ApplyVolumetricFogDefaults(fog);
        fogEnt.RecomputeWorldTransform();

        if (outSelectedSky) {
            *outSelectedSky = skyEnt;
        }
    }

} // namespace Kite::DefaultDaylightLighting
