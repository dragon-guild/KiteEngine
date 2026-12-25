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

#include <Kite/PluginSDK.hpp>
#include <cstdint>

namespace KiteVehicle {

// Registers CrossDriveGearbox and TrackBeltModule via M65 POD reflection.
// Optional ProceduralGeometryService enables 3D track-shoe GPU instancing.
bool RegisterTrackComponents(const Kite::SDK::RuntimeServices* runtime,
                             const Kite::SDK::PhysicsService* physics,
                             const Kite::SDK::ProceduralGeometryService* procGeo,
                             std::uint64_t owner) noexcept;

void UnregisterTrackState() noexcept;

Kite::SDK::ComponentTypeHandle GetCrossDriveGearboxHandle() noexcept;
Kite::SDK::ComponentTypeHandle GetTrackBeltModuleHandle() noexcept;

} // namespace KiteVehicle
