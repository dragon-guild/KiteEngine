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

#include <Kite/PluginSDK.hpp>

#include <cstdint>

namespace KiteNetENet {
void FillENetProviderV1(Kite::SDK::NetworkTransportProviderV1& out) noexcept;
} // namespace KiteNetENet

namespace {
const Kite::SDK::NetworkTransportService* g_NetSvc = nullptr;
std::uint64_t g_Owner = 0u;
} // namespace

#if defined(KITE_PLUGIN_DESCRIPTOR) && defined(KITE_PLUGIN_ID) && defined(KITE_PLUGIN_MODULE_NAME)
KITE_PLUGIN_DESCRIPTOR(KITE_PLUGIN_ID, KITE_PLUGIN_MODULE_NAME)
#endif

KITE_PLUGIN_EXPORT bool kite_plugin_start(const Kite::PluginRuntime::PluginHostApi* host) noexcept {
    try {
        if (!host || host->struct_size != sizeof(*host) ||
            host->abi_version != Kite::PluginRuntime::kPluginAbiVersion || !host->get_service) {
            return false;
        }
        g_Owner = host->owner_id;
        g_NetSvc = static_cast<const Kite::SDK::NetworkTransportService*>(
            host->get_service(host->user_data, Kite::SDK::NetworkTransportServiceId,
                              sizeof(Kite::SDK::NetworkTransportService)));
        if (!g_NetSvc || !g_NetSvc->RegisterTransportProvider) return false;

        Kite::SDK::NetworkTransportProviderV1 provider{};
        KiteNetENet::FillENetProviderV1(provider);
        return g_NetSvc->RegisterTransportProvider(g_NetSvc->User, g_Owner, &provider);
    } catch (...) {
        return false;
    }
}

KITE_PLUGIN_EXPORT void kite_plugin_stop() noexcept {
    if (g_NetSvc && g_NetSvc->UnregisterTransportProvider && g_Owner != 0u) {
        g_NetSvc->UnregisterTransportProvider(g_NetSvc->User, g_Owner, "enet");
    }
    g_NetSvc = nullptr;
    g_Owner = 0u;
}
