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

#include <cstdint>

namespace KiteVehicle {

inline constexpr std::uint32_t kVehicleAssemblySchemaVersion = 1u;
inline constexpr std::uint32_t kModularPartSchemaVersion = 1u;
inline constexpr const char* kVehicleAssemblyTypeId = "kite.vehicle/VehicleAssembly";
inline constexpr const char* kModularPartTypeId = "kite.vehicle/ModularPart";
inline constexpr std::int32_t kVehiclePhaseExecutionOrder = 100;

enum class PowertrainRealismMode : std::uint32_t {
    ArcadeAssist = 0,
    FullMechanical = 1
};

enum class ModularPartRole : std::uint32_t {
    Chassis = 0,
    Engine = 1,
    Clutch = 2,
    Gearbox = 3,
    Differential = 4,
    Driveshaft = 5,
    Wheel = 6,
    TrackBelt = 7,
    Actuator = 8,
    Seat = 9,
    Tank = 10,
    Structural = 11
};

struct VehicleAssemblyComponent {
    std::uint32_t AssemblyGroupId = 0u;
    std::uint32_t RealismMode = 0u;      // PowertrainRealismMode
    std::uint32_t SubSteps = 4u;         // 4..8 internal powertrain sub-steps
    bool ImpactShearEnabled = true;
    std::uint8_t IsDirty = 1u;
    std::uint8_t Reserved[2]{};
    float TotalMassKg = 1000.0f;
    float CenterOfMass[3] = { 0.0f, 0.0f, 0.0f };
    float PrincipalInertia[3] = { 500.0f, 500.0f, 500.0f };
    std::uint32_t PartCount = 0u;
    std::uint32_t TopologyRevision = 1u;
    std::uint64_t RootPartEntity = 0u;
};

struct ModularPartComponent {
    std::uint64_t AssemblyRootEntity = 0u;
    std::uint64_t ParentPartEntity = 0u;
    std::uint32_t PartRole = 11u;        // ModularPartRole
    std::uint32_t SubShapeIndex = 0u;
    std::uint32_t ShapeKind = 0u;        // 0=Box, 1=Sphere, 2=Capsule, 3=Cylinder
    std::uint8_t IsBolted = 0u;
    std::uint8_t IsRootPart = 0u;
    std::uint8_t SocketCategory = 0u;
    std::uint8_t SocketGender = 2u;
    std::uint8_t SocketSizeTier = 1u;
    std::uint8_t Reserved[3]{};
    std::uint64_t SocketIdHash = 0u;
    float MassKg = 50.0f;
    float HalfExtents[3] = { 0.5f, 0.25f, 0.5f };
    float LocalOffset[3] = { 0.0f, 0.0f, 0.0f };
    float LocalRotationWxyz[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    float BreakImpulseThreshold = 15000.0f;
    float Friction = 0.5f;
    float Restitution = 0.0f;
};

} // namespace KiteVehicle
