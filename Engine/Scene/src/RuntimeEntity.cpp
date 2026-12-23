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

#include <Kite/Scene.hpp>
#include <Kite/Components.hpp>
#include <Kite/UIComponents.hpp>
#include <Kite/Entity.hpp>
namespace Kite {
    Entity::Entity(entt::entity handle, Scene* scene) : Entity(handle, static_cast<SceneData*>(scene)) {}
    Entity UICanvasComponent::GetDataSourceEntity(Scene* scene, Entity currentEntity) const {
        if (DataSourceEntityID == 0) {
            return currentEntity;
        }
        if (scene) {
            Entity target = scene->GetEntityByUUID(DataSourceEntityID);
            if (target) {
                return target;
            }
        }
        return currentEntity;
    }

}
