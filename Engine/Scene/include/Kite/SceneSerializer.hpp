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
#include <Kite/Types.hpp>
#include <Kite/Scene.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/MeshResourceResolver.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <functional>
#include <vector>
#include <ostream>

namespace Kite {

    struct SceneSerializerContext {
        std::function<void(Entity, const std::string&)> ScriptBinder;
        std::function<void(Entity, std::ostream&)> CustomEntitySerializer;
        std::function<bool(Entity, const std::string&, const std::vector<std::string>&)> CustomSectionDeserializer;
    };

    class SceneSerializer {
    public:
        KITE_API SceneSerializer(Scene* scene, PhysicsScene* physicsScene = nullptr);
        KITE_API SceneSerializer(SceneData* scene, PhysicsScene* physicsScene = nullptr);
        ~SceneSerializer() = default;

        void SetContext(const SceneSerializerContext& context) { m_Context = context; }

        KITE_API bool Serialize(const std::filesystem::path& filepath);
        KITE_API bool SaveCanvasDocuments(std::string& error);
        KITE_API static std::filesystem::path CanvasDocumentPath(Entity entity);
        KITE_API bool Deserialize(const std::filesystem::path& filepath);

        KITE_API std::string SerializeToString();
        KITE_API bool DeserializeFromString(const std::string& data);

    private:
        SceneData* m_Scene = nullptr;
        PhysicsScene* m_PhysicsScene = nullptr;
        SceneSerializerContext m_Context;
        std::string m_ResourceOwnerPath;
    };

}
