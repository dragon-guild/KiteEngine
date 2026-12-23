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

#include <Kite/MaterialPreviewEnvironment.hpp>

#include <filesystem>
#include <memory>
#include <optional>

namespace Kite {
    class Layer;

    std::shared_ptr<Layer> CreateMaterialPreviewVerifyLayer(
        const std::filesystem::path& assetPath,
        const std::filesystem::path& outputPngPath,
        std::optional<bool> tessOverride,
        MaterialPreviewPreset preset,
        bool& completed, const std::string& expectedGeometry = {}, bool measuredGrass = false, float groundElevation = 0.f);
} // namespace Kite
