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

#include <Kite/SceneReplicationManager.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/BitStream.hpp>
#include <Kite/DataComponents.hpp>
#include <Kite/Entity.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneSpatialGrid.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Kite {
    namespace {

        std::vector<uint8_t> SerializePropertyScalar(const PropertyMeta& prop, const void* comp) {
            BitWriter w(32u);
            const void* ptr = prop.ResolveConstMemberPtr(comp);
            if (!ptr) return {};
            switch (prop.Type) {
                case PropertyType::Bool:   w.WriteBool(*static_cast<const bool*>(ptr)); break;
                case PropertyType::Int32:  w.WriteInt32(*static_cast<const int32_t*>(ptr)); break;
                case PropertyType::Int64:  w.WriteVarInt(*static_cast<const int64_t*>(ptr)); break;
                case PropertyType::UInt32: w.WriteUInt32(*static_cast<const uint32_t*>(ptr)); break;
                case PropertyType::UInt64:
                case PropertyType::EntityUUID:
                case PropertyType::AssetUUID:
                    w.WriteUInt64(*static_cast<const uint64_t*>(ptr));
                    break;
                case PropertyType::Float:  w.WriteFloat(*static_cast<const float*>(ptr)); break;
                case PropertyType::Double: w.WriteDouble(*static_cast<const double*>(ptr)); break;
                case PropertyType::Vec2: {
                    const auto* v = static_cast<const glm::vec2*>(ptr);
                    w.WriteFloat(v->x); w.WriteFloat(v->y);
                    break;
                }
                case PropertyType::Vec3:
                case PropertyType::Color3: {
                    const auto* v = static_cast<const glm::vec3*>(ptr);
                    w.WriteFloat(v->x); w.WriteFloat(v->y); w.WriteFloat(v->z);
                    break;
                }
                case PropertyType::Vec4:
                case PropertyType::Color4: {
                    const auto* v = static_cast<const glm::vec4*>(ptr);
                    w.WriteFloat(v->x); w.WriteFloat(v->y); w.WriteFloat(v->z); w.WriteFloat(v->w);
                    break;
                }
                case PropertyType::Quat: {
                    if (prop.Storage == PropertyStorageKind::QuatWxyzFloat4) {
                        const float* q = static_cast<const float*>(ptr);
                        w.WriteFloat(q[0]); w.WriteFloat(q[1]); w.WriteFloat(q[2]); w.WriteFloat(q[3]);
                    } else {
                        const auto* q = static_cast<const glm::quat*>(ptr);
                        w.WriteFloat(q->w); w.WriteFloat(q->x); w.WriteFloat(q->y); w.WriteFloat(q->z);
                    }
                    break;
                }
                case PropertyType::Enum:
                case PropertyType::Bitmask: {
                    uint64_t raw = 0u;
                    if (prop.SizeBytes == 1u) raw = *static_cast<const uint8_t*>(ptr);
                    else if (prop.SizeBytes == 2u) raw = *static_cast<const uint16_t*>(ptr);
                    else if (prop.SizeBytes == 4u) raw = *static_cast<const uint32_t*>(ptr);
                    else raw = *static_cast<const uint64_t*>(ptr);
                    w.WriteVarUInt(raw);
                    break;
                }
                case PropertyType::String: {
                    if (prop.Storage == PropertyStorageKind::FixedCharBuffer) {
                        const char* s = static_cast<const char*>(ptr);
                        const size_t len = prop.SizeBytes > 0 ? strnlen(s, prop.SizeBytes) : 0;
                        w.WriteString(std::string_view(s, len), 256u);
                    } else {
                        w.WriteString(*static_cast<const std::string*>(ptr), 256u);
                    }
                    break;
                }
                default:
                    return {};
            }
            return w.TakeBuffer();
        }

        void DeserializePropertyScalar(const PropertyMeta& prop, void* comp, BitReader& r) {
            void* ptr = prop.ResolveMemberPtr(comp);
            if (!ptr) return;
            switch (prop.Type) {
                case PropertyType::Bool: {
                    const bool v = r.ReadBool();
                    if (!r.HasError()) *static_cast<bool*>(ptr) = v;
                    break;
                }
                case PropertyType::Int32: {
                    const int32_t v = r.ReadInt32();
                    if (!r.HasError()) *static_cast<int32_t*>(ptr) = v;
                    break;
                }
                case PropertyType::Int64: {
                    const int64_t v = r.ReadVarInt();
                    if (!r.HasError()) *static_cast<int64_t*>(ptr) = v;
                    break;
                }
                case PropertyType::UInt32: {
                    const uint32_t v = r.ReadUInt32();
                    if (!r.HasError()) *static_cast<uint32_t*>(ptr) = v;
                    break;
                }
                case PropertyType::UInt64:
                case PropertyType::EntityUUID:
                case PropertyType::AssetUUID: {
                    const uint64_t v = r.ReadUInt64();
                    if (!r.HasError()) *static_cast<uint64_t*>(ptr) = v;
                    break;
                }
                case PropertyType::Float: {
                    const float v = r.ReadFloat();
                    if (!r.HasError() && std::isfinite(v)) *static_cast<float*>(ptr) = v;
                    break;
                }
                case PropertyType::Double: {
                    const double v = r.ReadDouble();
                    if (!r.HasError() && std::isfinite(v)) *static_cast<double*>(ptr) = v;
                    break;
                }
                case PropertyType::Vec2: {
                    glm::vec2 v{};
                    v.x = r.ReadFloat(); v.y = r.ReadFloat();
                    if (!r.HasError() && std::isfinite(v.x) && std::isfinite(v.y)) {
                        *static_cast<glm::vec2*>(ptr) = v;
                    }
                    break;
                }
                case PropertyType::Vec3:
                case PropertyType::Color3: {
                    glm::vec3 v{};
                    v.x = r.ReadFloat(); v.y = r.ReadFloat(); v.z = r.ReadFloat();
                    if (!r.HasError() && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
                        *static_cast<glm::vec3*>(ptr) = v;
                    }
                    break;
                }
                case PropertyType::Vec4:
                case PropertyType::Color4: {
                    glm::vec4 v{};
                    v.x = r.ReadFloat(); v.y = r.ReadFloat(); v.z = r.ReadFloat(); v.w = r.ReadFloat();
                    if (!r.HasError() && std::isfinite(v.x) && std::isfinite(v.y) &&
                        std::isfinite(v.z) && std::isfinite(v.w)) {
                        *static_cast<glm::vec4*>(ptr) = v;
                    }
                    break;
                }
                case PropertyType::Quat: {
                    const float qw = r.ReadFloat();
                    const float qx = r.ReadFloat();
                    const float qy = r.ReadFloat();
                    const float qz = r.ReadFloat();
                    if (!r.HasError() && std::isfinite(qw) && std::isfinite(qx) &&
                        std::isfinite(qy) && std::isfinite(qz)) {
                        if (prop.Storage == PropertyStorageKind::QuatWxyzFloat4) {
                            float* dst = static_cast<float*>(ptr);
                            dst[0] = qw; dst[1] = qx; dst[2] = qy; dst[3] = qz;
                        } else {
                            *static_cast<glm::quat*>(ptr) = glm::quat(qw, qx, qy, qz);
                        }
                    }
                    break;
                }
                case PropertyType::Enum:
                case PropertyType::Bitmask: {
                    const uint64_t raw = r.ReadVarUInt();
                    if (r.HasError()) break;
                    if (prop.SizeBytes == 1u) *static_cast<uint8_t*>(ptr) = static_cast<uint8_t>(raw);
                    else if (prop.SizeBytes == 2u) *static_cast<uint16_t*>(ptr) = static_cast<uint16_t>(raw);
                    else if (prop.SizeBytes == 4u) *static_cast<uint32_t*>(ptr) = static_cast<uint32_t>(raw);
                    else *static_cast<uint64_t*>(ptr) = raw;
                    break;
                }
                case PropertyType::String: {
                    std::string s;
                    if (r.ReadString(s, 256u) && !r.HasError()) {
                        if (prop.Storage == PropertyStorageKind::FixedCharBuffer) {
                            if (prop.SizeBytes > 0) {
                                std::memset(ptr, 0, prop.SizeBytes);
                                const size_t copyLen = std::min(s.size(), prop.SizeBytes - 1);
                                if (copyLen > 0) std::memcpy(ptr, s.data(), copyLen);
                            }
                        } else {
                            *static_cast<std::string*>(ptr) = std::move(s);
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }

        const TypeDescriptor* FindNetworkTransformDesc() {
            return ReflectionRegistry::Get().FindType("NetworkTransformComponent");
        }

    } // namespace

    void SceneReplicationManager::AttachSession(NetworkSession* session) {
        m_Session = session;
        if (!session) return;
        m_PeerStates.clear();
    }

    void SceneReplicationManager::SetPeerViewPosition(PeerId peerId, const glm::dvec3& worldPos) {
        auto& st = m_PeerStates[peerId];
        st.ViewPos = worldPos;
        st.HasViewPos = true;
    }

    void SceneReplicationManager::RemovePeerState(PeerId peerId) {
        m_PeerStates.erase(peerId);
    }

    void SceneReplicationManager::Reset() {
        m_PeerStates.clear();
        m_NetIdToEntity.clear();
        m_Metrics = {};
        m_NextDynamicNetId = 1u;
        m_NextSeq = 1u;
        m_SnapshotAccum = 0.0f;
    }

    entt::entity SceneReplicationManager::FindEntityByNetId(uint64_t netId) const noexcept {
        const auto it = m_NetIdToEntity.find(netId);
        return (it != m_NetIdToEntity.end()) ? it->second : entt::null;
    }

    uint64_t SceneReplicationManager::EnsureNetId(Scene& scene, entt::entity handle) {
        auto& reg = scene.GetRegistry();
        if (!reg.valid(handle) || !reg.all_of<NetworkIdentityComponent>(handle)) return 0u;
        auto& id = reg.get<NetworkIdentityComponent>(handle);
        if (id.NetId == 0u) {
            id.NetId = (id.StaticNetId != 0u) ? id.StaticNetId : m_NextDynamicNetId++;
        }
        m_NetIdToEntity[id.NetId] = handle;
        return id.NetId;
    }

    bool SceneReplicationManager::ComputeReplicatedPropertyChanges(
        const TypeDescriptor& desc, const void* component,
        const std::vector<std::vector<uint8_t>>& baselineBytes,
        uint64_t& outChangedMask,
        std::vector<std::vector<uint8_t>>& outCurrentBytes) {
        outChangedMask = 0u;
        outCurrentBytes.clear();
        if (!component) return false;
        uint32_t bitIdx = 0u;
        for (const auto& prop : desc.Properties) {
            if (!prop.IsReplicated() || bitIdx >= 64u) continue;
            auto encoded = SerializePropertyScalar(prop, component);
            const bool changed = (bitIdx >= baselineBytes.size()) || (baselineBytes[bitIdx] != encoded);
            if (changed) outChangedMask |= (1ull << bitIdx);
            outCurrentBytes.push_back(std::move(encoded));
            ++bitIdx;
        }
        return outChangedMask != 0u;
    }

    void SceneReplicationManager::EncodeReflectedFields(const void* comp, const TypeDescriptor& desc,
                                                        std::vector<std::vector<uint8_t>>& outBytes) const {
        outBytes.clear();
        if (!comp) return;
        for (const auto& prop : desc.Properties) {
            if (!prop.IsReplicated()) continue;
            outBytes.push_back(SerializePropertyScalar(prop, comp));
        }
    }

    std::vector<uint8_t> SceneReplicationManager::BuildEntitySnapshotPacket(
        Scene& scene, uint64_t netId, uint32_t sequence, bool forceFull, PeerId targetPeer) {
        const entt::entity handle = FindEntityByNetId(netId);
        auto& reg = scene.GetRegistry();
        if (handle == entt::null || !reg.valid(handle) || !reg.all_of<NetworkIdentityComponent>(handle)) {
            return {};
        }

        const auto& idComp = reg.get<NetworkIdentityComponent>(handle);
        const bool hasTransform = reg.all_of<TransformComponent>(handle);
        const bool hasNetXform = reg.all_of<NetworkTransformComponent>(handle);

        glm::dvec3 pos{ 0.0 };
        glm::quat rot{ 1.0f, 0.0f, 0.0f, 0.0f };
        glm::vec3 vel{ 0.0f };
        float range = m_Config.PositionQuantizeRange;
        if (hasTransform) {
            const auto& t = reg.get<TransformComponent>(handle);
            pos = glm::dvec3(t.Translation);
            rot = t.Rotation;
        }
        if (hasNetXform) {
            const auto& nt = reg.get<NetworkTransformComponent>(handle);
            vel = nt.LastVelocity;
            range = std::max(1.0f, nt.PositionQuantizeRange);
        }

        PeerEntityState* pEnt = nullptr;
        if (targetPeer != kInvalidPeerId) {
            pEnt = &m_PeerStates[targetPeer].Entities[netId];
        }
        const bool sendFull = forceFull || !pEnt || !pEnt->HasAckedBaseline;

        uint8_t xformMask = 0u;
        if (sendFull) {
            xformMask = 0x07u; // pos | rot | vel
        } else {
            if (glm::length(pos - pEnt->LastAckedPos) > 0.002) xformMask |= 0x01u;
            if (std::fabs(glm::dot(rot, pEnt->LastAckedRot)) < 0.9999f) xformMask |= 0x02u;
            if (glm::length(vel - pEnt->LastAckedVel) > 0.005f) xformMask |= 0x04u;
        }

        uint64_t propMask = 0u;
        std::vector<std::vector<uint8_t>> currentFields;
        const TypeDescriptor* ntDesc = hasNetXform ? FindNetworkTransformDesc() : nullptr;
        if (ntDesc && hasNetXform) {
            static const std::vector<std::vector<uint8_t>> kEmptyBaseline;
            const auto& base = (!sendFull && pEnt) ? pEnt->LastAckedFieldBytes : kEmptyBaseline;
            ComputeReplicatedPropertyChanges(*ntDesc, &reg.get<NetworkTransformComponent>(handle),
                                             base, propMask, currentFields);
        }

        BitWriter w(96u);
        w.WriteUInt8(static_cast<uint8_t>(sendFull ? ReplicationPacketKind::FullSnapshot : ReplicationPacketKind::DeltaSnapshot));
        w.WriteUInt64(netId);
        w.WriteUInt32(sequence);
        w.WriteUInt32(idComp.OwnerPeerId);
        w.WriteBits(xformMask, 3u);
        if (xformMask & 0x01u) w.WriteLwcPosition(pos, m_Config.QuantizeOrigin, range, 24u);
        if (xformMask & 0x02u) w.WriteSmallest3Quat(rot);
        if (xformMask & 0x04u) w.WriteQuantizedVec3(vel, -256.0f, 256.0f, 16u);
        w.WriteVarUInt(propMask);
        for (uint32_t i = 0u; i < currentFields.size(); ++i) {
            if ((propMask & (1ull << i)) == 0u) continue;
            const auto& bytes = currentFields[i];
            w.WriteVarUInt(bytes.size());
            if (!bytes.empty()) w.WriteBytes(bytes.data(), bytes.size());
        }

        if (pEnt) {
            pEnt->LastSentSeq = sequence;
            pEnt->LastSentPos = pos;
            pEnt->LastSentRot = rot;
            pEnt->LastSentVel = vel;
            pEnt->LastSentFieldBytes = std::move(currentFields);
            pEnt->UnackedCount++;
        }

        // M64-E1.2 / M64B-A0.2: Optional 12-byte MotionMatchReplicationComponent trailer (+4B BlendSpace params if IsBlendSpace).
        if (const auto* mm = reg.try_get<MotionMatchReplicationComponent>(handle); mm && mm->Enabled) {
            const std::array<uint32_t, 3> words = { mm->Word0, mm->Word1, mm->Word2 };
            const std::array<int16_t, 2> bsQ = { mm->BlendParamXQ, mm->BlendParamYQ };
            const bool isBS = mm->GetState().IsBlendSpace();
            const bool mmChanged = sendFull || !pEnt || !pEnt->HasAckedMotionMatch ||
                                   (words != pEnt->LastAckedMotionMatch) ||
                                   (isBS && bsQ != pEnt->LastAckedMotionMatchBlend);
            if (mmChanged) {
                w.AlignToByte();
                w.WriteUInt32(words[0]);
                w.WriteUInt32(words[1]);
                w.WriteUInt32(words[2]);
                if (isBS) {
                    w.WriteUInt16(static_cast<uint16_t>(bsQ[0]));
                    w.WriteUInt16(static_cast<uint16_t>(bsQ[1]));
                }
                if (pEnt) {
                    pEnt->LastSentMotionMatch = words;
                    pEnt->LastSentMotionMatchBlend = bsQ;
                }
            }
        }

        m_Metrics.LastPacketBytes = w.GetByteCount();
        return w.TakeBuffer();
    }

    std::vector<uint8_t> SceneReplicationManager::BuildReflectedComponentDeltaPacket(
        Scene& scene, uint64_t netId, const TypeDescriptor& desc,
        uint32_t sequence, bool forceFull, PeerId targetPeer) {
        if (desc.TypeName == "NetworkTransformComponent") return {};
        const entt::entity handle = FindEntityByNetId(netId);
        auto& reg = scene.GetRegistry();
        if (handle == entt::null || !reg.valid(handle) || !desc.CanQueryComponent() || !desc.HasComponent(reg, handle)) {
            return {};
        }
        const void* compPtr = desc.GetComponentConst(reg, handle);
        if (!compPtr) return {};

        bool hasAnyReplicated = false;
        for (const auto& prop : desc.Properties) {
            if (prop.IsReplicated()) { hasAnyReplicated = true; break; }
        }
        if (!hasAnyReplicated) return {};

        PeerEntityState* pEnt = (targetPeer != kInvalidPeerId) ? &m_PeerStates[targetPeer].Entities[netId] : nullptr;
        static const std::vector<std::vector<uint8_t>> kEmptyBaseline;
        const std::vector<std::vector<uint8_t>>* basePtr = &kEmptyBaseline;
        const bool hasBaseline = (pEnt && pEnt->LastAckedCompFields.contains(desc.TypeName));
        if (!forceFull && hasBaseline) {
            basePtr = &pEnt->LastAckedCompFields.at(desc.TypeName);
        }

        uint64_t propMask = 0u;
        std::vector<std::vector<uint8_t>> currentFields;
        ComputeReplicatedPropertyChanges(desc, compPtr, *basePtr, propMask, currentFields);
        if (!forceFull && propMask == 0u) return {};

        BitWriter w(64u);
        w.WriteUInt8(static_cast<uint8_t>(ReplicationPacketKind::ReflectedComponentDelta));
        w.WriteUInt64(netId);
        w.WriteUInt32(sequence);
        w.WriteString(desc.TypeName, 256u);
        w.WriteVarUInt(propMask);
        for (uint32_t i = 0u; i < currentFields.size(); ++i) {
            if ((propMask & (1ull << i)) == 0u) continue;
            const auto& bytes = currentFields[i];
            w.WriteVarUInt(bytes.size());
            if (!bytes.empty()) w.WriteBytes(bytes.data(), bytes.size());
        }

        if (pEnt) {
            pEnt->LastSentCompFields[desc.TypeName] = std::move(currentFields);
            pEnt->LastSentCompSeq[desc.TypeName] = sequence;
        }
        m_Metrics.LastPacketBytes = w.GetByteCount();
        return w.TakeBuffer();
    }

    void SceneReplicationManager::TickServer(Scene& scene, float dtSeconds, uint64_t) {
        if (!m_Session || !m_Session->IsServer() || dtSeconds < 0.0f) return;

        // Refresh NetId map and build SceneSpatialGrid for AOI queries.
        auto& reg = scene.GetRegistry();
        m_NetIdToEntity.clear();
        SceneSpatialGrid grid(64.0f);
        std::vector<entt::entity> activeEntities;
        for (auto h : reg.view<NetworkIdentityComponent>()) {
            const uint64_t netId = EnsureNetId(scene, h);
            if (netId == 0u) continue;
            activeEntities.push_back(h);
            if (reg.all_of<TransformComponent>(h)) {
                SpatialEntity se{};
                se.Handle = h;
                se.PositionD = glm::dvec3(reg.get<TransformComponent>(h).Translation);
                se.Position = glm::vec3(se.PositionD);
                se.UseDoublePosition = true;
                grid.Upsert(se);
            }
            // M64B-A0.2: Server auto-sync from AnimatorComponent into MotionMatchReplicationComponent.
            if (auto* mm = reg.try_get<MotionMatchReplicationComponent>(h); mm && mm->Enabled) {
                if (auto* animComp = reg.try_get<AnimatorComponent>(h);
                    animComp && animComp->AnimatorInstance && animComp->AnimatorInstance->GetStateMachine()) {
                    const auto& inst = animComp->AnimatorInstance->GetStateMachine()->GetInstanceState();
                    if (!inst.IsMotionMatchSimulatedProxy()) {
                        mm->SendAccumSec += dtSeconds;
                        const float minSendInterval = 1.0f / std::max(1.0f, mm->MaxSendRateHz);
                        const ReplicatedMotionMatchState prev = mm->GetState();
                        const ReplicatedMotionMatchState probe = inst.BuildReplicatedMotionMatchState(mm->LocalSequence);
                        const bool discreteChange =
                            probe.DatabaseHash16 != prev.DatabaseHash16 ||
                            probe.ClipIndex != prev.ClipIndex ||
                            probe.Flags != prev.Flags;
                        if (discreteChange || mm->SendAccumSec >= minSendInterval) {
                            mm->SendAccumSec = 0.0f;
                            const uint16_t seq = static_cast<uint16_t>(mm->LocalSequence + 1u);
                            mm->LocalSequence = seq;
                            mm->SetState(inst.BuildReplicatedMotionMatchState(seq));
                            float px = 0.0f, py = 0.0f;
                            inst.GetMotionMatchActiveBlendSpaceParams(px, py);
                            mm->SetBlendSpaceParams(px, py);
                        }
                    }
                }
            }
        }

        const float minInterval = 1.0f / std::max(1.0f, m_Config.SnapshotRateHz);
        m_SnapshotAccum += dtSeconds;

        // Refill per-peer bandwidth budget continuously.
        for (const auto& [pid, _] : m_Session->GetPeers()) {
            auto& pst = m_PeerStates[pid];
            pst.ByteBudget = std::min(static_cast<float>(m_Config.MaxBytesPerPeerPerSec),
                                      pst.ByteBudget + static_cast<float>(m_Config.MaxBytesPerPeerPerSec) * dtSeconds);
        }

        if (m_SnapshotAccum < minInterval) return;
        const float stepDt = m_SnapshotAccum;
        m_SnapshotAccum = 0.0f;

        uint32_t culledTotal = 0u;
        uint32_t deferredTotal = 0u;
        m_Metrics.BytesSentThisWindow = 0u;

        std::vector<SpatialEntity> nearby;
        for (const auto& [pid, peerInfo] : m_Session->GetPeers()) {
            if (!peerInfo.HandshakeComplete) continue;
            auto& pst = m_PeerStates[pid];

            // Determine AOI set.
            std::unordered_set<uint64_t> relevantNetIds;
            for (entt::entity h : activeEntities) {
                const auto& idc = reg.get<NetworkIdentityComponent>(h);
                bool inRange = true;
                if (pst.HasViewPos && idc.RelevancyRadius > 0.0f && reg.all_of<TransformComponent>(h)) {
                    const glm::dvec3 epos(reg.get<TransformComponent>(h).Translation);
                    inRange = glm::length(epos - pst.ViewPos) <= static_cast<double>(idc.RelevancyRadius);
                }
                if (inRange) relevantNetIds.insert(idc.NetId);
                else ++culledTotal;
            }

            // Despawn entities no longer relevant or destroyed.
            std::vector<uint64_t> toDespawn;
            for (const auto& [nid, est] : pst.Entities) {
                if (est.Spawned && !relevantNetIds.contains(nid)) {
                    toDespawn.push_back(nid);
                }
            }
            for (uint64_t nid : toDespawn) {
                BitWriter dw(16u);
                dw.WriteUInt8(static_cast<uint8_t>(ReplicationPacketKind::Despawn));
                dw.WriteUInt64(nid);
                if (m_Session->SendToPeer(pid, static_cast<uint8_t>(NetChannel::Control),
                                          SendFlags::ReliableOrdered, dw.GetBuffer().data(), dw.GetByteCount())) {
                    m_Metrics.DespawnsSent++;
                    m_Metrics.BytesSentTotal += dw.GetByteCount();
                    m_Metrics.BytesSentThisWindow += dw.GetByteCount();
                }
                pst.Entities.erase(nid);
            }

            // Gather priority-ordered candidates.
            struct Candidate { uint64_t NetId; entt::entity Handle; float Priority; bool NeedsSpawn; };
            std::vector<Candidate> candidates;
            candidates.reserve(relevantNetIds.size());
            for (uint64_t nid : relevantNetIds) {
                const entt::entity h = m_NetIdToEntity[nid];
                const auto& idc = reg.get<NetworkIdentityComponent>(h);
                auto& est = pst.Entities[nid];
                est.TimeSinceLastSend += stepDt;
                const float rate = std::max(0.5f, idc.UpdateRateHz);
                est.PriorityAccum += rate * stepDt;
                const bool needsSpawn = !est.Spawned;
                if (needsSpawn || est.TimeSinceLastSend >= (1.0f / rate) * 0.9f) {
                    candidates.push_back({ nid, h, needsSpawn ? 1e6f : est.PriorityAccum, needsSpawn });
                }
            }
            std::sort(candidates.begin(), candidates.end(),
                      [](const Candidate& a, const Candidate& b) { return a.Priority > b.Priority; });

            for (const auto& c : candidates) {
                auto& est = pst.Entities[c.NetId];
                if (c.NeedsSpawn) {
                    BitWriter sw(24u);
                    sw.WriteUInt8(static_cast<uint8_t>(ReplicationPacketKind::Spawn));
                    sw.WriteUInt64(c.NetId);
                    sw.WriteUInt32(reg.get<NetworkIdentityComponent>(c.Handle).OwnerPeerId);
                    const float spawnCost = static_cast<float>(sw.GetByteCount());
                    if (pst.ByteBudget < spawnCost) { ++deferredTotal; continue; }
                    if (m_Session->SendToPeer(pid, static_cast<uint8_t>(NetChannel::Control),
                                              SendFlags::ReliableOrdered, sw.GetBuffer().data(), sw.GetByteCount())) {
                        pst.ByteBudget -= spawnCost;
                        est.Spawned = true;
                        est.HasAckedBaseline = false;
                        m_Metrics.SpawnsSent++;
                        m_Metrics.BytesSentTotal += sw.GetByteCount();
                        m_Metrics.BytesSentThisWindow += sw.GetByteCount();
                    }
                }

                const bool forceFull = !est.HasAckedBaseline || est.UnackedCount >= m_Config.ResyncAfterMissedAcks;
                const uint32_t seq = m_NextSeq++;
                auto pkt = BuildEntitySnapshotPacket(scene, c.NetId, seq, forceFull, pid);
                if (pkt.empty()) continue;
                const float cost = static_cast<float>(pkt.size());
                if (pst.ByteBudget < cost) {
                    ++deferredTotal;
                    continue;
                }
                const SendFlags flags = forceFull ? SendFlags::ReliableOrdered : SendFlags::UnreliableSequenced;
                if (m_Session->SendToPeer(pid, static_cast<uint8_t>(NetChannel::Snapshots),
                                          flags, pkt.data(), pkt.size())) {
                    pst.ByteBudget -= cost;
                    est.TimeSinceLastSend = 0.0f;
                    est.PriorityAccum = 0.0f;
                    if (forceFull) m_Metrics.FullSnapshotsSent++;
                    else m_Metrics.DeltaSnapshotsSent++;
                    m_Metrics.BytesSentTotal += pkt.size();
                    m_Metrics.BytesSentThisWindow += pkt.size();
                }

                // M65-C1.1: Replicate any non-NetworkTransformComponent reflected component with Replicated fields.
                for (const TypeDescriptor* desc : ReflectionRegistry::Get().GetAllTypes()) {
                    if (!desc || desc->TypeName == "NetworkTransformComponent" || !desc->CanQueryComponent()) continue;
                    bool hasRep = false;
                    for (const auto& prop : desc->Properties) {
                        if (prop.IsReplicated()) { hasRep = true; break; }
                    }
                    if (!hasRep || !desc->HasComponent(reg, c.Handle)) continue;
                    const bool compForceFull = !est.LastAckedCompFields.contains(desc->TypeName) ||
                                               est.UnackedCount >= m_Config.ResyncAfterMissedAcks;
                    const uint32_t compSeq = m_NextSeq++;
                    auto cpkt = BuildReflectedComponentDeltaPacket(scene, c.NetId, *desc, compSeq, compForceFull, pid);
                    if (cpkt.empty()) continue;
                    const float ccost = static_cast<float>(cpkt.size());
                    if (pst.ByteBudget < ccost) { ++deferredTotal; continue; }
                    const SendFlags cflags = compForceFull ? SendFlags::ReliableOrdered : SendFlags::UnreliableSequenced;
                    if (m_Session->SendToPeer(pid, static_cast<uint8_t>(NetChannel::Snapshots),
                                              cflags, cpkt.data(), cpkt.size())) {
                        pst.ByteBudget -= ccost;
                        m_Metrics.DeltaSnapshotsSent++;
                        m_Metrics.BytesSentTotal += cpkt.size();
                        m_Metrics.BytesSentThisWindow += cpkt.size();
                    }
                }
            }
        }
        m_Metrics.LastEntitiesCulledAOI = culledTotal;
        m_Metrics.LastEntitiesBudgetDeferred = deferredTotal;
    }

    void SceneReplicationManager::SendAck(PeerId toPeer, uint64_t netId, uint32_t seq) {
        if (!m_Session || !m_Session->IsClient()) return;
        BitWriter w(24u);
        w.WriteUInt8(static_cast<uint8_t>(ReplicationPacketKind::SnapshotAck));
        w.WriteUInt64(netId);
        w.WriteUInt32(seq);
        m_Session->SendToServer(static_cast<uint8_t>(NetChannel::Snapshots),
                                SendFlags::Unreliable, w.GetBuffer().data(), w.GetByteCount());
    }

    bool SceneReplicationManager::HandlePacket(Scene& scene, PeerId fromPeer,
                                               const uint8_t* data, size_t sizeBytes,
                                               uint64_t currentTick, double simTimeSec) {
        if (!data || sizeBytes == 0u) return false;
        BitReader r(data, sizeBytes);
        const auto kind = static_cast<ReplicationPacketKind>(r.ReadUInt8());
        if (r.HasError()) return false;

        auto& reg = scene.GetRegistry();

        if (kind == ReplicationPacketKind::SnapshotAck) {
            const uint64_t netId = r.ReadUInt64();
            const uint32_t seq = r.ReadUInt32();
            if (r.HasError()) return false;
            auto pit = m_PeerStates.find(fromPeer);
            if (pit == m_PeerStates.end()) return false;
            auto eit = pit->second.Entities.find(netId);
            if (eit == pit->second.Entities.end()) return false;
            auto& est = eit->second;
            for (const auto& [compName, compSeq] : est.LastSentCompSeq) {
                if (compSeq == seq) {
                    if (const auto sit = est.LastSentCompFields.find(compName); sit != est.LastSentCompFields.end()) {
                        est.LastAckedCompFields[compName] = sit->second;
                    }
                    m_Metrics.AcksReceived++;
                    return true;
                }
            }
            if (seq >= est.LastAckedSeq && seq <= est.LastSentSeq) {
                est.LastAckedSeq = seq;
                est.HasAckedBaseline = true;
                est.UnackedCount = 0u;
                est.LastAckedPos = est.LastSentPos;
                est.LastAckedRot = est.LastSentRot;
                est.LastAckedVel = est.LastSentVel;
                est.LastAckedFieldBytes = est.LastSentFieldBytes;
                est.LastAckedMotionMatch = est.LastSentMotionMatch;
                est.LastAckedMotionMatchBlend = est.LastSentMotionMatchBlend;
                est.HasAckedMotionMatch = true;
                m_Metrics.AcksReceived++;
            }
            return true;
        }

        if (kind == ReplicationPacketKind::Spawn) {
            const uint64_t netId = r.ReadUInt64();
            const uint32_t ownerPeer = r.ReadUInt32();
            if (r.HasError() || netId == 0u) return false;
            if (FindEntityByNetId(netId) == entt::null) {
                Entity ent = scene.CreateEntity("NetEntity_" + std::to_string(netId));
                auto& idc = ent.AddComponent<NetworkIdentityComponent>();
                idc.NetId = netId;
                idc.OwnerPeerId = ownerPeer;
                idc.AuthorityRole = (m_Session && m_Session->GetLocalPeerId() == ownerPeer)
                    ? NetworkAuthorityRole::AutonomousProxy
                    : NetworkAuthorityRole::SimulatedProxy;
                ent.AddComponent<NetworkTransformComponent>();
                m_NetIdToEntity[netId] = static_cast<entt::entity>(ent);
            }
            return true;
        }

        if (kind == ReplicationPacketKind::Despawn) {
            const uint64_t netId = r.ReadUInt64();
            if (r.HasError()) return false;
            const entt::entity h = FindEntityByNetId(netId);
            if (h != entt::null && reg.valid(h)) {
                scene.DestroyEntity(Entity{ h, &scene });
            }
            m_NetIdToEntity.erase(netId);
            return true;
        }

        if (kind == ReplicationPacketKind::FullSnapshot || kind == ReplicationPacketKind::DeltaSnapshot) {
            const uint64_t netId = r.ReadUInt64();
            const uint32_t seq = r.ReadUInt32();
            const uint32_t ownerPeer = r.ReadUInt32();
            const uint8_t xformMask = static_cast<uint8_t>(r.ReadBits(3u));
            if (r.HasError()) return false;

            entt::entity h = FindEntityByNetId(netId);
            if (h == entt::null || !reg.valid(h)) {
                if (kind != ReplicationPacketKind::FullSnapshot) return false;
                Entity ent = scene.CreateEntity("NetEntity_" + std::to_string(netId));
                auto& idc = ent.AddComponent<NetworkIdentityComponent>();
                idc.NetId = netId;
                idc.OwnerPeerId = ownerPeer;
                ent.AddComponent<NetworkTransformComponent>();
                h = static_cast<entt::entity>(ent);
                m_NetIdToEntity[netId] = h;
            }

            if (reg.all_of<NetworkIdentityComponent>(h)) {
                reg.get<NetworkIdentityComponent>(h).OwnerPeerId = ownerPeer;
            }

            auto& tc = reg.get<TransformComponent>(h);
            float range = m_Config.PositionQuantizeRange;
            NetworkTransformComponent* nt = reg.try_get<NetworkTransformComponent>(h);
            if (nt) range = std::max(1.0f, nt->PositionQuantizeRange);

            if (xformMask & 0x01u) tc.Translation = glm::vec3(r.ReadLwcPosition(m_Config.QuantizeOrigin, range, 24u));
            if (xformMask & 0x02u) tc.Rotation = r.ReadSmallest3Quat();
            if (xformMask & 0x04u) {
                const glm::vec3 vel = r.ReadQuantizedVec3(-256.0f, 256.0f, 16u);
                if (nt) nt->LastVelocity = vel;
            }

            const uint64_t propMask = r.ReadVarUInt();
            const TypeDescriptor* desc = nt ? FindNetworkTransformDesc() : nullptr;
            if (nt && desc) {
                uint32_t bitIdx = 0u;
                for (const auto& prop : desc->Properties) {
                    if (!prop.IsReplicated() || bitIdx >= 64u) continue;
                    if (propMask & (1ull << bitIdx)) {
                        const uint64_t len = r.ReadVarUInt();
                        if (r.HasError() || len > 256u) return false;
                        std::vector<uint8_t> buf(static_cast<size_t>(len));
                        if (len > 0u && !r.ReadBytes(buf.data(), static_cast<size_t>(len))) return false;
                        BitReader fr(buf.data(), buf.size());
                        DeserializePropertyScalar(prop, nt, fr);
                    }
                    ++bitIdx;
                }
                NetworkTransformSnapshot snap{};
                snap.TickIndex = currentTick;
                snap.TimestampSec = simTimeSec;
                snap.Position = glm::dvec3(tc.Translation);
                snap.Rotation = tc.Rotation;
                snap.LinearVelocity = nt->LastVelocity;
                snap.AngularVelocity = nt->LastAngularVelocity;
                nt->SnapshotBuffer.push_back(snap);
                if (nt->SnapshotBuffer.size() > 32u) {
                    nt->SnapshotBuffer.erase(nt->SnapshotBuffer.begin());
                }
            }

            // M64-E1.2 / M64B-A0.2: Consume optional 12-byte MotionMatchReplicationComponent trailer (+4B BlendSpace params).
            if (r.GetBitsRemaining() >= 96u) {
                r.AlignToByte();
                if (r.GetBitsRemaining() >= 96u) {
                    const uint32_t w0 = r.ReadUInt32();
                    const uint32_t w1 = r.ReadUInt32();
                    const uint32_t w2 = r.ReadUInt32();
                    if (!r.HasError()) {
                        auto& mm = reg.get_or_emplace<MotionMatchReplicationComponent>(h);
                        mm.Word0 = w0;
                        mm.Word1 = w1;
                        mm.Word2 = w2;
                        const ReplicatedMotionMatchState repState = mm.GetState();
                        float px = 0.0f, py = 0.0f;
                        if (repState.IsBlendSpace() && r.GetBitsRemaining() >= 32u) {
                            mm.BlendParamXQ = static_cast<int16_t>(r.ReadUInt16());
                            mm.BlendParamYQ = static_cast<int16_t>(r.ReadUInt16());
                            mm.GetBlendSpaceParams(px, py);
                        }
                        if (auto* animComp = reg.try_get<AnimatorComponent>(h);
                            animComp && animComp->AnimatorInstance && animComp->AnimatorInstance->GetStateMachine()) {
                            auto& inst = animComp->AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
                            if (inst.IsMotionMatchSimulatedProxy()) {
                                float halfRttSec = 0.0f;
                                if (m_Session) {
                                    ConnectionStats stats{};
                                    if (m_Session->GetPeerStats(fromPeer, stats) && std::isfinite(stats.RttMs) && stats.RttMs > 0.0f) {
                                        halfRttSec = std::clamp(stats.RttMs * 0.0005f, 0.0f, 0.5f);
                                    }
                                }
                                inst.ApplyReplicatedMotionMatchState(repState, halfRttSec, px, py);
                            }
                        }
                    }
                }
            }

            if (r.HasError()) return false;
            SendAck(fromPeer, netId, seq);
            return true;
        }

        if (kind == ReplicationPacketKind::ReflectedComponentDelta) {
            const uint64_t netId = r.ReadUInt64();
            const uint32_t seq = r.ReadUInt32();
            std::string typeName;
            if (!r.ReadString(typeName, 256u) || r.HasError() || typeName.empty()) return false;
            const uint64_t propMask = r.ReadVarUInt();
            if (r.HasError()) return false;

            const entt::entity h = FindEntityByNetId(netId);
            if (h == entt::null || !reg.valid(h)) return false;

            const TypeDescriptor* desc = ReflectionRegistry::Get().FindType(typeName);
            if (!desc || !desc->CanQueryComponent() || !desc->CanMutateComponent()) return false;
            void* compPtr = desc->GetComponentMutable(reg, h);
            if (!compPtr && desc->CanEmplaceDefault()) {
                compPtr = desc->EmplaceDefault(reg, h);
            }
            if (!compPtr) return false;

            uint32_t bitIdx = 0u;
            for (const auto& prop : desc->Properties) {
                if (!prop.IsReplicated() || bitIdx >= 64u) continue;
                if (propMask & (1ull << bitIdx)) {
                    const uint64_t len = r.ReadVarUInt();
                    if (r.HasError() || len > 512u) return false;
                    std::vector<uint8_t> buf(static_cast<size_t>(len));
                    if (len > 0u && !r.ReadBytes(buf.data(), static_cast<size_t>(len))) return false;
                    BitReader fr(buf.data(), buf.size());
                    DeserializePropertyScalar(prop, compPtr, fr);
                }
                ++bitIdx;
            }
            if (r.HasError()) return false;
            if (desc->PostDeserializeClampFn) {
                desc->PostDeserializeClampFn(compPtr);
            }
            SendAck(fromPeer, netId, seq);
            return true;
        }
        return false;
    }

} // namespace Kite
