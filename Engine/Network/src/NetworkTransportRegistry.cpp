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

#include <Kite/NetworkTransport.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

namespace Kite {
    namespace {

        std::string LowerAscii(std::string_view sv) {
            std::string out(sv);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return out;
        }

        struct FactoryEntry {
            uint64_t OwnerId = 0u;
            NetworkTransportFactoryFn Factory;
        };

        struct RegistryState {
            std::mutex Mutex;
            std::unordered_map<std::string, FactoryEntry> Factories;
        };

        RegistryState& GetState() {
            static RegistryState s_State;
            return s_State;
        }

    } // namespace

    NetworkEndpoint NetworkEndpoint::Parse(std::string_view text, uint16_t defaultPort) {
        NetworkEndpoint ep{};
        ep.Port = defaultPort;
        if (text.empty()) return ep;

        // Identity-style endpoint (e.g., "steamid:7656119..." or "loopback:room1")
        if (text.rfind("steamid:", 0) == 0 || text.rfind("id:", 0) == 0) {
            ep.Identity = std::string(text);
            ep.Address.clear();
            return ep;
        }

        // IPv6 bracketed form "[::1]:7777"
        if (text.front() == '[') {
            const size_t close = text.find(']');
            if (close != std::string_view::npos) {
                ep.Address = std::string(text.substr(1u, close - 1u));
                if (close + 1u < text.size() && text[close + 1u] == ':') {
                    const long p = std::strtol(std::string(text.substr(close + 2u)).c_str(), nullptr, 10);
                    if (p >= 0 && p <= 65535) ep.Port = static_cast<uint16_t>(p);
                }
                return ep;
            }
        }

        const size_t colon = text.rfind(':');
        if (colon != std::string_view::npos) {
            ep.Address = std::string(text.substr(0u, colon));
            const long p = std::strtol(std::string(text.substr(colon + 1u)).c_str(), nullptr, 10);
            if (p >= 0 && p <= 65535) ep.Port = static_cast<uint16_t>(p);
        } else {
            ep.Address = std::string(text);
        }
        return ep;
    }

    std::string NetworkEndpoint::ToString() const {
        if (!Identity.empty() && Address.empty()) return Identity;
        if (Address.find(':') != std::string::npos) {
            return "[" + Address + "]:" + std::to_string(Port);
        }
        return Address + ":" + std::to_string(Port);
    }

    bool NetworkTransportRegistry::RegisterFactory(std::string_view backendName,
                                                   uint64_t ownerId,
                                                   NetworkTransportFactoryFn factory) {
        if (backendName.empty() || !factory) return false;
        const std::string key = LowerAscii(backendName);
        if (key == "loopback") return false; // Built-in loopback is reserved.
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        state.Factories[key] = FactoryEntry{ ownerId, std::move(factory) };
        return true;
    }

    void NetworkTransportRegistry::Unregister(std::string_view backendName) {
        if (backendName.empty()) return;
        const std::string key = LowerAscii(backendName);
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        state.Factories.erase(key);
    }

    void NetworkTransportRegistry::UnregisterByOwner(uint64_t ownerId) {
        if (ownerId == 0u) return;
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        for (auto it = state.Factories.begin(); it != state.Factories.end(); ) {
            if (it->second.OwnerId == ownerId) it = state.Factories.erase(it);
            else ++it;
        }
    }

    std::unique_ptr<INetworkTransport> NetworkTransportRegistry::Create(std::string_view backendName) {
        const std::string key = LowerAscii(backendName.empty() ? "loopback" : backendName);
        if (key == "loopback") {
            return CreateLoopbackTransport();
        }
        auto& state = GetState();
        NetworkTransportFactoryFn fn;
        {
            std::lock_guard<std::mutex> lock(state.Mutex);
            const auto it = state.Factories.find(key);
            if (it == state.Factories.end()) return nullptr;
            fn = it->second.Factory;
        }
        return fn ? fn() : nullptr;
    }

    bool NetworkTransportRegistry::HasBackend(std::string_view backendName) {
        const std::string key = LowerAscii(backendName);
        if (key == "loopback") return true;
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        return state.Factories.contains(key);
    }

    std::vector<std::string> NetworkTransportRegistry::ListBackends() {
        std::vector<std::string> out{ "loopback" };
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.Mutex);
        for (const auto& [name, _] : state.Factories) {
            out.push_back(name);
        }
        std::sort(out.begin(), out.end());
        return out;
    }

} // namespace Kite
