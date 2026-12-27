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
#include <Kite/DecalComponents.hpp>
#include <Kite/DestructibleComponent.hpp>
#include <Kite/Components.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>
#include <Kite/PhysicsComponents.hpp>
#include <Kite/PhysicsScene.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneVFXSystem.hpp>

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

void SceneDestructionSystem::InvalidateAssetCache(const std::string& pathKey) {
    if (pathKey.empty()) {
        m_AssetCache.clear();
        m_PreviewStates.clear();
    } else {
        m_AssetCache.erase(pathKey);
    }
}

glm::mat4 SceneDestructionSystem::ComputeAssetBaseTransform(const entt::registry& reg,
                                                            entt::entity entity,
                                                            const glm::mat4& entityWorldMatrix,
                                                            const DestructibleMeshData& asset) {
    if (reg.valid(entity) && reg.all_of<MeshInstance3D>(entity)) {
        const auto& mc = reg.get<MeshInstance3D>(entity);
        if (mc.AssetPath == "builtin://cube") {
            const glm::vec3 assetSize = glm::max(asset.BoundsMax - asset.BoundsMin, glm::vec3(1e-4f));
            const glm::vec3 assetCenter = 0.5f * (asset.BoundsMin + asset.BoundsMax);
            const glm::mat4 fit = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f) / assetSize) *
                                  glm::translate(glm::mat4(1.0f), -assetCenter);
            return entityWorldMatrix * fit;
        }
    }
    return entityWorldMatrix;
}

std::shared_ptr<const DestructibleMeshData> SceneDestructionSystem::ResolveAsset(const std::string& pathKey) const {
    if (pathKey.empty()) return nullptr;
    if (const auto it = m_AssetCache.find(pathKey); it != m_AssetCache.end()) {
        return it->second;
    }

    const std::filesystem::path logicalPath = PathFromUtf8(pathKey);
    std::string text;
    std::filesystem::path fracPath;

    if (FileSystem::IsStrictPackageMode()) {
        text = FileSystem::ReadTextFile(logicalPath);
    } else {
        const std::filesystem::path resolved = FileSystem::ResolveAssetPath(logicalPath);
        if (!resolved.empty()) {
            text = FileSystem::ReadTextFile(resolved);
            fracPath = resolved.parent_path();
        }
        if (text.empty()) {
            text = FileSystem::ReadTextFile(logicalPath);
            fracPath = logicalPath.parent_path();
        }
    }
    if (text.empty()) return nullptr;

    auto data = std::make_shared<DestructibleMeshData>();
    if (!data->DeserializeAssetDSL(text)) return nullptr;
    if (data->FracBinPath.empty()) return nullptr;

    const std::filesystem::path fracRel = FileSystem::IsStrictPackageMode()
        ? (logicalPath.parent_path() / PathFromUtf8(data->FracBinPath)).lexically_normal()
        : (fracPath / PathFromUtf8(data->FracBinPath)).lexically_normal();

    bool loaded = false;
    if (FileSystem::IsStrictPackageMode()) {
        const auto bytes = FileSystem::ReadBinaryFile(fracRel);
        if (!bytes.empty()) {
            loaded = data->DeserializeFracBinFromBytes(bytes.data(), bytes.size());
        }
    } else {
        loaded = data->LoadFracBin(fracRel);
        if (!loaded) {
            const auto bytes = FileSystem::ReadBinaryFile((logicalPath.parent_path() / PathFromUtf8(data->FracBinPath)).lexically_normal());
            if (!bytes.empty()) {
                loaded = data->DeserializeFracBinFromBytes(bytes.data(), bytes.size());
            }
        }
    }
    if (!loaded) return nullptr;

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

    m_BoundScene = &scene;
    const auto& tc = reg.get<TransformComponent>(entity);
    ActiveEntityState state;
    state.Asset = asset;
    state.BaseWorldTransform = ComputeAssetBaseTransform(reg, entity, tc.WorldMatrix, *asset);
    state.BaseWorldTransformInv = glm::inverse(state.BaseWorldTransform);
    state.StaticGeometryVersion = 1ull;
    DecomposeTRS(state.BaseWorldTransform, state.BaseWorldPos, state.BaseWorldRot, state.BaseWorldScale);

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
    m_LastDetachedWorldPositions.clear();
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
            m_LastDetachedWorldPositions.push_back(glm::vec3(state.BaseWorldTransform * glm::vec4(asset.Chunks[u].Centroid, 1.0f)));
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

        // Hierarchical L0 -> L1 grouping: spawn coherent spatial macro-slabs by ParentClusterId first
        std::vector<std::pair<uint32_t, uint32_t>> byCluster;
        byCluster.reserve(m_IslandScratch.size());
        for (const uint32_t cid : m_IslandScratch) {
            byCluster.emplace_back(asset.Chunks[cid].ParentClusterId, cid);
        }
        std::sort(byCluster.begin(), byCluster.end(), [](const auto& a, const auto& b) {
            if (a.first != b.first) return a.first < b.first;
            return a.second < b.second;
        });

        size_t start = 0u;
        while (start < byCluster.size()) {
            const uint32_t clusterId = byCluster[start].first;
            m_ClusterScratch.clear();
            while (start < byCluster.size() && byCluster[start].first == clusterId) {
                m_ClusterScratch.push_back(byCluster[start].second);
                ++start;
            }
            SpawnClusterBody(physicsScene, entity, state, m_ClusterScratch,
                             m_ClusterScratch.size() > 1u, blastCenter, blastDir, impulse, glm::vec3(0.0f));
        }
    }

    m_LastImpactDetachedCount = detachedTotal;
    if (detachedTotal > 0u) {
        ++state.StaticGeometryVersion;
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
    const glm::vec3 localPt = glm::vec3(state.BaseWorldTransformInv * glm::vec4(worldPoint, 1.0f));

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
            const uint32_t chipCount = std::min<uint32_t>(150u, 50u + m_LastImpactDetachedCount * 8u);
            UpdateEntityImpactAudioCounters(scene, entity, impulse, audioOk);
            const size_t rimCount = std::min<size_t>(6u, m_LastDetachedWorldPositions.size());
            if (rimCount > 1u) {
                const uint32_t perBurst = std::max<uint32_t>(8u, chipCount / static_cast<uint32_t>(rimCount));
                uint32_t spawned = 0u;
                for (size_t ri = 0u; ri < rimCount; ++ri) {
                    const size_t idx = (ri * m_LastDetachedWorldPositions.size()) / rimCount;
                    const uint32_t n = (ri + 1u == rimCount && chipCount > spawned) ? (chipCount - spawned) : perBurst;
                    spawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                        m_LastDetachedWorldPositions[idx], worldDir, impulse, n, physicsScene);
                }
                m_TotalVfxChipsSpawned += spawned;
            } else {
                m_TotalVfxChipsSpawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                    worldPoint, worldDir, impulse, chipCount, physicsScene);
            }
            SpawnOrRecycleScorchDecal(scene, worldPoint, worldDir);
            if (m_ImpactCallback) {
                m_ImpactCallback(DestructionImpactEvent{
                    entity, worldPoint, worldDir, scaledDamage, impulse,
                    m_LastImpactDetachedCount, chipCount, audioOk, true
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
        const glm::mat4 baseWorld = ComputeAssetBaseTransform(scene.GetRegistry(), e, tc.WorldMatrix, *asset);
        const glm::vec3 localCenter = glm::vec3(glm::inverse(baseWorld) * glm::vec4(worldCenter, 1.0f));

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
            const glm::vec3 fallbackDir = state.BaseWorldRot * glm::vec3(0.0f, 0.0f, 1.0f);
            RunConnectivityBFSAndDetach(scene, physicsScene, e, state, worldCenter, fallbackDir, impulse);
            totalDetached += m_LastImpactDetachedCount;
            const bool audioOk = TryEmitAudioBurst();
            if (dc.SpawnDebrisFX && m_LastImpactDetachedCount > 0u) {
                const uint32_t chipCount = std::min<uint32_t>(150u, 50u + m_LastImpactDetachedCount * 8u);
                UpdateEntityImpactAudioCounters(scene, e, impulse, audioOk);
                const size_t rimCount = std::min<size_t>(6u, m_LastDetachedWorldPositions.size());
                if (rimCount > 1u) {
                    const uint32_t perBurst = std::max<uint32_t>(8u, chipCount / static_cast<uint32_t>(rimCount));
                    uint32_t spawned = 0u;
                    for (size_t ri = 0u; ri < rimCount; ++ri) {
                        const size_t idx = (ri * m_LastDetachedWorldPositions.size()) / rimCount;
                        const uint32_t n = (ri + 1u == rimCount && chipCount > spawned) ? (chipCount - spawned) : perBurst;
                        spawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                            m_LastDetachedWorldPositions[idx], fallbackDir, impulse, n, physicsScene);
                    }
                    m_TotalVfxChipsSpawned += spawned;
                } else {
                    m_TotalVfxChipsSpawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                        worldCenter, fallbackDir, impulse, chipCount, physicsScene);
                }
                SpawnOrRecycleScorchDecal(scene, worldCenter, fallbackDir);
                if (m_ImpactCallback) {
                    m_ImpactCallback(DestructionImpactEvent{
                        e, worldCenter, fallbackDir, scaledDmg, impulse,
                        m_LastImpactDetachedCount, chipCount, audioOk, true
                    });
                }
            }
        }
    }
    // Propagate radial blast strain to already-flying L1 macro-clusters (L1 -> L2 sub-fracture)
    m_SubFractureScratch.clear();
    auto& reg = scene.GetRegistry();
    for (size_t i = 0; i < m_DynamicBodies.size(); ++i) {
        auto& db = m_DynamicBodies[i];
        if (!db.IsMacroCluster || db.ChunkIndices.size() <= 1u) continue;
        glm::vec3 bPos = db.SpawnPosition;
        if (physicsScene && db.Body.IsValid() && physicsScene->IsBodyAlive(db.Body)) {
            bPos = physicsScene->GetBodyPosition(db.Body);
        }
        const float dist = glm::length(bPos - worldCenter);
        if (dist > safeR) continue;
        const float atten = std::pow(std::clamp(1.0f - (dist / safeR), 0.0f, 1.0f), std::max(0.1f, falloff));
        db.L1Strain += damage * atten;
        float threshL1 = 45.0f;
        if (reg.valid(db.Owner) && reg.all_of<DestructibleComponent>(db.Owner)) {
            const auto& dc = reg.get<DestructibleComponent>(db.Owner);
            if (!dc.EnableSecondarySubFracture) continue;
            threshL1 = dc.ThresholdL1;
        }
        if (db.L1Strain >= threshL1) {
            m_SubFractureScratch.push_back(i);
        } else if (physicsScene && db.Body.IsValid() && physicsScene->IsBodyAlive(db.Body) && impulse > 1e-3f) {
            glm::vec3 dir = bPos - worldCenter;
            dir = (glm::length(dir) > 1e-3f) ? glm::normalize(dir) : glm::vec3(0.0f, 0.0f, 1.0f);
            physicsScene->AddImpulseAtPosition(db.Body, dir * (impulse * 4.0f * atten), bPos);
        }
    }
    if (!m_SubFractureScratch.empty()) {
        std::sort(m_SubFractureScratch.begin(), m_SubFractureScratch.end(), std::greater<size_t>());
        for (const size_t idx : m_SubFractureScratch) {
            if (idx >= m_DynamicBodies.size()) continue;
            const entt::entity owner = m_DynamicBodies[idx].Owner;
            const glm::vec3 inheritVel = m_DynamicBodies[idx].LastVelocity;
            const auto chunks = m_DynamicBodies[idx].ChunkIndices;
            glm::vec3 hitPos = m_DynamicBodies[idx].SpawnPosition;
            if (physicsScene && m_DynamicBodies[idx].Body.IsValid() && physicsScene->IsBodyAlive(m_DynamicBodies[idx].Body)) {
                hitPos = physicsScene->GetBodyPosition(m_DynamicBodies[idx].Body);
            }
            DestroyDynamicBodyAt(idx, physicsScene);
            if (auto it = m_ActiveEntities.find(owner); it != m_ActiveEntities.end()) {
                for (const uint32_t ci : chunks) {
                    it->second.ChunkStates[ci] = ChunkState::DetachedDynamic;
                    SpawnClusterBody(physicsScene, owner, it->second, {ci}, false, worldCenter, {0.0f, 0.0f, 1.0f}, impulse * 0.6f, inheritVel);
                }
                ++m_TotalSubFractures;
                m_TotalVfxChipsSpawned += scene.GetVFXSystem().TriggerDestructionDebrisBurst(
                    hitPos, glm::vec3(0.0f, 1.0f, 0.0f), impulse * 0.6f, 16u, physicsScene);
            }
        }
    }

    return totalDetached;
}

DestructionFieldResult SceneDestructionSystem::ApplyField(Scene& scene,
                                                          PhysicsScene* physicsScene,
                                                          const DestructionFieldDesc& field) {
    DestructionFieldResult res{};
    const float safeR = std::max(0.05f, field.Radius);
    const float safeDt = std::clamp(field.DeltaTime, 1.0f / 240.0f, 0.1f);
    auto& reg = scene.GetRegistry();

    auto segClosestPt = [](const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) -> glm::vec3 {
        const glm::vec3 ab = b - a;
        const float len2 = glm::dot(ab, ab);
        if (len2 <= 1e-6f) return a;
        return a + ab * std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
    };

    if (field.Kind == DestructionFieldKind::RadialImpulse) {
        if (field.AffectDestructibles) {
            res.DetachedChunks = ApplyRadialDamage(
                scene, physicsScene, field.Origin, safeR, field.StrainMagnitude, field.ForceMagnitude, field.Falloff);
        }
        if (field.AffectRigidBodies && physicsScene) {
            auto rbView = reg.view<RigidBody3D, TransformComponent>();
            for (auto e : rbView) {
                auto& rb = rbView.get<RigidBody3D>(e);
                if (rb.MotionType != BodyMotionType::Dynamic || !rb.RuntimeBodyID.IsValid() || !physicsScene->IsBodyAlive(rb.RuntimeBodyID)) continue;
                const glm::vec3 bPos = physicsScene->GetBodyPosition(rb.RuntimeBodyID);
                const glm::vec3 d = bPos - field.Origin;
                const float dist = glm::length(d);
                if (dist > safeR) continue;
                const float atten = std::pow(std::clamp(1.0f - (dist / safeR), 0.0f, 1.0f), std::max(0.1f, field.Falloff));
                const glm::vec3 dir = (dist > 1e-3f) ? (d / dist) : glm::vec3(0.0f, 1.0f, 0.0f);
                physicsScene->AddImpulseAtPosition(rb.RuntimeBodyID, dir * (field.ForceMagnitude * 6.0f * atten), bPos);
                ++res.AffectedDynamicBodies;
            }
        }
        if (field.AffectVFX) {
            res.AffectedVFXParticles = scene.GetVFXSystem().ApplyFieldImpulse(
                field.Origin, field.TargetOrDirection, safeR, field.ForceMagnitude * 0.5f, 0u, safeDt);
        }
        return res;
    }

    if (field.Kind == DestructionFieldKind::CuttingBeam) {
        if (field.AffectDestructibles) {
            auto view = reg.view<DestructibleComponent, TransformComponent>();
            std::vector<entt::entity> candidates;
            for (auto e : view) {
                const auto& dc = view.get<DestructibleComponent>(e);
                if (!dc.DestructibleAssetPath.empty()) candidates.push_back(e);
            }
            for (const entt::entity e : candidates) {
                auto& dc = reg.get<DestructibleComponent>(e);
                const auto asset = ResolveAsset(dc.DestructibleAssetPath);
                if (!asset) continue;
                const auto& tc = reg.get<TransformComponent>(e);
                const glm::mat4 baseWorld = ComputeAssetBaseTransform(reg, e, tc.WorldMatrix, *asset);
                const glm::mat4 invWorld = glm::inverse(baseWorld);
                const glm::vec3 segA = glm::vec3(invWorld * glm::vec4(field.Origin, 1.0f));
                const glm::vec3 segB = glm::vec3(invWorld * glm::vec4(field.TargetOrDirection, 1.0f));

                // Quick segment-vs-AABB broadphase check (sample 5 points along segment)
                bool intersects = false;
                for (int si = 0; si <= 4; ++si) {
                    const glm::vec3 p = glm::mix(segA, segB, static_cast<float>(si) * 0.25f);
                    const glm::vec3 clamped = glm::clamp(p, asset->BoundsMin, asset->BoundsMax);
                    if (glm::length(p - clamped) <= safeR + 0.5f) { intersects = true; break; }
                }
                if (!intersects) continue;

                const float scaledStrain = field.StrainMagnitude * dc.DamageScale;
                if (scaledStrain < dc.ThresholdL0 && m_ActiveEntities.find(e) == m_ActiveEntities.end()) continue;
                if (!EnsureFractured(scene, physicsScene, e)) continue;

                auto& state = m_ActiveEntities[e];
                const auto& g = asset->Graph;
                const uint32_t n = static_cast<uint32_t>(asset->Chunks.size());
                bool anySevered = false;
                glm::vec3 hitCenterWorld = field.TargetOrDirection;
                for (uint32_t i = 0; i < n; ++i) {
                    if (state.ChunkStates[i] != ChunkState::StaticGrounded) continue;
                    const glm::vec3 wCentroid = glm::vec3(state.BaseWorldTransform * glm::vec4(asset->Chunks[i].Centroid, 1.0f));
                    const glm::vec3 cp = segClosestPt(wCentroid, field.Origin, field.TargetOrDirection);
                    const float dist = glm::length(wCentroid - cp);
                    if (dist > safeR) continue;
                    hitCenterWorld = cp;
                    const float atten = 1.0f - (dist / safeR);
                    const float strain = scaledStrain * std::max(0.25f, atten);
                    for (uint32_t ei = g.RowOffsets[i]; ei < g.RowOffsets[i + 1u]; ++ei) {
                        state.EdgeStrain[ei] += strain;
                        if (state.EdgeSevered[ei] == 0u &&
                            (state.EdgeStrain[ei] >= g.EdgeWeights[ei] || strain >= dc.ThresholdL0)) {
                            state.EdgeSevered[ei] = 1u;
                            const uint32_t nbr = g.Neighbors[ei];
                            for (uint32_t ej = g.RowOffsets[nbr]; ej < g.RowOffsets[nbr + 1u]; ++ej) {
                                if (g.Neighbors[ej] == i) state.EdgeSevered[ej] = 1u;
                            }
                            anySevered = true;
                        }
                    }
                }
                if (anySevered) {
                    const glm::vec3 beamDir = glm::normalize(
                        (glm::length(field.TargetOrDirection - field.Origin) > 1e-4f)
                        ? (field.TargetOrDirection - field.Origin)
                        : glm::vec3(0.0f, 0.0f, 1.0f));
                    RunConnectivityBFSAndDetach(scene, physicsScene, e, state, hitCenterWorld, beamDir, field.ForceMagnitude);
                    res.DetachedChunks += m_LastImpactDetachedCount;
                    SpawnMeltScorchDecal(scene, hitCenterWorld, -beamDir);
                    scene.GetVFXSystem().TriggerLaserCutSparks(hitCenterWorld, -beamDir, physicsScene);
                }
            }
        }
        if (field.AffectVFX) {
            res.AffectedVFXParticles = scene.GetVFXSystem().ApplyFieldImpulse(
                field.Origin, field.TargetOrDirection, safeR * 1.5f, field.ForceMagnitude, 1u, safeDt);
        }
        return res;
    }

    // GravityVortex: attract/levitate/swirl (ForceMagnitude >= 0) or throw pulse (ForceMagnitude < 0)
    const bool isThrow = (field.ForceMagnitude < 0.0f);
    const float mag = std::abs(field.ForceMagnitude);
    const float throwLen = glm::length(field.TargetOrDirection);
    const glm::vec3 throwDir = (throwLen > 1e-4f) ? (field.TargetOrDirection / throwLen) : glm::vec3(0.0f, 0.0f, 1.0f);

    if (physicsScene && field.AffectDestructibles) {
        for (auto& db : m_DynamicBodies) {
            if (!db.Body.IsValid() || !physicsScene->IsBodyAlive(db.Body)) continue;
            const glm::vec3 bPos = physicsScene->GetBodyPosition(db.Body);
            const glm::vec3 d = field.Origin - bPos;
            const float dist = glm::length(d);
            if (dist > safeR) continue;
            const glm::vec3 curVel = physicsScene->GetLinearVelocity(db.Body);
            if (isThrow) {
                physicsScene->SetLinearVelocity(db.Body, throwDir * mag);
            } else {
                const glm::vec3 desiredVel = d * std::clamp(mag * 0.35f, 2.0f, 12.0f) + glm::vec3(0.0f, 0.6f, 0.0f);
                const glm::vec3 newVel = glm::mix(curVel, desiredVel, std::clamp(safeDt * 9.0f, 0.0f, 1.0f));
                physicsScene->SetLinearVelocity(db.Body, newVel);
            }
            ++res.AffectedDynamicBodies;
        }
    }
    if (physicsScene && field.AffectRigidBodies) {
        auto rbView = reg.view<RigidBody3D, TransformComponent>();
        for (auto e : rbView) {
            auto& rb = rbView.get<RigidBody3D>(e);
            if (rb.MotionType != BodyMotionType::Dynamic || !rb.RuntimeBodyID.IsValid() || !physicsScene->IsBodyAlive(rb.RuntimeBodyID)) continue;
            const glm::vec3 bPos = physicsScene->GetBodyPosition(rb.RuntimeBodyID);
            const glm::vec3 d = field.Origin - bPos;
            const float dist = glm::length(d);
            if (dist > safeR) continue;
            if (isThrow) {
                physicsScene->SetLinearVelocity(rb.RuntimeBodyID, throwDir * mag);
            } else {
                const glm::vec3 curVel = physicsScene->GetLinearVelocity(rb.RuntimeBodyID);
                const glm::vec3 desiredVel = d * std::clamp(mag * 0.35f, 2.0f, 12.0f);
                physicsScene->SetLinearVelocity(rb.RuntimeBodyID, glm::mix(curVel, desiredVel, std::clamp(safeDt * 9.0f, 0.0f, 1.0f)));
            }
            ++res.AffectedDynamicBodies;
        }
    }
    if (field.AffectVFX) {
        res.AffectedVFXParticles = scene.GetVFXSystem().ApplyFieldImpulse(
            field.Origin, field.TargetOrDirection, safeR, field.ForceMagnitude, 2u, safeDt);
    }
    return res;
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
    bool changedGrounded = false;
    for (uint32_t i = 0; i < static_cast<uint32_t>(state.ChunkStates.size()); ++i) {
        if (dcRef.IsChunkDestroyed(i) && state.ChunkStates[i] != ChunkState::Removed) {
            if (state.ChunkStates[i] == ChunkState::StaticGrounded) changedGrounded = true;
            state.ChunkStates[i] = ChunkState::Removed;
        }
    }
    if (changedGrounded) ++state.StaticGeometryVersion;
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

void SceneDestructionSystem::SpawnOrRecycleScorchDecal(Scene& scene,
                                                       const glm::vec3& worldPoint,
                                                       const glm::vec3& worldDir) {
    constexpr size_t kMaxScorchDecals = 16u;
    m_BoundScene = &scene;
    auto& reg = scene.GetRegistry();

    entt::entity decalEnt = entt::null;
    if (m_ScorchDecals.size() >= kMaxScorchDecals) {
        decalEnt = m_ScorchDecals.front().Entity;
        m_ScorchDecals.pop_front();
        if (!reg.valid(decalEnt)) {
            decalEnt = reg.create();
        }
    } else {
        decalEnt = reg.create();
    }

    glm::quat rot(1.0f, 0.0f, 0.0f, 0.0f);
    const float dLen = glm::length(worldDir);
    if (std::isfinite(dLen) && dLen > 1e-4f) {
        const glm::vec3 fwd = glm::normalize(worldDir);
        const glm::vec3 up = (std::abs(fwd.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        rot = glm::quatLookAt(fwd, up);
    }

    auto& tc = reg.get_or_emplace<TransformComponent>(decalEnt);
    tc.Translation = worldPoint;
    tc.Rotation = rot;
    tc.Scale = glm::vec3(1.0f);
    tc.WorldMatrix = glm::translate(glm::mat4(1.0f), tc.Translation) * glm::mat4_cast(tc.Rotation);

    auto& dv = reg.get_or_emplace<DecalVolumeComponent>(decalEnt);
    dv.Enabled = true;
    dv.BoxExtents = glm::vec3(1.1f, 1.1f, 0.6f);
    dv.TintColor = glm::vec4(0.08f, 0.07f, 0.06f, 1.0f);
    dv.Opacity = 0.72f;
    dv.OverrideRoughness = true;
    dv.RoughnessOverride = 0.95f;
    m_ScorchDecals.push_back(ScorchDecalEntry{ decalEnt, 0.0f, false, worldPoint });
}

void SceneDestructionSystem::SpawnMeltScorchDecal(Scene& scene,
                                                  const glm::vec3& worldPoint,
                                                  const glm::vec3& worldNormal) {
    constexpr size_t kMaxScorchDecals = 16u;
    if (!m_ScorchDecals.empty() && m_ScorchDecals.back().IsMolten &&
        glm::length(m_ScorchDecals.back().WorldPos - worldPoint) < 0.28f) {
        return; // Space out laser cut marks cleanly along the beam seam
    }
    m_BoundScene = &scene;
    auto& reg = scene.GetRegistry();

    entt::entity decalEnt = entt::null;
    if (m_ScorchDecals.size() >= kMaxScorchDecals) {
        decalEnt = m_ScorchDecals.front().Entity;
        m_ScorchDecals.pop_front();
        if (!reg.valid(decalEnt)) decalEnt = reg.create();
    } else {
        decalEnt = reg.create();
    }

    glm::quat rot(1.0f, 0.0f, 0.0f, 0.0f);
    const float nLen = glm::length(worldNormal);
    if (std::isfinite(nLen) && nLen > 1e-4f) {
        const glm::vec3 fwd = glm::normalize(worldNormal);
        const glm::vec3 up = (std::abs(fwd.y) < 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        rot = glm::quatLookAt(fwd, up);
    }

    auto& tc = reg.get_or_emplace<TransformComponent>(decalEnt);
    tc.Translation = worldPoint;
    tc.Rotation = rot;
    tc.Scale = glm::vec3(1.0f);
    tc.WorldMatrix = glm::translate(glm::mat4(1.0f), tc.Translation) * glm::mat4_cast(tc.Rotation);

    auto& dv = reg.get_or_emplace<DecalVolumeComponent>(decalEnt);
    dv.Enabled = true;
    dv.BoxExtents = glm::vec3(0.45f, 0.45f, 0.45f);
    dv.TintColor = glm::vec4(2.4f, 0.55f, 0.08f, 0.92f);
    dv.Opacity = 0.92f;
    dv.OverrideRoughness = true;
    dv.RoughnessOverride = 0.92f;
    m_ScorchDecals.push_back(ScorchDecalEntry{ decalEnt, 0.0f, true, worldPoint });
}

void SceneDestructionSystem::SetPreviewExplodedFactor(Scene& scene, entt::entity entity, float factor) {
    m_BoundScene = &scene;
    auto& reg = scene.GetRegistry();
    if (!reg.valid(entity) || !reg.all_of<DestructibleComponent, TransformComponent>(entity)) return;
    const float clamped = std::clamp(factor, 0.0f, 1.0f);
    if (clamped <= 0.001f) {
        auto it = m_PreviewStates.find(entity);
        if (it != m_PreviewStates.end()) {
            it->second.ExplodedFactor = 0.0f;
            if (!it->second.ShowAnchorBox) m_PreviewStates.erase(it);
        }
        return;
    }
    const auto& dc = reg.get<DestructibleComponent>(entity);
    const auto asset = ResolveAsset(dc.DestructibleAssetPath);
    if (!asset || asset->Chunks.empty()) return;
    auto& ps = m_PreviewStates[entity];
    ps.Asset = asset;
    ps.BaseWorldTransform = ComputeAssetBaseTransform(reg, entity, reg.get<TransformComponent>(entity).WorldMatrix, *asset);
    ps.ExplodedFactor = clamped;
}

void SceneDestructionSystem::SetPreviewAnchorBox(entt::entity entity, bool enabled, const glm::vec3& localMin, const glm::vec3& localMax) {
    if (!enabled) {
        auto it = m_PreviewStates.find(entity);
        if (it != m_PreviewStates.end()) {
            it->second.ShowAnchorBox = false;
            if (it->second.ExplodedFactor <= 0.001f) m_PreviewStates.erase(it);
        }
        return;
    }
    auto& ps = m_PreviewStates[entity];
    ps.ShowAnchorBox = true;
    ps.AnchorBoxMin = glm::min(localMin, localMax);
    ps.AnchorBoxMax = glm::max(localMin, localMax);
}

bool SceneDestructionSystem::HasActivePreview(entt::entity entity) const {
    const auto it = m_PreviewStates.find(entity);
    return it != m_PreviewStates.end() && it->second.ExplodedFactor > 0.001f && it->second.Asset != nullptr;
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
    if (m_BoundScene) {
        auto& reg = m_BoundScene->GetRegistry();
        for (const auto& de : m_ScorchDecals) {
            if (reg.valid(de.Entity)) reg.destroy(de.Entity);
        }
    }
    m_ScorchDecals.clear();
    m_ActiveEntities.clear();
    m_PreviewStates.clear();
    m_LastImpactDetachedCount = 0u;
    m_AudioBurstsThisFrame = 0u;
}

void SceneDestructionSystem::CollectActiveChunkDraws(std::vector<DestructibleChunkDrawInstance>& outDraws,
                                                     PhysicsScene* physicsScene) const {
    for (const auto& [e, ps] : m_PreviewStates) {
        if (ps.ExplodedFactor <= 0.001f || !ps.Asset) continue;
        if (m_ActiveEntities.find(e) != m_ActiveEntities.end()) continue;
        const glm::vec3 assetCenter = 0.5f * (ps.Asset->BoundsMin + ps.Asset->BoundsMax);
        const uint32_t extHash = HashPathFNV(ps.Asset->ExteriorMaterialPath);
        const uint32_t intHash = HashPathFNV(ps.Asset->InteriorMaterialPath);
        for (uint32_t i = 0; i < static_cast<uint32_t>(ps.Asset->Chunks.size()); ++i) {
            const auto& c = ps.Asset->Chunks[i];
            glm::vec3 dir = c.Centroid - assetCenter;
            const float len = glm::length(dir);
            dir = (len > 1e-4f) ? (dir / len) : glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 offsetPos = c.Centroid + dir * (ps.ExplodedFactor * 1.5f);
            outDraws.push_back({ ps.Asset.get(), i, ps.BaseWorldTransform * glm::translate(glm::mat4(1.0f), offsetPos), 1.0f, extHash, intHash });
        }
    }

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
        const glm::vec3 spawnLocal = glm::vec3(st.BaseWorldTransformInv * glm::vec4(db.SpawnPosition, 1.0f));
        for (const uint32_t ci : db.ChunkIndices) {
            if (ci >= st.Asset->Chunks.size()) continue;
            const glm::vec3 localOffset = st.Asset->Chunks[ci].Centroid - spawnLocal;
            outDraws.push_back({ st.Asset.get(), ci, bodyWorld * glm::translate(glm::mat4(1.0f), localOffset), fade, extHash, intHash });
        }
    }
}

void SceneDestructionSystem::CollectActiveStaticBatches(std::vector<DestructibleStaticBatchDraw>& outBatches) const {
    for (const auto& [e, st] : m_ActiveEntities) {
        if (!st.Asset) continue;
        DestructibleStaticBatchDraw batch;
        batch.Asset = st.Asset.get();
        batch.EntityKey = static_cast<std::uintptr_t>(e) ^ reinterpret_cast<std::uintptr_t>(st.Asset.get());
        batch.StaticVersion = st.StaticGeometryVersion;
        batch.BaseWorldTransform = st.BaseWorldTransform;
        batch.GroundedChunkIndices.reserve(st.ChunkStates.size());
        for (uint32_t i = 0u; i < static_cast<uint32_t>(st.ChunkStates.size()); ++i) {
            if (st.ChunkStates[i] == ChunkState::StaticGrounded) {
                batch.GroundedChunkIndices.push_back(i);
            }
        }
        if (!batch.GroundedChunkIndices.empty()) {
            outBatches.push_back(std::move(batch));
        }
    }
}

void SceneDestructionSystem::CollectActiveDynamicAndPreviewDraws(std::vector<DestructibleChunkDrawInstance>& outDraws,
                                                                 PhysicsScene* physicsScene) const {
    for (const auto& [e, ps] : m_PreviewStates) {
        if (ps.ExplodedFactor <= 0.001f || !ps.Asset) continue;
        if (m_ActiveEntities.find(e) != m_ActiveEntities.end()) continue;
        const glm::vec3 assetCenter = 0.5f * (ps.Asset->BoundsMin + ps.Asset->BoundsMax);
        const uint32_t extHash = HashPathFNV(ps.Asset->ExteriorMaterialPath);
        const uint32_t intHash = HashPathFNV(ps.Asset->InteriorMaterialPath);
        for (uint32_t i = 0; i < static_cast<uint32_t>(ps.Asset->Chunks.size()); ++i) {
            const auto& c = ps.Asset->Chunks[i];
            glm::vec3 dir = c.Centroid - assetCenter;
            const float len = glm::length(dir);
            dir = (len > 1e-4f) ? (dir / len) : glm::vec3(0.0f, 1.0f, 0.0f);
            const glm::vec3 offsetPos = c.Centroid + dir * (ps.ExplodedFactor * 1.5f);
            outDraws.push_back({ ps.Asset.get(), i, ps.BaseWorldTransform * glm::translate(glm::mat4(1.0f), offsetPos), 1.0f, extHash, intHash });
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
        const glm::vec3 spawnLocal = glm::vec3(st.BaseWorldTransformInv * glm::vec4(db.SpawnPosition, 1.0f));
        for (const uint32_t ci : db.ChunkIndices) {
            if (ci >= st.Asset->Chunks.size()) continue;
            const glm::vec3 localOffset = st.Asset->Chunks[ci].Centroid - spawnLocal;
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
    for (const auto& [e, ps] : m_PreviewStates) {
        if (filterEntity != entt::null && e != filterEntity) continue;
        if (!ps.ShowAnchorBox) continue;
        const glm::vec3 center = 0.5f * (ps.AnchorBoxMin + ps.AnchorBoxMax);
        const glm::vec3 halfExt = glm::max(0.5f * (ps.AnchorBoxMax - ps.AnchorBoxMin), glm::vec3(0.05f));
        const glm::vec3 wc = glm::vec3(ps.BaseWorldTransform * glm::vec4(center, 1.0f));
        physicsScene.DrawDebugBox(wc, halfExt, glm::quat(1, 0, 0, 0), {0.15f, 0.55f, 1.0f, 1.0f});
    }
}

} // namespace Kite
