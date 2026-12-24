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
#include <array>
#include <cmath>
#include <cstring>

namespace KiteSpline::Runtime {

void RebuildSplinePresentationPreview(Data& spline) {
    if (!spline.Valid() || spline.SceneId == 0u || spline.EntityId == 0u) return;

    KiteSpline::SplineArcLengthTable localTable;
    localTable.BuildLocal(spline, 8u);
    localTable.ComputeBounds(spline.CachedBoundsMin.data(), spline.CachedBoundsMax.data());

    // Fast preview extrusion: Step * 2.0f, 1 LOD, zero Jolt/Nav/Terrain-carve commits.
    if (ProcGeoService && spline.EnableExtrusion) {
        Data previewSpline = spline;
        previewSpline.Step = std::max(0.25f, previewSpline.Step * 2.0f);
        const KiteSpline::ExtrudedSplineResult extruded = KiteSpline::SplineExtruder::Build(previewSpline, 1u);
        if (!extruded.Chunks.empty()) {
            SyncProxySlotCount(spline.SceneId, spline.ChunkRenderProxyIds, extruded.Chunks.size());
            for (std::size_t ci = 0u; ci < extruded.Chunks.size(); ++ci) {
                const auto& chunk = extruded.Chunks[ci];
                if (chunk.LODs.empty()) continue;
                Kite::SDK::ProceduralMeshLODDescPOD lod0{};
                lod0.StructSize = sizeof(lod0);
                lod0.Version = Kite::SDK::Version;
                lod0.Vertices = chunk.LODs[0].Vertices.data();
                lod0.VertexCount = static_cast<std::uint32_t>(chunk.LODs[0].Vertices.size());
                lod0.Indices = chunk.LODs[0].Indices.data();
                lod0.IndexCount = static_cast<std::uint32_t>(chunk.LODs[0].Indices.size());
                lod0.MaxDistance = chunk.LODs[0].MaxDistance;
                const char* matPath = (chunk.MaterialSlot < spline.MaterialSlots.size() &&
                                       !spline.MaterialSlots[chunk.MaterialSlot].empty())
                    ? spline.MaterialSlots[chunk.MaterialSlot].c_str()
                    : (spline.MaterialPath.empty() ? nullptr : spline.MaterialPath.c_str());
                UploadProxyChain(spline.SceneId, spline.EntityId, spline.ChunkRenderProxyIds[ci],
                                 &lod0, 1u, chunk.LocalBoundsMin, chunk.LocalBoundsMax, matPath);
            }
            spline.RenderProxyId = spline.ChunkRenderProxyIds[0];
        }
    }

    RelinkExtrudesForSplinePreview(spline.SceneId, spline.EntityId);
    spline.GeometryDirty = false;
    ++spline.GeometryRevision;
    InvalidateSplineTableCache(spline.SceneId, spline.EntityId);
    ++CacheStats.PreviewRebuilds;
}

void NotifySplineModifiedPreviewImpl(Data& spline, bool previewOnly) {
    if (!spline.Valid()) return;
    if (previewOnly) {
        RebuildSplinePresentationPreview(spline);
    } else {
        ++CacheStats.FullCommits;
        NotifySplineModifiedImpl(spline);
    }
}

} // namespace KiteSpline::Runtime

KITE_PLUGIN_EXPORT void kite_spline_notify_modified_preview(void* value, bool previewOnly) noexcept {
    if (auto* data = static_cast<KiteSpline::Runtime::Data*>(value)) {
        KiteSpline::Runtime::NotifySplineModifiedPreviewImpl(*data, previewOnly);
    }
}

KITE_PLUGIN_EXPORT void kite_spline_get_cache_stats_v2(std::uint64_t* outPreviewRebuilds,
                                                       std::uint64_t* outFullCommits) noexcept {
    if (outPreviewRebuilds) *outPreviewRebuilds = KiteSpline::Runtime::CacheStats.PreviewRebuilds;
    if (outFullCommits) *outFullCommits = KiteSpline::Runtime::CacheStats.FullCommits;
}

KITE_PLUGIN_EXPORT std::uint32_t kite_junction_serialize_snapshot(void* value,
                                                                   char* outBuf,
                                                                   std::uint32_t bufBytes) noexcept {
    try {
        const auto* j = static_cast<const KiteSpline::Runtime::JunctionData*>(value);
        if (!j) return 0u;
        const std::string text = j->Write();
        if (outBuf && bufBytes > 0u) {
            const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(text.size(), bufBytes - 1u));
            if (n > 0u) std::memcpy(outBuf, text.data(), n);
            outBuf[n] = '\0';
        }
        return static_cast<std::uint32_t>(text.size());
    } catch (...) {
        return 0u;
    }
}

KITE_PLUGIN_EXPORT bool kite_junction_apply_snapshot(void* value,
                                                     const char* bytes,
                                                     std::uint32_t len) noexcept {
    try {
        auto* j = static_cast<KiteSpline::Runtime::JunctionData*>(value);
        if (!j || !bytes || len == 0u) return false;
        if (!j->Read(std::string(bytes, len))) return false;
        j->GeometryDirty = true;
        KiteSpline::Runtime::NotifyJunctionModifiedImpl(*j);
        return true;
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT float kite_spline_get_point_custom_attr(const void* value,
                                                           std::uint32_t knotIdx,
                                                           std::uint32_t attrIdx) noexcept {
    const auto* data = static_cast<const KiteSpline::Runtime::Data*>(value);
    if (!data || knotIdx >= data->ControlPoints.size() ||
        attrIdx >= KiteSpline::kSplineMaxCustomAttributes) {
        return 0.0f;
    }
    return data->ControlPoints[knotIdx].CustomAttributes[attrIdx];
}

KITE_PLUGIN_EXPORT bool kite_spline_set_point_custom_attr(void* value,
                                                          std::uint32_t knotIdx,
                                                          std::uint32_t attrIdx,
                                                          float val) noexcept {
    auto* data = static_cast<KiteSpline::Runtime::Data*>(value);
    if (!data || knotIdx >= data->ControlPoints.size() ||
        attrIdx >= KiteSpline::kSplineMaxCustomAttributes || !std::isfinite(val)) {
        return false;
    }
    data->ControlPoints[knotIdx].CustomAttributes[attrIdx] = val;
    return true;
}
