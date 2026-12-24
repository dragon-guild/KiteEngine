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
#include <KiteAI/AIComponentData.hpp>
#include <memory>

namespace KiteAI::Runtime {
namespace {

const Kite::SDK::RuntimeServices* g_RuntimeSvc = nullptr;
std::uint64_t g_Owner = 0u;

void* AgentCreate(void*, Kite::SDK::EntityRef entity, const char*, std::uint32_t) {
    auto d = std::make_unique<AIAgentData>();
    d->SceneId = entity.Scene;
    d->EntityId = entity.Entity;
    return d.release();
}

void AgentDestroy(void*, void* p) {
    delete static_cast<AIAgentData*>(p);
}

} // namespace
} // namespace KiteAI::Runtime

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion || !host->get_service) {
            return false;
        }
        KiteAI::Runtime::g_Owner = host->owner_id;
        KiteAI::Runtime::g_RuntimeSvc = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        if (!KiteAI::Runtime::g_RuntimeSvc || !KiteAI::Runtime::g_RuntimeSvc->RegisterComponent) {
            return false;
        }
        Kite::SDK::ComponentType agentType{};
        agentType.StructSize = sizeof(agentType);
        agentType.TypeId = "kite.ai/AIAgent";
        agentType.Schema = 1;
        agentType.Required = false;
        agentType.ContainsEntityReferences = true;
        agentType.Create = &KiteAI::Runtime::AgentCreate;
        agentType.Destroy = &KiteAI::Runtime::AgentDestroy;
        return KiteAI::Runtime::g_RuntimeSvc->RegisterComponent(
            KiteAI::Runtime::g_RuntimeSvc->User, KiteAI::Runtime::g_Owner, &agentType);
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    KiteAI::Runtime::g_RuntimeSvc = nullptr;
    KiteAI::Runtime::g_Owner = 0u;
}
