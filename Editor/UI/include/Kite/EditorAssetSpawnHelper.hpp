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
#include <glm/glm.hpp>
#include <filesystem>
#include <string>

namespace Kite {

    class Scene;
    class PhysicsScene;
    struct SceneSerializerContext;

    struct AssetSpawnResult {
        Entity SpawnedEntity{};
        std::string Summary;
        bool Handled = false;
    };

    /**
     * @brief Returns true if the asset path is a spawnable Prefab or 3D Model (.kiteasset/.obj/.gltf/.glb/.fbx).
     */
    bool IsSpawnableSceneAsset(const std::filesystem::path& path);

    /**
     * @brief Instantiates a Prefab or 3D Model asset into the target Scene at @p spawnPos.
     *        Unifies Prefab instantiation, external model auto-conversion, and multi-part package assembly.
     */
    AssetSpawnResult InstantiateSceneAsset(
        Scene& scene,
        PhysicsScene* physicsScene,
        const std::filesystem::path& assetPath,
        const glm::vec3& spawnPos,
        const SceneSerializerContext* serializerContext = nullptr,
        const char* logContext = "Editor");

} // namespace Kite
