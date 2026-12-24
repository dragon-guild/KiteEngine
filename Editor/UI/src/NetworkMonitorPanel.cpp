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

#include <Kite/NetworkMonitorPanel.hpp>
#include <Kite/NetworkSession.hpp>
#include <Kite/NetworkTransport.hpp>
#include <Kite/EditorTheme.hpp>

#include <imgui.h>

#include <algorithm>
#include <vector>

namespace Kite {

    void NetworkMonitorPanel::OnImGuiRender(bool* pOpen) {
        if (!ImGui::Begin("Network Monitor", pOpen)) {
            ImGui::End();
            return;
        }

        const auto backends = NetworkTransportRegistry::ListBackends();
        if (!backends.empty()) {
            m_BackendIdx = std::clamp(m_BackendIdx, 0, static_cast<int>(backends.size()) - 1);
            if (ImGui::BeginCombo("Backend", backends[static_cast<size_t>(m_BackendIdx)].c_str())) {
                for (int i = 0; i < static_cast<int>(backends.size()); ++i) {
                    const bool selected = (i == m_BackendIdx);
                    if (ImGui::Selectable(backends[static_cast<size_t>(i)].c_str(), selected)) {
                        m_BackendIdx = i;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
        }

        ImGui::Separator();
        if (!m_Session || !m_Session->IsActive()) {
            ImGui::TextDisabled("Session: Disconnected (%s)", m_StatusText.c_str());
        } else {
            const char* roleName = "None";
            switch (m_Session->GetRole()) {
                case NetworkRole::DedicatedServer: roleName = "Dedicated Server"; break;
                case NetworkRole::ListenServer:    roleName = "Listen Server"; break;
                case NetworkRole::Client:          roleName = "Client"; break;
                default: break;
            }
            ImGui::Text("Role: %s | Backend: %.*s | PeerId: %u | Connected: %zu",
                        roleName,
                        static_cast<int>(m_Session->GetBackendName().size()),
                        m_Session->GetBackendName().data(),
                        m_Session->GetLocalPeerId(),
                        m_Session->GetConnectedPeerCount());
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Quick Launch");
        ImGui::InputInt("Listen Port", &m_ListenPort);
        m_ListenPort = std::clamp(m_ListenPort, 1, 65535);
        char addrBuf[128]{};
        std::copy_n(m_ConnectAddress.c_str(), std::min<size_t>(m_ConnectAddress.size(), sizeof(addrBuf) - 1u), addrBuf);
        if (ImGui::InputText("Connect Endpoint", addrBuf, sizeof(addrBuf))) {
            m_ConnectAddress = addrBuf;
        }
        if (m_Session) {
            if (ImGui::Button("Start Listen Server")) {
                NetworkSessionConfig cfg{};
                cfg.Backend = backends.empty() ? "loopback" : backends[static_cast<size_t>(m_BackendIdx)];
                std::string err;
                if (m_Session->StartServer(cfg, NetworkEndpoint{ "0.0.0.0", static_cast<uint16_t>(m_ListenPort), {} }, false, &err)) {
                    m_StatusText = "Listening on :" + std::to_string(m_ListenPort);
                } else {
                    m_StatusText = err;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Connect Client")) {
                NetworkSessionConfig cfg{};
                cfg.Backend = backends.empty() ? "loopback" : backends[static_cast<size_t>(m_BackendIdx)];
                std::string err;
                if (m_Session->Connect(cfg, NetworkEndpoint::Parse(m_ConnectAddress), &err)) {
                    m_StatusText = "Connecting to " + m_ConnectAddress;
                } else {
                    m_StatusText = err;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Disconnect")) {
                m_Session->Shutdown();
                m_StatusText = "Disconnected";
            }
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Loopback Fault Injection");
        bool changed = false;
        changed |= ImGui::SliderFloat("Latency (ms)", &m_Fault.LatencyMs, 0.0f, 300.0f, "%.0f");
        changed |= ImGui::SliderFloat("Jitter (ms)", &m_Fault.JitterMs, 0.0f, 150.0f, "%.0f");
        changed |= ImGui::SliderFloat("Packet Loss (%)", &m_Fault.PacketLossPct, 0.0f, 40.0f, "%.1f");
        changed |= ImGui::SliderFloat("Reorder (%)", &m_Fault.ReorderPct, 0.0f, 40.0f, "%.1f");
        if (changed && m_Session) {
            m_Session->SetFaultConfig(m_Fault);
        }

        if (m_Session && m_Session->IsServer() && !m_Session->GetPeers().empty()) {
            ImGui::Separator();
            if (ImGui::BeginTable("PeersTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame)) {
                ImGui::TableSetupColumn("Peer");
                ImGui::TableSetupColumn("RTT (ms)");
                ImGui::TableSetupColumn("Loss (%)");
                ImGui::TableSetupColumn("Tx (KB/s)");
                ImGui::TableSetupColumn("Rx (KB/s)");
                ImGui::TableHeadersRow();
                for (const auto& [pid, info] : m_Session->GetPeers()) {
                    ConnectionStats stats{};
                    m_Session->GetPeerStats(pid, stats);
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%u", pid);
                    ImGui::TableSetColumnIndex(1); ImGui::Text("%.1f", stats.RttMs);
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%.1f", stats.PacketLossRatio * 100.0f);
                    ImGui::TableSetColumnIndex(3); ImGui::Text("%.2f", stats.BytesSentPerSec / 1024.0f);
                    ImGui::TableSetColumnIndex(4); ImGui::Text("%.2f", stats.BytesRecvPerSec / 1024.0f);
                }
                ImGui::EndTable();
            }
        }

        ImGui::End();
    }

} // namespace Kite
