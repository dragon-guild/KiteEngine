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
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <functional>
#include <string>

namespace Kite {

    struct TerrainSurfaceSample {
        bool Valid = false;
        bool IsHole = false;
        float Height = 0.0f;
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        uint32_t SurfaceTagId = 0u;
        uint32_t DominantLayerIndex = 0u;
    };

    struct SplineQuerySample {
        bool Valid = false;
        bool ClosedLoop = false;
        glm::vec3 Position{ 0.0f };
        glm::vec3 Tangent{ 0.0f, 0.0f, 1.0f };
        glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
        glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
        float Distance = 0.0f;
        float Width = 0.0f;
        float RollDeg = 0.0f;
        uint32_t SurfaceTagId = 0u;
        float Param = 0.0f;
        float HeightScale = 1.0f;
        glm::quat Orientation{ 1.0f, 0.0f, 0.0f, 0.0f };
    };

    struct SplineControlPointQuery {
        bool Valid = false;
        glm::vec3 Position{ 0.0f };
        glm::vec3 TangentIn{ 0.0f };
        glm::vec3 TangentOut{ 0.0f };
        float Width = 8.0f;
        float RollDeg = 0.0f;
        uint32_t TangentMode = 0u;
        float HeightScale = 1.0f;
    };

    struct FoliageFellResult {
        bool Felled = false;
        bool HasSpawnedEntity = false;
        bool MissingPrefabWarning = false;
        uint64_t SpawnedEntityUUID = 0ull;
        glm::vec3 WorldPosition{ 0.0f };
        glm::quat WorldRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        float Scale = 1.0f;
        int32_t CellX = 0;
        int32_t CellZ = 0;
        uint32_t InstanceIndex = 0u;
        std::string SpeciesId;
        std::string DynamicPrefabPath;
    };

    struct WaterSurfaceSample {
        bool Valid = false;
        uint8_t BodyKind = 0u; // 0 = Ocean, 1 = Lake, 2 = River, 3 = Volume
        uint32_t Flags = 0u;
        double SurfaceHeightD = 0.0;
        float WaterDepth = 0.0f;
        float FluidDensity = 1000.0f;
        float Turbidity = 0.18f;
        float ShoreDistanceMeters = 1000.0f;
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        glm::vec3 FlowVelocity{ 0.0f };
        glm::vec3 WaveVelocity{ 0.0f };
        uint64_t WaterEntityUUID = 0ull;
    };

    class WorldQueryRegistry {
    public:
        using TerrainSurfaceProviderFn = std::function<bool(
            uint64_t sceneId, float worldX, float worldZ, TerrainSurfaceSample& outSample)>;
        using TerrainSurfaceProviderDFn = std::function<bool(
            uint64_t sceneId, double worldX, double worldZ, TerrainSurfaceSample& outSample)>;
        using SplineAtDistanceFn = std::function<bool(
            uint64_t sceneId, uint64_t entityUuid, float distance, SplineQuerySample& outSample)>;
        using SplineClosestPointFn = std::function<bool(
            uint64_t sceneId, uint64_t entityUuid, const glm::vec3& worldPos, SplineQuerySample& outSample)>;
        using FoliageFellProviderFn = std::function<bool(
            uint64_t sceneId, const glm::vec3& worldPos, float searchRadius, FoliageFellResult& outResult)>;
        using WaterSurfaceProviderDFn = std::function<bool(
            uint64_t sceneId, double worldX, double worldZ, WaterSurfaceSample& outSample)>;
        using WaterSurfaceBatchProviderDFn = std::function<uint32_t(
            uint64_t sceneId, const double* worldXZ2, uint32_t count, WaterSurfaceSample* outSamples)>;

        struct SplineExtendedCallbacks {
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, float& outLen)> GetLength;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, float t01, SplineQuerySample& outSample)> SampleAtParam;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, uint32_t& outCount)> GetPointCount;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, uint32_t index, SplineControlPointQuery& outPt)> GetControlPoint;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, uint32_t attrIdx, float dist, float& outVal)> SampleAttribute;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid)> ClearPoints;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, const glm::vec3& localPos, float width, float rollDeg)> AddPoint;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid, uint32_t index, const glm::vec3& localPos, float width, float rollDeg)> SetPoint;
            std::function<bool(uint64_t sceneId, uint64_t entityUuid)> RebuildSpline;
        };

        struct AIPluginBridgeCallbacks {
            std::function<bool(uint64_t sceneId, uint64_t sourceEntityId, const glm::vec3& pos, float radius, float loudness)> ReportNoiseStimulus;
            std::function<bool(uint64_t sceneId, uint64_t victimEntityId, uint64_t attackerEntityId, float amount, const glm::vec3& hitPos)> ReportDamageStimulus;
            std::function<bool(uint64_t sceneId, uint64_t agentEntityId, const char* key, float value)> SetBlackboardFloat;
            std::function<bool(uint64_t sceneId, uint64_t agentEntityId, const char* key, bool value)> SetBlackboardBool;
            std::function<bool(uint64_t sceneId, uint64_t agentEntityId, const char* key, float& outValue)> GetBlackboardFloat;
            std::function<bool(uint64_t sceneId, uint64_t agentEntityId, const char* key, bool& outValue)> GetBlackboardBool;
        };

        KITE_API static bool RegisterTerrainSurfaceProvider(uint64_t ownerId, uint64_t providerId,
                                                            TerrainSurfaceProviderFn fn);
        KITE_API static bool RegisterTerrainSurfaceProviderD(uint64_t ownerId, uint64_t providerId,
                                                             TerrainSurfaceProviderDFn fn);
        KITE_API static bool UnregisterTerrainSurfaceProvider(uint64_t ownerId, uint64_t providerId);
        KITE_API static bool RegisterSplineCurveProvider(uint64_t ownerId, uint64_t providerId,
                                                         SplineAtDistanceFn atDistFn,
                                                         SplineClosestPointFn closestFn);
        KITE_API static bool UnregisterSplineCurveProvider(uint64_t ownerId, uint64_t providerId);
        KITE_API static bool RegisterFoliageInteractionProvider(uint64_t ownerId, uint64_t providerId,
                                                                FoliageFellProviderFn fn);
        KITE_API static bool UnregisterFoliageInteractionProvider(uint64_t ownerId, uint64_t providerId);
        KITE_API static bool RegisterSplineExtendedProvider(uint64_t ownerId, uint64_t providerId,
                                                            SplineExtendedCallbacks callbacks);
        KITE_API static bool UnregisterSplineExtendedProvider(uint64_t ownerId, uint64_t providerId);
        KITE_API static bool RegisterWaterSurfaceProviderD(uint64_t ownerId, uint64_t providerId,
                                                           WaterSurfaceProviderDFn fn,
                                                           WaterSurfaceBatchProviderDFn batchFn = nullptr);
        KITE_API static bool UnregisterWaterSurfaceProvider(uint64_t ownerId, uint64_t providerId);
        KITE_API static bool RegisterAIPluginBridge(uint64_t ownerId, AIPluginBridgeCallbacks callbacks);
        KITE_API static void UnregisterAIPluginBridge(uint64_t ownerId);
        KITE_API static void UnregisterAllProvidersForOwner(uint64_t ownerId);

        [[nodiscard]] KITE_API static TerrainSurfaceSample SampleTerrainSurface(
            uint64_t sceneId, float worldX, float worldZ);
        [[nodiscard]] KITE_API static TerrainSurfaceSample SampleTerrainSurfaceD(
            uint64_t sceneId, double worldX, double worldZ);
        [[nodiscard]] KITE_API static SplineQuerySample SampleSplineAtDistance(
            uint64_t sceneId, uint64_t entityUuid, float distance);
        [[nodiscard]] KITE_API static SplineQuerySample ClosestPointOnSpline(
            uint64_t sceneId, uint64_t entityUuid, const glm::vec3& worldPos);
        [[nodiscard]] KITE_API static float GetSplineLength(uint64_t sceneId, uint64_t entityUuid);
        [[nodiscard]] KITE_API static SplineQuerySample SampleSplineAtParam(
            uint64_t sceneId, uint64_t entityUuid, float t01);
        [[nodiscard]] KITE_API static uint32_t GetSplinePointCount(uint64_t sceneId, uint64_t entityUuid);
        [[nodiscard]] KITE_API static SplineControlPointQuery GetSplineControlPoint(
            uint64_t sceneId, uint64_t entityUuid, uint32_t index);
        [[nodiscard]] KITE_API static float SampleSplineAttribute(
            uint64_t sceneId, uint64_t entityUuid, uint32_t attrIndex, float distance, float defaultValue = 0.0f);
        KITE_API static bool ClearSplinePoints(uint64_t sceneId, uint64_t entityUuid);
        KITE_API static bool AddSplinePoint(uint64_t sceneId, uint64_t entityUuid,
                                            const glm::vec3& localPos, float width = -1.0f, float rollDeg = 0.0f);
        KITE_API static bool SetSplinePoint(uint64_t sceneId, uint64_t entityUuid, uint32_t index,
                                            const glm::vec3& localPos, float width = -1.0f, float rollDeg = 0.0f);
        KITE_API static bool RebuildSpline(uint64_t sceneId, uint64_t entityUuid);
        [[nodiscard]] KITE_API static FoliageFellResult FellFoliageInstance(
            uint64_t sceneId, const glm::vec3& worldPos, float searchRadius = 2.0f);
        [[nodiscard]] KITE_API static WaterSurfaceSample SampleWaterSurfaceD(
            uint64_t sceneId, double worldX, double worldZ);
        KITE_API static uint32_t BatchSampleWaterSurfaceD(
            uint64_t sceneId, const double* worldXZ2, uint32_t count, WaterSurfaceSample* outSamples);

        struct WeatherBridgeCallbacks {
            std::function<bool(uint64_t sceneId, float& outTimeOfDay)> GetTimeOfDay;
            std::function<bool(uint64_t sceneId, float hours)> SetTimeOfDay;
            std::function<bool(uint64_t sceneId, const char* presetOrPath, float transitionSec)> SetWeatherPreset;
            std::function<bool(uint64_t sceneId, float& outWetness)> GetWetness;
            std::function<bool(uint64_t sceneId, float& outSnow)> GetSnow;
            std::function<bool(uint64_t sceneId, const glm::vec3& worldPos, float& outShelterFactor)> QueryShelter;
        };

        KITE_API static bool RegisterWeatherBridge(uint64_t ownerId, WeatherBridgeCallbacks callbacks);
        KITE_API static void UnregisterWeatherBridge(uint64_t ownerId);

        KITE_API static bool QueryWeatherTimeOfDay(uint64_t sceneId, float& outTimeOfDay);
        KITE_API static bool SetWeatherTimeOfDay(uint64_t sceneId, float hours);
        KITE_API static bool SetWeatherPreset(uint64_t sceneId, const char* presetOrPath, float transitionSec = 5.0f);
        KITE_API static bool QueryWeatherWetness(uint64_t sceneId, float& outWetness);
        KITE_API static bool QueryWeatherSnow(uint64_t sceneId, float& outSnow);
        KITE_API static bool IsWeatherPositionSheltered(uint64_t sceneId, const glm::vec3& worldPos, float* outFactor = nullptr);

        KITE_API static bool ReportAINoiseStimulus(
            uint64_t sceneId, uint64_t sourceEntityId, const glm::vec3& pos, float radius, float loudness = 1.0f);
        KITE_API static bool ReportAIDamageStimulus(
            uint64_t sceneId, uint64_t victimEntityId, uint64_t attackerEntityId, float amount, const glm::vec3& hitPos);
        KITE_API static bool SetAIBlackboardFloat(
            uint64_t sceneId, uint64_t agentEntityId, const char* key, float value);
        KITE_API static bool SetAIBlackboardBool(
            uint64_t sceneId, uint64_t agentEntityId, const char* key, bool value);
        KITE_API static bool GetAIBlackboardFloat(
            uint64_t sceneId, uint64_t agentEntityId, const char* key, float& outValue);
        KITE_API static bool GetAIBlackboardBool(
            uint64_t sceneId, uint64_t agentEntityId, const char* key, bool& outValue);
    };

} // namespace Kite
