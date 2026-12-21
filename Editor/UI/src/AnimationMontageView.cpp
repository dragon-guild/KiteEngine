#include "AnimationStudioInternal.hpp"
#include <Kite/EditorTheme.hpp>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::NewMontageDocument(const std::string& name) {
        m_MontageDef = AnimationMontageDefinition{};
        m_MontageDef.Id = GenerateAnimationId();
        m_MontageDef.Name = name.empty() ? "NewMontage" : name;
        m_MontageDef.SlotName = "DefaultSlot";
        if (!m_SkeletonPath.empty()) {
            std::string skelRef;
            if (!FileSystem::MakeAssetReference(m_SkeletonPath, skelRef)) {
                skelRef = PathToUtf8(m_SkeletonPath);
            }
            m_MontageDef.SkeletonRef = skelRef;
            m_MontageDef.CompatibilitySignature = m_RigSignature;
        }
        m_MontagePath.clear();
        m_MontageDirty = false;
        m_HasExplicitMontageDoc = true;
        m_SelectedMontageSectionIdx = -1;
        m_SelectedNotifyStateIdx = -1;
        m_SelectedWarpWindowIdx = -1;
        ClearMontagePreviewCache();
    }

    bool AnimationStudioPanel::SaveMontageDocument(std::string* outError) {
        if (m_MontagePath.empty()) {
            const std::string msg = "No file path assigned to Montage document; use Save As.";
            if (outError) *outError = msg;
            m_StatusBanner = msg;
            m_StatusIsError = true;
            return false;
        }
        return SaveMontageDocumentAs(m_MontagePath, outError);
    }

    bool AnimationStudioPanel::SaveMontageDocumentAs(const std::filesystem::path& path, std::string* outError) {
        std::string err;
        if (!AnimationAssetCodec::SaveAnimationMontage(PathToUtf8(path), m_MontageDef, &err)) {
            if (outError) *outError = err;
            m_StatusBanner = err.empty() ? "Failed saving AnimationMontage" : err;
            m_StatusIsError = true;
            return false;
        }
        m_MontagePath = path;
        m_MontageDirty = false;
        AssetManager::GetOrCreateMetadata(path);
        NotifyPublished(path);
        m_StatusBanner = "Saved Montage: " + m_MontageDef.Name;
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::AddMontageSection(const MontageSectionDefinition& sec, std::string* outError) {
        MontageSectionDefinition item = sec;
        if (item.Id.empty()) item.Id = GenerateAnimationId();
        if (item.Name.empty()) {
            if (outError) *outError = "Montage section Name cannot be empty";
            return false;
        }
        if (item.EndTime <= item.StartTime) {
            item.EndTime = item.StartTime + 0.1f;
        }
        std::vector<std::string> errs;
        if (!item.Validate(0.0f, &errs)) {
            if (outError) *outError = errs.empty() ? "Invalid Montage section" : errs.front();
            return false;
        }
        m_MontageDef.Sections.push_back(std::move(item));
        m_SelectedMontageSectionIdx = static_cast<int>(m_MontageDef.Sections.size()) - 1;
        m_MontageDirty = true;
        return true;
    }

    bool AnimationStudioPanel::AddMontageNotifyState(const AnimationNotifyStateDefinition& ns, std::string* outError) {
        AnimationNotifyStateDefinition item = ns;
        if (item.Id.empty()) item.Id = GenerateAnimationId();
        if (item.NotifyName.empty()) {
            if (outError) *outError = "NotifyState NotifyName cannot be empty";
            return false;
        }
        if (item.EndTime <= item.StartTime) {
            item.EndTime = item.StartTime + 0.1f;
        }
        std::vector<std::string> errs;
        if (!item.Validate(0.0f, &errs)) {
            if (outError) *outError = errs.empty() ? "Invalid NotifyState window" : errs.front();
            return false;
        }
        m_MontageDef.NotifyStates.push_back(std::move(item));
        m_SelectedNotifyStateIdx = static_cast<int>(m_MontageDef.NotifyStates.size()) - 1;
        m_MontageDirty = true;
        return true;
    }

    bool AnimationStudioPanel::ResizeMontageNotifyState(size_t index, float newStart, float newEnd, std::string* outError) {
        if (index >= m_MontageDef.NotifyStates.size()) {
            if (outError) *outError = "NotifyState index out of range";
            return false;
        }
        if (!std::isfinite(newStart) || !std::isfinite(newEnd) || newStart < 0.0f || newEnd <= newStart + 1e-4f) {
            if (outError) *outError = "Invalid NotifyState interval bounds";
            return false;
        }
        m_MontageDef.NotifyStates[index].StartTime = newStart;
        m_MontageDef.NotifyStates[index].EndTime = newEnd;
        m_MontageDirty = true;
        return true;
    }

    bool AnimationStudioPanel::AddClipMotionWarpWindow(const MotionWarpWindowDefinition& mw, std::string* outError) {
        MotionWarpWindowDefinition item = mw;
        if (item.Id.empty()) item.Id = GenerateAnimationId();
        if (item.WindowName.empty()) item.WindowName = "WarpWindow";
        if (item.WarpTargetName.empty()) item.WarpTargetName = "Target";
        const float maxDur = std::max(0.05f, m_ClipDoc.GetDefinition().Duration);
        item.StartTime = std::clamp(item.StartTime, 0.0f, maxDur - 1e-3f);
        item.EndTime = std::clamp(std::max(item.EndTime, item.StartTime + 1e-3f), item.StartTime + 1e-3f, maxDur);
        const bool ok = m_ClipDoc.Modify("Add MotionWarp Window", [&](AnimationClipDefinition& d) {
            d.MotionWarpWindows.push_back(item);
            return true;
        }, outError);
        if (ok) {
            const size_t newIdx = m_ClipDoc.GetDefinition().MotionWarpWindows.size() - 1;
            SelectKey({ ClipTrackKind::MotionWarp, "MotionWarp", newIdx }, false);
            m_ClipPreviewRev = 0;
        }
        return ok;
    }

    void AnimationStudioPanel::RenderMontageMode(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimMontageAuthoring", ImVec2(paneW, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const char* hdr = "Action Montage";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdr);
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 12.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdr);

        ImGui::SetCursorPos(ImVec2(paneW - 92.0f, 5.0f));
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS " Montage", EditorTheme::AccentPrimary, ImVec2(82.0f, 24.0f))) {
            NewMontageDocument("NewMontage");
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimMontageBody", ImVec2(std::max(40.0f, paneW - 20.0f), std::max(40.0f, height - kHeaderH - 12.0f)), false);

        if (EditorWidgets::BeginComponentCardSvg("MontagePropsCard", "Montage Settings", EditorIconId::Animation, true)) {
            if (EditorWidgets::BeginPropertyGrid("##MontagePropsGrid", 0.38f)) {
                char nameBuf[128]{}; std::snprintf(nameBuf, sizeof(nameBuf), "%s", m_MontageDef.Name.c_str());
                EditorWidgets::PropertyRow("Name");
                if (ImGui::InputText("##MtgName", nameBuf, sizeof(nameBuf))) {
                    m_MontageDef.Name = nameBuf; m_MontageDirty = true;
                }
                char slotBuf[128]{}; std::snprintf(slotBuf, sizeof(slotBuf), "%s", m_MontageDef.SlotName.c_str());
                EditorWidgets::PropertyRow("Slot");
                if (ImGui::InputText("##MtgSlot", slotBuf, sizeof(slotBuf))) {
                    m_MontageDef.SlotName = slotBuf; m_MontageDirty = true;
                }
                EditorWidgets::PropertyRow("Clip Ref");
                if (!m_CompatibleClipPaths.empty()) {
                    const std::string curLabel = m_MontageDef.ClipRef.empty()
                        ? "Select Clip..."
                        : StripAssetExtension(PathToUtf8(PathFromUtf8(m_MontageDef.ClipRef).filename()));
                    if (ImGui::BeginCombo("##MtgClipCombo", curLabel.c_str())) {
                        for (const auto& cp : m_CompatibleClipPaths) {
                            const std::string ref = ToPreferredAssetRef(cp);
                            const std::string itemName = StripAssetExtension(PathToUtf8(cp.filename()));
                            const bool selected = (m_MontageDef.ClipRef == ref);
                            if (ImGui::Selectable((itemName + "##" + ref).c_str(), selected)) {
                                m_MontageDef.ClipRef = ref;
                                m_MontageDirty = true;
                                m_PreviewTimeSeconds = 0.0f;
                                UpdateMontagePreviewPose(0.0f);
                            }
                        }
                        ImGui::EndCombo();
                    }
                } else {
                    char clipBuf[256]{}; std::snprintf(clipBuf, sizeof(clipBuf), "%s", m_MontageDef.ClipRef.c_str());
                    if (ImGui::InputText("##MtgClip", clipBuf, sizeof(clipBuf))) {
                        m_MontageDef.ClipRef = clipBuf;
                        m_MontageDirty = true;
                        UpdateMontagePreviewPose(m_PreviewTimeSeconds);
                    }
                }
                EditorWidgets::PropertyRow("Blend In");
                m_MontageDirty |= ImGui::DragFloat("##MtgBI", &m_MontageDef.BlendInSeconds, 0.01f, 0.0f, 5.0f, "%.2f s");
                EditorWidgets::PropertyRow("Blend Out");
                m_MontageDirty |= ImGui::DragFloat("##MtgBO", &m_MontageDef.BlendOutSeconds, 0.01f, 0.0f, 5.0f, "%.2f s");
                EditorWidgets::PropertyRow("Play Rate");
                m_MontageDirty |= ImGui::DragFloat("##MtgPR", &m_MontageDef.PlayRate, 0.02f, 0.05f, 4.0f, "%.2fx");
                EditorWidgets::PropertyRow("Priority");
                m_MontageDirty |= ImGui::InputInt("##MtgPrio", &m_MontageDef.Priority);
                EditorWidgets::PropertyRow("Root Motion");
                m_MontageDirty |= ImGui::Checkbox("##MtgRMD", &m_MontageDef.RootMotionDominance);
                EditorWidgets::EndPropertyGrid();
            }
            EditorWidgets::EndComponentCard();
        }

        float maxDur = 1.0f;
        for (const auto& s : m_MontageDef.Sections) maxDur = std::max(maxDur, s.EndTime);
        for (const auto& ns : m_MontageDef.NotifyStates) maxDur = std::max(maxDur, ns.EndTime);
        for (const auto& mw : m_MontageDef.MotionWarpWindows) maxDur = std::max(maxDur, mw.EndTime);

        // Matte Graphite Section & NotifyState timeline strip
        const float stripW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + stripW, p0.y + 52.0f);
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        bdl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 5.0f);
        bdl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::BorderSubtle), 5.0f);
        for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
            const auto& sec = m_MontageDef.Sections[i];
            const float x0 = p0.x + (sec.StartTime / maxDur) * stripW;
            const float x1 = std::max(x0 + 4.0f, p0.x + (sec.EndTime / maxDur) * stripW);
            const ImU32 col = (static_cast<int>(i) == m_SelectedMontageSectionIdx)
                ? EditorTheme::ToU32(EditorTheme::CompileCyan)
                : EditorTheme::ToU32(EditorTheme::CompileCyan, 0.65f);
            bdl->AddRectFilled(ImVec2(x0, p0.y + 4.0f), ImVec2(x1, p0.y + 24.0f), col, 3.0f);
            bdl->AddText(ImVec2(x0 + 4.0f, p0.y + 6.0f), EditorTheme::ToU32(EditorTheme::TextPrimary), sec.Name.c_str());
        }
        for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
            const auto& ns = m_MontageDef.NotifyStates[i];
            const float x0 = p0.x + (ns.StartTime / maxDur) * stripW;
            const float x1 = std::max(x0 + 4.0f, p0.x + (ns.EndTime / maxDur) * stripW);
            const ImU32 col = (static_cast<int>(i) == m_SelectedNotifyStateIdx)
                ? EditorTheme::ToU32(EditorTheme::AccentPrimaryHover)
                : EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.72f);
            bdl->AddRectFilled(ImVec2(x0, p0.y + 28.0f), ImVec2(x1, p0.y + 48.0f), col, 3.0f);
            bdl->AddText(ImVec2(x0 + 4.0f, p0.y + 30.0f), EditorTheme::ToU32(EditorTheme::BgVoid), ns.NotifyName.c_str());
        }
        ImGui::Dummy(ImVec2(stripW, 58.0f));

        if (EditorWidgets::BeginComponentCardSvg("MontageSectionsCard", "Sections", EditorIconId::Layout, true)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Section")) {
                MontageSectionDefinition sec;
                sec.Name = "Section_" + std::to_string(m_MontageDef.Sections.size());
                sec.StartTime = m_MontageDef.Sections.empty() ? 0.0f : m_MontageDef.Sections.back().EndTime;
                sec.EndTime = sec.StartTime + 0.4f;
                AddMontageSection(sec);
            }
            if (m_MontageDef.Sections.empty()) {
                EditorWidgets::DrawEmptyState(EditorIconId::Layout, "No Montage Sections", "Click '+ Section' to add a branching playback segment.");
            }
            for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 100);
                auto& sec = m_MontageDef.Sections[i];
                ImGui::TextColored(EditorTheme::TextSecondary, "[%zu] %s (%.2f -> %.2f)%s%s", i, sec.Name.c_str(), sec.StartTime, sec.EndTime,
                                   sec.NextSectionName.empty() ? "" : " -> ", sec.NextSectionName.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton(KITE_ICON_TRASH "##Sec")) {
                    m_MontageDef.Sections.erase(m_MontageDef.Sections.begin() + static_cast<ptrdiff_t>(i));
                    m_MontageDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("MontageNotifyCard", "Notify States", EditorIconId::Info, true)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Notify State")) {
                AnimationNotifyStateDefinition ns;
                ns.NotifyName = "ActiveWindow_" + std::to_string(m_MontageDef.NotifyStates.size());
                ns.StartTime = 0.1f;
                ns.EndTime = 0.4f;
                AddMontageNotifyState(ns);
            }
            if (m_MontageDef.NotifyStates.empty()) {
                EditorWidgets::DrawEmptyState(EditorIconId::Info, "No Notify States", "Click '+ Notify State' to author an active interval window.");
            }
            for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 500);
                auto& ns = m_MontageDef.NotifyStates[i];
                float st = ns.StartTime;
                float en = ns.EndTime;
                ImGui::TextColored(EditorTheme::TextPrimary, "%s", ns.NotifyName.c_str());
                ImGui::SetNextItemWidth(78.0f);
                bool ch = ImGui::DragFloat("Start##NS", &st, 0.01f, 0.0f, 100.0f, "%.2fs");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(78.0f);
                ch |= ImGui::DragFloat("End##NS", &en, 0.01f, 0.01f, 100.0f, "%.2fs");
                if (ch) ResizeMontageNotifyState(i, st, en);
                ImGui::PopID();
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
