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
#include "KiteVehicle/VehicleModularRuntime.hpp"
#include "KiteVehicle/VehiclePowertrainRuntime.hpp"
#include "KiteVehicle/VehicleWheelRuntime.hpp"
#include "KiteVehicle/VehicleTrackRuntime.hpp"
#include "KiteVehicle/VehicleContraptionBuilder.hpp"
#include "KiteVehicle/VehicleAeroWing.hpp"
#include "KiteVehicle/VehicleRotorBEMT.hpp"
#include "KiteVehicle/VehicleJetAndFCS.hpp"

#include <cstdint>

namespace {

const Kite::SDK::RuntimeServices* s_Services = nullptr;
std::uint64_t s_Owner = 0u;

} // namespace

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion) {
            return false;
        }
        s_Services = static_cast<const Kite::SDK::RuntimeServices*>(
            host->get_service(host->user_data, Kite::SDK::RuntimeService, sizeof(Kite::SDK::RuntimeServices)));
        if (!s_Services || s_Services != KiteRuntimeHost_GetV1()) {
            return false;
        }
        const auto* physicsSvc = static_cast<const Kite::SDK::PhysicsService*>(
            host->get_service(host->user_data, Kite::SDK::PhysicsServiceId, sizeof(Kite::SDK::PhysicsService)));
        if (!physicsSvc || physicsSvc->StructSize < sizeof(Kite::SDK::PhysicsService)) {
            return false;
        }
        const auto* busSvc = static_cast<const Kite::SDK::PluginBusService*>(
            host->get_service(host->user_data, Kite::SDK::PluginBusServiceId, sizeof(Kite::SDK::PluginBusService)));
        const auto* procGeoSvc = static_cast<const Kite::SDK::ProceduralGeometryService*>(
            host->get_service(host->user_data, Kite::SDK::ProceduralGeometryServiceId,
                              sizeof(Kite::SDK::ProceduralGeometryService)));
        const auto* envSvc = static_cast<const Kite::SDK::EnvironmentService*>(
            host->get_service(host->user_data, Kite::SDK::EnvironmentServiceId,
                              sizeof(Kite::SDK::EnvironmentService)));
        s_Owner = host->owner_id;
        if (!KiteVehicle::RegisterModularVehicleComponents(s_Services, physicsSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterPowertrainComponents(s_Services, physicsSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterWheelAndBusComponents(s_Services, physicsSvc, busSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterTrackComponents(s_Services, physicsSvc, procGeoSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterAeroWingComponents(s_Services, physicsSvc, envSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterRotorComponents(s_Services, physicsSvc, envSvc, procGeoSvc, s_Owner)) {
            return false;
        }
        if (!KiteVehicle::RegisterPropulsionAndFcsComponents(s_Services, physicsSvc, s_Owner)) {
            return false;
        }
        return KiteVehicle::RegisterContraptionBuilder(s_Services, physicsSvc, busSvc, s_Owner);
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    KiteVehicle::UnregisterContraptionBuilder();
    KiteVehicle::UnregisterPropulsionAndFcsState();
    KiteVehicle::UnregisterRotorState();
    KiteVehicle::UnregisterAeroWingState();
    KiteVehicle::UnregisterTrackState();
    KiteVehicle::UnregisterWheelAndBusState();
    KiteVehicle::UnregisterPowertrainState();
    KiteVehicle::UnregisterModularVehicleState();
    s_Services = nullptr;
    s_Owner = 0u;
}
