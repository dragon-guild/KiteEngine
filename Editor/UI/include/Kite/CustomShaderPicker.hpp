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
#include <vector>

namespace Kite {

    struct MaterialComponent;

    // Shared by material asset and entity inspectors. File operations are also
    // exposed independently of ImGui for asset tooling and headless validation.
    class CustomShaderPicker {
    public:
        bool Draw(const char* id, MaterialComponent& material, const std::string& suggestedName,
                  const std::function<void(const std::filesystem::path&)>& openShader);

        static std::vector<std::filesystem::path> FindShaders(const std::filesystem::path& assetRoot);
        static bool GetNewShaderPath(const std::filesystem::path& assetRoot, const std::string& name,
                                     std::filesystem::path& result, std::string& error);
        static bool CreateShader(const std::filesystem::path& assetRoot, const std::string& name,
                                 std::filesystem::path& result, std::string& error);
        static bool AssignShader(MaterialComponent& material, const std::filesystem::path& assetRoot,
                                 const std::filesystem::path& shaderPath, std::string& error);
        static bool DecodeDragDropPayload(const void* data, size_t size,
                                          std::filesystem::path& outPath, std::string& error);

    private:
        char m_Search[128] = {};
        char m_Name[128] = {};
        std::vector<std::filesystem::path> m_Shaders;
        std::string m_Error;
        std::string m_CreateError;
    };
}
