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
#include "VehicleModularTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace KiteVehicle {

struct MassPartInput {
    std::uint32_t ShapeKind = 0u; // 0=Box, 1=Sphere, 2=Capsule, 3=Cylinder
    float MassKg = 1.0f;
    float HalfExtentsOrDims[3] = { 0.5f, 0.5f, 0.5f };
    float LocalPosition[3] = { 0.0f, 0.0f, 0.0f };
    float LocalRotationWxyz[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
};

struct CompositeMassProperties {
    float TotalMassKg = 0.0f;
    float CenterOfMass[3] = { 0.0f, 0.0f, 0.0f };
    float InertiaTensor[3][3]{};     // Symmetric 3x3 about composite CoM
    float PrincipalInertia[3] = { 1.0f, 1.0f, 1.0f }; // Diagonal (Ixx, Iyy, Izz)
};

struct PartEdge {
    std::uint32_t ParentIdx = 0u;
    std::uint32_t ChildIdx = 0u;
};

struct DetachSplitResult {
    std::vector<std::uint8_t> SurvivingMask; // 1 = still connected to root
    std::vector<std::vector<std::uint32_t>> DetachedIslands;
};

// Pure-CPU exact parallel-axis mass / Center-of-Mass / 3x3 inertia tensor aggregation.
CompositeMassProperties ComputeCompositeMassProperties(const MassPartInput* parts, std::size_t count) noexcept;

// Computes surviving root component and detached islands after removing one or more part indices.
DetachSplitResult ComputeConnectedComponentsAfterDetach(std::uint32_t nodeCount,
                                                        std::uint32_t rootIndex,
                                                        const PartEdge* edges,
                                                        std::size_t edgeCount,
                                                        const std::uint8_t* removedMask);

// Rigid-body release velocity: v_part = v_root + omega_root x (x_part - x_CoM).
void ComputeReleaseVelocity(const float vRoot3[3],
                            const float omegaRoot3[3],
                            const float partWorldPos3[3],
                            const float comWorldPos3[3],
                            float outVelocity3[3]) noexcept;

// SDK-level assembly compound rebuild and impact shear helper.
bool RebuildAssemblyCompound(const Kite::SDK::PhysicsService* physics,
                             std::uint64_t owner,
                             Kite::SDK::EntityRef rootRef,
                             VehicleAssemblyComponent& assembly,
                             ModularPartComponent* const* parts,
                             const Kite::SDK::EntityRef* partRefs,
                             std::uint32_t partCount);

std::uint32_t ProcessAssemblyImpacts(const Kite::SDK::PhysicsService* physics,
                                     std::uint64_t owner,
                                     std::uint64_t sceneId,
                                     const Kite::SDK::RuntimeServices* runtime,
                                     Kite::SDK::ComponentTypeHandle assemblyHandle,
                                     Kite::SDK::ComponentTypeHandle partHandle);

} // namespace KiteVehicle
