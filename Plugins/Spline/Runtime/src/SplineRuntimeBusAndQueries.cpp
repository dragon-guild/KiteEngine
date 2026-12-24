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

#include "SplineRuntimeInternal.hpp"
#include <algorithm>
#include <cstring>
#include <vector>

namespace KiteSpline::Runtime {
namespace {

void FillSplineSampleV1(const KiteSpline::SplineFrameSample& src,
                        Kite::SDK::Contracts::SplineSampleV1* dst) {
    *dst = {};
    dst->StructSize = sizeof(*dst);
    dst->Version = Kite::SDK::Version;
    dst->Valid = 1u;
    dst->ClosedLoop = src.ClosedLoop ? 1u : 0u;
    std::memcpy(dst->Position, src.Position, sizeof(dst->Position));
    std::memcpy(dst->Tangent, src.Tangent, sizeof(dst->Tangent));
    std::memcpy(dst->Up, src.Up, sizeof(dst->Up));
    std::memcpy(dst->Right, src.Right, sizeof(dst->Right));
    dst->Distance = src.Distance;
    dst->Width = src.Width;
    dst->RollDeg = src.RollDeg;
    dst->SurfaceTagId = src.SurfaceTagId;
}

void FillWorldSplineSamplePOD(const KiteSpline::SplineFrameSample& src,
                              KiteSpline::SplineForwardAxis fwdAxis,
                              Kite::SDK::WorldSplineSamplePOD* dst) {
    const std::uint32_t origSize = dst->StructSize;
    *dst = {};
    dst->StructSize = origSize ? origSize : sizeof(*dst);
    dst->Version = Kite::SDK::Version;
    dst->Valid = 1u;
    dst->ClosedLoop = src.ClosedLoop ? 1u : 0u;
    std::memcpy(dst->Position, src.Position, sizeof(dst->Position));
    std::memcpy(dst->Tangent, src.Tangent, sizeof(dst->Tangent));
    std::memcpy(dst->Up, src.Up, sizeof(dst->Up));
    std::memcpy(dst->Right, src.Right, sizeof(dst->Right));
    dst->Distance = src.Distance;
    dst->Width = src.Width;
    dst->RollDeg = src.RollDeg;
    dst->SurfaceTagId = src.SurfaceTagId;
    if (origSize == 0u || origSize >= sizeof(Kite::SDK::WorldSplineSamplePOD)) {
        dst->Param = src.Param;
        dst->HeightScale = src.HeightScale;
        KiteSpline::SplineArcLengthTable::FrameToQuaternionWxyz(
            src.Right, src.Up, src.Tangent, dst->OrientationWxyz, fwdAxis);
    }
}

KiteSpline::SplineForwardAxis LookupSplineForwardAxis(std::uint64_t sceneId, std::uint64_t entityId) {
    const auto it = SceneSplines.find({sceneId, entityId});
    return (it != SceneSplines.end() && it->second) ? it->second->ForwardAxis : KiteSpline::SplineForwardAxis::NegZ;
}

bool BusGetTotalLength(void*, std::uint64_t sceneId, std::uint64_t entityId, float* outLength) {
    if (!outLength) return false;
    *outLength = 0.0f;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    *outLength = table->TotalLength();
    return true;
}

bool BusSampleAtDistance(void*,
                         std::uint64_t sceneId,
                         std::uint64_t entityId,
                         float distance,
                         Kite::SDK::Contracts::SplineSampleV1* outSample) {
    if (!outSample || !std::isfinite(distance)) return false;
    *outSample = {};
    outSample->StructSize = sizeof(*outSample);
    outSample->Version = Kite::SDK::Version;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    FillSplineSampleV1(table->SampleAtDistance(distance), outSample);
    return true;
}

bool BusClosestPoint(void*,
                     std::uint64_t sceneId,
                     std::uint64_t entityId,
                     const float* worldPos3,
                     Kite::SDK::Contracts::SplineSampleV1* outSample) {
    if (!outSample || !worldPos3) return false;
    *outSample = {};
    outSample->StructSize = sizeof(*outSample);
    outSample->Version = Kite::SDK::Version;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    FillSplineSampleV1(table->ClosestPoint(worldPos3), outSample);
    return true;
}

std::uint32_t BusListSceneSplines(void*,
                                  std::uint64_t sceneId,
                                  std::uint64_t* outEntityIds,
                                  std::uint32_t maxCount) {
    std::vector<std::uint64_t> matching;
    for (const auto& [key, splinePtr] : SceneSplines) {
        if (key.SceneId == sceneId && splinePtr && splinePtr->Valid()) {
            matching.push_back(key.EntityId);
        }
    }
    std::sort(matching.begin(), matching.end());
    const std::uint32_t total = static_cast<std::uint32_t>(matching.size());
    if (outEntityIds && maxCount > 0u) {
        const std::uint32_t toCopy = std::min(total, maxCount);
        for (std::uint32_t i = 0u; i < toCopy; ++i) {
            outEntityIds[i] = matching[i];
        }
    }
    return total;
}

Kite::SDK::Contracts::SplineCurveInterfaceV1 g_SplineBusVTable{
    sizeof(Kite::SDK::Contracts::SplineCurveInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusGetTotalLength,
    &BusSampleAtDistance,
    &BusClosestPoint,
    &BusListSceneSplines
};

std::uint32_t BusListSceneJunctions(void*,
                                    std::uint64_t sceneId,
                                    std::uint64_t* outEntityIds,
                                    std::uint32_t maxCount) {
    std::vector<std::uint64_t> ids;
    for (const auto& [k, jPtr] : SceneJunctions) {
        if (k.SceneId == sceneId && jPtr && jPtr->Valid()) ids.push_back(k.EntityId);
    }
    std::sort(ids.begin(), ids.end());
    const std::uint32_t total = static_cast<std::uint32_t>(ids.size());
    if (outEntityIds && maxCount > 0u) {
        const std::uint32_t n = std::min(total, maxCount);
        for (std::uint32_t i = 0u; i < n; ++i) outEntityIds[i] = ids[i];
    }
    return total;
}

bool BusGetJunctionFootprint(void*,
                             std::uint64_t sceneId,
                             std::uint64_t junctionEntityId,
                             Kite::SDK::Contracts::SplineJunctionFootprintV1* outFootprint) {
    if (!outFootprint) return false;
    *outFootprint = {};
    outFootprint->StructSize = sizeof(*outFootprint);
    outFootprint->Version = Kite::SDK::Version;
    const auto it = SceneJunctions.find({sceneId, junctionEntityId});
    if (it == SceneJunctions.end() || !it->second || !it->second->Valid()) return false;
    const JunctionData& j = *it->second;
    Kite::SDK::Transform xf{{0,0,0},{1,0,0,0},{1,1,1}};
    if (Services && Services->GetTransform) {
        (void)Services->GetTransform(Services->User, Owner, {sceneId, junctionEntityId}, &xf);
    }
    const auto arms = ResolveJunctionArmsWorldToLocal(j);
    outFootprint->Valid = 1u;
    outFootprint->Topology = static_cast<std::uint8_t>(j.Topology);
    outFootprint->ArmCount = static_cast<std::uint8_t>(std::min<std::size_t>(arms.size(), 8u));
    std::memcpy(outFootprint->Center, xf.Position, sizeof(outFootprint->Center));
    outFootprint->Radius = j.CachedOuterRadius;
    outFootprint->InnerIslandRadius = j.InnerIslandRadius;
    outFootprint->FilletRadius = j.FilletRadius;
    outFootprint->SurfaceTagId = ComputeSplineSurfaceTagId(j.SurfaceTag);
    for (std::uint8_t i = 0u; i < outFootprint->ArmCount; ++i) {
        outFootprint->ArmDirsXZ[i][0] = arms[i].OutDirXZ[0];
        outFootprint->ArmDirsXZ[i][1] = arms[i].OutDirXZ[1];
        outFootprint->ArmWidths[i] = arms[i].Width;
        outFootprint->ArmSplineUUIDs[i] = arms[i].SplineEntityUUID;
    }
    return true;
}

bool SampleRiverWaterSurfaceAtXZ(std::uint64_t sceneId,
                                 const double sceneOriginD[3],
                                 double worldX,
                                 double worldZ,
                                 Kite::SDK::WorldWaterSamplePOD* outSample) noexcept {
    if (!outSample) return false;
    const std::uint32_t savedSize = outSample->StructSize;
    *outSample = {};
    outSample->StructSize = savedSize ? savedSize : sizeof(*outSample);
    outSample->Version = Kite::SDK::Version;
    outSample->Normal[1] = 1.0f;

    const double rx = worldX - sceneOriginD[0];
    const double rz = worldZ - sceneOriginD[2];
    bool found = false;
    float bestEdgeClearance = -1.0f;

    for (const auto& [key, ribbon] : SceneWaterRibbons) {
        if (key.SceneId != sceneId || !ribbon || !ribbon->Valid() || ribbon->CachedSegments.empty()) continue;
        const auto& segs = ribbon->CachedSegments;
        const std::size_t n = segs.size();
        for (std::size_t i = 0u; i < n; ++i) {
            const auto& a = segs[i];
            const auto& b = (i + 1u < n) ? segs[i + 1u] : segs[i];
            const double ax = a.WorldCenter[0], az = a.WorldCenter[2];
            const double bx = b.WorldCenter[0], bz = b.WorldCenter[2];
            const double abx = bx - ax, abz = bz - az;
            const double abLenSq = abx * abx + abz * abz;
            double t = 0.0;
            if (abLenSq > 1e-8) {
                t = std::clamp(((rx - ax) * abx + (rz - az) * abz) / abLenSq, 0.0, 1.0);
            }
            const double px = ax + abx * t;
            const double pz = az + abz * t;
            const double py = static_cast<double>(a.WorldCenter[1]) +
                              (static_cast<double>(b.WorldCenter[1]) - static_cast<double>(a.WorldCenter[1])) * t;
            const float halfW = a.HalfWidth + (b.HalfWidth - a.HalfWidth) * static_cast<float>(t);
            const float depth = a.Depth + (b.Depth - a.Depth) * static_cast<float>(t);
            const float dist = static_cast<float>(std::hypot(rx - px, rz - pz));
            if (dist <= halfW) {
                const float clearance = halfW - dist;
                if (!found || clearance > bestEdgeClearance) {
                    float tx = a.TangentXZ[0] + (b.TangentXZ[0] - a.TangentXZ[0]) * static_cast<float>(t);
                    float tz = a.TangentXZ[1] + (b.TangentXZ[1] - a.TangentXZ[1]) * static_cast<float>(t);
                    const float tLen = std::hypot(tx, tz);
                    if (tLen > 1e-5f) { tx /= tLen; tz /= tLen; } else { tx = 0.0f; tz = 1.0f; }

                    found = true;
                    bestEdgeClearance = clearance;
                    outSample->Valid = 1u;
                    outSample->BodyKind = 2u; // River (River > Lake > Ocean priority)
                    outSample->SurfaceHeightD = sceneOriginD[1] + py;
                    outSample->WaterDepth = depth;
                    outSample->FluidDensity = ribbon->BuoyancyDensity;
                    outSample->Turbidity = 0.28f;
                    outSample->ShoreDistanceMeters = clearance;
                    outSample->Normal[0] = 0.0f;
                    outSample->Normal[1] = 1.0f;
                    outSample->Normal[2] = 0.0f;
                    outSample->FlowVelocity[0] = tx * ribbon->FlowSpeed;
                    outSample->FlowVelocity[1] = 0.0f;
                    outSample->FlowVelocity[2] = tz * ribbon->FlowSpeed;
                    outSample->WaterEntityUUID = ribbon->EntityId;
                }
            }
        }
    }
    return found;
}

bool WorldQueryWaterSurfaceD(void*,
                             std::uint64_t sceneId,
                             double worldX,
                             double worldZ,
                             Kite::SDK::WorldWaterSamplePOD* outSample) {
    if (!outSample || !std::isfinite(worldX) || !std::isfinite(worldZ)) return false;
    double originD[3]{0.0, 0.0, 0.0};
    if (WorldQueryService && WorldQueryService->StructSize >= Kite::SDK::kWorldQueryServiceV4Size &&
        WorldQueryService->GetWorldOriginD && sceneId != 0u) {
        (void)WorldQueryService->GetWorldOriginD(WorldQueryService->User, Owner, sceneId, originD);
    }
    return SampleRiverWaterSurfaceAtXZ(sceneId, originD, worldX, worldZ, outSample);
}

std::uint32_t WorldBatchQueryWaterSurfaceD(void*,
                                           std::uint64_t sceneId,
                                           const double* worldXZ2,
                                           std::uint32_t count,
                                           Kite::SDK::WorldWaterSamplePOD* outSamples) {
    if (!worldXZ2 || !outSamples || count == 0u) return 0u;
    double originD[3]{0.0, 0.0, 0.0};
    if (WorldQueryService && WorldQueryService->StructSize >= Kite::SDK::kWorldQueryServiceV4Size &&
        WorldQueryService->GetWorldOriginD && sceneId != 0u) {
        (void)WorldQueryService->GetWorldOriginD(WorldQueryService->User, Owner, sceneId, originD);
    }
    std::uint32_t hits = 0u;
    for (std::uint32_t i = 0u; i < count; ++i) {
        if (SampleRiverWaterSurfaceAtXZ(
                sceneId, originD,
                worldXZ2[static_cast<std::size_t>(i) * 2u + 0u],
                worldXZ2[static_cast<std::size_t>(i) * 2u + 1u],
                &outSamples[i])) {
            ++hits;
        }
    }
    return hits;
}

Kite::SDK::Contracts::SplineJunctionInterfaceV1 g_JunctionBusVTable{
    sizeof(Kite::SDK::Contracts::SplineJunctionInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusListSceneJunctions,
    &BusGetJunctionFootprint
};

bool WorldQuerySplineAtDistance(void*,
                                std::uint64_t sceneId,
                                std::uint64_t entityId,
                                float distance,
                                Kite::SDK::WorldSplineSamplePOD* outSample) {
    if (!outSample || !std::isfinite(distance)) return false;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    FillWorldSplineSamplePOD(table->SampleAtDistance(distance), LookupSplineForwardAxis(sceneId, entityId), outSample);
    return true;
}

bool WorldQuerySplineClosest(void*,
                             std::uint64_t sceneId,
                             std::uint64_t entityId,
                             const float* worldPos3,
                             Kite::SDK::WorldSplineSamplePOD* outSample) {
    if (!outSample || !worldPos3) return false;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    FillWorldSplineSamplePOD(table->ClosestPoint(worldPos3), LookupSplineForwardAxis(sceneId, entityId), outSample);
    return true;
}

bool WorldExtGetLength(void*, std::uint64_t sceneId, std::uint64_t entityId, float* outLength) {
    if (!outLength) return false;
    *outLength = 0.0f;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    *outLength = table->TotalLength();
    return true;
}

bool WorldExtSampleAtParam(void*, std::uint64_t sceneId, std::uint64_t entityId, float t01, Kite::SDK::WorldSplineSamplePOD* outSample) {
    if (!outSample || !std::isfinite(t01)) return false;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    FillWorldSplineSamplePOD(table->SampleAtParam(t01), LookupSplineForwardAxis(sceneId, entityId), outSample);
    return true;
}

bool WorldExtGetPointCount(void*, std::uint64_t sceneId, std::uint64_t entityId, std::uint32_t* outCount) {
    if (!outCount) return false;
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second) return false;
    *outCount = static_cast<std::uint32_t>(it->second->ControlPoints.size());
    return true;
}

bool WorldExtGetControlPoint(void*, std::uint64_t sceneId, std::uint64_t entityId, std::uint32_t index,
                             Kite::SDK::WorldSplineControlPointPOD* outPoint) {
    if (!outPoint) return false;
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second || index >= it->second->ControlPoints.size()) return false;
    const auto& cp = it->second->ControlPoints[index];
    std::memcpy(outPoint->Position, cp.Position.data(), sizeof(outPoint->Position));
    std::memcpy(outPoint->TangentIn, cp.TangentIn.data(), sizeof(outPoint->TangentIn));
    std::memcpy(outPoint->TangentOut, cp.TangentOut.data(), sizeof(outPoint->TangentOut));
    outPoint->Width = cp.Width;
    outPoint->RollDeg = cp.RollDeg;
    outPoint->TangentMode = static_cast<std::uint32_t>(cp.TangentMode);
    outPoint->HeightScale = cp.HeightScale;
    return true;
}

bool WorldExtSampleAttribute(void*, std::uint64_t sceneId, std::uint64_t entityId,
                             std::uint32_t attrIndex, float distance, float* outValue) {
    if (!outValue || attrIndex >= KiteSpline::kSplineMaxCustomAttributes || !std::isfinite(distance)) return false;
    const auto* table = GetOrBuildWorldSplineTable(sceneId, entityId);
    if (!table) return false;
    *outValue = table->SampleAtDistance(distance).CustomAttributes[attrIndex];
    return true;
}

bool WorldExtClearPoints(void*, std::uint64_t sceneId, std::uint64_t entityId) {
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second) return false;
    it->second->ControlPoints.clear();
    it->second->GeometryDirty = true;
    return true;
}

bool WorldExtAddPoint(void*, std::uint64_t sceneId, std::uint64_t entityId,
                      const float* localPos3, float width, float rollDeg) {
    if (!localPos3) return false;
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second) return false;
    KiteSpline::SplineControlPoint cp{};
    std::memcpy(cp.Position.data(), localPos3, sizeof(cp.Position));
    cp.Width = (width > 0.0f) ? width : it->second->Width;
    cp.RollDeg = rollDeg;
    it->second->ControlPoints.push_back(cp);
    it->second->GeometryDirty = true;
    return true;
}

bool WorldExtSetPoint(void*, std::uint64_t sceneId, std::uint64_t entityId, std::uint32_t index,
                      const float* localPos3, float width, float rollDeg) {
    if (!localPos3) return false;
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second || index >= it->second->ControlPoints.size()) return false;
    auto& cp = it->second->ControlPoints[index];
    std::memcpy(cp.Position.data(), localPos3, sizeof(cp.Position));
    if (width > 0.0f) cp.Width = width;
    cp.RollDeg = rollDeg;
    it->second->GeometryDirty = true;
    return true;
}

bool WorldExtRebuildSpline(void*, std::uint64_t sceneId, std::uint64_t entityId) {
    const auto it = SceneSplines.find({sceneId, entityId});
    if (it == SceneSplines.end() || !it->second) return false;
    Data& sp = *it->second;
    if (sp.ControlPoints.size() >= 2u) {
        KiteSpline::AutoComputeKnotTangents(sp);
        NotifySplineModifiedImpl(sp);
    } else {
        DestroySplineRuntimeHandles(sp);
        InvalidateSplineTableCache(sceneId, entityId);
    }
    return true;
}

bool BoundsOverlap3D(const float wmin[3], const float wmax[3],
                     const float* clipMin3, const float* clipMax3) {
    if (!clipMin3 || !clipMax3) return true;
    return wmax[0] >= clipMin3[0] && wmin[0] <= clipMax3[0] &&
           wmax[1] >= clipMin3[1] && wmin[1] <= clipMax3[1] &&
           wmax[2] >= clipMin3[2] && wmin[2] <= clipMax3[2];
}

void NavWalkableSplineProvider(void*,
                               std::uint64_t sceneId,
                               const float* clipMin3,
                               const float* clipMax3,
                               Kite::SDK::NavWalkableEmitFn emit,
                               void* emitUser) {
    if (!emit || sceneId == 0u) return;

    for (const auto& [key, spline] : SceneSplines) {
        if (key.SceneId != sceneId || !spline || !spline->Valid() || !spline->ExportNavRoad) continue;
        Kite::SDK::Transform xf{{0,0,0},{1,0,0,0},{1,1,1}};
        if (Services && Services->GetTransform) {
            (void)Services->GetTransform(Services->User, Owner, {sceneId, key.EntityId}, &xf);
        }

        const KiteSpline::ExtrudedSplineResult extruded = KiteSpline::SplineExtruder::Build(*spline, 1u);
        if (extruded.LODs.empty() || extruded.LODs[0].Vertices.empty() || extruded.LODs[0].Indices.size() < 3u) {
            continue;
        }
        const auto& srcVerts = extruded.LODs[0].Vertices;
        const auto& srcIndices = extruded.LODs[0].Indices;
        std::vector<float> worldXYZ(srcVerts.size() * 3u);
        float wmin[3]{1e20f, 1e20f, 1e20f};
        float wmax[3]{-1e20f, -1e20f, -1e20f};
        for (std::size_t v = 0u; v < srcVerts.size(); ++v) {
            TransformPoint(xf, srcVerts[v].Position, worldXYZ.data() + v * 3u);
            for (int c = 0; c < 3; ++c) {
                wmin[c] = std::min(wmin[c], worldXYZ[v * 3u + c]);
                wmax[c] = std::max(wmax[c], worldXYZ[v * 3u + c]);
            }
        }
        if (!BoundsOverlap3D(wmin, wmax, clipMin3, clipMax3)) continue;

        const std::uint32_t triCount = static_cast<std::uint32_t>(srcIndices.size() / 3u);
        std::vector<std::uint8_t> areaOverrides(triCount, kNavAreaRoad);
        Kite::SDK::NavTriangleChunkPOD chunk{};
        chunk.StructSize = sizeof(chunk);
        chunk.Version = Kite::SDK::Version;
        chunk.VerticesXYZ = worldXYZ.data();
        chunk.VertexCount = static_cast<std::uint32_t>(srcVerts.size());
        chunk.Indices = srcIndices.data();
        chunk.IndexCount = static_cast<std::uint32_t>(srcIndices.size());
        chunk.PerTriangleSurfaceTags = extruded.PhysicsSurfaceTagIds.size() >= triCount
            ? extruded.PhysicsSurfaceTagIds.data() : nullptr;
        chunk.PerTriangleAreaOverrides = areaOverrides.data();
        chunk.TriangleCount = triCount;
        emit(emitUser, &chunk);
    }

    for (const auto& [key, extrude] : SceneExtrudes) {
        if (key.SceneId != sceneId || !extrude || !extrude->Valid() || !extrude->ExportNavRoad) continue;
        const std::uint64_t splineEid = (extrude->TargetSplineEntityUUID != 0u)
            ? extrude->TargetSplineEntityUUID : extrude->EntityId;
        const auto sIt = SceneSplines.find({sceneId, splineEid});
        if (sIt == SceneSplines.end() || !sIt->second || !sIt->second->Valid()) continue;

        Kite::SDK::Transform xf{{0,0,0},{1,0,0,0},{1,1,1}};
        if (Services && Services->GetTransform) {
            (void)Services->GetTransform(Services->User, Owner, {sceneId, splineEid}, &xf);
        }

        const KiteSpline::NativeSpline eff = extrude->BuildEffectiveSpline(*sIt->second);
        const KiteSpline::ExtrudedSplineResult extruded = KiteSpline::SplineExtruder::Build(eff, 1u);
        if (extruded.LODs.empty() || extruded.LODs[0].Vertices.empty() || extruded.LODs[0].Indices.size() < 3u) {
            continue;
        }
        const auto& srcVerts = extruded.LODs[0].Vertices;
        const auto& srcIndices = extruded.LODs[0].Indices;
        std::vector<float> worldXYZ(srcVerts.size() * 3u);
        float wmin[3]{1e20f, 1e20f, 1e20f};
        float wmax[3]{-1e20f, -1e20f, -1e20f};
        for (std::size_t v = 0u; v < srcVerts.size(); ++v) {
            TransformPoint(xf, srcVerts[v].Position, worldXYZ.data() + v * 3u);
            for (int c = 0; c < 3; ++c) {
                wmin[c] = std::min(wmin[c], worldXYZ[v * 3u + c]);
                wmax[c] = std::max(wmax[c], worldXYZ[v * 3u + c]);
            }
        }
        if (!BoundsOverlap3D(wmin, wmax, clipMin3, clipMax3)) continue;

        const std::uint32_t triCount = static_cast<std::uint32_t>(srcIndices.size() / 3u);
        std::vector<std::uint8_t> areaOverrides(triCount, kNavAreaRoad);
        Kite::SDK::NavTriangleChunkPOD chunk{};
        chunk.StructSize = sizeof(chunk);
        chunk.Version = Kite::SDK::Version;
        chunk.VerticesXYZ = worldXYZ.data();
        chunk.VertexCount = static_cast<std::uint32_t>(srcVerts.size());
        chunk.Indices = srcIndices.data();
        chunk.IndexCount = static_cast<std::uint32_t>(srcIndices.size());
        chunk.PerTriangleSurfaceTags = extruded.PhysicsSurfaceTagIds.size() >= triCount
            ? extruded.PhysicsSurfaceTagIds.data() : nullptr;
        chunk.PerTriangleAreaOverrides = areaOverrides.data();
        chunk.TriangleCount = triCount;
        emit(emitUser, &chunk);
    }

    for (const auto& [key, junc] : SceneJunctions) {
        if (key.SceneId != sceneId || !junc || !junc->Valid() || !junc->ExportNavRoad) continue;
        Kite::SDK::Transform xf{{0,0,0},{1,0,0,0},{1,1,1}};
        if (Services && Services->GetTransform) {
            (void)Services->GetTransform(Services->User, Owner, {sceneId, key.EntityId}, &xf);
        }
        const auto arms = ResolveJunctionArmsWorldToLocal(*junc);
        KiteSpline::BuiltJunctionMesh built{};
        if (!KiteSpline::SplineJunctionBuilder::Build(*junc, arms, ComputeSplineSurfaceTagId(junc->SurfaceTag), built)) {
            continue;
        }
        std::vector<float> worldXYZ(built.Vertices.size() * 3u);
        float wmin[3]{1e20f, 1e20f, 1e20f};
        float wmax[3]{-1e20f, -1e20f, -1e20f};
        for (std::size_t v = 0u; v < built.Vertices.size(); ++v) {
            TransformPoint(xf, built.Vertices[v].Position, worldXYZ.data() + v * 3u);
            for (int c = 0; c < 3; ++c) {
                wmin[c] = std::min(wmin[c], worldXYZ[v * 3u + c]);
                wmax[c] = std::max(wmax[c], worldXYZ[v * 3u + c]);
            }
        }
        if (!BoundsOverlap3D(wmin, wmax, clipMin3, clipMax3)) continue;

        const std::uint32_t triCount = static_cast<std::uint32_t>(built.Indices.size() / 3u);
        std::vector<std::uint8_t> areaOverrides(triCount, kNavAreaRoad);
        Kite::SDK::NavTriangleChunkPOD chunk{};
        chunk.StructSize = sizeof(chunk);
        chunk.Version = Kite::SDK::Version;
        chunk.VerticesXYZ = worldXYZ.data();
        chunk.VertexCount = static_cast<std::uint32_t>(built.Vertices.size());
        chunk.Indices = built.Indices.data();
        chunk.IndexCount = static_cast<std::uint32_t>(built.Indices.size());
        chunk.PerTriangleSurfaceTags = built.PhysicsSurfaceTagIds.data();
        chunk.PerTriangleAreaOverrides = areaOverrides.data();
        chunk.TriangleCount = triCount;
        emit(emitUser, &chunk);
    }

    for (const auto& [key, ribbon] : SceneWaterRibbons) {
        if (key.SceneId != sceneId || !ribbon || !ribbon->Valid() || !ribbon->ExportNavWater) continue;
        const std::uint64_t splineEid = (ribbon->TargetSplineEntityUUID != 0u)
            ? ribbon->TargetSplineEntityUUID : ribbon->EntityId;
        const auto sIt = SceneSplines.find({sceneId, splineEid});
        if (sIt == SceneSplines.end() || !sIt->second || !sIt->second->Valid()) continue;

        Kite::SDK::Transform ribbonXf{{0,0,0},{1,0,0,0},{1,1,1}};
        Kite::SDK::Transform splineXf{{0,0,0},{1,0,0,0},{1,1,1}};
        if (Services && Services->GetTransform) {
            (void)Services->GetTransform(Services->User, Owner, {sceneId, key.EntityId}, &ribbonXf);
            (void)Services->GetTransform(Services->User, Owner, {sceneId, splineEid}, &splineXf);
        }
        KiteSpline::BuiltWaterRibbonMesh built{};
        const std::uint32_t waterTag = ComputeSplineSurfaceTagId(ribbon->SurfaceTag);
        if (!KiteSpline::SplineWaterRibbonBuilder::Build(
                *ribbon, *sIt->second, ribbonXf, splineXf, WorldQueryService, Owner, waterTag, built)) {
            continue;
        }
        std::vector<float> worldXYZ(built.Vertices.size() * 3u);
        float wmin[3]{1e20f, 1e20f, 1e20f};
        float wmax[3]{-1e20f, -1e20f, -1e20f};
        for (std::size_t v = 0u; v < built.Vertices.size(); ++v) {
            TransformPoint(ribbonXf, built.Vertices[v].Position, worldXYZ.data() + v * 3u);
            for (int c = 0; c < 3; ++c) {
                wmin[c] = std::min(wmin[c], worldXYZ[v * 3u + c]);
                wmax[c] = std::max(wmax[c], worldXYZ[v * 3u + c]);
            }
        }
        if (!BoundsOverlap3D(wmin, wmax, clipMin3, clipMax3)) continue;

        const std::uint32_t triCount = static_cast<std::uint32_t>(built.Indices.size() / 3u);
        std::vector<std::uint32_t> tags(triCount, waterTag);
        std::vector<std::uint8_t> areas(triCount, kNavAreaWater);
        Kite::SDK::NavTriangleChunkPOD chunk{};
        chunk.StructSize = sizeof(chunk);
        chunk.Version = Kite::SDK::Version;
        chunk.VerticesXYZ = worldXYZ.data();
        chunk.VertexCount = static_cast<std::uint32_t>(built.Vertices.size());
        chunk.Indices = built.Indices.data();
        chunk.IndexCount = static_cast<std::uint32_t>(built.Indices.size());
        chunk.PerTriangleSurfaceTags = tags.data();
        chunk.PerTriangleAreaOverrides = areas.data();
        chunk.TriangleCount = triCount;
        emit(emitUser, &chunk);
    }
}

} // namespace

bool BusNetGetSplineEndpoints(void*,
                              std::uint64_t sceneId,
                              std::uint64_t splineEntityUUID,
                              std::uint64_t* outStartJunctionUUID,
                              std::uint64_t* outEndJunctionUUID) {
    if (outStartJunctionUUID) *outStartJunctionUUID = 0u;
    if (outEndJunctionUUID) *outEndJunctionUUID = 0u;
    if (sceneId == 0u || splineEntityUUID == 0u) return false;
    const auto sIt = SceneSplines.find({sceneId, splineEntityUUID});
    if (sIt == SceneSplines.end() || !sIt->second) return false;
    std::uint64_t startJ = 0u;
    std::uint64_t endJ = 0u;
    for (const auto& [jKey, jPtr] : SceneJunctions) {
        if (jKey.SceneId != sceneId || !jPtr) continue;
        for (const auto& arm : jPtr->Arms) {
            if (arm.SplineEntityUUID != splineEntityUUID) continue;
            if (arm.AttachEnd == 0u && startJ == 0u) startJ = jKey.EntityId;
            if (arm.AttachEnd != 0u && endJ == 0u) endJ = jKey.EntityId;
        }
    }
    if (outStartJunctionUUID) *outStartJunctionUUID = startJ;
    if (outEndJunctionUUID) *outEndJunctionUUID = endJ;
    return true;
}

bool ReadSplineKnotPatrolMeta(const Data& spline, std::uint32_t knotIdx,
                              Kite::SDK::Contracts::SplineWaypointMetaV1& outMeta) {
    outMeta = {};
    outMeta.StructSize = sizeof(outMeta);
    outMeta.Version = Kite::SDK::Version;
    if (knotIdx >= spline.ControlPoints.size()) return false;
    const auto& attrs = spline.ControlPoints[knotIdx].CustomAttributes;
    outMeta.Valid = 1u;
    outMeta.DwellTimeSec = std::max(0.0f, attrs[KiteSpline::kSplineAttrDwellTimeSec]);
    outMeta.SpeedHintMps = std::max(0.0f, attrs[KiteSpline::kSplineAttrSpeedHintMps]);
    outMeta.OneWayFlag = (attrs[KiteSpline::kSplineAttrOneWayFlag] > 0.5f) ? 1u : 0u;
    return true;
}

std::uint32_t BusNetGetJunctionArms(void*,
                                    std::uint64_t sceneId,
                                    std::uint64_t junctionEntityUUID,
                                    Kite::SDK::Contracts::SplineNetworkArmV1* outArms,
                                    std::uint32_t maxArms,
                                    std::uint32_t* outTotalCount) {
    if (outTotalCount) *outTotalCount = 0u;
    if (sceneId == 0u || junctionEntityUUID == 0u) return 0u;
    const auto it = SceneJunctions.find({sceneId, junctionEntityUUID});
    if (it == SceneJunctions.end() || !it->second) return 0u;
    const JunctionData& j = *it->second;
    const auto resolved = ResolveJunctionArmsWorldToLocal(j);
    const std::uint32_t total = static_cast<std::uint32_t>(j.Arms.size());
    if (outTotalCount) *outTotalCount = total;
    if (!outArms || maxArms == 0u) return 0u;

    const std::uint32_t written = std::min(total, maxArms);
    for (std::uint32_t i = 0u; i < written; ++i) {
        const auto& src = j.Arms[i];
        auto& dst = outArms[i];
        dst = {};
        dst.StructSize = sizeof(dst);
        dst.Version = Kite::SDK::Version;
        dst.SplineEntityUUID = src.SplineEntityUUID;
        dst.AttachEnd = src.AttachEnd;
        dst.Width = src.Width;
        if (i < resolved.size()) {
            dst.OutDirXZ[0] = resolved[i].OutDirXZ[0];
            dst.OutDirXZ[1] = resolved[i].OutDirXZ[1];
        }
        const auto sIt = SceneSplines.find({sceneId, src.SplineEntityUUID});
        if (sIt != SceneSplines.end() && sIt->second && !sIt->second->ControlPoints.empty()) {
            const std::uint32_t knotIdx = (src.AttachEnd == 0u)
                ? 0u
                : static_cast<std::uint32_t>(sIt->second->ControlPoints.size() - 1u);
            Kite::SDK::Contracts::SplineWaypointMetaV1 meta{};
            Kite::SDK::Contracts::SplineWaypointMetaV1 startMeta{};
            (void)ReadSplineKnotPatrolMeta(*sIt->second, knotIdx, meta);
            (void)ReadSplineKnotPatrolMeta(*sIt->second, 0u, startMeta);
            dst.OneWayFlag = (meta.OneWayFlag != 0u || startMeta.OneWayFlag != 0u) ? 1u : 0u;
            dst.SpeedHintMps = meta.SpeedHintMps > 0.0f ? meta.SpeedHintMps : startMeta.SpeedHintMps;
        }
    }
    return written;
}

bool BusNetGetNextPatrolSegment(void* user,
                                std::uint64_t sceneId,
                                std::uint64_t currentSplineUUID,
                                std::uint8_t atEnd,
                                Kite::SDK::Contracts::SplineNetworkBranchMode branchMode,
                                std::uint32_t seedOrCounter,
                                std::uint64_t* outNextSplineUUID,
                                std::uint8_t* outNextAtEnd,
                                std::uint64_t* outViaJunctionUUID) {
    if (outNextSplineUUID) *outNextSplineUUID = 0u;
    if (outNextAtEnd) *outNextAtEnd = 0u;
    if (outViaJunctionUUID) *outViaJunctionUUID = 0u;
    std::uint64_t startJ = 0u, endJ = 0u;
    if (!BusNetGetSplineEndpoints(user, sceneId, currentSplineUUID, &startJ, &endJ)) return false;
    const std::uint64_t junctionId = (atEnd != 0u) ? endJ : startJ;
    if (junctionId == 0u) return false;

    std::array<Kite::SDK::Contracts::SplineNetworkArmV1, 16> arms{};
    std::uint32_t total = 0u;
    const std::uint32_t n = BusNetGetJunctionArms(
        user, sceneId, junctionId, arms.data(), static_cast<std::uint32_t>(arms.size()), &total);
    if (n == 0u) return false;

    float inDirXZ[2]{0.0f, 0.0f};
    bool haveInDir = false;
    for (std::uint32_t i = 0u; i < n; ++i) {
        if (arms[i].SplineEntityUUID == currentSplineUUID &&
            (arms[i].AttachEnd != 0u) == (atEnd != 0u)) {
            inDirXZ[0] = -arms[i].OutDirXZ[0];
            inDirXZ[1] = -arms[i].OutDirXZ[1];
            haveInDir = true;
            break;
        }
    }

    std::vector<const Kite::SDK::Contracts::SplineNetworkArmV1*> candidates;
    candidates.reserve(n);
    for (std::uint32_t i = 0u; i < n; ++i) {
        if (arms[i].SplineEntityUUID == 0u) continue;
        if (arms[i].SplineEntityUUID == currentSplineUUID &&
            (arms[i].AttachEnd != 0u) == (atEnd != 0u)) {
            continue; // skip self arrival arm
        }
        // Respect one-way restriction: disallow entering a one-way spline from its end (AttachEnd == 1)
        if (arms[i].OneWayFlag != 0u && arms[i].AttachEnd != 0u) {
            continue;
        }
        candidates.push_back(&arms[i]);
    }
    if (candidates.empty()) return false;

    const Kite::SDK::Contracts::SplineNetworkArmV1* chosen = candidates[0];
    if (branchMode == Kite::SDK::Contracts::SplineNetworkBranchMode::RoundRobin) {
        chosen = candidates[seedOrCounter % candidates.size()];
    } else if (branchMode == Kite::SDK::Contracts::SplineNetworkBranchMode::Random) {
        std::uint32_t h = seedOrCounter * 747796405u + 2891336453u;
        h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
        h = (h >> 22u) ^ h;
        chosen = candidates[h % candidates.size()];
    } else if (branchMode == Kite::SDK::Contracts::SplineNetworkBranchMode::ClosestHeading && haveInDir) {
        float bestDot = -2.0f;
        for (const auto* cand : candidates) {
            const float d = inDirXZ[0] * cand->OutDirXZ[0] + inDirXZ[1] * cand->OutDirXZ[1];
            if (d > bestDot) {
                bestDot = d;
                chosen = cand;
            }
        }
    }

    if (outNextSplineUUID) *outNextSplineUUID = chosen->SplineEntityUUID;
    if (outNextAtEnd) *outNextAtEnd = chosen->AttachEnd;
    if (outViaJunctionUUID) *outViaJunctionUUID = junctionId;
    return true;
}

bool BusNetGetKnotPatrolMeta(void*,
                             std::uint64_t sceneId,
                             std::uint64_t splineEntityUUID,
                             std::uint32_t knotIndex,
                             Kite::SDK::Contracts::SplineWaypointMetaV1* outMeta) {
    if (!outMeta) return false;
    *outMeta = {};
    outMeta->StructSize = sizeof(*outMeta);
    outMeta->Version = Kite::SDK::Version;
    const auto sIt = SceneSplines.find({sceneId, splineEntityUUID});
    if (sIt == SceneSplines.end() || !sIt->second) return false;
    return ReadSplineKnotPatrolMeta(*sIt->second, knotIndex, *outMeta);
}

Kite::SDK::Contracts::SplineNetworkInterfaceV1 g_NetworkBusVTable{
    sizeof(Kite::SDK::Contracts::SplineNetworkInterfaceV1),
    Kite::SDK::Version,
    nullptr,
    &BusNetGetSplineEndpoints,
    &BusNetGetJunctionArms,
    &BusNetGetNextPatrolSegment,
    &BusNetGetKnotPatrolMeta
};

void RegisterBusAndQueryProviders() {
    if (BusService && BusService->RegisterPluginInterface) {
        BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kSplineCurveInterfaceV1,
            &g_SplineBusVTable, sizeof(g_SplineBusVTable));
        BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kSplineJunctionInterfaceV1,
            &g_JunctionBusVTable, sizeof(g_JunctionBusVTable));
        BusService->RegisterPluginInterface(
            BusService->User, Owner,
            Kite::SDK::Contracts::kSplineNetworkInterfaceV1,
            &g_NetworkBusVTable, sizeof(g_NetworkBusVTable));
    }
    if (WorldQueryService && WorldQueryService->RegisterSplineCurveProvider) {
        WorldQueryService->RegisterSplineCurveProvider(
            WorldQueryService->User, Owner, kWorldQueryProviderId,
            &WorldQuerySplineAtDistance, &WorldQuerySplineClosest, nullptr);
    }
    if (WorldQueryService && WorldQueryService->RegisterSplineExtendedProvider) {
        Kite::SDK::WorldSplineExtendedProviderPOD ext{};
        ext.StructSize = sizeof(ext);
        ext.Version = Kite::SDK::Version;
        ext.GetLength = &WorldExtGetLength;
        ext.SampleAtParam = &WorldExtSampleAtParam;
        ext.GetPointCount = &WorldExtGetPointCount;
        ext.GetControlPoint = &WorldExtGetControlPoint;
        ext.SampleAttribute = &WorldExtSampleAttribute;
        ext.ClearPoints = &WorldExtClearPoints;
        ext.AddPoint = &WorldExtAddPoint;
        ext.SetPoint = &WorldExtSetPoint;
        ext.RebuildSpline = &WorldExtRebuildSpline;
        WorldQueryService->RegisterSplineExtendedProvider(
            WorldQueryService->User, Owner, kWorldQueryProviderId, &ext);
    }
    if (WorldQueryService && WorldQueryService->StructSize >= Kite::SDK::kWorldQueryServiceV4Size &&
        WorldQueryService->RegisterWaterSurfaceProviderD) {
        WorldQueryService->RegisterWaterSurfaceProviderD(
            WorldQueryService->User, Owner, kWorldQueryProviderId,
            &WorldQueryWaterSurfaceD, &WorldBatchQueryWaterSurfaceD, nullptr);
    }
    if (NavService && NavService->RegisterWalkableGeometryProvider) {
        NavService->RegisterWalkableGeometryProvider(
            NavService->User, Owner, kNavProviderId, &NavWalkableSplineProvider, nullptr);
    }
}

void UnregisterBusAndQueryProviders() {
    if (NavService && NavService->UnregisterWalkableGeometryProvider && Owner != 0u) {
        NavService->UnregisterWalkableGeometryProvider(NavService->User, Owner, kNavProviderId);
    }
    if (WorldQueryService && WorldQueryService->StructSize >= Kite::SDK::kWorldQueryServiceV4Size &&
        WorldQueryService->UnregisterWaterSurfaceProvider && Owner != 0u) {
        WorldQueryService->UnregisterWaterSurfaceProvider(
            WorldQueryService->User, Owner, kWorldQueryProviderId);
    }
    if (WorldQueryService && WorldQueryService->UnregisterSplineExtendedProvider && Owner != 0u) {
        WorldQueryService->UnregisterSplineExtendedProvider(WorldQueryService->User, Owner, kWorldQueryProviderId);
    }
    if (WorldQueryService && WorldQueryService->UnregisterSplineCurveProvider && Owner != 0u) {
        WorldQueryService->UnregisterSplineCurveProvider(WorldQueryService->User, Owner, kWorldQueryProviderId);
    }
    if (BusService && BusService->UnregisterPluginInterface && Owner != 0u) {
        BusService->UnregisterPluginInterface(BusService->User, Owner, Kite::SDK::Contracts::kSplineCurveInterfaceV1);
        BusService->UnregisterPluginInterface(BusService->User, Owner, Kite::SDK::Contracts::kSplineJunctionInterfaceV1);
        BusService->UnregisterPluginInterface(BusService->User, Owner, Kite::SDK::Contracts::kSplineNetworkInterfaceV1);
    }
}

} // namespace KiteSpline::Runtime
