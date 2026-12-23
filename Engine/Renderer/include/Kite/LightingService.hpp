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
#include <Kite/Export.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/SceneLighting.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIResource.hpp>
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include <string>
namespace Kite {
    constexpr uint32_t MaxLightingPointLights = 16;
    constexpr uint32_t MaxLightingSpotLights = 16;
    constexpr uint32_t MaxLightingRectLights = 2;

    enum class LightingFrameStatus : uint8_t { Supported, Fallback, Failed };
    struct ShadowPublication {
        bool CascadedAvailable=false, LocalAtlasAvailable=false;
        RHI::RHIResourceHandle CascadeGeneration, LocalGeneration;
    };
    struct LightFunctionAtlasTelemetry {
        uint32_t ActiveSlots = 0u;
        uint32_t StaticSlots = 0u;
        uint32_t AnimatedSlots = 0u;
        uint32_t RenderedThisFrame = 0u;
        uint32_t AnimatedRenderedThisFrame = 0u;
        uint32_t DeferredRoundRobinCount = 0u;
        uint32_t CacheHitSkippedCount = 0u;
        uint32_t InvalidMaterialCount = 0u;
    };

    inline uint64_t MakeLightFunctionStableKey(uint32_t lightKind, uint32_t entityId, uint32_t listIndex) noexcept {
        if (lightKind == 1u) {
            return static_cast<uint64_t>(listIndex);
        }
        if (entityId != 0u) {
            return static_cast<uint64_t>(entityId);
        }
        return (lightKind == 2u ? 0x2000000000000000ull : 0x1000000000000000ull) | static_cast<uint64_t>(listIndex);
    }

    struct LightProfileResolver {
        uint32_t (*ResolveIES)(void*, const std::string&) = nullptr;
        uint32_t (*ResolveCookie)(void*, const std::string&) = nullptr;
        void* User = nullptr;
        uint32_t (*ResolveLightFunction)(void*, uint32_t lightKind, uint64_t stableKey, const std::string&) = nullptr;
        void* LightFunctionUser = nullptr;

        uint32_t GetIES(const std::string& path) const {
            return (ResolveIES && !path.empty()) ? ResolveIES(User, path) : 0u;
        }
        uint32_t GetCookie(const std::string& path) const {
            return (ResolveCookie && !path.empty()) ? ResolveCookie(User, path) : 0u;
        }
        uint32_t GetLightFunction(uint32_t lightKind, uint64_t stableKey, const std::string& path) const {
            return (ResolveLightFunction && !path.empty())
                ? ResolveLightFunction(LightFunctionUser, lightKind, stableKey, path)
                : 0u;
        }
    };
    struct LightingDirectionalFrame {
        glm::vec3 Direction{0.45f, 1.0f, 0.65f};
        float Illuminance=0.0f;
        glm::vec3 Color{1.0f, 0.98f, 0.92f};
        float AmbientIntensity=0.0f;
        glm::vec3 AmbientColor{0.22f, 0.25f, 0.32f};
        float ShadowBias=0.0012f;
        float ShadowFilterRadius=2.0f;
        float SolarAngularRadius=0.00462512f;
        uint32_t LightChannelMask=0xFFFFFFFFu;
        uint32_t CookieBindlessIndex=0u;
        float CookieScale=20.0f;
    };
    struct LightingPointFrame {
        glm::vec3 Position{0.0f};
        float Radius=0.0f;
        glm::vec3 Color{0.0f};
        float Intensity=0.0f;
        float Falloff=0.0f;
        float MinRadius=0.0f;
        bool Directional=false;
        uint32_t LightChannelMask=0xFFFFFFFFu;
        uint32_t IESBindlessIndex=0u;
        uint32_t CookieBindlessIndex=0u;
        float CookieScale=20.0f;
    };
    struct LightingSpotFrame {
        glm::vec3 Position{0.0f};
        float Range=0.0f;
        glm::vec3 Direction{0.0f, -1.0f, 0.0f};
        float Intensity=0.0f;
        glm::vec3 Color{0.0f};
        float CosInnerAngle=1.0f;
        float CosOuterAngle=1.0f;
        float Falloff=1.0f;
        uint32_t LightChannelMask=0xFFFFFFFFu;
        uint32_t IESBindlessIndex=0u;
        uint32_t CookieBindlessIndex=0u;
        float CookieScale=20.0f;
    };
    struct LightingRectFrame {
        glm::vec3 Position{0.0f};
        float Width=0.0f;
        glm::vec3 Direction{0.0f, 0.0f, -1.0f};
        float Height=0.0f;
        glm::vec3 Up{0.0f, 1.0f, 0.0f};
        float Range=0.0f;
        glm::vec3 Color{0.0f};
        float SignedIntensity=0.0f;
        AreaLightShape Shape=AreaLightShape::Rectangle;
        AreaLightShadowPolicy ShadowPolicy=AreaLightShadowPolicy::UnshadowedAnalyticLTC;
        uint32_t LightChannelMask=0xFFFFFFFFu;
        uint32_t CookieBindlessIndex=0u;
    };
    struct LightingFrame {
        LightingFrameStatus Status=LightingFrameStatus::Supported;
        SceneLighting Scene;
        LightingDirectionalFrame Sun;
        std::array<LightingPointFrame,MaxLightingPointLights> PointLights{};
        std::array<LightingSpotFrame,MaxLightingSpotLights> SpotLights{};
        std::array<LightingRectFrame,MaxLightingRectLights> RectLights{};
        // PointCount is the occupied native point-array prefix, including
        // additional directionals encoded with Directional=true.
        uint32_t DirectionalCount=0, PointCount=0, SpotCount=0, RectCount=0;
        ShadowPublication Shadows;
        std::string Diagnostic;
        explicit operator bool() const { return Status != LightingFrameStatus::Failed; }
    };
    class LightingService { public: KITE_API LightingFrame BuildFrame(const RenderWorld&, const SceneRenderSettings&, const ShadowPublication& = {}, const LightProfileResolver* = nullptr, float cameraAltitudeMeters = 50.0f) const; };
}
