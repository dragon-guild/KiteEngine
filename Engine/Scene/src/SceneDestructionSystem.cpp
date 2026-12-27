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
#include <Kite/AudioComponents.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/Components.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {
namespace {

    uint32_t HashPathFNV(const std::string& s) {
        uint32_t h = 2166136261u;
        for (unsigned char c : s) {
            h ^= c;
            h *= 16777619u;
        }
        return h;
    }

    void DecomposeTRS(const glm::mat4& m, glm::vec3& pos, glm::quat& rot, glm::vec3& scale) {
        pos = glm::vec3(m[3]);
        scale.x = std::max(1e-4f, glm::length(glm::vec3(m[0])));
        scale.y = std::max(1e-4f, glm::length(glm::vec3(m[1])));
        scale.z = std::max(1e-4f, glm::length(glm::vec3(m[2])));
        glm::mat3 rm(glm::vec3(m[0]) / scale.x, glm::vec3(m[1]) / scale.y, glm::vec3(m[2]) / scale.z);
        rot = glm::normalize(glm::quat_cast(rm));
    }

    void UpdateEntityImpactAudioCounters(Scene& scene, entt::entity entity, float impulse, bool audioAllowed) {
        auto& reg = scene.GetRegistry();
        if (!reg.valid(entity) || !reg.all_of<PhysicsImpactAudioComponent>(entity)) return;
        auto& iac = reg.get<PhysicsImpactAudioComponent>(entity);
        if (!iac.Enabled) return;
        if (!audioAllowed) {
            ++iac.TotalSuppressedByCooldown;
            return;
        }
        const float norm = (iac.ReferenceImpulse > 1e-4f)
            ? std::clamp(impulse / iac.ReferenceImpulse, 0.0f, 1.0f)
            : 1.0f;
        iac.LastTriggeredVolume = std::clamp(iac.MinVolume + (iac.MaxVolume - iac.MinVolume) * norm, 0.0f, 1.0f);
        ++iac.TotalTriggeredCount;
    }

} // namespace

void SceneDestructionSystem::RegisterAsset(const std::string& pathKey,
                                           std::shared_ptr<const DestructibleMeshData> data) {
    if (!pathKey.empty() && data) {
        m_AssetCache[pathKey] = std::move(data);
    }
}

std::shared_ptr<const DestructibleMeshData> SceneDestructionSystem::ResolveAsset(const std::string& pathKey) const {
    if (pathKey.empty()) return nullptr;
    if (const auto it = m_AssetCache.find(pathKey); it != m_AssetCache.end()) {
        return it->second;
    }
    const std::filesystem::path resolved = FileSystem::ResolveAssetPath(PathFromUtf8(pathKey));
    if (resolved.empty()) return nullptr;
    const std::string text = FileSystem::ReadTextFile(resolved);
    if (text.empty()) return nullptr;
    auto data = std::make_shared<DestructibleMeshData>();
    if (!data->DeserializeAssetDSL(text)) return nullptr;
    const std::filesystem::path fracPath = resolved.parent_path() / PathFromUtf8(data->FracBinPath);
    if (!data->LoadFracBin(fracPath)) return nullptr;
    const_cast<SceneDestructionSystem*>(this)->m_AssetCache[pathKey] = data;
    return data;
}

const SceneDestructionSystem::ActiveEntityState* SceneDestructionSystem::FindActiveState(entt::entity entity) const {
    const auto it = m_ActiveEntities.find(entity);
    return (it != m_ActiveEntities.end()) ? &it->second : nullptr;
}

bool SceneDestructionSystem::TryEmitAudioBurst() {
    if (m_AudioBurstsThisFrame >= m_PoolConfig.MaxAudioBurstsPerFrame ||
        (m_ClockSec - m_LastAudioTimeSec) < m_PoolConfig.MinAudioCooldownSec) {
        ++m_TotalAudioThrottled;
        return false;
    }
    m_LastAudioTimeSec = m_ClockSec;
    ++m_AudioBurstsThisFrame;
    ++m_TotalAudioTriggers;
    return true;
}

bool SceneDestructionSystem::EnsureFractured(Scene& scene, PhysicsScene* physicsScene, entt::entity entity, bool clearDestroyedBits) {
    if (m_ActiveEntities.find(entity) != m_ActiveEntities.end()) return true;
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent, TransformComponent>(entity)) return false;

    auto& dc = reg.get<DestructibleComponent>(entity);
    const auto asset = ResolveAsset(dc.DestructibleAssetPath);
    if (!asset || asset->Chunks.empty()) return false;

    const auto& tc = reg.get<TransformComponent>(entity);
    ActiveEntityState state;
    state.Asset = asset;
    state.BaseWorldTransform = tc.WorldMatrix;
    DecomposeTRS(tc.WorldMatrix, state.BaseWorldPos, state.BaseWorldRot, state.BaseWorldScale);

    const size_t chunkCount = asset->Chunks.size();
    const size_t edgeCount = asset->Graph.GetEdgeCount();
    state.ChunkStates.assign(chunkCount, ChunkState::StaticGrounded);
    state.EdgeStrain.assign(edgeCount, 0.0f);
    state.EdgeSevered.assign(edgeCount, 0u);

    // Pre-reserve scratch capacities once so subsequent BFS/detachment causes ZERO steady-state heap allocs
    if (m_BfsQueue.capacity() < chunkCount) m_BfsQueue.reserve(chunkCount);
    if (m_BfsVisited.capacity() < chunkCount) m_BfsVisited.reserve(chunkCount);
    if (m_GroundedMask.capacity() < chunkCount) m_GroundedMask.reserve(chunkCount);
    if (m_IslandScratch.capacity() < chunkCount) m_IslandScratch.reserve(chunkCount);
    if (m_ClusterScratch.capacity() < chunkCount) m_ClusterScratch.reserve(chunkCount);

    // Swap out intact static physics body lazily on first qualifying impact
    if (physicsScene && reg.all_of<RigidBody3D>(entity)) {
        auto& rb = reg.get<RigidBody3D>(entity);
        if (rb.RuntimeBodyID.IsValid()) {
            physicsScene->DestroyBody(rb.RuntimeBodyID);
            rb.RuntimeBodyID = {};
        }
    }

    // Intact mesh hiding is driven directly by dc.IsFractured == true in SceneExtraction.
    state.HidOriginalMesh = true;

    dc.IsFractured = true;
    if (clearDestroyedBits) {
        dc.DestroyedChunkBits.assign((chunkCount + 63u) / 64u, 0ull);
    } else if (dc.DestroyedChunkBits.size() < (chunkCount + 63u) / 64u) {
        dc.DestroyedChunkBits.resize((chunkCount + 63u) / 64u, 0ull);
    }
    dc.RuntimeIntactRatio = 1.0f;

    m_ActiveEntities.emplace(entity, std::move(state));
    return true;
}

void SceneDestructionSystem::UpdateIntactRatio(Scene& scene, entt::entity entity, const ActiveEntityState& state) {
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent>(entity) || state.ChunkStates.empty()) return;
    auto& dc = reg.get<DestructibleComponent>(entity);
    size_t grounded = 0u;
    for (size_t i = 0; i < state.ChunkStates.size(); ++i) {
        if (state.ChunkStates[i] == ChunkState::StaticGrounded) ++grounded;
        else dc.MarkChunkDestroyed(static_cast<uint32_t>(i), true);
    }
    dc.RuntimeIntactRatio = static_cast<float>(grounded) / static_cast<float>(state.ChunkStates.size());
}

void SceneDestructionSystem::RunConnectivityBFSAndDetach(Scene& scene,
                                                         PhysicsScene* physicsScene,
                                                         entt::entity entity,
                                                         ActiveEntityState& state,
                                                         const glm::vec3& blastCenter,
                                                         const glm::vec3& blastDir,
                                                         float impulse) {
    const auto& asset = *state.Asset;
    const uint32_t n = static_cast<uint32_t>(asset.Chunks.size());
    const auto& g = asset.Graph;

    // Step 1: Zero-alloc BFS seeded from all intact StaticGrounded Anchor chunks
    m_GroundedMask.assign(n, 0u);
    m_BfsQueue.clear();
    for (uint32_t i = 0; i < n; ++i) {
        if (state.ChunkStates[i] == ChunkState::StaticGrounded && asset.Chunks[i].IsAnchor != 0u) {
            m_GroundedMask[i] = 1u;
            m_BfsQueue.push_back(i);
        }
    }

    size_t head = 0u;
    while (head < m_BfsQueue.size()) {
        const uint32_t u = m_BfsQueue[head++];
        for (uint32_t ei = g.RowOffsets[u]; ei < g.RowOffsets[u + 1u]; ++ei) {
            if (state.EdgeSevered[ei] != 0u) continue;
            const uint32_t v = g.Neighbors[ei];
            if (v < n && state.ChunkStates[v] == ChunkState::StaticGrounded && m_GroundedMask[v] == 0u) {
                m_GroundedMask[v] = 1u;
                m_BfsQueue.push_back(v);
            }
        }
    }

    // Step 2: Find disconnected floating islands -> detach as 1-3 dynamic compound clusters
    m_BfsVisited.assign(n, 0u);
    uint32_t detachedTotal = 0u;
    for (uint32_t i = 0; i < n; ++i) {
        if (state.ChunkStates[i] != ChunkState::StaticGrounded || m_GroundedMask[i] != 0u || m_BfsVisited[i] != 0u) {
            continue;
        }
        m_IslandScratch.clear();
        m_BfsQueue.clear();
        m_BfsVisited[i] = 1u;
        m_BfsQueue.push_back(i);
        size_t qh = 0u;
        while (qh < m_BfsQueue.size()) {
            const uint32_t u = m_BfsQueue[qh++];
            m_IslandScratch.push_back(u);
            state.ChunkStates[u] = ChunkState::DetachedDynamic;
            for (uint32_t ei = g.RowOffsets[u]; ei < g.RowOffsets[u + 1u]; ++ei) {
                if (state.EdgeSevered[ei] != 0u) continue;
                const uint32_t v = g.Neighbors[ei];
                if (v < n && state.ChunkStates[v] == ChunkState::StaticGrounded &&
                    m_GroundedMask[v] == 0u && m_BfsVisited[v] == 0u) {
                    m_BfsVisited[v] = 1u;
                    m_BfsQueue.push_back(v);
                }
            }
        }
        detachedTotal += static_cast<uint32_t>(m_IslandScratch.size());

        // Split large floating islands into up to 3 macro compound clusters
        const size_t islandSize = m_IslandScratch.size();
        const size_t numClusters = (islandSize <= 3u) ? islandSize : 3u;
        const size_t perCluster = (islandSize + numClusters - 1u) / numClusters;
        for (size_t ci = 0; ci < islandSize; ci += perCluster) {
            m_ClusterScratch.clear();
            const size_t end = std::min(ci + perCluster, islandSize);
            for (size_t k = ci; k < end; ++k) m_ClusterScratch.push_back(m_IslandScratch[k]);
            SpawnClusterBody(physicsScene, entity, state, m_ClusterScratch,
                             m_ClusterScratch.size() > 1u, blastCenter, blastDir, impulse, glm::vec3(0.0f));
        }
    }

    m_LastImpactDetachedCount = detachedTotal;
    if (detachedTotal > 0u) {
        RebuildStaticGroundedBody(physicsScene, entity, state);
        UpdateIntactRatio(scene, entity, state);
    }
}

bool SceneDestructionSystem::ApplyPointDamage(Scene& scene,
                                              PhysicsScene* physicsScene,
                                              entt::entity entity,
                                              const glm::vec3& worldPoint,
                                              const glm::vec3& worldDir,
                                              float damage,
                                              float impulse) {
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent>(entity)) return false;
    auto& dc = reg.get<DestructibleComponent>(entity);
    const float scaledDamage = damage * dc.DamageScale;
    if (scaledDamage < dc.ThresholdL0 && m_ActiveEntities.find(entity) == m_ActiveEntities.end()) {
        return false; // Zero undamaged overhead below L0 threshold
    }
    if (!EnsureFractured(scene, physicsScene, entity, false)) return false;

    auto& state = m_ActiveEntities[entity];
    const auto& asset = *state.Asset;
    const auto& g = asset.Graph;
    const glm::vec3 localPt = glm::vec3(glm::inverse(state.BaseWorldTransform) * glm::vec4(worldPoint, 1.0f));

    // Find closest chunk to impact point and apply strain to its incident graph edges + blast radius
    uint32_t closest = 0u;
    float bestDist = 1e30f;
    for (uint32_t i = 0; i < static_cast<uint32_t>(asset.Chunks.size()); ++i) {
        if (state.ChunkStates[i] != ChunkState::StaticGrounded) continue;
        const float d = glm::length(asset.Chunks[i].Centroid - localPt);
        if (d < bestDist) { bestDist = d; closest = i; }
    }

    bool severedAny = false;
    for (uint32_t ei = g.RowOffsets[closest]; ei < g.RowOffsets[closest + 1u]; ++ei) {
        state.EdgeStrain[ei] += scaledDamage;
        if (state.EdgeStrain[ei] >= g.EdgeWeights[ei] && state.EdgeSevered[ei] == 0u) {
            state.EdgeSevered[ei] = 1u;
            const uint32_t nbr = g.Neighbors[ei];
            for (uint32_t ej = g.RowOffsets[nbr]; ej < g.RowOffsets[nbr + 1u]; ++ej) {
                if (g.Neighbors[ej] == closest) state.EdgeSevered[ej] = 1u;
            }
            severedAny = true;
        }
    }

    if (severedAny || scaledDamage >= dc.ThresholdL0) {
        // Ensure direct-hit non-anchor chunk always detaches when hit exceeds L0 threshold
        if (asset.Chunks[closest].IsAnchor == 0u && state.ChunkStates[closest] == ChunkState::StaticGrounded) {
            for (uint32_t ei = g.RowOffsets[closest]; ei < g.RowOffsets[closest + 1u]; ++ei) {
                state.EdgeSevered[ei] = 1u;
                const uint32_t nbr = g.Neighbors[ei];
                for (uint32_t ej = g.RowOffsets[nbr]; ej < g.RowOffsets[nbr + 1u]; ++ej) {
                    if (g.Neighbors[ej] == closest) state.EdgeSevered[ej] = 1u;
                }
            }
        }
        RunConnectivityBFSAndDetach(scene, physicsScene, entity, state, worldPoint, worldDir, impulse);
        const bool audioOk = TryEmitAudioBurst();
        if (dc.SpawnDebrisFX && m_LastImpactDetachedCount > 0u) {
            UpdateEntityImpactAudioCounters(scene, entity, impulse, audioOk);
            if (m_ImpactCallback) {
                m_ImpactCallback(DestructionImpactEvent{
                    entity, worldPoint, worldDir, scaledDamage, impulse,
                    m_LastImpactDetachedCount,
                    std::min<uint32_t>(150u, 50u + m_LastImpactDetachedCount * 8u),
                    audioOk, true
                });
            }
        }
        return true;
    }
    return false;
}

uint32_t SceneDestructionSystem::ApplyRadialDamage(Scene& scene,
                                                   PhysicsScene* physicsScene,
                                                   const glm::vec3& worldCenter,
                                                   float radius,
                                                   float damage,
                                                   float impulse,
                                                   float falloff) {
    uint32_t totalDetached = 0u;
    const float safeR = std::max(0.05f, radius);
    auto view = scene.GetRegistry().view<DestructibleComponent, TransformComponent>();

    // Collect candidates first to keep EnTT view safe
    std::vector<entt::entity> candidates;
    for (auto e : view) {
        const auto& dc = view.get<DestructibleComponent>(e);
        if (dc.DestructibleAssetPath.empty()) continue;
        const auto& tc = view.get<TransformComponent>(e);
        const glm::vec3 pos = glm::vec3(tc.WorldMatrix[3]);
        if (glm::length(pos - worldCenter) <= safeR + 12.0f) {
            candidates.push_back(e);
        }
    }

    for (const entt::entity e : candidates) {
        auto& dc = scene.GetRegistry().get<DestructibleComponent>(e);
        const float scaledDmg = damage * dc.DamageScale;
        if (scaledDmg < dc.ThresholdL0 && m_ActiveEntities.find(e) == m_ActiveEntities.end()) continue;
        const auto asset = ResolveAsset(dc.DestructibleAssetPath);
        if (!asset) continue;

        const auto& tc = scene.GetRegistry().get<TransformComponent>(e);
        const glm::vec3 localCenter = glm::vec3(glm::inverse(tc.WorldMatrix) * glm::vec4(worldCenter, 1.0f));

        // Quick bounds check so intact walls outside blast radius incur zero swap cost!
        const glm::vec3 clamped = glm::clamp(localCenter, asset->BoundsMin, asset->BoundsMax);
        const float boxDist = glm::length(clamped - localCenter);
        if (boxDist > safeR) continue;

        if (!EnsureFractured(scene, physicsScene, e)) continue;
        auto& state = m_ActiveEntities[e];
        const auto& g = asset->Graph;
        const uint32_t n = static_cast<uint32_t>(asset->Chunks.size());

        bool anyEdgeHit = false;
        for (uint32_t i = 0; i < n; ++i) {
            if (state.ChunkStates[i] != ChunkState::StaticGrounded) continue;
            const float dist = glm::length(asset->Chunks[i].Centroid - localCenter);
            if (dist > safeR) continue;
            const float atten = std::pow(std::clamp(1.0f - (dist / safeR), 0.0f, 1.0f), std::max(0.1f, falloff));
            const float chunkDmg = scaledDmg * atten;
            for (uint32_t ei = g.RowOffsets[i]; ei < g.RowOffsets[i + 1u]; ++ei) {
                state.EdgeStrain[ei] += chunkDmg;
                if (state.EdgeStrain[ei] >= g.EdgeWeights[ei] && state.EdgeSevered[ei] == 0u) {
                    state.EdgeSevered[ei] = 1u;
                    const uint32_t nbr = g.Neighbors[ei];
                    for (uint32_t ej = g.RowOffsets[nbr]; ej < g.RowOffsets[nbr + 1u]; ++ej) {
                        if (g.Neighbors[ej] == i) state.EdgeSevered[ej] = 1u;
                    }
                    anyEdgeHit = true;
                }
            }
            if (chunkDmg >= dc.ThresholdL0 && asset->Chunks[i].IsAnchor == 0u) {
                for (uint32_t ei = g.RowOffsets[i]; ei < g.RowOffsets[i + 1u]; ++ei) {
                    state.EdgeSevered[ei] = 1u;
                    const uint32_t nbr = g.Neighbors[ei];
                    for (uint32_t ej = g.RowOffsets[nbr]; ej < g.RowOffsets[nbr + 1u]; ++ej) {
                        if (g.Neighbors[ej] == i) state.EdgeSevered[ej] = 1u;
                    }
                }
                anyEdgeHit = true;
            }
        }

        if (anyEdgeHit) {
            RunConnectivityBFSAndDetach(scene, physicsScene, e, state, worldCenter, glm::vec3(0.0f, 1.0f, 0.0f), impulse);
            totalDetached += m_LastImpactDetachedCount;
            const bool audioOk = TryEmitAudioBurst();
            if (dc.SpawnDebrisFX && m_LastImpactDetachedCount > 0u) {
                UpdateEntityImpactAudioCounters(scene, e, impulse, audioOk);
                if (m_ImpactCallback) {
                    m_ImpactCallback(DestructionImpactEvent{
                        e, worldCenter, glm::vec3(0.0f, 1.0f, 0.0f), scaledDmg, impulse,
                        m_LastImpactDetachedCount,
                        std::min<uint32_t>(150u, 50u + m_LastImpactDetachedCount * 8u),
                        audioOk, true
                    });
                }
            }
        }
    }
    return totalDetached;
}

bool SceneDestructionSystem::ResetDestructible(Scene& scene, PhysicsScene* physicsScene, entt::entity entity) {
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent>(entity)) return false;

    TeardownEntity(entity, physicsScene);
    auto& dc = reg.get<DestructibleComponent>(entity);
    dc.IsFractured = false;
    dc.RuntimeIntactRatio = 1.0f;
    dc.ClearDestroyedBits();
    return true;
}

bool SceneDestructionSystem::ApplyDestroyedChunkMask(Scene& scene, PhysicsScene* physicsScene, entt::entity entity) {
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent>(entity)) return false;
    const auto& dc = reg.get<DestructibleComponent>(entity);
    if (dc.DestroyedChunkBits.empty()) return false;
    bool anyDestroyed = false;
    for (uint64_t w : dc.DestroyedChunkBits) if (w != 0ull) { anyDestroyed = true; break; }
    if (!anyDestroyed) return false;
    if (!EnsureFractured(scene, physicsScene, entity, false)) return false;

    auto& state = m_ActiveEntities[entity];
    const auto& dcRef = reg.get<DestructibleComponent>(entity);
    for (uint32_t i = 0; i < static_cast<uint32_t>(state.ChunkStates.size()); ++i) {
        if (dcRef.IsChunkDestroyed(i)) {
            state.ChunkStates[i] = ChunkState::Removed;
        }
    }
    RebuildStaticGroundedBody(physicsScene, entity, state);
    UpdateIntactRatio(scene, entity, state);
    return true;
}

void SceneDestructionSystem::TeardownEntity(entt::entity entity, PhysicsScene* physicsScene) {
    for (size_t i = m_DynamicBodies.size(); i > 0u; --i) {
        if (m_DynamicBodies[i - 1u].Owner == entity) {
            DestroyDynamicBodyAt(i - 1u, physicsScene);
        }
    }
    if (const auto it = m_ActiveEntities.find(entity); it != m_ActiveEntities.end()) {
        if (physicsScene && it->second.StaticBody.IsValid()) {
            physicsScene->DestroyBody(it->second.StaticBody);
        }
        m_ActiveEntities.erase(it);
    }
}

void SceneDestructionSystem::Clear(PhysicsScene* physicsScene) {
    for (size_t i = m_DynamicBodies.size(); i > 0u; --i) {
        DestroyDynamicBodyAt(i - 1u, physicsScene);
    }
    for (auto& [e, st] : m_ActiveEntities) {
        if (physicsScene && st.StaticBody.IsValid()) {
            physicsScene->DestroyBody(st.StaticBody);
        }
    }
    m_ActiveEntities.clear();
    m_LastImpactDetachedCount = 0u;
    m_AudioBurstsThisFrame = 0u;
}

void SceneDestructionSystem::CollectActiveChunkDraws(std::vector<DestructibleChunkDrawInstance>& outDraws,
                                                     PhysicsScene* physicsScene) const {
    for (const auto& [e, st] : m_ActiveEntities) {
        if (!st.Asset) continue;
        const uint32_t extHash = HashPathFNV(st.Asset->ExteriorMaterialPath);
        const uint32_t intHash = HashPathFNV(st.Asset->InteriorMaterialPath);
        for (uint32_t i = 0; i < static_cast<uint32_t>(st.ChunkStates.size()); ++i) {
            if (st.ChunkStates[i] != ChunkState::StaticGrounded) continue;
            const auto& c = st.Asset->Chunks[i];
            const glm::mat4 world = st.BaseWorldTransform * glm::translate(glm::mat4(1.0f), c.Centroid);
            outDraws.push_back({ st.Asset.get(), i, world, 1.0f, extHash, intHash });
        }
    }

    for (const auto& db : m_DynamicBodies) {
        const auto it = m_ActiveEntities.find(db.Owner);
        if (it == m_ActiveEntities.end() || !it->second.Asset) continue;
        const auto& st = it->second;
        const uint32_t extHash = HashPathFNV(st.Asset->ExteriorMaterialPath);
        const uint32_t intHash = HashPathFNV(st.Asset->InteriorMaterialPath);

        const float remain = db.LifetimeSec - db.AgeSec;
        const float fade = (db.FadeOutSec > 1e-4f) ? std::clamp(remain / db.FadeOutSec, 0.0f, 1.0f) : 1.0f;

        glm::vec3 bPos = db.SpawnPosition;
        glm::quat bRot = db.SpawnRotation;
        if (physicsScene && db.Body.IsValid() && physicsScene->IsBodyAlive(db.Body)) {
            bPos = physicsScene->GetBodyPosition(db.Body);
            bRot = physicsScene->GetBodyRotation(db.Body);
        }
        const glm::mat4 bodyWorld = glm::translate(glm::mat4(1.0f), bPos) *
                                    glm::mat4_cast(bRot) *
                                    glm::scale(glm::mat4(1.0f), st.BaseWorldScale * fade);
        for (const uint32_t ci : db.ChunkIndices) {
            if (ci >= st.Asset->Chunks.size()) continue;
            const glm::vec3 localOffset = st.Asset->Chunks[ci].Centroid -
                                          glm::vec3(glm::inverse(st.BaseWorldTransform) * glm::vec4(db.SpawnPosition, 1.0f));
            outDraws.push_back({ st.Asset.get(), ci, bodyWorld * glm::translate(glm::mat4(1.0f), localOffset), fade, extHash, intHash });
        }
    }
}

void SceneDestructionSystem::DrawConnectivityDebug(PhysicsScene& physicsScene, entt::entity filterEntity) const {
    for (const auto& [e, st] : m_ActiveEntities) {
        if (filterEntity != entt::null && e != filterEntity) continue;
        if (!st.Asset) continue;
        const auto& chunks = st.Asset->Chunks;
        const auto& g = st.Asset->Graph;
        for (uint32_t i = 0; i < static_cast<uint32_t>(chunks.size()); ++i) {
            if (st.ChunkStates[i] != ChunkState::StaticGrounded) continue;
            const glm::vec3 pi = glm::vec3(st.BaseWorldTransform * glm::vec4(chunks[i].Centroid, 1.0f));
            if (chunks[i].IsAnchor != 0u) {
                physicsScene.DrawDebugBox(pi, glm::vec3(0.08f), glm::quat(1, 0, 0, 0), {0.15f, 0.45f, 1.0f, 1.0f});
            }
            for (uint32_t ei = g.RowOffsets[i]; ei < g.RowOffsets[i + 1u]; ++ei) {
                const uint32_t j = g.Neighbors[ei];
                if (j <= i || st.ChunkStates[j] != ChunkState::StaticGrounded) continue;
                const glm::vec3 pj = glm::vec3(st.BaseWorldTransform * glm::vec4(chunks[j].Centroid, 1.0f));
                glm::vec4 col{0.2f, 0.9f, 0.25f, 1.0f}; // intact green
                if (st.EdgeSevered[ei] != 0u) col = {0.95f, 0.15f, 0.15f, 1.0f};
                else if (st.EdgeStrain[ei] > 0.0f) col = {1.0f, 0.7f, 0.1f, 1.0f};
                physicsScene.DrawDebugLine(pi, pj, col);
            }
        }
    }
}

    void UpdateEntityImpactAudioCounters(Scene& scene, entt::entity entity, float impulse, bool audioAllowed) {
        auto& reg = scene.GetRegistry();
        if (!reg.valid(entity) || !reg.all_of<PhysicsImpactAudioComponent>(entity)) return;
        auto& iac = reg.get<PhysicsImpactAudioComponent>(entity);
        if (!iac.Enabled) return;
        if (!audioAllowed) {
            ++iac.TotalSuppressedByCooldown;
            return;
        }
        const float norm = (iac.ReferenceImpulse > 1e-4f)
            ? std::clamp(impulse / iac.ReferenceImpulse, 0.0f, 1.0f)
            : 1.0f;
        iac.LastTriggeredVolume = std::clamp(iac.MinVolume + (iac.MaxVolume - iac.MinVolume) * norm, 0.0f, 1.0f);
        ++iac.TotalTriggeredCount;
    }

} // namespace Kite
