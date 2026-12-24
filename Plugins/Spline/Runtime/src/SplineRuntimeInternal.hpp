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
#include <Kite/PluginSDK.hpp>
#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <KiteSpline/NativeSpline.hpp>
#include <KiteSpline/SplineCurve.hpp>
#include <KiteSpline/SplineExtruder.hpp>
#include <KiteSpline/SplineExtrudeComponent.hpp>
#include <KiteSpline/SplineFollower.hpp>
#include <KiteSpline/SplineJunction.hpp>
#include <KiteSpline/SplineMeshDeformer.hpp>
#include <KiteSpline/SplineMeshDeformerComponent.hpp>
#include <KiteSpline/SplineScatter.hpp>
#include <KiteSpline/SplineWaterRibbon.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace KiteSpline::Runtime {

using Data = KiteSpline::NativeSpline;
using FollowerData = KiteSpline::NativeSplineFollower;
using JunctionData = KiteSpline::NativeSplineJunction;
using WaterRibbonData = KiteSpline::NativeWaterRibbon;
using ScatterData = KiteSpline::NativeSplineScatter;
using ExtrudeData = KiteSpline::NativeSplineExtrude;
using DeformerData = KiteSpline::NativeSplineMeshDeformer;

inline constexpr std::uint64_t kWorldQueryProviderId = 1u;
inline constexpr std::uint64_t kNavProviderId = 1u;
inline constexpr std::uint8_t kNavAreaRoad = 2u;
inline constexpr std::uint8_t kNavAreaWater = 5u;

struct SceneEntityKey {
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    bool operator==(const SceneEntityKey&) const = default;
};

struct SceneEntityKeyHash {
    std::size_t operator()(const SceneEntityKey& k) const noexcept {
        return std::hash<std::uint64_t>{}(k.SceneId) ^
               (std::hash<std::uint64_t>{}(k.EntityId) * 0x9E3779B97F4A7C15ull);
    }
};

struct SplineCacheStats {
    std::uint64_t WorldTableBuilds = 0u;
    std::uint64_t WorldTableHits = 0u;
    std::uint64_t SourceMeshDiskReads = 0u;
    std::uint64_t SourceMeshCacheHits = 0u;
    std::uint64_t PreviewRebuilds = 0u;
    std::uint64_t FullCommits = 0u;
};

struct CachedSourceMesh {
    std::vector<Kite::SDK::ProceduralVertexPOD> Vertices;
    std::vector<std::uint32_t> Indices;
    float BoundsMin[3]{0.0f, 0.0f, 0.0f};
    float BoundsMax[3]{0.0f, 0.0f, 0.0f};
};

extern const Kite::SDK::RuntimeServices* Services;
extern const Kite::SDK::PluginBusService* BusService;
extern const Kite::SDK::ProceduralGeometryService* ProcGeoService;
extern const Kite::SDK::PhysicsService* PhysicsService;
extern const Kite::SDK::AssetIOService* AssetIOService;
extern const Kite::SDK::WorldQueryService* WorldQueryService;
extern const Kite::SDK::NavigationService* NavService;
extern std::uint64_t Owner;

extern std::unordered_map<SceneEntityKey, Data*, SceneEntityKeyHash> SceneSplines;
extern std::unordered_map<SceneEntityKey, JunctionData*, SceneEntityKeyHash> SceneJunctions;
extern std::unordered_map<SceneEntityKey, WaterRibbonData*, SceneEntityKeyHash> SceneWaterRibbons;
extern std::unordered_map<SceneEntityKey, ScatterData*, SceneEntityKeyHash> SceneScatters;
extern std::unordered_map<SceneEntityKey, ExtrudeData*, SceneEntityKeyHash> SceneExtrudes;
extern std::unordered_map<SceneEntityKey, DeformerData*, SceneEntityKeyHash> SceneDeformers;
extern SplineCacheStats CacheStats;

Kite::SDK::Transform GetEntityWorldTransform(std::uint64_t sceneId, std::uint64_t entityId);
const CachedSourceMesh* ReadCachedSourceMeshGeometry(const std::string& path);
void SyncProxySlotCount(std::uint64_t sceneId, std::vector<std::uint64_t>& ids, std::size_t targetCount);
void UploadProxyChain(std::uint64_t sceneId,
                      std::uint64_t entityId,
                      std::uint64_t& inOutProxyId,
                      const Kite::SDK::ProceduralMeshLODDescPOD* lods,
                      std::uint32_t lodCount,
                      const float boundsMin[3],
                      const float boundsMax[3],
                      const char* materialPath,
                      const Kite::SDK::Transform* overrideWorldTransform = nullptr);

void TransformPoint(const Kite::SDK::Transform& t, const float* point, float* out);
std::uint32_t ComputeSplineSurfaceTagId(std::string_view tagName) noexcept;
std::uint64_t HashTransform(const Kite::SDK::Transform& t) noexcept;

const KiteSpline::SplineArcLengthTable* GetOrBuildLocalSplineTable(const Data& spline);
const KiteSpline::SplineArcLengthTable* GetOrBuildWorldSplineTable(std::uint64_t sceneId, std::uint64_t entityId);
void InvalidateSplineTableCache(std::uint64_t sceneId, std::uint64_t entityId);
void ClearAllSplineCaches();

void CreateOrReplaceStaticMeshCollider(std::uint64_t sceneId,
                                       std::uint64_t entityId,
                                       const std::vector<float>& localVerticesXYZ,
                                       const std::vector<std::uint32_t>& indices,
                                       const std::vector<std::uint32_t>* surfaceTagIds,
                                       std::uint64_t& inOutBodyId,
                                       bool isTrigger = false,
                                       std::uint64_t transformEntityId = 0u);

void DestroySplineRuntimeHandles(Data& spline);
void RebuildSplinePresentation(Data& spline, bool buildPhysicsIfReady);
void RebuildSplinePresentationPreview(Data& spline);
void NotifySplineModifiedImpl(Data& spline);
void NotifySplineModifiedPreviewImpl(Data& spline, bool previewOnly);
bool PollSplineTransformChange(Data& spline);

std::vector<KiteSpline::ResolvedJunctionArm> ResolveJunctionArmsWorldToLocal(const JunctionData& junction);
void DestroyJunctionRuntimeHandles(JunctionData& junction);
void RebuildJunctionPresentation(JunctionData& junction, bool buildPhysicsIfReady);
void NotifyJunctionModifiedImpl(JunctionData& junction);
bool SnapConnectedArmsToJunctionImpl(JunctionData& junction);

void DestroyWaterRibbonRuntimeHandles(WaterRibbonData& ribbon);
void RebuildWaterRibbonPresentation(WaterRibbonData& ribbon);

void DestroyScatterRuntimeHandles(ScatterData& scatter);
void RebuildSplineScatterPresentation(ScatterData& scatter);
void RelinkScattersForSpline(std::uint64_t sceneId, std::uint64_t splineEntityId);

void DestroyExtrudeRuntimeHandles(ExtrudeData& extrude);
void RebuildSplineExtrudePresentation(ExtrudeData& extrude, bool buildPhysicsIfReady,
                                      float stepMultiplier = 1.0f, std::uint32_t maxLods = 3u);
void RelinkExtrudesForSpline(std::uint64_t sceneId, std::uint64_t splineEntityId);
void RelinkExtrudesForSplinePreview(std::uint64_t sceneId, std::uint64_t splineEntityId);

void DestroyDeformerRuntimeHandles(DeformerData& deformer);
void RebuildSplineDeformerPresentation(DeformerData& deformer, bool buildPhysicsIfReady);
void RelinkDeformersForSpline(std::uint64_t sceneId, std::uint64_t splineEntityId);

void RegisterSplineComponentHooks(Kite::SDK::ComponentType& outSpline,
                                  Kite::SDK::ComponentType& outFollower);
void RegisterJunctionAndWaterHooks(Kite::SDK::ComponentType& outJunction,
                                   Kite::SDK::ComponentType& outWater);
void RegisterScatterHook(Kite::SDK::ComponentType& outScatter);
void RegisterExtrudeAndDeformerHooks(Kite::SDK::ComponentType& outExtrude,
                                     Kite::SDK::ComponentType& outDeformer);

void RegisterBusAndQueryProviders();
void UnregisterBusAndQueryProviders();

} // namespace KiteSpline::Runtime
