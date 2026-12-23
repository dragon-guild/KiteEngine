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
#include <entt/entt.hpp>
#include <cstdint>
#include <mutex>
#include <string>

namespace Kite {

    class Scene;

    class NavMeshBakerPanel {
    public:
        void OnImGuiRender(Scene* scene, bool* pOpen = nullptr);

    private:
        entt::entity m_SelectedVolume = entt::null;
        std::mutex m_StatusMutex;
        std::string m_StatusMessage = "Ready";
        bool m_LastBakeSucceeded = true;

        bool m_HasStaleCheck = false;
        uint64_t m_CheckedVolumeUuid = 0;
        uint64_t m_CurrentSceneHash = 0;
        uint64_t m_CurrentExternalHash = 0;
        uint64_t m_CurrentConfigHash = 0;
        bool m_HasExternalGeometry = false;
        uint32_t m_LastExtractedTriangles = 0;
    };

} // namespace Kite
