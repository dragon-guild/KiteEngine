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

#include <Kite/PluginSDK.hpp>
#include "Contracts.hpp"

// Plugin 2.0 Editor module:
// Mover declares ComponentSchemaDescPOD in Runtime/Mover.cpp, so the host Inspector
// automatically renders every field with Undo/Redo, Prefab overrides, and M63 replication.
// Resolve the sibling ComponentTypeHandle here (zero dllimport coupling!) whenever an
// editor panel or custom tool needs O(1) read/write access to @MODULE@Contracts::MoverData.
namespace {

const Kite::SDK::RuntimeServices* s_Runtime = nullptr;
const Kite::SDK::EditorServices* s_Editor = nullptr;
std::uint64_t s_Owner = 0u;
Kite::SDK::ComponentTypeHandle s_MoverHandle = Kite::SDK::kInvalidComponentTypeHandle;

} // namespace

KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    if (!host) return false;
    s_Owner = host->owner_id;
    s_Editor = static_cast<const Kite::SDK::EditorServices*>(
        host->get_service(host->user_data, Kite::SDK::EditorService, sizeof(Kite::SDK::EditorServices)));
    s_Runtime = static_cast<const Kite::SDK::RuntimeServices*>(
        host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
    if (!s_Editor || s_Editor != KiteEditorHost_GetV1() || !s_Runtime || s_Runtime != KiteRuntimeHost_GetV1()) {
        return false;
    }
    return s_Runtime->ResolveComponentType(
        s_Runtime->User, s_Owner, @MODULE@Contracts::kMoverTypeId, &s_MoverHandle);
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    s_MoverHandle = Kite::SDK::kInvalidComponentTypeHandle;
    s_Runtime = nullptr;
    s_Editor = nullptr;
    s_Owner = 0u;
}
