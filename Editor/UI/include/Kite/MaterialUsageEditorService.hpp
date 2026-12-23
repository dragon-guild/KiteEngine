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

#include <Kite/MaterialUsageFlags.hpp>
#include <filesystem>
#include <string>

namespace Kite {

    struct MaterialGraphDocument;

    class MaterialUsageEditorService {
    public:
        // Ensures `requiredFlag` is present on an in-memory MaterialGraphDocument.
        // Sets `*outDirtied = true` when the document was mutated.
        static bool EnsureUsageOnDocument(MaterialGraphDocument& doc,
                                          MaterialUsageFlag requiredFlag,
                                          bool* outDirtied = nullptr,
                                          std::string* outError = nullptr);

        // Loads a MaterialGraph (or resolves a MaterialInstance to its parent master graph),
        // ensures `requiredFlag` is set, and optionally persists the updated master graph.
        // Sets `*outAssetDirtied = true` when a modification was needed.
        static bool EnsureUsageOnAssign(const std::filesystem::path& materialAssetPath,
                                        MaterialUsageFlag requiredFlag,
                                        bool* outAssetDirtied = nullptr,
                                        bool persistToDisk = false,
                                        std::string* outError = nullptr);
    };

} // namespace Kite
