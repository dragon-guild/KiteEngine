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
        m_MontageUndoStack.clear();
        m_MontageRedoStack.clear();
        m_HasExplicitMontageDoc = true;
        m_SelectedMontageSectionIdx = -1;
        m_SelectedNotifyStateIdx = -1;
        m_SelectedWarpWindowIdx = -1;
        ClearMontagePreviewCache();
    }

    void AnimationStudioPanel::PushMontageUndoSnapshot() {
        constexpr size_t kMaxMontageUndo = 64u;
        if (m_MontageUndoStack.size() >= kMaxMontageUndo) {
            m_MontageUndoStack.erase(m_MontageUndoStack.begin());
        }
        m_MontageUndoStack.push_back(m_MontageDef);
        m_MontageRedoStack.clear();
    }

    bool AnimationStudioPanel::UndoMontage() {
        if (m_MontageUndoStack.empty()) return false;
        m_MontageRedoStack.push_back(m_MontageDef);
        m_MontageDef = std::move(m_MontageUndoStack.back());
        m_MontageUndoStack.pop_back();
        if (m_SelectedMontageSectionIdx >= static_cast<int>(m_MontageDef.Sections.size())) {
            m_SelectedMontageSectionIdx = static_cast<int>(m_MontageDef.Sections.size()) - 1;
        }
        if (m_SelectedNotifyStateIdx >= static_cast<int>(m_MontageDef.NotifyStates.size())) {
            m_SelectedNotifyStateIdx = static_cast<int>(m_MontageDef.NotifyStates.size()) - 1;
        }
        m_MontageDirty = true;
        if (m_Mode == AnimationStudioMode::Montage) {
            UpdateMontagePreviewPose(m_PreviewTimeSeconds);
        }
        m_StatusBanner = "Undo Montage edit";
        m_StatusIsError = false;
        return true;
    }

    bool AnimationStudioPanel::RedoMontage() {
        if (m_MontageRedoStack.empty()) return false;
        m_MontageUndoStack.push_back(m_MontageDef);
        m_MontageDef = std::move(m_MontageRedoStack.back());
        m_MontageRedoStack.pop_back();
        if (m_SelectedMontageSectionIdx >= static_cast<int>(m_MontageDef.Sections.size())) {
            m_SelectedMontageSectionIdx = static_cast<int>(m_MontageDef.Sections.size()) - 1;
        }
        if (m_SelectedNotifyStateIdx >= static_cast<int>(m_MontageDef.NotifyStates.size())) {
            m_SelectedNotifyStateIdx = static_cast<int>(m_MontageDef.NotifyStates.size()) - 1;
        }
        m_MontageDirty = true;
        if (m_Mode == AnimationStudioMode::Montage) {
            UpdateMontagePreviewPose(m_PreviewTimeSeconds);
        }
        m_StatusBanner = "Redo Montage edit";
        m_StatusIsError = false;
        return true;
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
        PushMontageUndoSnapshot();
        m_MontageDef.Sections.push_back(std::move(item));
        m_SelectedMontageSectionIdx = static_cast<int>(m_MontageDef.Sections.size()) - 1;
        m_MontageDirty = true;
        return true;
    }

    bool AnimationStudioPanel::UpdateMontageSection(size_t index, const MontageSectionDefinition& updated, std::string* outError) {
        if (index >= m_MontageDef.Sections.size()) {
            if (outError) *outError = "Montage section index out of range";
            return false;
        }
        MontageSectionDefinition item = updated;
        if (item.Id.empty()) item.Id = m_MontageDef.Sections[index].Id;
        if (item.Name.empty()) {
            if (outError) *outError = "Montage section Name cannot be empty";
            return false;
        }
        std::vector<std::string> errs;
        if (!item.Validate(0.0f, &errs)) {
            if (outError) *outError = errs.empty() ? "Invalid Montage section" : errs.front();
            return false;
        }
        if (!ImGui::GetCurrentContext() || !ImGui::IsAnyItemActive() || ImGui::IsItemActivated()) {
            PushMontageUndoSnapshot();
        }
        m_MontageDef.Sections[index] = std::move(item);
        m_MontageDirty = true;
        return true;
    }

    bool AnimationStudioPanel::RenameMontageNotifyState(size_t index, const std::string& newName, std::string* outError) {
        if (index >= m_MontageDef.NotifyStates.size()) {
            if (outError) *outError = "NotifyState index out of range";
            return false;
        }
        if (newName.empty()) {
            if (outError) *outError = "NotifyState NotifyName cannot be empty";
            return false;
        }
        if (!ImGui::GetCurrentContext() || !ImGui::IsAnyItemActive() || ImGui::IsItemActivated()) {
            PushMontageUndoSnapshot();
        }
        m_MontageDef.NotifyStates[index].NotifyName = newName;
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
        PushMontageUndoSnapshot();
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
        if (!ImGui::GetCurrentContext() || !ImGui::IsAnyItemActive() || ImGui::IsItemActivated()) {
            PushMontageUndoSnapshot();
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
                                PushMontageUndoSnapshot();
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

        float maxDur = GetActiveTransportDuration();
        for (const auto& s : m_MontageDef.Sections) maxDur = std::max(maxDur, s.EndTime);
        for (const auto& ns : m_MontageDef.NotifyStates) maxDur = std::max(maxDur, ns.EndTime);
        for (const auto& mw : m_MontageDef.MotionWarpWindows) maxDur = std::max(maxDur, mw.EndTime);
        maxDur = std::max(0.001f, maxDur);

        // Interactive Matte Graphite Section & NotifyState timeline strip with ruler & playhead
        const float stripW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
        constexpr float kStripH = 66.0f;
        constexpr float kRulerH = 16.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + stripW, p0.y + kStripH);
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        const float smallSz = ImGui::GetFontSize() * 0.80f;

        bdl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 5.0f);
        bdl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::BorderSubtle), 5.0f);
        bdl->AddLine(ImVec2(p0.x, p0.y + kRulerH), ImVec2(p1.x, p0.y + kRulerH),
                     EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);

        // Ruler ticks
        const float pxPerSec = stripW / maxDur;
        static constexpr float kNiceSteps[] = { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f };
        float majorStep = 1.0f;
        for (float step : kNiceSteps) {
            if (step * pxPerSec >= 54.0f) { majorStep = step; break; }
        }
        for (float t = 0.0f; t <= maxDur + 1e-4f; t += majorStep) {
            const float x = p0.x + (t / maxDur) * stripW;
            bdl->AddLine(ImVec2(x, p0.y + kRulerH - 5.0f), ImVec2(x, p0.y + kRulerH),
                         EditorTheme::ToU32(EditorTheme::TextMuted, 0.85f), 1.0f);
            bdl->AddLine(ImVec2(x, p0.y + kRulerH), ImVec2(x, p1.y),
                         EditorTheme::ToU32(EditorTheme::BorderSubtle, 0.45f), 1.0f);
            char tbuf[16];
            std::snprintf(tbuf, sizeof(tbuf), majorStep < 1.0f ? "%.2fs" : "%.1fs", t);
            bdl->AddText(smallFont, smallSz, ImVec2(x + 3.0f, p0.y + 2.0f),
                         EditorTheme::ToU32(EditorTheme::TextMuted), tbuf);
        }

        // Sections band (top)
        const float secY0 = p0.y + kRulerH + 3.0f;
        const float secY1 = secY0 + 20.0f;
        for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
            const auto& sec = m_MontageDef.Sections[i];
            const float x0 = p0.x + std::clamp(sec.StartTime / maxDur, 0.0f, 1.0f) * stripW;
            const float x1 = std::max(x0 + 6.0f, p0.x + std::clamp(sec.EndTime / maxDur, 0.0f, 1.0f) * stripW);
            const bool isSel = (static_cast<int>(i) == m_SelectedMontageSectionIdx);
            const ImU32 col = isSel
                ? EditorTheme::ToU32(EditorTheme::CompileCyan)
                : EditorTheme::ToU32(EditorTheme::CompileCyan, 0.65f);
            bdl->AddRectFilled(ImVec2(x0, secY0), ImVec2(x1, secY1), col, 3.0f);
            if (isSel) {
                bdl->AddRect(ImVec2(x0, secY0), ImVec2(x1, secY1), EditorTheme::ToU32(EditorTheme::TextPrimary, 0.88f), 3.0f);
            }
            bdl->AddText(smallFont, smallSz, ImVec2(x0 + 4.0f, secY0 + 3.5f),
                         EditorTheme::ToU32(EditorTheme::TextPrimary), sec.Name.c_str());
        }

        // Notify States band (bottom)
        const float nsY0 = secY1 + 4.0f;
        const float nsY1 = nsY0 + 20.0f;
        for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
            const auto& ns = m_MontageDef.NotifyStates[i];
            const float x0 = p0.x + std::clamp(ns.StartTime / maxDur, 0.0f, 1.0f) * stripW;
            const float x1 = std::max(x0 + 6.0f, p0.x + std::clamp(ns.EndTime / maxDur, 0.0f, 1.0f) * stripW);
            const bool isSel = (static_cast<int>(i) == m_SelectedNotifyStateIdx);
            const ImU32 col = isSel
                ? EditorTheme::ToU32(EditorTheme::AccentPrimaryHover)
                : EditorTheme::ToU32(EditorTheme::AccentPrimary, 0.72f);
            bdl->AddRectFilled(ImVec2(x0, nsY0), ImVec2(x1, nsY1), col, 3.0f);
            if (isSel) {
                bdl->AddRect(ImVec2(x0, nsY0), ImVec2(x1, nsY1), EditorTheme::ToU32(EditorTheme::TextPrimary, 0.88f), 3.0f);
            }
            bdl->AddText(smallFont, smallSz, ImVec2(x0 + 4.0f, nsY0 + 3.5f),
                         EditorTheme::ToU32(EditorTheme::BgVoid), ns.NotifyName.c_str());
        }

        // Playhead needle
        const float phX = p0.x + std::clamp(m_PreviewTimeSeconds / maxDur, 0.0f, 1.0f) * stripW;
        const ImU32 phCol = EditorTheme::ToU32(EditorTheme::AccentPrimary);
        const ImVec2 phCap[5] = {
            ImVec2(phX - 4.5f, p0.y + 2.0f),
            ImVec2(phX + 4.5f, p0.y + 2.0f),
            ImVec2(phX + 4.5f, p0.y + kRulerH - 5.0f),
            ImVec2(phX,        p0.y + kRulerH),
            ImVec2(phX - 4.5f, p0.y + kRulerH - 5.0f)
        };
        bdl->AddConvexPolyFilled(phCap, 5, phCol);
        bdl->AddLine(ImVec2(phX, p0.y + kRulerH), ImVec2(phX, p1.y), phCol, 1.6f);

        // Scrubbing & click-selection on strip
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##MontageTimelineStrip", ImVec2(stripW, kStripH));
        const bool stripClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
        if (ImGui::IsItemActive()) {
            const float mx = ImGui::GetIO().MousePos.x;
            const float scrubT = std::clamp(((mx - p0.x) / std::max(1.0f, stripW)) * maxDur, 0.0f, maxDur);
            m_Playing = false;
            SetPreviewTimeSeconds(scrubT);
        }
        if (stripClicked) {
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const float tClick = std::clamp(((mp.x - p0.x) / std::max(1.0f, stripW)) * maxDur, 0.0f, maxDur);
            if (mp.y >= secY0 && mp.y <= secY1) {
                for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
                    if (tClick >= m_MontageDef.Sections[i].StartTime && tClick <= m_MontageDef.Sections[i].EndTime) {
                        m_SelectedMontageSectionIdx = static_cast<int>(i);
                        break;
                    }
                }
            } else if (mp.y >= nsY0 && mp.y <= nsY1) {
                for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
                    if (tClick >= m_MontageDef.NotifyStates[i].StartTime && tClick <= m_MontageDef.NotifyStates[i].EndTime) {
                        m_SelectedNotifyStateIdx = static_cast<int>(i);
                        break;
                    }
                }
            }
        }

        // Compact live active Section / Notify readout at current playhead
        std::string activeSecName;
        for (const auto& s : m_MontageDef.Sections) {
            if (m_PreviewTimeSeconds >= s.StartTime && m_PreviewTimeSeconds <= s.EndTime) {
                activeSecName = s.Name;
                break;
            }
        }
        std::string activeNotifyNames;
        for (const auto& ns : m_MontageDef.NotifyStates) {
            if (m_PreviewTimeSeconds >= ns.StartTime && m_PreviewTimeSeconds <= ns.EndTime) {
                if (!activeNotifyNames.empty()) activeNotifyNames += ", ";
                activeNotifyNames += ns.NotifyName;
            }
        }
        if (!activeSecName.empty() || !activeNotifyNames.empty()) {
            if (!activeSecName.empty()) {
                ImGui::TextColored(EditorTheme::CompileCyan, "Section: %s", activeSecName.c_str());
                if (!activeNotifyNames.empty()) ImGui::SameLine(0.0f, 12.0f);
            }
            if (!activeNotifyNames.empty()) {
                ImGui::TextColored(EditorTheme::AccentPrimaryHover, "Active Notify: %s", activeNotifyNames.c_str());
            }
        }
        ImGui::Spacing();

        if (EditorWidgets::BeginComponentCardSvg("MontageSectionsCard", "Sections", EditorIconId::Layout, true)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Section")) {
                MontageSectionDefinition sec;
                sec.Name = "Section_" + std::to_string(m_MontageDef.Sections.size());
                sec.StartTime = m_MontageDef.Sections.empty() ? 0.0f : m_MontageDef.Sections.back().EndTime;
                sec.EndTime = std::max(sec.StartTime + 0.1f, std::min(maxDur, sec.StartTime + 0.4f));
                if (sec.EndTime <= sec.StartTime) sec.EndTime = sec.StartTime + 0.4f;
                AddMontageSection(sec);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton(KITE_ICON_PLUS " At Playhead##SecPH")) {
                MontageSectionDefinition sec;
                sec.Name = "Section_" + std::to_string(m_MontageDef.Sections.size());
                sec.StartTime = std::clamp(m_PreviewTimeSeconds, 0.0f, std::max(0.0f, maxDur - 0.05f));
                sec.EndTime = std::min(maxDur, sec.StartTime + 0.4f);
                if (sec.EndTime <= sec.StartTime) sec.EndTime = sec.StartTime + 0.25f;
                AddMontageSection(sec);
            }
            if (m_MontageDef.Sections.empty()) {
                EditorWidgets::DrawEmptyState(EditorIconId::Layout, "No Montage Sections", "Click '+ Section' to add a branching playback segment.");
            }
            for (size_t i = 0; i < m_MontageDef.Sections.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 100);
                const auto& sec = m_MontageDef.Sections[i];
                const bool isSel = (static_cast<int>(i) == m_SelectedMontageSectionIdx);
                char rowBuf[192];
                std::snprintf(rowBuf, sizeof(rowBuf), "%s  (%.2fs - %.2fs)%s%s",
                              sec.Name.c_str(), sec.StartTime, sec.EndTime,
                              sec.NextSectionName.empty() ? "" : "  ->  ",
                              sec.NextSectionName.c_str());
                const float availRowW = ImGui::GetContentRegionAvail().x;
                if (ImGui::Selectable(rowBuf, isSel, 0, ImVec2(std::max(80.0f, availRowW - 54.0f), 0.0f))) {
                    m_SelectedMontageSectionIdx = static_cast<int>(i);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton(KITE_ICON_PLAY "##SecJump")) {
                    m_Playing = false;
                    SetPreviewTimeSeconds(sec.StartTime);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Jump playhead to start");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::SmallButton(KITE_ICON_TRASH "##Sec")) {
                    PushMontageUndoSnapshot();
                    m_MontageDef.Sections.erase(m_MontageDef.Sections.begin() + static_cast<ptrdiff_t>(i));
                    if (m_SelectedMontageSectionIdx >= static_cast<int>(m_MontageDef.Sections.size())) {
                        m_SelectedMontageSectionIdx = static_cast<int>(m_MontageDef.Sections.size()) - 1;
                    }
                    m_MontageDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }

            if (m_SelectedMontageSectionIdx >= 0 &&
                static_cast<size_t>(m_SelectedMontageSectionIdx) < m_MontageDef.Sections.size()) {
                const size_t selIdx = static_cast<size_t>(m_SelectedMontageSectionIdx);
                MontageSectionDefinition editSec = m_MontageDef.Sections[selIdx];
                bool secChanged = false;
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();
                if (EditorWidgets::BeginPropertyGrid("##MtgSelSecGrid", 0.34f)) {
                    char sNameBuf[128]{};
                    std::snprintf(sNameBuf, sizeof(sNameBuf), "%s", editSec.Name.c_str());
                    EditorWidgets::PropertyRow("Name");
                    if (ImGui::InputText("##MtgSecName", sNameBuf, sizeof(sNameBuf)) && sNameBuf[0] != '\0') {
                        editSec.Name = sNameBuf;
                        secChanged = true;
                    }

                    EditorWidgets::PropertyRow("Start");
                    ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - 28.0f));
                    secChanged |= ImGui::DragFloat("##MtgSecStart", &editSec.StartTime, 0.01f, 0.0f, std::max(0.01f, editSec.EndTime - 0.01f), "%.2fs");
                    ImGui::SameLine(0.0f, 3.0f);
                    if (ImGui::SmallButton("[##SecSetS")) {
                        editSec.StartTime = std::clamp(m_PreviewTimeSeconds, 0.0f, std::max(0.0f, editSec.EndTime - 0.01f));
                        secChanged = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set Start = Playhead");

                    EditorWidgets::PropertyRow("End");
                    ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - 28.0f));
                    secChanged |= ImGui::DragFloat("##MtgSecEnd", &editSec.EndTime, 0.01f, editSec.StartTime + 0.01f, std::max(100.0f, maxDur), "%.2fs");
                    ImGui::SameLine(0.0f, 3.0f);
                    if (ImGui::SmallButton("]##SecSetE")) {
                        editSec.EndTime = std::max(editSec.StartTime + 0.01f, m_PreviewTimeSeconds);
                        secChanged = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set End = Playhead");

                    EditorWidgets::PropertyRow("Next");
                    const char* nextLbl = editSec.NextSectionName.empty() ? "<None (End)>" : editSec.NextSectionName.c_str();
                    if (ImGui::BeginCombo("##MtgSecNext", nextLbl)) {
                        if (ImGui::Selectable("<None (End)>", editSec.NextSectionName.empty())) {
                            editSec.NextSectionName.clear();
                            secChanged = true;
                        }
                        for (const auto& cand : m_MontageDef.Sections) {
                            if (cand.Name.empty()) continue;
                            const bool isCur = (editSec.NextSectionName == cand.Name);
                            if (ImGui::Selectable(cand.Name.c_str(), isCur)) {
                                editSec.NextSectionName = cand.Name;
                                secChanged = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    EditorWidgets::EndPropertyGrid();
                }
                if (secChanged) {
                    UpdateMontageSection(selIdx, editSec);
                }
            }
            EditorWidgets::EndComponentCard();
        }

        if (EditorWidgets::BeginComponentCardSvg("MontageNotifyCard", "Notify States", EditorIconId::Info, true)) {
            if (ImGui::SmallButton(KITE_ICON_PLUS " Notify State")) {
                AnimationNotifyStateDefinition ns;
                ns.NotifyName = "ActiveWindow_" + std::to_string(m_MontageDef.NotifyStates.size());
                ns.StartTime = 0.1f;
                ns.EndTime = std::min(maxDur, 0.4f);
                if (ns.EndTime <= ns.StartTime) ns.EndTime = ns.StartTime + 0.25f;
                AddMontageNotifyState(ns);
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (ImGui::SmallButton(KITE_ICON_PLUS " At Playhead##NsPH")) {
                AnimationNotifyStateDefinition ns;
                ns.NotifyName = "ActiveWindow_" + std::to_string(m_MontageDef.NotifyStates.size());
                ns.StartTime = std::clamp(m_PreviewTimeSeconds, 0.0f, std::max(0.0f, maxDur - 0.05f));
                ns.EndTime = std::min(maxDur, ns.StartTime + 0.25f);
                if (ns.EndTime <= ns.StartTime) ns.EndTime = ns.StartTime + 0.2f;
                AddMontageNotifyState(ns);
            }
            if (m_MontageDef.NotifyStates.empty()) {
                EditorWidgets::DrawEmptyState(EditorIconId::Info, "No Notify States", "Click '+ Notify State' to author an active interval window.");
            }
            for (size_t i = 0; i < m_MontageDef.NotifyStates.size(); ++i) {
                ImGui::PushID(static_cast<int>(i) + 500);
                const auto& ns = m_MontageDef.NotifyStates[i];
                char nsNameBuf[128]{};
                std::snprintf(nsNameBuf, sizeof(nsNameBuf), "%s", ns.NotifyName.c_str());
                const float availRowW = ImGui::GetContentRegionAvail().x;
                ImGui::SetNextItemWidth(std::max(80.0f, availRowW - 28.0f));
                if (ImGui::InputText("##NSName", nsNameBuf, sizeof(nsNameBuf)) && nsNameBuf[0] != '\0') {
                    RenameMontageNotifyState(i, nsNameBuf);
                    m_SelectedNotifyStateIdx = static_cast<int>(i);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton(KITE_ICON_TRASH "##NSDel")) {
                    PushMontageUndoSnapshot();
                    m_MontageDef.NotifyStates.erase(m_MontageDef.NotifyStates.begin() + static_cast<ptrdiff_t>(i));
                    if (m_SelectedNotifyStateIdx >= static_cast<int>(m_MontageDef.NotifyStates.size())) {
                        m_SelectedNotifyStateIdx = static_cast<int>(m_MontageDef.NotifyStates.size()) - 1;
                    }
                    m_MontageDirty = true;
                    ImGui::PopID();
                    break;
                }

                float st = ns.StartTime;
                float en = ns.EndTime;
                bool ch = false;
                ImGui::SetNextItemWidth(68.0f);
                ch |= ImGui::DragFloat("##NSStart", &st, 0.01f, 0.0f, std::max(0.01f, en - 0.01f), "%.2fs");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::SmallButton("[##NSSetS")) {
                    st = std::clamp(m_PreviewTimeSeconds, 0.0f, std::max(0.0f, en - 0.01f));
                    ch = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set Start = Playhead");
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::SetNextItemWidth(68.0f);
                ch |= ImGui::DragFloat("##NSEnd", &en, 0.01f, st + 0.01f, std::max(100.0f, maxDur), "%.2fs");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::SmallButton("]##NSSetE")) {
                    en = std::max(st + 0.01f, m_PreviewTimeSeconds);
                    ch = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Set End = Playhead");
                if (ch) {
                    ResizeMontageNotifyState(i, st, en);
                    m_SelectedNotifyStateIdx = static_cast<int>(i);
                }
                ImGui::Spacing();
                ImGui::PopID();
            }
            EditorWidgets::EndComponentCard();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
