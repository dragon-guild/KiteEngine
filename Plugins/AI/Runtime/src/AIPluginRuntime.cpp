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

#include "AIRuntimeInternal.hpp"

namespace KiteAI::Runtime {

const Kite::SDK::RuntimeServices* Services = nullptr;
const Kite::SDK::PluginBusService* BusService = nullptr;
const Kite::SDK::NavigationService* NavService = nullptr;
const Kite::SDK::PhysicsService* PhysicsService = nullptr;
const Kite::SDK::AssetIOService* AssetIOService = nullptr;
const Kite::SDK::SimulationScaleService* SimScaleService = nullptr;
std::uint64_t Owner = 0u;

std::unordered_map<SceneEntityKey, AgentRuntimeInstance*, SceneEntityKeyHash> SceneAgents;
std::unordered_map<SceneEntityKey, AIPerceptionData*, SceneEntityKeyHash> ScenePerceptions;
std::unordered_map<SceneEntityKey, AIStimulusSourceData*, SceneEntityKeyHash> SceneStimulusSources;
std::unordered_map<SceneEntityKey, AIEnvironmentQueryData*, SceneEntityKeyHash> SceneEQS;
AIRuntimeStats Stats{};

} // namespace KiteAI::Runtime

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        using namespace KiteAI::Runtime;
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion || !host->get_service) {
            return false;
        }
        Owner = host->owner_id;
        Services = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        if (!Services || !Services->RegisterComponent) return false;

        BusService = static_cast<const Kite::SDK::PluginBusService*>(
            host->get_service(host->user_data, Kite::SDK::PluginBusServiceId, sizeof(Kite::SDK::PluginBusService)));
        NavService = static_cast<const Kite::SDK::NavigationService*>(
            host->get_service(host->user_data, Kite::SDK::NavigationServiceId, sizeof(Kite::SDK::NavigationService)));
        PhysicsService = static_cast<const Kite::SDK::PhysicsService*>(
            host->get_service(host->user_data, Kite::SDK::PhysicsServiceId, sizeof(Kite::SDK::PhysicsService)));
        AssetIOService = static_cast<const Kite::SDK::AssetIOService*>(
            host->get_service(host->user_data, Kite::SDK::AssetIOServiceId, sizeof(Kite::SDK::AssetIOService)));
        SimScaleService = static_cast<const Kite::SDK::SimulationScaleService*>(
            host->get_service(host->user_data, Kite::SDK::SimulationScaleServiceId, sizeof(Kite::SDK::SimulationScaleService)));

        Kite::SDK::ComponentType agentType{};
        RegisterAgentComponent(agentType);
        if (!Services->RegisterComponent(Services->User, Owner, &agentType)) return false;

        Kite::SDK::ComponentType percType{}, stimType{}, eqsType{};
        RegisterPerceptionComponent(percType, stimType);
        if (percType.TypeId) (void)Services->RegisterComponent(Services->User, Owner, &percType);
        if (stimType.TypeId) (void)Services->RegisterComponent(Services->User, Owner, &stimType);
        RegisterEQSComponent(eqsType);
        if (eqsType.TypeId) (void)Services->RegisterComponent(Services->User, Owner, &eqsType);

        RegisterAIInterfaces();
        RegisterPerceptionInterface();
        return true;
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    using namespace KiteAI::Runtime;
    UnregisterPerceptionInterface();
    UnregisterAIInterfaces();
    ClearBehaviorTreeCache();
    SceneAgents.clear();
    ScenePerceptions.clear();
    SceneStimulusSources.clear();
    SceneEQS.clear();
    Stats = {};
    SimScaleService = nullptr;
    AssetIOService = nullptr;
    PhysicsService = nullptr;
    NavService = nullptr;
    BusService = nullptr;
    Services = nullptr;
    Owner = 0u;
}
