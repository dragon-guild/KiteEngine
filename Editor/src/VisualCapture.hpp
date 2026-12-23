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
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class EditorLayer;

namespace Kite {
    class Layer;
    namespace RHI { class RHITexture; }
    bool WriteEditorPngRGBA8(
        const std::filesystem::path& path,
        uint32_t width,
        uint32_t height,
        const std::vector<uint8_t>& rgba8);
    bool CaptureEditorTextureRGBA8(
        RHI::RHITexture* texture,
        uint32_t& outW,
        uint32_t& outH,
        std::vector<uint8_t>& outRgba8,
        std::string& outStats);
    std::shared_ptr<Layer> CreateEditorVisualCaptureLayer(
        std::shared_ptr<EditorLayer> editor,
        const std::filesystem::path& planPath,
        bool& completed);
}
