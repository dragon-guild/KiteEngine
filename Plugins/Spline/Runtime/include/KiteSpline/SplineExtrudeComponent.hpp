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
#include <KiteSpline/NativeSpline.hpp>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace KiteSpline {

// Standalone procedural road/curb/trench/custom-profile extrusion component.
// Attaches either alongside a sibling kite.spline/Spline (TargetSplineEntityUUID == 0)
// or references a separate Spline entity in the same scene.
struct NativeSplineExtrude {
    std::uint64_t TargetSplineEntityUUID = 0u;
    SplineProfileKind ProfileKind = SplineProfileKind::FlatRoad;
    std::vector<SplineProfileVertex> CustomProfile;
    float WidthOverride = 0.0f;
    float StepOverride = 0.0f;
    float CurvatureTolerance = 0.05f;
    float UVTileLength = 4.0f;
    float ChunkLength = 64.0f;
    float CreaseAngleDeg = 35.0f;
    bool StartCap = false;
    bool EndCap = false;
    bool GenerateCollider = true;
    bool ExportNavRoad = true;
    std::string MaterialPath;
    std::vector<std::string> MaterialSlots;

    // Transient runtime handles (never serialized).
    bool Running = false;
    bool GeometryDirty = true;
    std::uint64_t SceneId = 0u;
    std::uint64_t EntityId = 0u;
    std::uint64_t RenderProxyId = 0u;
    std::vector<std::uint64_t> ChunkRenderProxyIds;
    std::uint64_t PhysicsBodyId = 0u;
    std::array<float, 3> CachedBoundsMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> CachedBoundsMax{0.0f, 0.0f, 0.0f};

    bool Valid() const noexcept {
        if (static_cast<std::uint32_t>(ProfileKind) > static_cast<std::uint32_t>(SplineProfileKind::CustomPolyline)) {
            return false;
        }
        if (!std::isfinite(WidthOverride) || WidthOverride < 0.0f || WidthOverride > 100000.0f) return false;
        if (!std::isfinite(StepOverride) || StepOverride < 0.0f || StepOverride > 10000.0f) return false;
        if (!std::isfinite(CurvatureTolerance) || CurvatureTolerance < 0.0001f || CurvatureTolerance > 10.0f) {
            return false;
        }
        if (!std::isfinite(UVTileLength) || UVTileLength < 0.01f || UVTileLength > 100000.0f) return false;
        if (!std::isfinite(ChunkLength) || ChunkLength < 0.0f || ChunkLength > 100000.0f) return false;
        if (!std::isfinite(CreaseAngleDeg) || CreaseAngleDeg < 0.0f || CreaseAngleDeg > 180.0f) return false;
        if (MaterialSlots.size() > 32u || CustomProfile.size() > 256u) return false;
        for (const auto& pv : CustomProfile) {
            if (!std::isfinite(pv.OffsetX) || !std::isfinite(pv.OffsetY) || !std::isfinite(pv.U)) return false;
        }
        return true;
    }

    bool Read(const std::string& text) {
        std::istringstream in(text);
        in.imbue(std::locale::classic());
        std::string tag;
        if (!(in >> tag) || tag != "spline-extrude-v1") return false;

        NativeSplineExtrude parsed;
        std::uint32_t profKindU32 = 0u;
        std::uint32_t startCapU32 = 0u;
        std::uint32_t endCapU32 = 0u;
        std::uint32_t colliderU32 = 1u;
        std::uint32_t navRoadU32 = 1u;
        std::string matTok;
        std::size_t slotCount = 0u;
        std::size_t profCount = 0u;

        if (!(in >> parsed.TargetSplineEntityUUID >> profKindU32 >> parsed.WidthOverride >> parsed.StepOverride
                 >> parsed.CurvatureTolerance >> parsed.UVTileLength >> parsed.ChunkLength >> parsed.CreaseAngleDeg
                 >> startCapU32 >> endCapU32 >> colliderU32 >> navRoadU32 >> matTok >> slotCount >> profCount)) {
            return false;
        }
        if (profKindU32 > static_cast<std::uint32_t>(SplineProfileKind::CustomPolyline)) return false;
        if (slotCount > 32u || profCount > 256u) return false;
        if (!detail::DecodeHexToken(matTok, parsed.MaterialPath)) return false;

        parsed.ProfileKind = static_cast<SplineProfileKind>(profKindU32);
        parsed.StartCap = (startCapU32 != 0u);
        parsed.EndCap = (endCapU32 != 0u);
        parsed.GenerateCollider = (colliderU32 != 0u);
        parsed.ExportNavRoad = (navRoadU32 != 0u);

        parsed.MaterialSlots.resize(slotCount);
        for (std::size_t i = 0u; i < slotCount; ++i) {
            std::string tok;
            if (!(in >> tok) || !detail::DecodeHexToken(tok, parsed.MaterialSlots[i])) return false;
        }
        parsed.CustomProfile.resize(profCount);
        for (auto& pv : parsed.CustomProfile) {
            if (!(in >> pv.OffsetX >> pv.OffsetY >> pv.U >> pv.MaterialSlot)) return false;
        }

        in >> std::ws;
        if (!in.eof() || !parsed.Valid()) return false;
        *this = std::move(parsed);
        GeometryDirty = true;
        return true;
    }

    std::string Write() const {
        if (!Valid()) return {};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::setprecision(9)
            << "spline-extrude-v1 "
            << TargetSplineEntityUUID << ' '
            << static_cast<std::uint32_t>(ProfileKind) << ' '
            << WidthOverride << ' '
            << StepOverride << ' '
            << CurvatureTolerance << ' '
            << UVTileLength << ' '
            << ChunkLength << ' '
            << CreaseAngleDeg << ' '
            << (StartCap ? 1u : 0u) << ' '
            << (EndCap ? 1u : 0u) << ' '
            << (GenerateCollider ? 1u : 0u) << ' '
            << (ExportNavRoad ? 1u : 0u) << ' '
            << detail::EncodeHexToken(MaterialPath) << ' '
            << MaterialSlots.size() << ' '
            << CustomProfile.size();
        for (const auto& s : MaterialSlots) {
            out << ' ' << detail::EncodeHexToken(s);
        }
        for (const auto& pv : CustomProfile) {
            out << ' ' << pv.OffsetX << ' ' << pv.OffsetY << ' ' << pv.U << ' ' << pv.MaterialSlot;
        }
        return out.str();
    }

    void RemapEntities(const Kite::SDK::EntityRemap* remaps, std::uint32_t count) noexcept {
        if (!remaps || count == 0u || TargetSplineEntityUUID == 0u) return;
        for (std::uint32_t i = 0u; i < count; ++i) {
            if (remaps[i].Source == TargetSplineEntityUUID) {
                TargetSplineEntityUUID = remaps[i].Destination;
                break;
            }
        }
    }

    NativeSpline BuildEffectiveSpline(const NativeSpline& source) const {
        NativeSpline eff;
        eff.Width = (WidthOverride > 0.0f) ? WidthOverride : source.Width;
        eff.Step = (StepOverride > 0.0f) ? StepOverride : source.Step;
        eff.Mode = source.Mode;
        eff.ClosedLoop = source.ClosedLoop;
        eff.ControlPoints = source.ControlPoints;
        if (WidthOverride > 0.0f) {
            for (auto& cp : eff.ControlPoints) {
                cp.Width = WidthOverride;
            }
        }
        eff.EnableExtrusion = true;
        eff.ProfileKind = ProfileKind;
        eff.CustomProfile = CustomProfile;
        eff.CurvatureTolerance = CurvatureTolerance;
        eff.UVTileLength = UVTileLength;
        eff.MaterialPath = MaterialPath;
        eff.GenerateCollider = GenerateCollider;
        eff.ExportNavRoad = ExportNavRoad;
        eff.DefaultSurfaceTagId = source.DefaultSurfaceTagId;
        eff.ForwardAxis = source.ForwardAxis;
        eff.Tension = source.Tension;
        eff.ChunkLength = ChunkLength;
        eff.CreaseAngleDeg = CreaseAngleDeg;
        eff.StartCap = StartCap;
        eff.EndCap = EndCap;
        eff.MaterialSlots = MaterialSlots;
        return eff;
    }
};

} // namespace KiteSpline
