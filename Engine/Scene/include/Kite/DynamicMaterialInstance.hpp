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
#include <Kite/Entity.hpp>
#include <Kite/Export.hpp>

#include <glm/glm.hpp>
#include <cstdint>
#include <string_view>

namespace Kite {

    /**
     * @brief Lightweight per-entity runtime handle for O(1) material parameter mutation without shader recompiles.
     * Supports both MaterialGraph/MaterialInstance assets and flat BaseMaterial3D MaterialComponents.
     */
    class DynamicMaterialInstance {
    public:
        DynamicMaterialInstance() = default;

        KITE_API static DynamicMaterialInstance Create(Entity entity, uint32_t slot = 0u);

        KITE_API bool IsValid() const;
        uint32_t GetSlot() const { return m_Slot; }
        Entity GetEntity() const { return m_Entity; }

        KITE_API bool SetScalar(std::string_view name, float value);
        KITE_API bool SetVector(std::string_view name, const glm::vec4& value);
        KITE_API bool SetTexture(std::string_view name, std::string_view vfsPath);
        KITE_API bool ResetOverrides();

    private:
        Entity m_Entity;
        uint32_t m_Slot = 0u;
    };

} // namespace Kite
