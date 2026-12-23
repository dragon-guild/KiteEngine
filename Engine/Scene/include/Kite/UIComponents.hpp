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

#include <Kite/UUID.hpp>
#include <Kite/UI/UIDocument.hpp>
#include <Kite/UI/UIInstance.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace Kite {

    class Scene;
    class Entity;

    struct UICanvasComponent {
        UUID AssetHandle = 0;
        std::string AssetPath;
        UUID DataSourceEntityID = 0; // 0 = Self (This Entity / Auto-detect), or explicit UUID of target entity
        int32_t SortOrder = 0;
        bool Visible = true;
        std::string RenderTargetId;
        std::shared_ptr<const UIDocumentDef> Definition = nullptr;
        std::shared_ptr<UIInstance> Instance = nullptr;
        std::shared_ptr<UIDocument> Document = nullptr;

        UICanvasComponent() = default;
        UICanvasComponent(const UICanvasComponent&) = default;
        explicit UICanvasComponent(const std::string& path) : AssetPath(path) {}

        KITE_API Entity GetDataSourceEntity(Scene* scene, Entity currentEntity) const;
    };

} // namespace Kite
