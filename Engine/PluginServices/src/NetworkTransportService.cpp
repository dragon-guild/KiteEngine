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

#include "PluginServicesInternal.hpp"
#include <Kite/NetworkTransport.hpp>

#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace Kite {
using namespace Kite::PluginServicesDetail;
namespace {

struct ProviderLease {
    std::shared_ptr<void> CodeLease;
    std::uint64_t Owner = 0u;
    std::string BackendName;
    SDK::NetworkTransportProviderV1 Vtable{};
    std::mutex Mutex;
    bool Active = true;
};

class PluginTransportAdapter final : public INetworkTransport {
public:
    explicit PluginTransportAdapter(std::shared_ptr<ProviderLease> lease)
        : m_Lease(std::move(lease)) {
        if (m_Lease && m_Lease->Active && m_Lease->Vtable.CreateInstance) {
            m_Instance = m_Lease->Vtable.CreateInstance(m_Lease->Vtable.User);
        }
    }

    ~PluginTransportAdapter() override {
        Shutdown();
        DestroyRemote();
    }

    bool IsValid() const noexcept { return m_Instance != nullptr; }

    std::string_view GetBackendName() const noexcept override {
        return m_Lease ? std::string_view(m_Lease->BackendName) : std::string_view{};
    }

    TransportCapabilities GetCapabilities() const noexcept override {
        return m_Lease ? static_cast<TransportCapabilities>(m_Lease->Vtable.Capabilities)
                       : TransportCapabilities::None;
    }

    bool Listen(const NetworkEndpoint& endpoint, uint32_t maxPeers) override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.Listen) return false;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return false;
        const auto ep = ToPOD(endpoint);
        return m_Lease->Vtable.Listen(m_Instance, &ep, maxPeers);
    }

    ConnectionHandle Connect(const NetworkEndpoint& endpoint) override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.Connect) return kInvalidConnectionHandle;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return kInvalidConnectionHandle;
        const auto ep = ToPOD(endpoint);
        return m_Lease->Vtable.Connect(m_Instance, &ep);
    }

    void Disconnect(ConnectionHandle handle, uint32_t reasonCode) override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.Disconnect) return;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return;
        m_Lease->Vtable.Disconnect(m_Instance, handle, reasonCode);
    }

    bool SendPacket(ConnectionHandle handle, uint8_t channel, SendFlags flags,
                    const uint8_t* data, size_t sizeBytes) override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.SendPacket) return false;
        if (sizeBytes > 0xFFFFFFFFu) return false;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return false;
        return m_Lease->Vtable.SendPacket(m_Instance, handle, channel, static_cast<uint8_t>(flags),
                                          data, static_cast<uint32_t>(sizeBytes));
    }

    void PollEvents(float dtSeconds, std::vector<NetworkEvent>& outEvents) override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.PollEvents) return;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return;
        m_Lease->Vtable.PollEvents(m_Instance, dtSeconds, &OnEventPOD, &outEvents);
    }

    bool GetConnectionStats(ConnectionHandle handle, ConnectionStats& outStats) const override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.GetConnectionStats) return false;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return false;
        SDK::ConnectionStatsPOD pod{};
        if (!m_Lease->Vtable.GetConnectionStats(m_Instance, handle, &pod)) return false;
        outStats = FromPOD(pod);
        return true;
    }

    uint16_t GetBoundPort() const noexcept override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.GetBoundPort) return 0u;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return 0u;
        return m_Lease->Vtable.GetBoundPort(m_Instance);
    }

    void Shutdown() override {
        if (!m_Lease || !m_Instance || !m_Lease->Vtable.Shutdown) return;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (!m_Lease->Active) return;
        m_Lease->Vtable.Shutdown(m_Instance);
    }

private:
    static SDK::NetworkEndpointPOD ToPOD(const NetworkEndpoint& ep) noexcept {
        SDK::NetworkEndpointPOD pod{};
        std::strncpy(pod.Address, ep.Address.c_str(), sizeof(pod.Address) - 1u);
        std::strncpy(pod.Identity, ep.Identity.c_str(), sizeof(pod.Identity) - 1u);
        pod.Port = ep.Port;
        return pod;
    }

    static ConnectionStats FromPOD(const SDK::ConnectionStatsPOD& p) noexcept {
        ConnectionStats s{};
        s.RttMs = p.RttMs;
        s.JitterMs = p.JitterMs;
        s.PacketLossRatio = p.PacketLossRatio;
        s.BytesSentPerSec = p.BytesSentPerSec;
        s.BytesRecvPerSec = p.BytesRecvPerSec;
        s.PacketsSent = p.PacketsSent;
        s.PacketsRecv = p.PacketsRecv;
        return s;
    }

    static void OnEventPOD(void* user, const SDK::NetworkEventPOD* ev) {
        if (!user || !ev) return;
        auto* out = static_cast<std::vector<NetworkEvent>*>(user);
        NetworkEvent dst{};
        dst.Kind = static_cast<NetworkEventKind>(ev->Kind);
        dst.Connection = ev->Connection;
        dst.Channel = ev->Channel;
        dst.ReasonCode = ev->ReasonCode;
        dst.Stats = FromPOD(ev->Stats);
        if (ev->Data && ev->DataSize > 0u) {
            dst.Payload.assign(ev->Data, ev->Data + ev->DataSize);
        }
        out->push_back(std::move(dst));
    }

    void DestroyRemote() {
        if (!m_Lease || !m_Instance) return;
        std::lock_guard<std::mutex> lock(m_Lease->Mutex);
        if (m_Lease->Active && m_Lease->Vtable.DestroyInstance) {
            m_Lease->Vtable.DestroyInstance(m_Lease->Vtable.User, m_Instance);
        }
        m_Instance = nullptr;
    }

    std::shared_ptr<ProviderLease> m_Lease;
    void* m_Instance = nullptr;
};

} // namespace

namespace PluginServicesDetail {

void InitNetworkTransportService(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&ClearOwnerNetworkTransports);
    state.NetworkTransportApi = {};
    state.NetworkTransportApi.StructSize = sizeof(SDK::NetworkTransportService);
    state.NetworkTransportApi.Version = SDK::Version;
    state.NetworkTransportApi.User = &state;

    state.NetworkTransportApi.RegisterTransportProvider =
        [](void* user, std::uint64_t owner, const SDK::NetworkTransportProviderV1* provider) -> bool {
            auto* st = Access(user, owner);
            if (!st || !provider || provider->StructSize < sizeof(SDK::NetworkTransportProviderV1) ||
                provider->Version != SDK::Version || !provider->BackendName || provider->BackendName[0] == '\0' ||
                !provider->CreateInstance || !provider->DestroyInstance) {
                return false;
            }
            auto ctx = st->EnsureOwner(owner);
            if (!ctx || !ctx->Code) return false;

            auto lease = std::make_shared<ProviderLease>();
            lease->CodeLease = ctx->Code;
            lease->Owner = owner;
            lease->BackendName = provider->BackendName;
            lease->Vtable = *provider;
            const std::string name = lease->BackendName;

            const bool registered = NetworkTransportRegistry::RegisterFactory(
                name, owner,
                [lease]() -> std::unique_ptr<INetworkTransport> {
                    if (!lease->Active) return nullptr;
                    auto adapter = std::make_unique<PluginTransportAdapter>(lease);
                    return adapter->IsValid() ? std::move(adapter) : nullptr;
                });
            if (!registered) return false;

            st->NetworkTransportLeases[owner].push_back(std::move(lease));
            return true;
        };

    state.NetworkTransportApi.UnregisterTransportProvider =
        [](void* user, std::uint64_t owner, const char* backendName) {
            auto* st = Access(user, owner);
            if (!st || !backendName || backendName[0] == '\0') return;
            NetworkTransportRegistry::Unregister(backendName);
            if (auto it = st->NetworkTransportLeases.find(owner); it != st->NetworkTransportLeases.end()) {
                for (auto lit = it->second.begin(); lit != it->second.end(); ) {
                    auto lease = std::static_pointer_cast<ProviderLease>(*lit);
                    if (lease && lease->BackendName == backendName) {
                        std::lock_guard<std::mutex> lock(lease->Mutex);
                        lease->Active = false;
                        lit = it->second.erase(lit);
                    } else {
                        ++lit;
                    }
                }
            }
        };
}

void ClearOwnerNetworkTransports(PluginServiceSession::State& state, std::uint64_t owner) {
    NetworkTransportRegistry::UnregisterByOwner(owner);
    if (auto it = state.NetworkTransportLeases.find(owner); it != state.NetworkTransportLeases.end()) {
        for (auto& raw : it->second) {
            auto lease = std::static_pointer_cast<ProviderLease>(raw);
            if (!lease) continue;
            std::lock_guard<std::mutex> lock(lease->Mutex);
            lease->Active = false;
        }
        state.NetworkTransportLeases.erase(it);
    }
}

} // namespace PluginServicesDetail

} // namespace Kite
