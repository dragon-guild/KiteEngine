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
#include <Kite/PluginServices.hpp>
#include <Kite/Entity.hpp>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace Kite {

struct PluginSceneHostCallbacks {
    std::function<bool(std::uint64_t sceneId, std::uint64_t entityUUID)> SelectEntity;
    std::function<bool(std::uint64_t owner, std::uint64_t sceneId, const char* displayName, const char* typeId, std::uint64_t* outEntityUUID)>
        CreateEntityWithComponent;
    std::function<bool(const char* assetPath)> SelectAsset;
};

class PluginEditorServices final {
public:
    struct State;
    PluginEditorServices(PluginServiceSession& runtime, PluginRuntime::RegistrationRegistry& registry);
    ~PluginEditorServices();
    bool Bind(std::string& error);
    void Stop();
    void SetSceneHostCallbacks(PluginSceneHostCallbacks callbacks);
    void SetViewportGizmoContext(const float* view16, const float* proj16,
                                 float rectX, float rectY, float rectW, float rectH,
                                 bool enabled);
    bool HasInspector(std::string_view typeId) const;
    bool DrawComponents(Entity entity);
    bool DrawAddComponents(Entity entity,
                           std::string_view searchQuery = {},
                           int* outVisibleCount = nullptr,
                           bool drawLeadingSeparator = false);
private:
    PluginServiceSession& m_Runtime;
    std::shared_ptr<State> m_State;
};

} // namespace Kite
