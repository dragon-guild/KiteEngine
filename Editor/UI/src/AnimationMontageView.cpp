#include "AnimationStudioInternal.hpp"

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
        m_SelectedMontageSectionIdx = -1;
        m_SelectedNotifyStateIdx = -1;
        m_SelectedWarpWindowIdx = -1;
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
        ImGui::BeginChild("##AnimMontageAuthoring", ImVec2(0.0f, height), true);
        ImGui::TextColored(EditorTheme::CatAnimation, "Action Montage (M55)");
        ImGui::SameLine();
        if (ImGui::SmallButton("New Montage")) {
            NewMontageDocument("NewMontage");
        }
        ImGui::Separator();

        char nameBuf[128]{};
        std::snprintf(nameBuf, sizeof(nameBuf), "%s", m_MontageDef.Name.c_str());
        if (ImGui::InputText("Name##MtgName", nameBuf, sizeof(nameBuf), ImGuiInputTextFlags_EnterReturnsTrue)) {
            m_MontageDef.Name = nameBuf;
            m_MontageDirty = true;
        }
        char slotBuf[128]{};
        std::snprintf(slotBuf, sizeof(slotBuf), "%s", m_MontageDef.SlotName.c_str());
        if (ImGui::InputText("Slot Name##MtgSlot", slotBuf, sizeof(slotBuf), ImGuiInputTextFlags_EnterReturnsTrue)) {
            m_MontageDef.SlotName = slotBuf;
            m_MontageDirty = true;
        }
        char clipBuf[256]{};
        std::snprintf(clipBuf, sizeof(clipBuf), "%s", m_MontageDef.ClipRef.c_str());
        if (ImGui::InputText("Clip Ref##MtgClip", clipBuf, sizeof(clipBuf), ImGuiInputTextFlags_EnterReturnsTrue)) {
            m_MontageDef.ClipRef = clipBuf;
            m_MontageDirty = true;
        }

        m_MontageDirty |= ImGui::DragFloat("Blend In (s)##MtgBI", &m_MontageDef.BlendInSeconds, 0.01f, 0.0f, 5.0f);
        m_MontageDirty |= ImGui::DragFloat("Blend Out (s)##MtgBO", &m_MontageDef.BlendOutSeconds, 0.01f, 0.0f, 5.0f);
        m_MontageDirty |= ImGui::DragFloat("Play Rate##MtgPR", &m_MontageDef.PlayRate, 0.02f, 0.05f, 4.0f);
        m_MontageDirty |= ImGui::InputInt("Priority##MtgPrio", &m_MontageDef.Priority);
        m_MontageDirty |= ImGui::Checkbox("Root Motion Dominance##MtgRMD", &m_MontageDef.RootMotionDominance);

        ImGui::Separator();
        float maxDur = 1.0f;
        for (const auto& s : m_MontageDef.Sections) maxDur = std::max(maxDur, s.EndTime);
        for (const auto& ns : m_MontageDef.NotifyStates) maxDur = std::max(maxDur, ns.EndTime);
        for (const auto& mw : m_MontageDef.MotionWarpWindows) maxDur = std::max(maxDur, mw.EndTime);

        // Visual NotifyState & Section timeline strip
        const float stripW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + stripW, p0.y + 52.0f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, IM_COL32(20, 23, 29, 255), 4.0f);
        dl->AddRect(p0, p1, IM_COL32(58, 65, 78, 255), 4.0f);
        for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
            const auto& sec = m_MontageDef.Sections[i];
            const float x0 = p0.x + (sec.StartTime / maxDur) * stripW;
            const float x1 = std::max(x0 + 4.0f, p0.x + (sec.EndTime / maxDur) * stripW);
            const ImU32 col = (static_cast<int>(i) == m_SelectedMontageSectionIdx)
                ? IM_COL32(95, 175, 255, 210) : IM_COL32(60, 125, 195, 170);
            dl->AddRectFilled(ImVec2(x0, p0.y + 4.0f), ImVec2(x1, p0.y + 24.0f), col, 3.0f);
            dl->AddText(ImVec2(x0 + 3.0f, p0.y + 6.0f), IM_COL32(240, 244, 250, 255), sec.Name.c_str());
        }
        for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
            const auto& ns = m_MontageDef.NotifyStates[i];
            const float x0 = p0.x + (ns.StartTime / maxDur) * stripW;
            const float x1 = std::max(x0 + 4.0f, p0.x + (ns.EndTime / maxDur) * stripW);
            const ImU32 col = (static_cast<int>(i) == m_SelectedNotifyStateIdx)
                ? IM_COL32(255, 190, 65, 220) : IM_COL32(220, 140, 50, 180);
            dl->AddRectFilled(ImVec2(x0, p0.y + 28.0f), ImVec2(x1, p0.y + 48.0f), col, 3.0f);
            dl->AddText(ImVec2(x0 + 3.0f, p0.y + 30.0f), IM_COL32(16, 18, 22, 255), ns.NotifyName.c_str());
        }
        ImGui::Dummy(ImVec2(stripW, 56.0f));

        if (ImGui::CollapsingHeader("Sections", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::SmallButton("+ Section")) {
                MontageSectionDefinition sec;
                sec.Name = "Section_" + std::to_string(m_MontageDef.Sections.size());
                sec.StartTime = m_MontageDef.Sections.empty() ? 0.0f : m_MontageDef.Sections.back().EndTime;
                sec.EndTime = sec.StartTime + 0.4f;
                AddMontageSection(sec);
            }
            for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 100);
                auto& sec = m_MontageDef.Sections[i];
                ImGui::Text("[%zu] %s (%.2f -> %.2f)%s%s", i, sec.Name.c_str(), sec.StartTime, sec.EndTime,
                            sec.NextSectionName.empty() ? "" : " -> ", sec.NextSectionName.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Del##Sec")) {
                    m_MontageDef.Sections.erase(m_MontageDef.Sections.begin() + static_cast<ptrdiff_t>(i));
                    m_MontageDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
        }

        if (ImGui::CollapsingHeader("NotifyStates", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::SmallButton("+ NotifyState")) {
                AnimationNotifyStateDefinition ns;
                ns.NotifyName = "ActiveWindow_" + std::to_string(m_MontageDef.NotifyStates.size());
                ns.StartTime = 0.1f;
                ns.EndTime = 0.4f;
                AddMontageNotifyState(ns);
            }
            for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 500);
                auto& ns = m_MontageDef.NotifyStates[i];
                float st = ns.StartTime;
                float en = ns.EndTime;
                ImGui::Text("%s", ns.NotifyName.c_str());
                ImGui::SetNextItemWidth(75.0f);
                bool ch = ImGui::DragFloat("Start##NS", &st, 0.01f, 0.0f, 100.0f);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(75.0f);
                ch |= ImGui::DragFloat("End##NS", &en, 0.01f, 0.01f, 100.0f);
                if (ch) ResizeMontageNotifyState(i, st, en);
                ImGui::PopID();
            }
        }

        ImGui::EndChild();
    }

} // namespace Kite
