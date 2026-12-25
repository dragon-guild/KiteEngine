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

#include <Kite/Export.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/PropertyReflection.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite {

    class Scene;

    enum class ReplicationPacketKind : uint8_t {
        Spawn = 1,
        Despawn = 2,
        FullSnapshot = 3,
        DeltaSnapshot = 4,
        SnapshotAck = 5,
        ReflectedComponentDelta = 6
    };

    struct ReplicationConfig {
        float SnapshotRateHz = 20.0f;
        uint32_t MaxBytesPerPeerPerSec = 65536u;
        glm::dvec3 QuantizeOrigin{ 0.0 };
        float PositionQuantizeRange = 1024.0f;
        uint32_t ResyncAfterMissedAcks = 4u;
    };

    struct ReplicationMetrics {
        uint64_t SpawnsSent = 0u;
        uint64_t DespawnsSent = 0u;
        uint64_t FullSnapshotsSent = 0u;
        uint64_t DeltaSnapshotsSent = 0u;
        uint64_t AcksReceived = 0u;
        uint64_t BytesSentTotal = 0u;
        uint64_t BytesSentThisWindow = 0u;
        uint64_t LastPacketBytes = 0u;
        uint32_t LastEntitiesCulledAOI = 0u;
        uint32_t LastEntitiesBudgetDeferred = 0u;
    };

    struct ReplicatedFieldValue {
        std::string Name;
        PropertyValue Value;
    };

    class KITE_API SceneReplicationManager {
    public:
        SceneReplicationManager() = default;

        void AttachSession(NetworkSession* session);
        NetworkSession* GetSession() const noexcept { return m_Session; }

        void SetConfig(const ReplicationConfig& cfg) { m_Config = cfg; }
        const ReplicationConfig& GetConfig() const noexcept { return m_Config; }

        void SetPeerViewPosition(PeerId peerId, const glm::dvec3& worldPos);
        void RemovePeerState(PeerId peerId);

        // Assigns a deterministic NetId to any entity carrying NetworkIdentityComponent with NetId == 0.
        uint64_t EnsureNetId(Scene& scene, entt::entity handle);

        // Advances replication timers, performs AOI culling + PriorityAccumulator budgeting, and emits packets.
        void TickServer(Scene& scene, float dtSeconds, uint64_t currentTick);

        // Processes an incoming snapshot/spawn/despawn/ack packet on either server or client.
        bool HandlePacket(Scene& scene, PeerId fromPeer, const uint8_t* data, size_t sizeBytes,
                          uint64_t currentTick, double simTimeSec);

        // Builds a standalone delta or full snapshot packet for a single entity (for tests/diagnostics).
        std::vector<uint8_t> BuildEntitySnapshotPacket(Scene& scene, uint64_t netId,
                                                       uint32_t sequence, bool forceFull,
                                                       PeerId targetPeer = kInvalidPeerId);

        // Builds a standalone delta or full packet for any reflected component with Replicated fields.
        std::vector<uint8_t> BuildReflectedComponentDeltaPacket(Scene& scene, uint64_t netId,
                                                              const TypeDescriptor& desc,
                                                              uint32_t sequence, bool forceFull,
                                                              PeerId targetPeer = kInvalidPeerId);

        // Helper for M25 reflection delta queries.
        static bool ComputeReplicatedPropertyChanges(const TypeDescriptor& desc, const void* component,
                                                     const std::vector<std::vector<uint8_t>>& baselineBytes,
                                                     uint64_t& outChangedMask,
                                                     std::vector<std::vector<uint8_t>>& outCurrentBytes);

        const ReplicationMetrics& GetMetrics() const noexcept { return m_Metrics; }
        void ResetMetrics() noexcept { m_Metrics = {}; }
        void Reset();

        entt::entity FindEntityByNetId(uint64_t netId) const noexcept;

    private:
        struct PeerEntityState {
            bool Spawned = false;
            bool HasAckedBaseline = false;
            uint32_t LastSentSeq = 0u;
            uint32_t LastAckedSeq = 0u;
            uint32_t UnackedCount = 0u;
            float PriorityAccum = 0.0f;
            float TimeSinceLastSend = 100.0f;
            glm::dvec3 LastAckedPos{ 0.0 };
            glm::quat LastAckedRot{ 1.0f, 0.0f, 0.0f, 0.0f };
            glm::vec3 LastAckedVel{ 0.0f };
            std::vector<std::vector<uint8_t>> LastAckedFieldBytes;
            std::vector<std::vector<uint8_t>> LastSentFieldBytes;
            glm::dvec3 LastSentPos{ 0.0 };
            glm::quat LastSentRot{ 1.0f, 0.0f, 0.0f, 0.0f };
            glm::vec3 LastSentVel{ 0.0f };
            bool HasAckedMotionMatch = false;
            std::array<uint32_t, 3> LastAckedMotionMatch{};
            std::array<uint32_t, 3> LastSentMotionMatch{};
            std::array<int16_t, 2> LastAckedMotionMatchBlend{};
            std::array<int16_t, 2> LastSentMotionMatchBlend{};
            std::unordered_map<std::string, std::vector<std::vector<uint8_t>>> LastAckedCompFields;
            std::unordered_map<std::string, std::vector<std::vector<uint8_t>>> LastSentCompFields;
            std::unordered_map<std::string, uint32_t> LastSentCompSeq;
        };

        struct PeerReplicationState {
            glm::dvec3 ViewPos{ 0.0 };
            bool HasViewPos = false;
            float ByteBudget = 0.0f;
            std::unordered_map<uint64_t, PeerEntityState> Entities;
        };

        void EncodeReflectedFields(const void* comp, const TypeDescriptor& desc,
                                   std::vector<std::vector<uint8_t>>& outBytes) const;
        void SendAck(PeerId toPeer, uint64_t netId, uint32_t seq);

        NetworkSession* m_Session = nullptr;
        ReplicationConfig m_Config{};
        ReplicationMetrics m_Metrics{};
        uint64_t m_NextDynamicNetId = 1u;
        uint32_t m_NextSeq = 1u;
        float m_SnapshotAccum = 0.0f;
        std::unordered_map<PeerId, PeerReplicationState> m_PeerStates;
        std::unordered_map<uint64_t, entt::entity> m_NetIdToEntity;
    };

} // namespace Kite
