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

#include <Kite/SceneDestructionSystem.hpp>
#include <Kite/DecalComponents.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {

void SceneDestructionSystem::DestroyDynamicBodyAt(size_t index, PhysicsScene* physicsScene) {
    if (index >= m_DynamicBodies.size()) return;
    if (physicsScene && m_DynamicBodies[index].Body.IsValid()) {
        physicsScene->DestroyBody(m_DynamicBodies[index].Body);
    }
    const auto ownerIt = m_ActiveEntities.find(m_DynamicBodies[index].Owner);
    if (ownerIt != m_ActiveEntities.end()) {
        for (const uint32_t ci : m_DynamicBodies[index].ChunkIndices) {
            if (ci < ownerIt->second.ChunkStates.size()) {
                ownerIt->second.ChunkStates[ci] = ChunkState::Removed;
            }
        }
    }
    m_DynamicBodies.erase(m_DynamicBodies.begin() + static_cast<std::ptrdiff_t>(index));
}

void SceneDestructionSystem::EnforceDebrisPoolCap(PhysicsScene* physicsScene) {
    const uint32_t cap = std::max(1u, m_PoolConfig.MaxActiveDebrisBodies);
    while (m_DynamicBodies.size() > cap) {
        // FIFO eviction preferring oldest sleeping body first
        size_t evictIdx = 0u;
        for (size_t i = 0; i < m_DynamicBodies.size(); ++i) {
            if (physicsScene && m_DynamicBodies[i].Body.IsValid() &&
                glm::length(physicsScene->GetLinearVelocity(m_DynamicBodies[i].Body)) < 0.05f) {
                evictIdx = i;
                break;
            }
        }
        DestroyDynamicBodyAt(evictIdx, physicsScene);
        ++m_TotalRecycledBodies;
    }
}

void SceneDestructionSystem::RebuildStaticGroundedBody(PhysicsScene* physicsScene,
                                                       entt::entity entity,
                                                       ActiveEntityState& state) {
    if (!physicsScene || !state.Asset) return;
    if (state.StaticBody.IsValid()) {
        physicsScene->DestroyBody(state.StaticBody);
        state.StaticBody = {};
    }

    BodyDesc desc{};
    desc.Position = state.BaseWorldPos;
    desc.Rotation = state.BaseWorldRot;
    desc.IsDynamic = false;
    desc.IsKinematic = false;
    desc.IsDebris = false;
    desc.UserData = static_cast<uint64_t>(entity);

    for (uint32_t i = 0; i < static_cast<uint32_t>(state.Asset->Chunks.size()); ++i) {
        if (state.ChunkStates[i] != ChunkState::StaticGrounded) continue;
        const auto& c = state.Asset->Chunks[i];
        CompoundSubShapeDesc sub{};
        sub.Shape.Offset = c.Centroid * state.BaseWorldScale;
        if (c.CookedHullBlobSize > 0u &&
            static_cast<size_t>(c.CookedHullBlobOffset) + static_cast<size_t>(c.CookedHullBlobSize) <= state.Asset->CookedHullBlobs.size()) {
            sub.Shape.Kind = PhysicsShapeKind::ConvexHull;
            sub.Shape.Scale = state.BaseWorldScale;
            sub.CookedShapeBytes = std::span<const u8>(
                state.Asset->CookedHullBlobs.data() + c.CookedHullBlobOffset,
                c.CookedHullBlobSize);
        } else {
            const glm::vec3 halfExt = glm::max((c.BoundsMax - c.BoundsMin) * 0.5f * state.BaseWorldScale, glm::vec3(0.02f));
            sub.Shape.Kind = PhysicsShapeKind::Box;
            sub.Shape.HalfExtent = halfExt;
        }
        sub.SubShapeUserData = i;
        desc.CompoundSubShapes.push_back(sub);
    }
    if (desc.CompoundSubShapes.empty()) return;
    state.StaticBody = physicsScene->CreateBody(desc);
}

void SceneDestructionSystem::SpawnClusterBody(PhysicsScene* physicsScene,
                                              entt::entity entity,
                                              ActiveEntityState& state,
                                              const std::vector<uint32_t>& chunks,
                                              bool isMacroCluster,
                                              const glm::vec3& blastCenter,
                                              const glm::vec3& blastDir,
                                              float impulse,
                                              const glm::vec3& inheritVel) {
    if (chunks.empty() || !state.Asset) return;

    // Compute mass-weighted world centroid of the cluster
    float totalMass = 0.0f;
    glm::vec3 localSum(0.0f);
    for (const uint32_t ci : chunks) {
        const auto& c = state.Asset->Chunks[ci];
        localSum += c.Centroid * c.Mass;
        totalMass += c.Mass;
    }
    const glm::vec3 localCenter = (totalMass > 1e-4f) ? (localSum / totalMass) : state.Asset->Chunks[chunks[0]].Centroid;
    const glm::vec3 worldCenter = glm::vec3(state.BaseWorldTransform * glm::vec4(localCenter, 1.0f));

    DynamicBodyEntry entry;
    entry.Owner = entity;
    entry.ChunkIndices = chunks;
    entry.IsMacroCluster = isMacroCluster;
    entry.LifetimeSec = m_PoolConfig.MaxDebrisLifetimeSec;
    entry.FadeOutSec = m_PoolConfig.DebrisFadeOutSec;
    entry.SpawnPosition = worldCenter;
    entry.SpawnRotation = state.BaseWorldRot;
    entry.LastVelocity = inheritVel;

    if (physicsScene) {
        BodyDesc desc{};
        desc.Position = worldCenter;
        desc.Rotation = state.BaseWorldRot;
        desc.IsDynamic = true;
        desc.IsDebris = true;        // Routes strictly to M29D DEBRIS broadphase layer!
        desc.AllowSleeping = true;
        desc.Mass = std::max(0.5f, totalMass);
        desc.LinearDamping = 0.15f;
        desc.AngularDamping = 0.25f;
        desc.UserData = static_cast<uint64_t>(entity);

        for (const uint32_t ci : chunks) {
            const auto& c = state.Asset->Chunks[ci];
            CompoundSubShapeDesc sub{};
            sub.Shape.Offset = (c.Centroid - localCenter) * state.BaseWorldScale;
            if (c.CookedHullBlobSize > 0u &&
                static_cast<size_t>(c.CookedHullBlobOffset) + static_cast<size_t>(c.CookedHullBlobSize) <= state.Asset->CookedHullBlobs.size()) {
                sub.Shape.Kind = PhysicsShapeKind::ConvexHull;
                sub.Shape.Scale = state.BaseWorldScale;
                sub.CookedShapeBytes = std::span<const u8>(
                    state.Asset->CookedHullBlobs.data() + c.CookedHullBlobOffset,
                    c.CookedHullBlobSize);
            } else {
                const glm::vec3 halfExt = glm::max((c.BoundsMax - c.BoundsMin) * 0.5f * state.BaseWorldScale, glm::vec3(0.02f));
                sub.Shape.Kind = PhysicsShapeKind::Box;
                sub.Shape.HalfExtent = halfExt;
            }
            sub.SubShapeUserData = ci;
            desc.CompoundSubShapes.push_back(sub);
        }

        entry.Body = physicsScene->CreateBody(desc);
        if (entry.Body.IsValid()) {
            if (glm::length(inheritVel) > 1e-3f) {
                physicsScene->SetLinearVelocity(entry.Body, inheritVel);
            }
            if (impulse > 1e-3f) {
                glm::vec3 pushDir = worldCenter - blastCenter;
                if (glm::length(pushDir) < 1e-3f) pushDir = blastDir;
                if (glm::length(pushDir) < 1e-3f) pushDir = {0.0f, 0.0f, 1.0f};
                pushDir = glm::normalize(pushDir);
                const float deltaV = std::clamp(impulse * 0.35f, 2.0f, 12.0f);
                const glm::vec3 impulsePos = worldCenter + glm::vec3(0.0f, 0.12f, 0.0f);
                physicsScene->AddImpulseAtPosition(entry.Body, pushDir * (deltaV * desc.Mass), impulsePos);
            }
        }
    }

    if (isMacroCluster) ++m_TotalMacroClustersSpawned;
    m_DynamicBodies.push_back(std::move(entry));
    EnforceDebrisPoolCap(physicsScene);
}

void SceneDestructionSystem::Step(Scene& scene, PhysicsScene* physicsScene, float dt) {
    m_ClockSec += std::max(0.0f, dt);
    m_AudioBurstsThisFrame = 0u;
    auto& reg = scene.GetRegistry();

    // Cool down molten laser-cut scorch decals toward charred soot over 2.5s
    for (auto& se : m_ScorchDecals) {
        if (!se.IsMolten || !reg.valid(se.Entity) || !reg.all_of<DecalVolumeComponent>(se.Entity)) continue;
        se.HeatAgeSec += dt;
        const float coolT = std::clamp(se.HeatAgeSec / 2.5f, 0.0f, 1.0f);
        auto& dv = reg.get<DecalVolumeComponent>(se.Entity);
        dv.TintColor = glm::mix(glm::vec4(2.4f, 0.55f, 0.08f, 0.92f),
                                glm::vec4(0.08f, 0.07f, 0.07f, 0.85f),
                                coolT);
        if (coolT >= 1.0f) se.IsMolten = false;
    }

    if (m_DynamicBodies.empty()) return;

    m_SubFractureScratch.clear();
    uint32_t trailingCount = 0u;

    for (size_t i = m_DynamicBodies.size(); i > 0u; --i) {
        const size_t idx = i - 1u;
        auto& db = m_DynamicBodies[idx];
        db.AgeSec += dt;

        // Monitor secondary high-impulse contact delta (L1 -> L2) and emit trailing dust on fast debris
        if (physicsScene && db.Body.IsValid() && physicsScene->IsBodyAlive(db.Body)) {
            const glm::vec3 curVel = physicsScene->GetLinearVelocity(db.Body);
            const float speed = glm::length(curVel);
            const float deltaV = glm::length(curVel - db.LastVelocity);
            db.LastVelocity = curVel;

            if (trailingCount < m_PoolConfig.MaxTrailingDebrisBodies &&
                db.AgeSec < 3.5f && speed >= m_PoolConfig.TrailDustMinSpeed) {
                ++trailingCount;
                db.TrailDustAccumSec += dt;
                if (db.TrailDustAccumSec >= 0.065f) {
                    db.TrailDustAccumSec = 0.0f;
                    const glm::vec3 bPos = physicsScene->GetBodyPosition(db.Body);
                    scene.GetVFXSystem().TriggerDestructionTrailDust(bPos, curVel / speed, physicsScene);
                    ++m_TotalTrailDustBursts;
                }
            }

            if (db.IsMacroCluster && db.ChunkIndices.size() > 1u &&
                reg.valid(db.Owner) && reg.all_of<DestructibleComponent>(db.Owner)) {
                const auto& dc = reg.get<DestructibleComponent>(db.Owner);
                if (dc.EnableSecondarySubFracture && deltaV * 8.0f >= dc.ThresholdL1) {
                    m_SubFractureScratch.push_back(idx);
                    continue;
                }
            }
        }

        if (db.AgeSec >= db.LifetimeSec) {
            DestroyDynamicBodyAt(idx, physicsScene);
            ++m_TotalRecycledBodies;
        }
    }

    // Perform deferred L1 -> L2 sub-fractures safely outside loop
    std::sort(m_SubFractureScratch.begin(), m_SubFractureScratch.end(), std::greater<size_t>());
    for (const size_t idx : m_SubFractureScratch) {
        if (idx >= m_DynamicBodies.size()) continue;
        const entt::entity owner = m_DynamicBodies[idx].Owner;
        const glm::vec3 inheritVel = m_DynamicBodies[idx].LastVelocity;
        const auto chunks = m_DynamicBodies[idx].ChunkIndices;
        glm::vec3 hitPos = m_DynamicBodies[idx].SpawnPosition;
        if (physicsScene && m_DynamicBodies[idx].Body.IsValid()) {
            hitPos = physicsScene->GetBodyPosition(m_DynamicBodies[idx].Body);
        }
        DestroyDynamicBodyAt(idx, physicsScene);
        if (auto it = m_ActiveEntities.find(owner); it != m_ActiveEntities.end()) {
            for (const uint32_t ci : chunks) {
                it->second.ChunkStates[ci] = ChunkState::DetachedDynamic;
                SpawnClusterBody(physicsScene, owner, it->second, {ci}, false, hitPos, {0.0f, 1.0f, 0.0f}, 2.0f, inheritVel);
            }
            ++m_TotalSubFractures;
            m_TotalVfxChipsSpawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                hitPos, glm::vec3(0.0f, 1.0f, 0.0f), 6.0f, 16u, physicsScene);
        }
    }
}

} // namespace Kite
