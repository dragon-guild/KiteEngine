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
#include <Kite/ImageSource.hpp>
#include <Kite/StaticHLODContainer.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <array>
#include <memory>
#include <span>
#include <vector>

namespace Kite {
    struct StaticHLODDecodedPayload {
        StaticHLOD Product;
        std::vector<RHI::RHIVertex3D> Vertices;
        std::array<std::shared_ptr<DecodedImage>, 3> Images;
    };

    struct StaticHLODResources {
        RenderMeshRecord Mesh;
        RenderMaterialData Material;
        std::vector<RHI::RHICompletionToken> Pending;
        SHA256Digest Coverage, Revision;
        bool CastShadow = true;
        KITE_API static bool DecodePayload(std::span<const uint8_t> geometry,
                                           const std::array<std::span<const uint8_t>, 3>& pages,
                                           StaticHLODDecodedPayload& outPayload,
                                           std::string& error);
        KITE_API bool UploadDecoded(const StaticHLODDecodedPayload& payload, std::string& error);
        KITE_API bool Upload(std::span<const uint8_t> geometry, const std::array<std::span<const uint8_t>,3>& pages,
                             std::string& error);
        KITE_API bool Ready() const;
        KITE_API bool Append(RenderWorld& world, uint32_t pickId, uint64_t stableId, const glm::mat4& localToView) const;
    };
}
