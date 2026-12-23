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
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Kite {
    struct MaterialComponent;
    struct SceneRenderSettings;
    class MaterialInspectorControls {
    public:
        using GenerateHeightFromNormalFn = bool (*)(
            const std::filesystem::path& normalPath,
            const std::filesystem::path& optionalOrmPath,
            const std::filesystem::path& outHeightPath,
            std::string& outError);

        static void SetGenerateHeightFromNormalHook(GenerateHeightFromNormalFn fn);

        bool Draw(MaterialComponent& material, const SceneRenderSettings* activeViewSettings = nullptr);
        static std::vector<std::filesystem::path> FindTextures(const std::filesystem::path& root);
        bool TextureSlot(const char* id, std::string& path, bool& enabled,
                         const std::function<void(const std::string&)>& assign, bool showEnabled = true);

    private:
        struct CachedSlotPath {
            std::filesystem::path ResolvedPath;
            std::string Filename;
        };
        char m_Search[128]{};
        std::vector<std::filesystem::path> m_Textures;
        std::unordered_map<std::string, CachedSlotPath> m_SlotPathCache;
        std::string m_Error;
    };
}
