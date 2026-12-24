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
#include <Kite/NetworkTypes.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    class KITE_API INetworkTransport {
    public:
        virtual ~INetworkTransport() = default;

        virtual std::string_view GetBackendName() const noexcept = 0;
        virtual TransportCapabilities GetCapabilities() const noexcept = 0;
        virtual bool Listen(const NetworkEndpoint& endpoint, uint32_t maxPeers) = 0;
        virtual ConnectionHandle Connect(const NetworkEndpoint& endpoint) = 0;
        virtual void Disconnect(ConnectionHandle handle, uint32_t reasonCode = 0u) = 0;
        virtual bool SendPacket(ConnectionHandle handle, uint8_t channel, SendFlags flags,
                                const uint8_t* data, size_t sizeBytes) = 0;
        virtual void PollEvents(float dtSeconds, std::vector<NetworkEvent>& outEvents) = 0;
        virtual bool GetConnectionStats(ConnectionHandle handle, ConnectionStats& outStats) const = 0;
        virtual void Shutdown() = 0;
        virtual void SetFaultConfig(const NetworkFaultConfig&) {}
        virtual uint16_t GetBoundPort() const noexcept { return 0u; }
    };

    using NetworkTransportFactoryFn = std::function<std::unique_ptr<INetworkTransport>()>;

    class KITE_API NetworkTransportRegistry {
    public:
        static bool RegisterFactory(std::string_view backendName, uint64_t ownerId, NetworkTransportFactoryFn factory);
        static void Unregister(std::string_view backendName);
        static void UnregisterByOwner(uint64_t ownerId);
        static std::unique_ptr<INetworkTransport> Create(std::string_view backendName);
        static bool HasBackend(std::string_view backendName);
        static std::vector<std::string> ListBackends();
    };

    KITE_API std::unique_ptr<INetworkTransport> CreateLoopbackTransport();

} // namespace Kite
