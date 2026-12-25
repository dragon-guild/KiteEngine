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

#include "KiteVehicle/VehicleAssemblySolver.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>

namespace KiteVehicle {
namespace {

void QuatToMat3(const float qWxyz[4], float outR[3][3]) noexcept {
    float w = qWxyz[0], x = qWxyz[1], y = qWxyz[2], z = qWxyz[3];
    const float nSq = w * w + x * x + y * y + z * z;
    if (!std::isfinite(nSq) || nSq < 1e-8f) {
        w = 1.0f; x = y = z = 0.0f;
    } else {
        const float inv = 1.0f / std::sqrt(nSq);
        w *= inv; x *= inv; y *= inv; z *= inv;
    }
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    outR[0][0] = 1.0f - 2.0f * (yy + zz);
    outR[0][1] = 2.0f * (xy - wz);
    outR[0][2] = 2.0f * (xz + wy);

    outR[1][0] = 2.0f * (xy + wz);
    outR[1][1] = 1.0f - 2.0f * (xx + zz);
    outR[1][2] = 2.0f * (yz - wx);

    outR[2][0] = 2.0f * (xz - wy);
    outR[2][1] = 2.0f * (yz + wx);
    outR[2][2] = 1.0f - 2.0f * (xx + yy);
}

void LocalPrimitiveInertiaDiag(const MassPartInput& p, float outDiag[3]) noexcept {
    const float m = std::max(0.0f, p.MassKg);
    switch (p.ShapeKind) {
        case 1u: { // Sphere: radius in [0]
            const float r = std::max(0.01f, p.HalfExtentsOrDims[0]);
            const float i = 0.4f * m * r * r;
            outDiag[0] = outDiag[1] = outDiag[2] = i;
            break;
        }
        case 2u: // Capsule (Y-axis approx cylinder+hemispheres)
        case 3u: { // Cylinder: halfHeight in [0], radius in [1]
            const float h = 2.0f * std::max(0.01f, p.HalfExtentsOrDims[0]);
            const float r = std::max(0.01f, p.HalfExtentsOrDims[1]);
            const float iy = 0.5f * m * r * r;
            const float ix = (1.0f / 12.0f) * m * (3.0f * r * r + h * h);
            outDiag[0] = ix;
            outDiag[1] = iy;
            outDiag[2] = ix;
            break;
        }
        case 0u:
        default: { // Box: half extents (hx, hy, hz) => full lengths (2hx, 2hy, 2hz)
            const float a = 2.0f * std::max(0.01f, p.HalfExtentsOrDims[0]);
            const float b = 2.0f * std::max(0.01f, p.HalfExtentsOrDims[1]);
            const float c = 2.0f * std::max(0.01f, p.HalfExtentsOrDims[2]);
            outDiag[0] = (1.0f / 12.0f) * m * (b * b + c * c);
            outDiag[1] = (1.0f / 12.0f) * m * (a * a + c * c);
            outDiag[2] = (1.0f / 12.0f) * m * (a * a + b * b);
            break;
        }
    }
}

} // namespace

CompositeMassProperties ComputeCompositeMassProperties(const MassPartInput* parts, std::size_t count) noexcept {
    CompositeMassProperties out{};
    if (!parts || count == 0u) return out;

    double totalMass = 0.0;
    double comX = 0.0, comY = 0.0, comZ = 0.0;
    for (std::size_t i = 0u; i < count; ++i) {
        const double m = (std::isfinite(parts[i].MassKg) && parts[i].MassKg > 0.0f) ? parts[i].MassKg : 0.0;
        totalMass += m;
        comX += m * parts[i].LocalPosition[0];
        comY += m * parts[i].LocalPosition[1];
        comZ += m * parts[i].LocalPosition[2];
    }
    if (totalMass <= 1e-6) return out;
    out.TotalMassKg = static_cast<float>(totalMass);
    out.CenterOfMass[0] = static_cast<float>(comX / totalMass);
    out.CenterOfMass[1] = static_cast<float>(comY / totalMass);
    out.CenterOfMass[2] = static_cast<float>(comZ / totalMass);

    double tensor[3][3]{};
    for (std::size_t i = 0u; i < count; ++i) {
        const double m = (std::isfinite(parts[i].MassKg) && parts[i].MassKg > 0.0f) ? parts[i].MassKg : 0.0;
        if (m <= 0.0) continue;

        float diag[3]{};
        LocalPrimitiveInertiaDiag(parts[i], diag);
        float R[3][3]{};
        QuatToMat3(parts[i].LocalRotationWxyz, R);

        // R * diag(I) * R^T
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                tensor[r][c] += static_cast<double>(R[r][0]) * diag[0] * R[c][0] +
                                static_cast<double>(R[r][1]) * diag[1] * R[c][1] +
                                static_cast<double>(R[r][2]) * diag[2] * R[c][2];
            }
        }

        // Parallel-axis theorem: m * ((d.d)*I - d*d^T)
        const double dx = static_cast<double>(parts[i].LocalPosition[0]) - out.CenterOfMass[0];
        const double dy = static_cast<double>(parts[i].LocalPosition[1]) - out.CenterOfMass[1];
        const double dz = static_cast<double>(parts[i].LocalPosition[2]) - out.CenterOfMass[2];
        const double dSq = dx * dx + dy * dy + dz * dz;
        const double d[3] = { dx, dy, dz };
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                const double kron = (r == c) ? 1.0 : 0.0;
                tensor[r][c] += m * (dSq * kron - d[r] * d[c]);
            }
        }
    }

    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out.InertiaTensor[r][c] = static_cast<float>(tensor[r][c]);
        }
        out.PrincipalInertia[r] = std::max(1e-3f, static_cast<float>(tensor[r][r]));
    }
    return out;
}

DetachSplitResult ComputeConnectedComponentsAfterDetach(std::uint32_t nodeCount,
                                                        std::uint32_t rootIndex,
                                                        const PartEdge* edges,
                                                        std::size_t edgeCount,
                                                        const std::uint8_t* removedMask) {
    DetachSplitResult result{};
    result.SurvivingMask.assign(nodeCount, 0u);
    if (nodeCount == 0u || rootIndex >= nodeCount) return result;

    std::vector<std::vector<std::uint32_t>> adj(nodeCount);
    for (std::size_t i = 0u; i < edgeCount; ++i) {
        const auto a = edges[i].ParentIdx;
        const auto b = edges[i].ChildIdx;
        if (a >= nodeCount || b >= nodeCount) continue;
        if (removedMask && (removedMask[a] || removedMask[b])) continue;
        adj[a].push_back(b);
        adj[b].push_back(a);
    }

    auto bfs = [&](std::uint32_t seed, std::vector<std::uint8_t>& visited, std::vector<std::uint32_t>& outComp) {
        std::queue<std::uint32_t> q;
        visited[seed] = 1u;
        q.push(seed);
        while (!q.empty()) {
            const std::uint32_t u = q.front();
            q.pop();
            outComp.push_back(u);
            for (const std::uint32_t v : adj[u]) {
                if (!visited[v]) {
                    visited[v] = 1u;
                    q.push(v);
                }
            }
        }
    };

    std::vector<std::uint8_t> visited(nodeCount, 0u);
    if (!removedMask || !removedMask[rootIndex]) {
        std::vector<std::uint32_t> rootComp;
        bfs(rootIndex, visited, rootComp);
        for (const std::uint32_t u : rootComp) result.SurvivingMask[u] = 1u;
    }

    for (std::uint32_t i = 0u; i < nodeCount; ++i) {
        if (visited[i] || (removedMask && removedMask[i])) continue;
        std::vector<std::uint32_t> island;
        bfs(i, visited, island);
        std::sort(island.begin(), island.end());
        result.DetachedIslands.push_back(std::move(island));
    }
    return result;
}

void ComputeReleaseVelocity(const float vRoot3[3],
                            const float omegaRoot3[3],
                            const float partWorldPos3[3],
                            const float comWorldPos3[3],
                            float outVelocity3[3]) noexcept {
    const float rx = partWorldPos3[0] - comWorldPos3[0];
    const float ry = partWorldPos3[1] - comWorldPos3[1];
    const float rz = partWorldPos3[2] - comWorldPos3[2];
    const float cx = omegaRoot3[1] * rz - omegaRoot3[2] * ry;
    const float cy = omegaRoot3[2] * rx - omegaRoot3[0] * rz;
    const float cz = omegaRoot3[0] * ry - omegaRoot3[1] * rx;
    outVelocity3[0] = vRoot3[0] + cx;
    outVelocity3[1] = vRoot3[1] + cy;
    outVelocity3[2] = vRoot3[2] + cz;
}

bool RebuildAssemblyCompound(const Kite::SDK::PhysicsService* physics,
                             std::uint64_t owner,
                             Kite::SDK::EntityRef rootRef,
                             VehicleAssemblyComponent& assembly,
                             ModularPartComponent* const* parts,
                             const Kite::SDK::EntityRef* partRefs,
                             std::uint32_t partCount) {
    if (!physics || !physics->RebuildDynamicCompoundBody || !parts || !partRefs || partCount == 0u) {
        return false;
    }
    std::vector<MassPartInput> massInputs;
    std::vector<Kite::SDK::CompoundSubShapePOD> subShapes;
    massInputs.reserve(partCount);
    subShapes.reserve(partCount);

    std::uint32_t subIdx = 0u;
    for (std::uint32_t i = 0u; i < partCount; ++i) {
        ModularPartComponent* p = parts[i];
        if (!p || !p->IsBolted) continue;
        p->SubShapeIndex = subIdx;

        MassPartInput mi{};
        mi.ShapeKind = p->ShapeKind;
        mi.MassKg = p->MassKg;
        mi.HalfExtentsOrDims[0] = p->HalfExtents[0];
        mi.HalfExtentsOrDims[1] = p->HalfExtents[1];
        mi.HalfExtentsOrDims[2] = p->HalfExtents[2];
        mi.LocalPosition[0] = p->LocalOffset[0];
        mi.LocalPosition[1] = p->LocalOffset[1];
        mi.LocalPosition[2] = p->LocalOffset[2];
        for (int k = 0; k < 4; ++k) mi.LocalRotationWxyz[k] = p->LocalRotationWxyz[k];
        massInputs.push_back(mi);

        Kite::SDK::CompoundSubShapePOD s{};
        s.StructSize = sizeof(s);
        s.Version = Kite::SDK::Version;
        s.Kind = static_cast<Kite::SDK::CompoundSubShapeKind>(p->ShapeKind);
        s.SubShapeUserData = subIdx;
        for (int k = 0; k < 3; ++k) {
            s.LocalPosition[k] = p->LocalOffset[k];
            s.HalfExtentsOrDims[k] = p->HalfExtents[k];
        }
        for (int k = 0; k < 4; ++k) s.LocalRotationWxyz[k] = p->LocalRotationWxyz[k];
        s.Friction = p->Friction;
        s.Restitution = p->Restitution;
        subShapes.push_back(s);
        ++subIdx;
    }
    if (subShapes.empty()) return false;

    const CompositeMassProperties props = ComputeCompositeMassProperties(massInputs.data(), massInputs.size());
    assembly.TotalMassKg = props.TotalMassKg;
    assembly.CenterOfMass[0] = props.CenterOfMass[0];
    assembly.CenterOfMass[1] = props.CenterOfMass[1];
    assembly.CenterOfMass[2] = props.CenterOfMass[2];
    assembly.PrincipalInertia[0] = props.PrincipalInertia[0];
    assembly.PrincipalInertia[1] = props.PrincipalInertia[1];
    assembly.PrincipalInertia[2] = props.PrincipalInertia[2];
    assembly.PartCount = subIdx;
    assembly.IsDirty = 0u;
    ++assembly.TopologyRevision;

    Kite::SDK::DynamicCompoundMassDescPOD massDesc{};
    massDesc.StructSize = sizeof(massDesc);
    massDesc.Version = Kite::SDK::Version;
    massDesc.TotalMassKg = props.TotalMassKg;
    for (int k = 0; k < 3; ++k) {
        massDesc.CenterOfMassOffset[k] = props.CenterOfMass[k];
        massDesc.PrincipalInertiaDiag[k] = props.PrincipalInertia[k];
    }
    massDesc.OverrideInertia = 1u;

    const auto st = physics->RebuildDynamicCompoundBody(
        physics->User, owner, rootRef,
        subShapes.data(), static_cast<std::uint32_t>(subShapes.size()), &massDesc);
    if (st != Kite::SDK::PhysicsStatus::Ok) return false;

    if (assembly.AssemblyGroupId != 0u && physics->SetBodyAssemblyCollisionGroup) {
        physics->SetBodyAssemblyCollisionGroup(physics->User, owner, rootRef, assembly.AssemblyGroupId, 0u);
    }
    return true;
}

std::uint32_t ProcessAssemblyImpacts(const Kite::SDK::PhysicsService* physics,
                                     std::uint64_t owner,
                                     std::uint64_t sceneId,
                                     const Kite::SDK::RuntimeServices* runtime,
                                     Kite::SDK::ComponentTypeHandle assemblyHandle,
                                     Kite::SDK::ComponentTypeHandle partHandle) {
    if (!physics || !physics->DrainAssemblyImpactEvents || !runtime ||
        assemblyHandle == Kite::SDK::kInvalidComponentTypeHandle ||
        partHandle == Kite::SDK::kInvalidComponentTypeHandle) {
        return 0u;
    }
    std::array<Kite::SDK::AssemblyImpactEventPOD, 64> events{};
    std::uint32_t count = 0u;
    if (physics->DrainAssemblyImpactEvents(physics->User, owner, sceneId, events.data(),
                                           static_cast<std::uint32_t>(events.size()), &count) != Kite::SDK::PhysicsStatus::Ok ||
        count == 0u) {
        return 0u;
    }

    Kite::SDK::ComponentBucketViewPOD partView{};
    if (!runtime->GetComponentBucketView ||
        !runtime->GetComponentBucketView(runtime->User, owner, sceneId, partHandle, &partView)) {
        return 0u;
    }

    std::uint32_t shearedCount = 0u;
    auto checkSide = [&](Kite::SDK::EntityRef entity, std::uint32_t subShapeIdx, float impulse) {
        if (entity.Entity == 0u) return;
        auto* assembly = static_cast<VehicleAssemblyComponent*>(
            runtime->GetComponentByHandle(runtime->User, owner, entity, assemblyHandle));
        if (!assembly || !assembly->ImpactShearEnabled) return;
        for (std::uint32_t i = 0u; i < partView.TotalCount; ++i) {
            auto* part = static_cast<ModularPartComponent*>(partView.Instances[i]);
            if (!part || !part->IsBolted || part->IsRootPart) continue;
            if (part->AssemblyRootEntity == entity.Entity &&
                part->SubShapeIndex == subShapeIdx &&
                impulse >= part->BreakImpulseThreshold) {
                part->IsBolted = 0u;
                assembly->IsDirty = 1u;
                ++shearedCount;
                break;
            }
        }
    };

    for (std::uint32_t i = 0u; i < count; ++i) {
        checkSide(events[i].EntityA, events[i].SubShapeIndexA, events[i].NormalImpulse);
        checkSide(events[i].EntityB, events[i].SubShapeIndexB, events[i].NormalImpulse);
    }
    return shearedCount;
}

} // namespace KiteVehicle
