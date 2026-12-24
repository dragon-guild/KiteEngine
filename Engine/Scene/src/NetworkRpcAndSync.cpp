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

#include <Kite/NetworkRpcAndSync.hpp>
#include <Kite/BitStream.hpp>
#include <Kite/Scene.hpp>
#include <Kite/SceneWeatherState.hpp>

#include <algorithm>

namespace Kite {
    namespace {

        SendFlags ToSendFlags(RpcReliability rel) noexcept {
            return (rel == RpcReliability::Reliable) ? SendFlags::ReliableOrdered : SendFlags::Unreliable;
        }

        uint8_t ToChannel(RpcReliability rel) noexcept {
            return static_cast<uint8_t>(rel == RpcReliability::Reliable ? NetChannel::ReliableRPC : NetChannel::UnreliableRPC);
        }

    } // namespace

    void NetworkRpcDispatcher::AttachSession(NetworkSession* session) {
        m_Session = session;
    }

    void NetworkRpcDispatcher::RegisterHandler(std::string_view rpcName, RpcHandlerFn handler) {
        if (rpcName.empty() || !handler) return;
        m_Handlers[std::string(rpcName)] = std::move(handler);
    }

    void NetworkRpcDispatcher::UnregisterHandler(std::string_view rpcName) {
        m_Handlers.erase(std::string(rpcName));
    }

    void NetworkRpcDispatcher::ClearHandlers() {
        m_Handlers.clear();
    }

    std::vector<uint8_t> NetworkRpcDispatcher::EncodeRpc(RpcTarget target, uint64_t netId,
                                                         std::string_view rpcName,
                                                         const std::vector<uint8_t>& payload) const {
        BitWriter w(32u + rpcName.size() + payload.size());
        w.WriteUInt8(static_cast<uint8_t>(target));
        w.WriteUInt64(netId);
        w.WriteString(rpcName, 128u);
        w.WriteVarUInt(payload.size());
        if (!payload.empty()) w.WriteBytes(payload.data(), payload.size());
        return w.HasError() ? std::vector<uint8_t>{} : w.TakeBuffer();
    }

    bool NetworkRpcDispatcher::SendServerRpc(uint64_t netId, std::string_view rpcName,
                                             const std::vector<uint8_t>& payload,
                                             RpcReliability reliability) {
        if (!m_Session || !m_Session->IsClient() || rpcName.empty()) return false;
        auto buf = EncodeRpc(RpcTarget::Server, netId, rpcName, payload);
        if (buf.empty()) return false;
        return m_Session->SendToServer(ToChannel(reliability), ToSendFlags(reliability), buf.data(), buf.size());
    }

    bool NetworkRpcDispatcher::SendClientRpc(PeerId targetPeer, uint64_t netId, std::string_view rpcName,
                                             const std::vector<uint8_t>& payload,
                                             RpcReliability reliability) {
        if (!m_Session || !m_Session->IsServer() || rpcName.empty()) return false;
        auto buf = EncodeRpc(RpcTarget::Client, netId, rpcName, payload);
        if (buf.empty()) return false;
        return m_Session->SendToPeer(targetPeer, ToChannel(reliability), ToSendFlags(reliability), buf.data(), buf.size());
    }

    bool NetworkRpcDispatcher::SendMulticastRpc(uint64_t netId, std::string_view rpcName,
                                                const std::vector<uint8_t>& payload,
                                                RpcReliability reliability) {
        if (!m_Session || !m_Session->IsServer() || rpcName.empty()) return false;
        auto buf = EncodeRpc(RpcTarget::Multicast, netId, rpcName, payload);
        if (buf.empty()) return false;
        m_Session->Broadcast(ToChannel(reliability), ToSendFlags(reliability), buf.data(), buf.size());
        return true;
    }

    bool NetworkRpcDispatcher::HandlePacket(PeerId fromPeer, const uint8_t* data, size_t sizeBytes,
                                            const std::function<PeerId(uint64_t netId)>& ownerLookup) {
        if (!data || sizeBytes == 0u) {
            ++m_RejectedCount;
            return false;
        }
        BitReader r(data, sizeBytes);
        const auto target = static_cast<RpcTarget>(r.ReadUInt8());
        const uint64_t netId = r.ReadUInt64();
        std::string name;
        if (!r.ReadString(name, 128u)) {
            ++m_RejectedCount;
            return false;
        }
        const uint64_t payloadLen = r.ReadVarUInt();
        if (r.HasError() || payloadLen > 65536u) {
            ++m_RejectedCount;
            return false;
        }
        std::vector<uint8_t> payload(static_cast<size_t>(payloadLen));
        if (payloadLen > 0u && !r.ReadBytes(payload.data(), static_cast<size_t>(payloadLen))) {
            ++m_RejectedCount;
            return false;
        }

        // Authority enforcement:
        // - Server RPCs accepted only on server and (if ownerLookup supplied and owner != 0) only from owning peer.
        // - Client / Multicast RPCs accepted only from kServerPeerId on clients.
        if (target == RpcTarget::Server) {
            if (m_Session && !m_Session->IsServer()) { ++m_RejectedCount; return false; }
            if (ownerLookup && netId != 0u) {
                const PeerId owner = ownerLookup(netId);
                if (owner != kInvalidPeerId && owner != fromPeer) {
                    ++m_RejectedCount;
                    return false;
                }
            }
        } else {
            if (fromPeer != kServerPeerId) {
                ++m_RejectedCount;
                return false;
            }
        }

        const auto it = m_Handlers.find(name);
        if (it == m_Handlers.end()) {
            ++m_RejectedCount;
            return false;
        }
        RpcInvocation inv{};
        inv.SenderPeer = fromPeer;
        inv.NetId = netId;
        inv.Target = target;
        inv.Name = std::move(name);
        inv.Payload = std::move(payload);
        it->second(inv);
        ++m_DispatchedCount;
        return true;
    }

    std::vector<uint8_t> PackWeatherSyncPacket(const WeatherSyncPacket& pkt) {
        BitWriter w(24u);
        w.WriteFloat(pkt.TimeOfDayHours);
        w.WriteBits(pkt.ActivePreset & 0xFu, 4u);
        w.WriteBits(pkt.TargetPreset & 0xFu, 4u);
        w.WriteQuantizedFloat(pkt.BlendAlpha, 0.0f, 1.0f, 8u);
        w.WriteUInt32(pkt.ForecastSeed);
        w.WriteUInt32(pkt.LightningSeq);
        w.WriteQuantizedFloat(pkt.LightningDistanceM, 0.0f, 2000.0f, 16u);
        return w.TakeBuffer(); // Exact 16 bytes (<= 32 B budget!)
    }

    bool UnpackWeatherSyncPacket(const uint8_t* data, size_t sizeBytes, WeatherSyncPacket& outPkt) {
        if (!data || sizeBytes == 0u) return false;
        BitReader r(data, sizeBytes);
        outPkt.TimeOfDayHours = r.ReadFloat();
        outPkt.ActivePreset = static_cast<uint32_t>(r.ReadBits(4u));
        outPkt.TargetPreset = static_cast<uint32_t>(r.ReadBits(4u));
        outPkt.BlendAlpha = r.ReadQuantizedFloat(0.0f, 1.0f, 8u);
        outPkt.ForecastSeed = r.ReadUInt32();
        outPkt.LightningSeq = r.ReadUInt32();
        outPkt.LightningDistanceM = r.ReadQuantizedFloat(0.0f, 2000.0f, 16u);
        return !r.HasError();
    }

    void ApplyWeatherSyncToScene(Scene& scene, const WeatherSyncPacket& pkt, uint64_t ownerId) {
        auto& ws = scene.GetWeatherState();
        WeatherPrecipitationState precip{};
        if (const auto* active = ws.GetActivePrecipitation()) precip = *active;
        precip.OwnerId = ownerId;
        precip.Enabled = true;
        ws.SetPrecipitationState(precip);
        if (pkt.LightningSeq > 0u) {
            ws.TriggerLightningFlash(ownerId, 3.0f, 0.35f);
        }
    }

    bool BroadcastSoundCueRpc(NetworkRpcDispatcher& rpc,
                              std::string_view soundCuePath,
                              const glm::vec3& worldPos,
                              float gain,
                              RpcReliability reliability) {
        BitWriter w(48u + soundCuePath.size());
        w.WriteString(soundCuePath, 256u);
        w.WriteFloat(worldPos.x);
        w.WriteFloat(worldPos.y);
        w.WriteFloat(worldPos.z);
        w.WriteQuantizedFloat(std::clamp(gain, 0.0f, 4.0f), 0.0f, 4.0f, 12u);
        if (w.HasError()) return false;
        return rpc.SendMulticastRpc(0u, "audio.play_cue", w.GetBuffer(), reliability);
    }

    bool UnpackSoundCueRpcPayload(const std::vector<uint8_t>& payload,
                                  std::string& outCuePath,
                                  glm::vec3& outWorldPos,
                                  float& outGain) {
        BitReader r(payload.data(), payload.size());
        if (!r.ReadString(outCuePath, 256u)) return false;
        outWorldPos.x = r.ReadFloat();
        outWorldPos.y = r.ReadFloat();
        outWorldPos.z = r.ReadFloat();
        outGain = r.ReadQuantizedFloat(0.0f, 4.0f, 12u);
        return !r.HasError();
    }

    bool ShouldTickAISimulation(const NetworkSession* session) noexcept {
        if (!session || session->GetRole() == NetworkRole::None) return true;
        return session->IsServer();
    }

} // namespace Kite
