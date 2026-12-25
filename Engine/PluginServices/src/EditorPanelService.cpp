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
#include "PluginSDKConfig.hpp"
#include <Kite/JobSystem.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Kite::PluginServicesDetail {
namespace {
bool ValidatePanelAccess(void* user,
                         std::uint64_t owner,
                         PluginServiceSession::State*& outState,
                         SDK::EditorPanelStatus& outStatus) {
    auto* state = static_cast<PluginServiceSession::State*>(user);
    if (!state || !state->Alive) {
        outStatus = SDK::EditorPanelStatus::InactiveScope;
        return false;
    }
    if (state->Thread != std::this_thread::get_id() || JobSystem::GetActiveTaskDepth() != 0) {
        outStatus = SDK::EditorPanelStatus::WrongThread;
        return false;
    }
    if (!state->Access(owner)) {
        outStatus = SDK::EditorPanelStatus::InactiveScope;
        return false;
    }
    outState = state;
    outStatus = SDK::EditorPanelStatus::Ok;
    return true;
}

bool OwnsComponentType(const PluginServiceSession::State& state,
                       std::uint64_t callerOwner,
                       const std::string& typeId) {
    const auto tIt = state.Types.find(typeId);
    if (tIt == state.Types.end() || !tIt->second || !tIt->second->Active) return false;
    if (tIt->second->Owner == callerOwner) return true;
    const auto callerPlugin = Registry::PluginIdFor(state.Registrations, callerOwner);
    const auto typePlugin = Registry::PluginIdFor(state.Registrations, tIt->second->Owner);
    return !callerPlugin.empty() && callerPlugin == typePlugin;
}

SDK::EditorPanelStatus RegisterPanelImpl(void* user,
                                         std::uint64_t owner,
                                         const SDK::EditorPanelDescPOD* desc) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!desc || !desc->PanelId || desc->PanelId[0] == '\0' || !desc->Draw) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (desc->Version != SDK::Version || desc->StructSize != sizeof(SDK::EditorPanelDescPOD)) {
        return SDK::EditorPanelStatus::UnsupportedVersion;
    }
    if (desc->User && !desc->DestroyUser) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if ((desc->Kind != SDK::EditorPanelKind::ViewportMode && desc->Kind != SDK::EditorPanelKind::UtilityPanel) ||
        static_cast<std::uint32_t>(desc->DefaultSlot) > static_cast<std::uint32_t>(SDK::EditorPanelSlot::BottomDock)) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (desc->Kind == SDK::EditorPanelKind::ViewportMode &&
        desc->DefaultSlot != SDK::EditorPanelSlot::ViewportToolbar) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (desc->Kind == SDK::EditorPanelKind::UtilityPanel &&
        desc->DefaultSlot == SDK::EditorPanelSlot::ViewportToolbar) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    const std::string pluginId = Registry::PluginIdFor(state->Registrations, owner);
    const std::string panelId = desc->PanelId;
    if (pluginId.empty() || !panelId.starts_with(pluginId + "/") || panelId.size() <= pluginId.size() + 1u) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (state->EditorPanels.contains(panelId)) {
        return SDK::EditorPanelStatus::AlreadyRegistered;
    }
    auto codeLease = Registry::LeaseFor(state->Registrations, owner);
    if (!codeLease) {
        return SDK::EditorPanelStatus::InactiveScope;
    }

    auto entry = std::make_shared<RegisteredEditorPanel>();
    entry->Owner = owner;
    entry->CodeLease = std::move(codeLease);
    entry->PanelId = panelId;
    entry->Title = (desc->Title && desc->Title[0] != '\0') ? desc->Title : panelId;
    entry->ShortLabel = (desc->ShortLabel && desc->ShortLabel[0] != '\0')
        ? desc->ShortLabel
        : entry->Title.substr(0, std::min<std::size_t>(2u, entry->Title.size()));
    entry->IconName = desc->IconName ? desc->IconName : "";
    entry->Tooltip = desc->Tooltip ? desc->Tooltip : entry->Title;
    entry->LinkedViewportToolId = desc->LinkedViewportToolId ? desc->LinkedViewportToolId : "";
    entry->TargetComponentTypeId = desc->TargetComponentTypeId ? desc->TargetComponentTypeId : "";
    entry->Desc = *desc;
    entry->Desc.PanelId = entry->PanelId.c_str();
    entry->Desc.Title = entry->Title.c_str();
    entry->Desc.ShortLabel = entry->ShortLabel.c_str();
    entry->Desc.IconName = entry->IconName.c_str();
    entry->Desc.Tooltip = entry->Tooltip.c_str();
    entry->Desc.LinkedViewportToolId = entry->LinkedViewportToolId.empty() ? nullptr : entry->LinkedViewportToolId.c_str();
    entry->Desc.TargetComponentTypeId = entry->TargetComponentTypeId.empty() ? nullptr : entry->TargetComponentTypeId.c_str();
    entry->Active = true;

    struct Token {
        std::weak_ptr<PluginServiceSession::State> Session;
        std::weak_ptr<RegisteredEditorPanel> Entry;
    };
    auto token = std::make_unique<Token>(Token{state->weak_from_this(), entry});
    const std::string regKey = "kite.native.editor_panel/" + panelId;
    if (!Registry::RegisterFor(state->Registrations, owner, regKey.c_str(), token.get(), [](void* raw) {
            std::unique_ptr<Token> tok(static_cast<Token*>(raw));
            auto panel = tok->Entry.lock();
            if (!panel) return;
            panel->Active = false;
            if (auto s = tok->Session.lock()) {
                if (s->ActiveViewportModePanelId == panel->PanelId) {
                    s->ActiveViewportModePanelId.clear();
                    s->ViewportModeSuspendedForPlay = false;
                    if (!panel->LinkedViewportToolId.empty() &&
                        s->ExplicitActiveViewportToolId == panel->LinkedViewportToolId) {
                        s->ExplicitActiveViewportToolId.clear();
                    }
                }
                const auto it = s->EditorPanels.find(panel->PanelId);
                if (it != s->EditorPanels.end() && it->second == panel) {
                    s->EditorPanels.erase(it);
                }
            }
        })) {
        return SDK::EditorPanelStatus::InactiveScope;
    }
    token.release();
    state->EditorPanels.emplace(panelId, std::move(entry));
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus UnregisterPanelImpl(void* user, std::uint64_t owner, const char* panelId) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!panelId || panelId[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;

    const auto it = state->EditorPanels.find(panelId);
    if (it == state->EditorPanels.end()) return SDK::EditorPanelStatus::NotFound;
    if (it->second->Owner != owner) return SDK::EditorPanelStatus::InactiveScope;

    if (state->ActiveViewportModePanelId == panelId) {
        if (it->second->Active && it->second->Desc.OnDeactivated) {
            const auto ctx = BuildEditorPanelContext(*state, *it->second, 0ull, 0ull, false);
            Checked([&] { it->second->Desc.OnDeactivated(it->second->Desc.User, &ctx); return true; });
        }
        if (!it->second->LinkedViewportToolId.empty() &&
            state->ExplicitActiveViewportToolId == it->second->LinkedViewportToolId) {
            state->ExplicitActiveViewportToolId.clear();
        }
        state->ActiveViewportModePanelId.clear();
        state->ViewportModeSuspendedForPlay = false;
    }
    it->second->Active = false;
    state->EditorPanels.erase(it);
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus SetActiveModeImpl(void* user, std::uint64_t owner, const char* panelId) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;

    if (panelId && panelId[0] != '\0') {
        const auto it = state->EditorPanels.find(panelId);
        if (it == state->EditorPanels.end() || !it->second || !it->second->Active) {
            return SDK::EditorPanelStatus::NotFound;
        }
        if (it->second->Desc.Kind != SDK::EditorPanelKind::ViewportMode) {
            return SDK::EditorPanelStatus::InvalidArgument;
        }
    }

    std::uint64_t activeSceneId = 0ull;
    for (const auto& weak : state->Scenes) {
        if (const auto s = std::dynamic_pointer_cast<PluginScene>(weak.lock())) {
            activeSceneId = s->Scene.GetInstanceId();
            break;
        }
    }

    if (!state->ActiveViewportModePanelId.empty() &&
        (!panelId || state->ActiveViewportModePanelId != panelId)) {
        if (const auto prevIt = state->EditorPanels.find(state->ActiveViewportModePanelId);
            prevIt != state->EditorPanels.end() && prevIt->second && prevIt->second->Active) {
            if (prevIt->second->Desc.OnDeactivated) {
                const auto ctx = BuildEditorPanelContext(*state, *prevIt->second, activeSceneId, 0ull, false);
                Checked([&] { prevIt->second->Desc.OnDeactivated(prevIt->second->Desc.User, &ctx); return true; });
            }
            if (!prevIt->second->LinkedViewportToolId.empty() &&
                state->ExplicitActiveViewportToolId == prevIt->second->LinkedViewportToolId) {
                state->ExplicitActiveViewportToolId.clear();
            }
        }
        state->ActiveViewportModePanelId.clear();
        state->ViewportModeSuspendedForPlay = false;
    }

    if (!panelId || panelId[0] == '\0') {
        return SDK::EditorPanelStatus::Ok;
    }

    const auto nextIt = state->EditorPanels.find(panelId);
    if (nextIt == state->EditorPanels.end() || !nextIt->second || !nextIt->second->Active) {
        return SDK::EditorPanelStatus::NotFound;
    }
    auto& nextPanel = *nextIt->second;
    const bool changing = (state->ActiveViewportModePanelId != nextPanel.PanelId);
    state->ActiveViewportModePanelId = nextPanel.PanelId;
    state->ViewportModeSuspendedForPlay = false;
    nextPanel.Open = true;
    if (!nextPanel.LinkedViewportToolId.empty()) {
        state->ExplicitActiveViewportToolId = nextPanel.LinkedViewportToolId;
    } else {
        state->ExplicitActiveViewportToolId.clear();
    }
    if (changing && nextPanel.Desc.OnActivated) {
        const auto ctx = BuildEditorPanelContext(*state, nextPanel, activeSceneId, 0ull, false);
        Checked([&] { nextPanel.Desc.OnActivated(nextPanel.Desc.User, &ctx); return true; });
    }
    return SDK::EditorPanelStatus::Ok;
}

std::uint32_t GetActiveModeImpl(void* user, std::uint64_t owner, char* outPanelId, std::uint32_t bufferBytes) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return 0u;
    const std::uint32_t len = static_cast<std::uint32_t>(state->ActiveViewportModePanelId.size());
    if (outPanelId && bufferBytes > 0u) {
        const std::uint32_t copyLen = std::min<std::uint32_t>(len, bufferBytes - 1u);
        if (copyLen > 0u) {
            std::memcpy(outPanelId, state->ActiveViewportModePanelId.data(), copyLen);
        }
        outPanelId[copyLen] = '\0';
    }
    return len;
}

SDK::EditorPanelStatus SetPanelOpenImpl(void* user, std::uint64_t owner, const char* panelId, bool open) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!panelId || panelId[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;

    const auto it = state->EditorPanels.find(panelId);
    if (it == state->EditorPanels.end() || !it->second || !it->second->Active) {
        return SDK::EditorPanelStatus::NotFound;
    }
    if (it->second->Desc.Kind == SDK::EditorPanelKind::ViewportMode) {
        return open ? SetActiveModeImpl(user, owner, panelId)
                    : (state->ActiveViewportModePanelId == panelId ? SetActiveModeImpl(user, owner, nullptr)
                                                                   : SDK::EditorPanelStatus::Ok);
    }
    it->second->Open = open;
    return SDK::EditorPanelStatus::Ok;
}

bool IsPanelOpenImpl(void* user, std::uint64_t owner, const char* panelId) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status) || !panelId || panelId[0] == '\0') return false;
    const auto it = state->EditorPanels.find(panelId);
    if (it == state->EditorPanels.end() || !it->second || !it->second->Active) return false;
    if (it->second->Desc.Kind == SDK::EditorPanelKind::ViewportMode) {
        return state->ActiveViewportModePanelId == panelId && it->second->Open;
    }
    return it->second->Open;
}

SDK::EditorPanelStatus FindEntitiesWithComponentImpl(void* user,
                                                     std::uint64_t owner,
                                                     std::uint64_t sceneId,
                                                     const char* typeId,
                                                     std::uint64_t* outEntityUUIDs,
                                                     std::uint32_t maxCount,
                                                     std::uint32_t* outTotalCount) {
    if (outTotalCount) *outTotalCount = 0u;
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (sceneId == 0ull || !typeId || typeId[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;
    PluginScene* scene = FindPluginScene(*state, sceneId);
    if (!scene) return SDK::EditorPanelStatus::InvalidScene;

    const auto bIt = scene->Buckets.find(typeId);
    if (bIt == scene->Buckets.end() || !bIt->second) {
        return SDK::EditorPanelStatus::Ok;
    }
    const TypeBucket& bucket = *bIt->second;
    const std::uint32_t total = static_cast<std::uint32_t>(bucket.Entities.size());
    if (outTotalCount) *outTotalCount = total;
    if (outEntityUUIDs && maxCount > 0u) {
        const std::uint32_t n = std::min(total, maxCount);
        for (std::uint32_t i = 0u; i < n; ++i) {
            outEntityUUIDs[i] = bucket.Entities[i].Entity;
        }
    }
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus SelectEntityImpl(void* user,
                                        std::uint64_t owner,
                                        std::uint64_t sceneId,
                                        std::uint64_t entityUUID) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (sceneId == 0ull) return SDK::EditorPanelStatus::InvalidArgument;
    if (!state->EditorPanelHost.SelectEntity) return SDK::EditorPanelStatus::NotAvailable;
    return Checked([&] {
        return state->EditorPanelHost.SelectEntity(state->EditorPanelHost.User, sceneId, entityUUID);
    }) ? SDK::EditorPanelStatus::Ok : SDK::EditorPanelStatus::InvalidScene;
}

SDK::EditorPanelStatus CreateEntityWithComponentImpl(void* user,
                                                     std::uint64_t owner,
                                                     std::uint64_t sceneId,
                                                     const char* displayName,
                                                     const char* typeId,
                                                     std::uint64_t* outEntityUUID) {
    if (outEntityUUID) *outEntityUUID = 0ull;
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (sceneId == 0ull || !typeId || typeId[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;
    if (!OwnsComponentType(*state, owner, typeId)) return SDK::EditorPanelStatus::InactiveScope;
    if (!state->EditorPanelHost.CreateEntityWithComponent) return SDK::EditorPanelStatus::NotAvailable;
    std::uint64_t createdUUID = 0ull;
    const bool ok = Checked([&] {
        return state->EditorPanelHost.CreateEntityWithComponent(
            state->EditorPanelHost.User, owner, sceneId, displayName, typeId, &createdUUID);
    });
    if (outEntityUUID) *outEntityUUID = createdUUID;
    return ok ? SDK::EditorPanelStatus::Ok : SDK::EditorPanelStatus::InvalidScene;
}

bool IsValidPluginIconName(const std::string& pluginId, std::string_view iconName) {
    if (pluginId.empty() || iconName.empty() || iconName.size() > 128u) return false;
    if (!iconName.starts_with(pluginId) || iconName.size() <= pluginId.size() + 1u ||
        iconName[pluginId.size()] != '/') {
        return false;
    }
    const std::string_view suffix = iconName.substr(pluginId.size() + 1u);
    if (suffix.empty() || suffix.front() == '/' || suffix.back() == '/') return false;
    if (suffix.find("..") != std::string_view::npos || suffix.find("//") != std::string_view::npos) return false;
    for (const char ch : suffix) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (!(std::isalnum(u) || ch == '_' || ch == '-' || ch == '.' || ch == '/')) return false;
    }
    return true;
}

bool ValidateRelativeSvgPath(std::string_view relPathStr) {
    if (relPathStr.empty() || relPathStr.size() > 512u) return false;
    if (relPathStr.find(':') != std::string_view::npos) return false;
    const std::filesystem::path rel(relPathStr);
    if (rel.is_absolute() || rel.has_root_path() || rel.has_root_name()) return false;
    for (const auto& part : rel) {
        if (part == "..") return false;
    }
    std::string ext = rel.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".svg";
}

SDK::EditorPanelStatus RegisterIconSvgInternal(PluginServiceSession::State& state,
                                               std::uint64_t owner,
                                               const char* iconNameRaw,
                                               std::string svgContent) {
    if (!iconNameRaw || iconNameRaw[0] == '\0' || svgContent.empty() || svgContent.size() > (1024u * 1024u)) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    const std::string pluginId = Registry::PluginIdFor(state.Registrations, owner);
    const std::string iconName = iconNameRaw;
    if (!IsValidPluginIconName(pluginId, iconName)) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    std::string svgLower;
    svgLower.reserve(std::min<std::size_t>(svgContent.size(), 512u));
    for (std::size_t i = 0; i < svgContent.size() && i < 512u; ++i) {
        svgLower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(svgContent[i]))));
    }
    if (svgLower.find("<svg") == std::string::npos && svgContent.find("<svg") == std::string::npos) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (state.PluginIcons.contains(iconName)) {
        return SDK::EditorPanelStatus::AlreadyRegistered;
    }
    auto codeLease = Registry::LeaseFor(state.Registrations, owner);
    if (!codeLease) {
        return SDK::EditorPanelStatus::InactiveScope;
    }

    if (!state.PluginIconCleanupOwners.contains(owner)) {
        struct Token {
            std::weak_ptr<PluginServiceSession::State> Session;
            std::uint64_t Owner = 0;
        };
        auto token = std::make_unique<Token>(Token{state.weak_from_this(), owner});
        const std::string regKey = "kite.native.editor_icons/" + std::to_string(owner);
        if (!Registry::RegisterFor(state.Registrations, owner, regKey.c_str(), token.get(), [](void* raw) {
                std::unique_ptr<Token> tok(static_cast<Token*>(raw));
                if (auto s = tok->Session.lock()) {
                    for (auto it = s->PluginIcons.begin(); it != s->PluginIcons.end();) {
                        if (it->second && it->second->Owner == tok->Owner) {
                            const std::string removedName = it->first;
                            it->second->Active = false;
                            it = s->PluginIcons.erase(it);
                            if (s->EditorPanelHost.UnregisterPluginIcon) {
                                Checked([&] {
                                    s->EditorPanelHost.UnregisterPluginIcon(
                                        s->EditorPanelHost.User, removedName.c_str());
                                    return true;
                                });
                            }
                        } else {
                            ++it;
                        }
                    }
                    s->PluginIconCleanupOwners.erase(tok->Owner);
                }
            })) {
            return SDK::EditorPanelStatus::InactiveScope;
        }
        token.release();
        state.PluginIconCleanupOwners.insert(owner);
    }

    if (state.EditorPanelHost.RegisterPluginIconSvg) {
        const bool ok = Checked([&] {
            return state.EditorPanelHost.RegisterPluginIconSvg(
                state.EditorPanelHost.User, iconName.c_str(), svgContent.c_str());
        });
        if (!ok) return SDK::EditorPanelStatus::InvalidArgument;
    }

    auto entry = std::make_shared<RegisteredPluginIcon>();
    entry->Owner = owner;
    entry->CodeLease = std::move(codeLease);
    entry->IconName = iconName;
    entry->SvgContent = std::move(svgContent);
    entry->Active = true;
    state.PluginIcons.emplace(iconName, std::move(entry));
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus RegisterIconFileImpl(void* user,
                                            std::uint64_t owner,
                                            const char* iconName,
                                            const char* relativePath) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!iconName || iconName[0] == '\0' || !relativePath || !ValidateRelativeSvgPath(relativePath)) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }

    const std::filesystem::path pluginRoot = Registry::PluginRootFor(state->Registrations, owner);
    if (pluginRoot.empty()) return SDK::EditorPanelStatus::NotFound;

    std::error_code ec;
    const std::filesystem::path rootCanon = std::filesystem::weakly_canonical(pluginRoot, ec);
    if (ec || rootCanon.empty()) return SDK::EditorPanelStatus::NotFound;

    const std::filesystem::path candidate = pluginRoot / std::filesystem::path(relativePath);
    const std::filesystem::path fullCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return SDK::EditorPanelStatus::NotFound;

    const auto [rootEnd, fullPos] = std::mismatch(rootCanon.begin(), rootCanon.end(), fullCanon.begin(), fullCanon.end());
    if (rootEnd != rootCanon.end() || fullPos == fullCanon.end()) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (!std::filesystem::is_regular_file(fullCanon, ec) || ec) {
        return SDK::EditorPanelStatus::NotFound;
    }

    const std::uintmax_t fileSize = std::filesystem::file_size(fullCanon, ec);
    if (ec || fileSize == 0u || fileSize > (1024u * 1024u)) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }

    std::ifstream in(fullCanon, std::ios::binary);
    if (!in) return SDK::EditorPanelStatus::NotFound;
    std::ostringstream ss;
    ss << in.rdbuf();
    return RegisterIconSvgInternal(*state, owner, iconName, ss.str());
}

SDK::EditorPanelStatus RegisterIconSvgImpl(void* user,
                                           std::uint64_t owner,
                                           const char* iconName,
                                           const char* svgContent) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!svgContent) return SDK::EditorPanelStatus::InvalidArgument;
    return RegisterIconSvgInternal(*state, owner, iconName, std::string(svgContent));
}

SDK::EditorPanelStatus UnregisterIconImpl(void* user,
                                          std::uint64_t owner,
                                          const char* iconName) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!iconName || iconName[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;

    const auto it = state->PluginIcons.find(iconName);
    if (it == state->PluginIcons.end()) return SDK::EditorPanelStatus::NotFound;
    if (it->second->Owner != owner) return SDK::EditorPanelStatus::InactiveScope;

    it->second->Active = false;
    state->PluginIcons.erase(it);
    if (state->EditorPanelHost.UnregisterPluginIcon) {
        Checked([&] {
            state->EditorPanelHost.UnregisterPluginIcon(state->EditorPanelHost.User, iconName);
            return true;
        });
    }
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus RegisterEntityTemplateImpl(void* user,
                                                  std::uint64_t owner,
                                                  const SDK::EditorEntityTemplateDescPOD* desc) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!desc || !desc->TemplateId || desc->TemplateId[0] == '\0' ||
        !desc->DisplayName || desc->DisplayName[0] == '\0' ||
        !desc->ComponentTypeId || desc->ComponentTypeId[0] == '\0') {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (desc->Version != SDK::Version || desc->StructSize != sizeof(SDK::EditorEntityTemplateDescPOD)) {
        return SDK::EditorPanelStatus::UnsupportedVersion;
    }
    const std::string pluginId = Registry::PluginIdFor(state->Registrations, owner);
    const std::string templateId = desc->TemplateId;
    if (pluginId.empty() || !templateId.starts_with(pluginId + "/") || templateId.size() <= pluginId.size() + 1u) {
        return SDK::EditorPanelStatus::InvalidArgument;
    }
    if (state->EntityTemplates.contains(templateId)) {
        return SDK::EditorPanelStatus::AlreadyRegistered;
    }
    if (!OwnsComponentType(*state, owner, desc->ComponentTypeId)) {
        return SDK::EditorPanelStatus::InactiveScope;
    }
    auto codeLease = Registry::LeaseFor(state->Registrations, owner);
    if (!codeLease) {
        return SDK::EditorPanelStatus::InactiveScope;
    }

    auto entry = std::make_shared<RegisteredEntityTemplate>();
    entry->Owner = owner;
    entry->CodeLease = std::move(codeLease);
    entry->TemplateId = templateId;
    entry->DisplayName = desc->DisplayName;
    entry->Category = desc->Category ? desc->Category : "";
    entry->IconName = desc->IconName ? desc->IconName : "";
    entry->ComponentTypeId = desc->ComponentTypeId;
    entry->ActivatePanelId = desc->ActivatePanelId ? desc->ActivatePanelId : "";
    entry->DefaultPosition = {desc->DefaultPosition[0], desc->DefaultPosition[1], desc->DefaultPosition[2]};
    entry->SortOrder = desc->SortOrder;
    entry->Active = true;

    if (!state->EntityTemplateCleanupOwners.contains(owner)) {
        struct Token {
            std::weak_ptr<PluginServiceSession::State> Session;
            std::uint64_t Owner = 0;
        };
        auto token = std::make_unique<Token>(Token{state->weak_from_this(), owner});
        const std::string regKey = "kite.native.entity_templates/" + std::to_string(owner);
        if (!Registry::RegisterFor(state->Registrations, owner, regKey.c_str(), token.get(), [](void* raw) {
                std::unique_ptr<Token> tok(static_cast<Token*>(raw));
                if (auto s = tok->Session.lock()) {
                    for (auto it = s->EntityTemplates.begin(); it != s->EntityTemplates.end();) {
                        if (it->second && it->second->Owner == tok->Owner) {
                            it->second->Active = false;
                            it = s->EntityTemplates.erase(it);
                        } else {
                            ++it;
                        }
                    }
                    s->EntityTemplateCleanupOwners.erase(tok->Owner);
                }
            })) {
            return SDK::EditorPanelStatus::InactiveScope;
        }
        token.release();
        state->EntityTemplateCleanupOwners.insert(owner);
    }
    state->EntityTemplates.emplace(templateId, std::move(entry));
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus UnregisterEntityTemplateImpl(void* user,
                                                    std::uint64_t owner,
                                                    const char* templateId) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!templateId || templateId[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;

    const auto it = state->EntityTemplates.find(templateId);
    if (it == state->EntityTemplates.end()) return SDK::EditorPanelStatus::NotFound;
    if (it->second->Owner != owner) return SDK::EditorPanelStatus::InactiveScope;

    it->second->Active = false;
    state->EntityTemplates.erase(it);
    return SDK::EditorPanelStatus::Ok;
}

SDK::EditorPanelStatus SelectAssetImpl(void* user,
                                       std::uint64_t owner,
                                       const char* assetPath) {
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (!assetPath || assetPath[0] == '\0') return SDK::EditorPanelStatus::InvalidArgument;
    if (!state->EditorPanelHost.SelectAsset) return SDK::EditorPanelStatus::NotAvailable;
    return Checked([&] {
        return state->EditorPanelHost.SelectAsset(state->EditorPanelHost.User, assetPath);
    }) ? SDK::EditorPanelStatus::Ok : SDK::EditorPanelStatus::NotFound;
}

SDK::EditorPanelStatus GetEntityDisplayNameImpl(void* user,
                                                std::uint64_t owner,
                                                std::uint64_t sceneId,
                                                std::uint64_t entityUUID,
                                                char* outName,
                                                std::uint32_t bufferBytes) {
    if (outName && bufferBytes > 0u) outName[0] = '\0';
    SDK::EditorPanelStatus status = SDK::EditorPanelStatus::Ok;
    PluginServiceSession::State* state = nullptr;
    if (!ValidatePanelAccess(user, owner, state, status)) return status;
    if (sceneId == 0ull || entityUUID == 0ull) return SDK::EditorPanelStatus::InvalidArgument;
    PluginScene* scene = FindPluginScene(*state, sceneId);
    if (!scene) return SDK::EditorPanelStatus::InvalidScene;
    const Entity ent = scene->Scene.GetEntityByUUID(UUID(entityUUID));
    if (!ent) return SDK::EditorPanelStatus::NotFound;
    std::string name;
    if (ent.HasComponent<TagComponent>()) {
        name = ent.GetComponent<TagComponent>().Tag;
    }
    if (outName && bufferBytes > 0u) {
        const std::uint32_t copyLen = static_cast<std::uint32_t>(
            std::min<std::size_t>(name.size(), static_cast<std::size_t>(bufferBytes - 1u)));
        if (copyLen > 0u) {
            std::memcpy(outName, name.data(), copyLen);
        }
        outName[copyLen] = '\0';
    }
    return SDK::EditorPanelStatus::Ok;
}

} // namespace

SDK::EditorPanelContextPOD BuildEditorPanelContext(const PluginServiceSession::State& state,
                                        const RegisteredEditorPanel& panel,
                                        std::uint64_t sceneId,
                                        std::uint64_t selectedEntityUUID,
                                        bool isPlayMode) {
    SDK::EditorPanelContextPOD ctx{};
    ctx.StructSize = sizeof(ctx);
    ctx.Version = SDK::Version;
    ctx.ActiveSceneId = sceneId;
    ctx.SelectedEntityUUID = selectedEntityUUID;
    ctx.PrimaryTargetEntityUUID = ResolveEditorPanelTargetEntity(state, panel, sceneId, selectedEntityUUID);
    ctx.IsPlayMode = isPlayMode ? 1u : 0u;
    return ctx;
}

std::uint64_t ResolveEditorPanelTargetEntity(const PluginServiceSession::State& state,
                                             const RegisteredEditorPanel& panel,
                                             std::uint64_t sceneId,
                                             std::uint64_t selectedEntityUUID) {
    if (sceneId == 0ull || panel.TargetComponentTypeId.empty()) {
        return selectedEntityUUID;
    }
    PluginScene* scene = FindPluginScene(const_cast<PluginServiceSession::State&>(state), sceneId);
    if (!scene) return 0ull;

    const auto bIt = scene->Buckets.find(panel.TargetComponentTypeId);
    if (bIt == scene->Buckets.end() || !bIt->second || bIt->second->Entities.empty()) {
        panel.LastTargetEntityUUID = 0ull;
        return 0ull;
    }
    const TypeBucket& bucket = *bIt->second;

    if (selectedEntityUUID != 0ull) {
        const Entity selEnt = scene->Scene.GetEntityByUUID(UUID(selectedEntityUUID));
        if (selEnt && bucket.EntityToSlot.contains(static_cast<entt::entity>(selEnt))) {
            panel.LastTargetEntityUUID = selectedEntityUUID;
            return selectedEntityUUID;
        }
    }

    if (panel.LastTargetEntityUUID != 0ull) {
        const Entity cachedEnt = scene->Scene.GetEntityByUUID(UUID(panel.LastTargetEntityUUID));
        if (cachedEnt && bucket.EntityToSlot.contains(static_cast<entt::entity>(cachedEnt))) {
            return panel.LastTargetEntityUUID;
        }
    }

    panel.LastTargetEntityUUID = bucket.Entities.front().Entity;
    return panel.LastTargetEntityUUID;
}

void InitEditorPanelService(PluginServiceSession::State& state) {
    state.RegisterOwnerTeardownHook(&ClearOwnerEditorPanels);
    state.EditorPanelApi = {};
    state.EditorPanelApi.StructSize = sizeof(SDK::EditorPanelService);
    state.EditorPanelApi.Version = SDK::Version;
    state.EditorPanelApi.SdkFingerprint = KITE_PLUGIN_SDK_FINGERPRINT;
    state.EditorPanelApi.User = &state;
    state.EditorPanelApi.RegisterPanel = &RegisterPanelImpl;
    state.EditorPanelApi.UnregisterPanel = &UnregisterPanelImpl;
    state.EditorPanelApi.SetActiveMode = &SetActiveModeImpl;
    state.EditorPanelApi.GetActiveMode = &GetActiveModeImpl;
    state.EditorPanelApi.SetPanelOpen = &SetPanelOpenImpl;
    state.EditorPanelApi.IsPanelOpen = &IsPanelOpenImpl;
    state.EditorPanelApi.FindEntitiesWithComponent = &FindEntitiesWithComponentImpl;
    state.EditorPanelApi.SelectEntity = &SelectEntityImpl;
    state.EditorPanelApi.CreateEntityWithComponent = &CreateEntityWithComponentImpl;
    state.EditorPanelApi.RegisterIconFile = &RegisterIconFileImpl;
    state.EditorPanelApi.RegisterIconSvg = &RegisterIconSvgImpl;
    state.EditorPanelApi.UnregisterIcon = &UnregisterIconImpl;
    state.EditorPanelApi.RegisterEntityTemplate = &RegisterEntityTemplateImpl;
    state.EditorPanelApi.UnregisterEntityTemplate = &UnregisterEntityTemplateImpl;
    state.EditorPanelApi.SelectAsset = &SelectAssetImpl;
    state.EditorPanelApi.GetEntityDisplayName = &GetEntityDisplayNameImpl;
    InitEditorPanelWidgetCallbacks(state);
}

void ClearOwnerEditorPanels(PluginServiceSession::State& state, std::uint64_t owner) {
    for (auto it = state.EditorPanels.begin(); it != state.EditorPanels.end();) {
        if (it->second && it->second->Owner == owner) {
            if (state.ActiveViewportModePanelId == it->first) {
                if (!it->second->LinkedViewportToolId.empty() &&
                    state.ExplicitActiveViewportToolId == it->second->LinkedViewportToolId) {
                    state.ExplicitActiveViewportToolId.clear();
                }
                state.ActiveViewportModePanelId.clear();
                state.ViewportModeSuspendedForPlay = false;
            }
            it->second->Active = false;
            it = state.EditorPanels.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = state.EntityTemplates.begin(); it != state.EntityTemplates.end();) {
        if (it->second && it->second->Owner == owner) {
            it->second->Active = false;
            it = state.EntityTemplates.erase(it);
        } else {
            ++it;
        }
    }
    state.EntityTemplateCleanupOwners.erase(owner);
    for (auto it = state.PluginIcons.begin(); it != state.PluginIcons.end();) {
        if (it->second && it->second->Owner == owner) {
            const std::string removedName = it->first;
            it->second->Active = false;
            it = state.PluginIcons.erase(it);
            if (state.EditorPanelHost.UnregisterPluginIcon) {
                Checked([&] {
                    state.EditorPanelHost.UnregisterPluginIcon(state.EditorPanelHost.User, removedName.c_str());
                    return true;
                });
            }
        } else {
            ++it;
        }
    }
    state.PluginIconCleanupOwners.erase(owner);
}

} // namespace Kite::PluginServicesDetail
