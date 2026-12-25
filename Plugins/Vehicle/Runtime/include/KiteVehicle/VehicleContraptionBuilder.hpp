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

#include <Kite/Contracts/WorldPluginContracts.hpp>
#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

// Registers kVehicleAssemblyInterfaceV1 on PluginBusService so gameplay scripts
// consume the modular vehicle system via M65 QueryPluginContract<VehicleAssemblyInterfaceV1>().
bool RegisterContraptionBuilder(const Kite::SDK::RuntimeServices* runtime,
                                const Kite::SDK::PhysicsService* physics,
                                const Kite::SDK::PluginBusService* bus,
                                std::uint64_t owner) noexcept;

void UnregisterContraptionBuilder() noexcept;

const Kite::SDK::Contracts::VehicleAssemblyInterfaceV1* GetContraptionBuilderInterface() noexcept;

} // namespace KiteVehicle
