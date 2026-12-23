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
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/DecodedImage.hpp>
#include <span>

namespace Kite {
    struct MaterialGraphDependency {
        uint64_t NodeID = 0;
        std::string Path;
        bool Descriptor = false;
        bool Available = false;
        uint64_t Revision = 0;
    };
    struct MaterialGraphImage {
        MaterialHLSLTexture Binding;
        ImageSourceData Source;
        std::string Key;
        bool UsedFallback = false;
    };
    struct MaterialGraphResourceSet {
        std::vector<MaterialGraphImage> Images;
        std::vector<MaterialGraphDependency> Dependencies;
        std::vector<MaterialGraphDiagnostic> Warnings;
        std::string Key;
    };
    class MaterialGraphResources {
    public:
        // Strict project-root/VFS references; never discovers companion descriptors
        // or borrows another source's last-good image. Graph sampling is authoritative.
        // null liveSymbols resolves all lowered textures; an empty span resolves none.
        // Outputs are transactional. Only authored I/O/decode fallbacks are allowed;
        // invalid descriptors, paths and interpretation contracts always fail.
        KITE_API static bool Resolve(const MaterialGraphDocument& document, const MaterialHLSLSource& graph,
                            MaterialGraphResourceSet& resources, MaterialGraphDiagnostic* error = nullptr,
                            const std::span<const std::string>* liveSymbols = nullptr);
    };
}
