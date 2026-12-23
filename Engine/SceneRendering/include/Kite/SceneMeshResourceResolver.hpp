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
#include <Kite/MeshResourceResolver.hpp>
#include <Kite/UnifiedGeometryArena.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <memory>
#include <string>

namespace Kite {
    struct KiteMeshSource;

    std::shared_ptr<RHI::RHIMesh> CreateRHIMeshFromSource(const KiteMeshSource& source, const std::string& debugName);

    ArenaGeometryHandle AdmitKiteMeshSourceToArena(UnifiedGeometryArena& arena,
                                                   uint64_t assetKey,
                                                   const KiteMeshSource& source,
                                                   const std::shared_ptr<const RHI::RHIMeshView>& meshView,
                                                   RHI::RHICompletionToken prevToken = {},
                                                   RHI::RHICommandBuffer* activeCmd = nullptr,
                                                   AssetAdmissionReport* outReport = nullptr);

    // Lazy RHI GPU mesh resolution & upload.
    KITE_API bool ResolveMeshResources(MeshInstance3D& mesh);
}
