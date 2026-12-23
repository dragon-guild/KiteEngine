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
#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    ImVec4 JointDotColor(const std::string& boneName) {
        std::string low;
        low.reserve(boneName.size());
        for (char c : boneName) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

        if (low.rfind("ik_", 0) == 0 || low.rfind("vb_", 0) == 0 || low.ends_with("_ik") ||
            low == "interaction" || low == "center_of_mass") {
            return ImVec4(0.46f, 0.48f, 0.52f, 0.72f);
        }
        const int side = DetectJointSide(boneName);
        if (side < 0) return ImVec4(0.36f, 0.72f, 0.96f, 0.95f); // Left = Sky Blue
        if (side > 0) return ImVec4(0.92f, 0.50f, 0.34f, 0.95f); // Right = Coral
        return ImVec4(0.84f, 0.85f, 0.88f, 0.90f);               // Center = Ivory
    }

    std::string ElideMiddleOrEnd(const std::string& s, ImFont* font, float fontSize, float maxWidth) {
        if (!font || maxWidth <= 16.0f) return {};
        if (font->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, s.c_str()).x <= maxWidth) return s;
        std::string out = s;
        while (out.size() > 3) {
            out.pop_back();
            std::string candidate = out + "...";
            if (font->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, candidate.c_str()).x <= maxWidth) {
                return candidate;
            }
        }
        return "...";
    }

} // namespace

    void AnimationStudioPanel::RenderToolbar() {
        constexpr float toolbarHeight = 40.0f;
        const ImVec2 toolbarPos = ImGui::GetCursorScreenPos();
        const float toolbarWidth = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimationStudioToolbar", ImVec2(toolbarWidth, toolbarHeight), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        EditorWidgets::DrawElevatedSurface(
            dl, toolbarPos,
            ImVec2(toolbarPos.x + toolbarWidth, toolbarPos.y + toolbarHeight),
            EditorTheme::BgPanel, 6.0f, true, true, &EditorTheme::BorderSubtle);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImFont* regFont = ImGuiLayer::GetRegularFont() ? ImGuiLayer::GetRegularFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();

        // --- Left Cluster: Icon + Rig Title + Joint Pill + Undo/Redo + Save ---
        ImGui::SetCursorPos(ImVec2(10.0f, 0.0f));
        const ImVec2 iconPos(toolbarPos.x + 10.0f, toolbarPos.y + (toolbarHeight - 18.0f) * 0.5f);
        EditorIconAtlas::Get().Draw(dl, iconPos, 18.0f, EditorIconId::Animation,
                                    EditorTheme::ToU32(EditorTheme::AccentPrimary));

        const std::string rigTitle = m_Skeleton
            ? (m_SkeletonDef.Name.empty() ? StripAssetExtension(PathToUtf8(m_SkeletonPath.filename())) : m_SkeletonDef.Name)
            : "Animation Studio";
        std::string activeDocLabel;
        const char* docKindPill = "No Rig";
        bool hasEditableActiveDoc = false;
        switch (m_Mode) {
            case AnimationStudioMode::Rig:
                activeDocLabel = "Skeleton & Mesh";
                docKindPill = m_Skeleton ? "Read-Only" : "No Rig";
                break;
            case AnimationStudioMode::Clip:
                activeDocLabel = m_HasExplicitClipDoc ? (m_ClipDoc.GetDefinition().Name.empty() ? "Clip" : m_ClipDoc.GetDefinition().Name) : "Select Animation";
                docKindPill = m_HasExplicitClipDoc ? "Clip" : "No Asset";
                hasEditableActiveDoc = m_HasExplicitClipDoc;
                break;
            case AnimationStudioMode::Montage:
                activeDocLabel = m_HasExplicitMontageDoc ? (m_MontageDef.Name.empty() ? "Montage" : m_MontageDef.Name) : "Select Montage";
                docKindPill = m_HasExplicitMontageDoc ? "Montage" : "No Asset";
                hasEditableActiveDoc = m_HasExplicitMontageDoc;
                break;
            case AnimationStudioMode::Controller:
                activeDocLabel = m_HasExplicitControllerDoc ? (m_ControllerDoc.GetDefinition().Name.empty() ? "Controller" : m_ControllerDoc.GetDefinition().Name) : "Select Controller";
                docKindPill = m_HasExplicitControllerDoc ? "Controller" : "No Asset";
                hasEditableActiveDoc = m_HasExplicitControllerDoc;
                break;
        }
        const float maxBreadcrumbW = std::clamp(toolbarWidth * 0.24f, 120.0f, 320.0f);
        const std::string rawBreadcrumb = m_Skeleton ? (rigTitle + "  /  " + activeDocLabel) : rigTitle;
        const std::string titleStr = ElideMiddleOrEnd(rawBreadcrumb, boldFont, fontSize, maxBreadcrumbW);
        const ImVec2 titleSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, titleStr.c_str());
        dl->AddText(boldFont, fontSize,
                    ImVec2(toolbarPos.x + 34.0f, toolbarPos.y + (toolbarHeight - titleSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), titleStr.c_str());
        if (ImGui::IsMouseHoveringRect(
                ImVec2(toolbarPos.x + 34.0f, toolbarPos.y + 4.0f),
                ImVec2(toolbarPos.x + 34.0f + titleSz.x, toolbarPos.y + toolbarHeight - 4.0f))) {
            ImGui::SetTooltip("%s", rawBreadcrumb.c_str());
        }

        float cursorX = 34.0f + titleSz.x + 10.0f;
        if (m_Mode == AnimationStudioMode::Clip || m_Mode == AnimationStudioMode::Montage) {
            const bool isClipActive = (m_Mode == AnimationStudioMode::Clip);
            ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 24.0f) * 0.5f));
            if (EditorWidgets::SegmentedTextButton(
                    "##AnimKindClip", nullptr, "Clip", isClipActive,
                    "Switch to Animation Clip editor", 46.0f, false, false)) {
                ClearInPlacePreview();
                SetMode(AnimationStudioMode::Clip);
            }
            cursorX += 48.0f;
            ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 24.0f) * 0.5f));
            if (EditorWidgets::SegmentedTextButton(
                    "##AnimKindMontage", nullptr, "Montage", !isClipActive,
                    m_HasExplicitMontageDoc ? "Switch to Animation Montage editor" : "Create and edit a Montage from the current Clip",
                    64.0f, false, false)) {
                ClearInPlacePreview();
                if (!m_HasExplicitMontageDoc) {
                    const std::string baseName = (m_HasExplicitClipDoc && !m_ClipDoc.GetDefinition().Name.empty())
                        ? (m_ClipDoc.GetDefinition().Name + "_Montage")
                        : "NewMontage";
                    NewMontageDocument(baseName);
                    if (m_HasExplicitClipDoc && !m_ClipDoc.GetFilePath().empty()) {
                        m_MontageDef.ClipRef = ToPreferredAssetRef(PathFromUtf8(m_ClipDoc.GetFilePath()));
                        m_MontageDirty = true;
                    }
                }
                SetMode(AnimationStudioMode::Montage);
            }
            cursorX += 72.0f;
        } else {
            ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 22.0f) * 0.5f));
            DrawStudioMetricPill(nullptr, docKindPill,
                                 hasEditableActiveDoc ? &EditorTheme::AccentPrimary : &EditorTheme::TextMuted);
            cursorX += ImGui::GetItemRectSize().x + 10.0f;
        }

        ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 18.0f) * 0.5f));
        EditorWidgets::ToolbarSeparator(18.0f);
        cursorX += 10.0f;

        // Active document state
        bool canUndo = false;
        bool canRedo = false;
        bool activeDirty = false;
        if (m_Mode == AnimationStudioMode::Clip) {
            canUndo = m_ClipDoc.CanUndo();
            canRedo = m_ClipDoc.CanRedo();
            activeDirty = m_ClipDoc.IsDirty();
        } else if (m_Mode == AnimationStudioMode::Controller) {
            canUndo = m_ControllerDoc.CanUndo();
            canRedo = m_ControllerDoc.CanRedo();
            activeDirty = m_ControllerDoc.IsDirty();
        } else if (m_Mode == AnimationStudioMode::Montage) {
            canUndo = CanUndoMontage();
            canRedo = CanRedoMontage();
            activeDirty = m_MontageDirty;
        }

        const int dirtyDocCount =
            (m_ClipDoc.IsDirty() ? 1 : 0) +
            (m_ControllerDoc.IsDirty() ? 1 : 0) +
            (m_MontageDirty ? 1 : 0);

        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f, 3.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::BgHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::BgActive);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);

        // Undo / Redo icon buttons
        ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 26.0f) * 0.5f));
        ImGui::BeginDisabled(!canUndo);
        if (EditorWidgets::HudSvgButton("##AnimUndo", EditorIconId::Undo, false, "Undo (Ctrl+Z)", ImVec2(28.0f, 26.0f))) {
            if (m_Mode == AnimationStudioMode::Clip && m_ClipDoc.Undo()) {
                RepairClipKeySelection();
                m_ClipPreviewRev = 0;
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
            } else if (m_Mode == AnimationStudioMode::Controller && m_ControllerDoc.Undo()) {
                RefreshControllerAfterUndoRedo();
            } else if (m_Mode == AnimationStudioMode::Montage) {
                UndoMontage();
            }
        }
        ImGui::EndDisabled();
        cursorX += 31.0f;

        ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 26.0f) * 0.5f));
        ImGui::BeginDisabled(!canRedo);
        if (ImGui::Button(KITE_ICON_REDO "##AnimRedo", ImVec2(28.0f, 26.0f))) {
            if (m_Mode == AnimationStudioMode::Clip && m_ClipDoc.Redo()) {
                RepairClipKeySelection();
                m_ClipPreviewRev = 0;
                UpdateClipPreviewPose(m_PreviewTimeSeconds);
            } else if (m_Mode == AnimationStudioMode::Controller && m_ControllerDoc.Redo()) {
                RefreshControllerAfterUndoRedo();
            } else if (m_Mode == AnimationStudioMode::Montage) {
                RedoMontage();
            }
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
            ImGui::SetTooltip("Redo (Ctrl+Y)");
        }
        cursorX += 34.0f;

        // Save button (disabled cleanly when inspecting read-only Skeleton or empty mode)
        ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 26.0f) * 0.5f));
        ImGui::BeginDisabled(!hasEditableActiveDoc);
        if (activeDirty && hasEditableActiveDoc) {
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
            ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.72f));
            ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
        }
        const char* saveLabel = (activeDirty && hasEditableActiveDoc) ? (KITE_ICON_SAVE " Save*") : (KITE_ICON_SAVE " Save");
        if (ImGui::Button(saveLabel, ImVec2(66.0f, 26.0f))) {
            const auto pathOpt = GetActiveDocumentPath();
            if (pathOpt.has_value() && !pathOpt->empty()) {
                SaveActiveDocument();
            } else {
                const std::filesystem::path root = FileSystem::GetAssetDirectory();
                const std::string picked = FileDialogs::SaveFile("Animation Asset (*.kiteasset)\0*.kiteasset\0", PathToUtf8(root).c_str(), "kiteasset");
                if (!picked.empty()) {
                    if (m_Mode == AnimationStudioMode::Clip) SaveClipDocumentAs(PathFromUtf8(picked));
                    else if (m_Mode == AnimationStudioMode::Controller) SaveControllerDocumentAs(PathFromUtf8(picked));
                    else if (m_Mode == AnimationStudioMode::Montage) SaveMontageDocumentAs(PathFromUtf8(picked));
                }
            }
        }
        if (activeDirty && hasEditableActiveDoc) ImGui::PopStyleColor(3);
        ImGui::EndDisabled();
        cursorX += 70.0f;

        ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 26.0f) * 0.5f));
        ImGui::BeginDisabled(!hasEditableActiveDoc);
        if (ImGui::Button("Save As...", ImVec2(76.0f, 26.0f))) {
            const std::filesystem::path root = FileSystem::GetAssetDirectory();
            const std::string picked = FileDialogs::SaveFile("Animation Asset (*.kiteasset)\0*.kiteasset\0", PathToUtf8(root).c_str(), "kiteasset");
            if (!picked.empty()) {
                if (m_Mode == AnimationStudioMode::Clip) SaveClipDocumentAs(PathFromUtf8(picked));
                else if (m_Mode == AnimationStudioMode::Controller) SaveControllerDocumentAs(PathFromUtf8(picked));
                else if (m_Mode == AnimationStudioMode::Montage) SaveMontageDocumentAs(PathFromUtf8(picked));
            }
        }
        ImGui::EndDisabled();
        cursorX += 80.0f;

        if (dirtyDocCount > 1) {
            ImGui::SetCursorPos(ImVec2(cursorX, (toolbarHeight - 26.0f) * 0.5f));
            if (ImGui::Button(KITE_ICON_SAVE_ALL " Save All", ImVec2(80.0f, 26.0f))) {
                SaveAllDocuments();
            }
            cursorX += 84.0f;
        }

        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);

        // --- Right Cluster: Calm 3-Mode Segmented Switcher (Skeleton | Animations | Animator) ---
        struct ModeBtn { AnimationStudioMode Mode; const char* Text; float Width; bool Dirty; bool Active; };
        const std::array<ModeBtn, 3> modes = {{
            { AnimationStudioMode::Rig,        "Skeleton",   76.0f, false,
              m_Mode == AnimationStudioMode::Rig },
            { AnimationStudioMode::Clip,       "Animations", 86.0f, m_ClipDoc.IsDirty() || m_MontageDirty,
              m_Mode == AnimationStudioMode::Clip || m_Mode == AnimationStudioMode::Montage },
            { AnimationStudioMode::Controller, "Animator",   76.0f, m_ControllerDoc.IsDirty(),
              m_Mode == AnimationStudioMode::Controller }
        }};
        constexpr float kModeGap = 2.0f;
        constexpr float kTrackPad = 3.0f;
        float switcherInnerW = 0.0f;
        for (size_t i = 0; i < modes.size(); ++i) {
            switcherInnerW += modes[i].Width + (i > 0 ? kModeGap : 0.0f);
        }
        const float switcherTotalW = switcherInnerW + kTrackPad * 2.0f;
        const bool showTimelineToggle = (m_Mode == AnimationStudioMode::Clip && m_HasExplicitClipDoc);
        const float shellTogglesW = showTimelineToggle ? 182.0f : 120.0f;
        const float switcherX = std::max(cursorX + 10.0f, toolbarWidth - switcherTotalW - shellTogglesW - 14.0f);

        // Inline subtle status pill in leftover center space (never wraps or adds a 2nd row!)
        const float statusAvailW = switcherX - cursorX - 16.0f;
        if (!m_StatusBanner.empty() && statusAvailW >= 150.0f) {
            const float maxTextW = std::min(320.0f, statusAvailW - 26.0f);
            const std::string elided = ElideMiddleOrEnd(m_StatusBanner, regFont, fontSize * 0.92f, maxTextW);
            const ImVec2 msgSz = regFont->CalcTextSizeA(fontSize * 0.92f, FLT_MAX, -1.0f, elided.c_str());
            const float pillW = msgSz.x + 24.0f;
            const ImVec2 p0(toolbarPos.x + cursorX + 8.0f, toolbarPos.y + (toolbarHeight - 22.0f) * 0.5f);
            const ImVec2 p1(p0.x + pillW, p0.y + 22.0f);
            dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 4.0f);
            dl->AddRect(p0, p1, EditorTheme::ToU32(m_StatusIsError ? EditorTheme::WithAlpha(EditorTheme::StopRed, 0.55f) : EditorTheme::BorderSubtle), 4.0f);
            dl->AddCircleFilled(ImVec2(p0.x + 9.0f, (p0.y + p1.y) * 0.5f), 3.0f,
                                EditorTheme::ToU32(m_StatusIsError ? EditorTheme::StopRed : EditorTheme::PlayGreen));
            dl->AddText(regFont, fontSize * 0.92f, ImVec2(p0.x + 17.0f, (p0.y + p1.y - msgSz.y) * 0.5f),
                        EditorTheme::ToU32(m_StatusIsError ? EditorTheme::ErrorRed : EditorTheme::TextSecondary), elided.c_str());
            if (ImGui::IsMouseHoveringRect(p0, p1)) {
                ImGui::SetTooltip("%s", m_StatusBanner.c_str());
            }
        }

        // Draw mode switcher recessed track
        const ImVec2 trackMin(toolbarPos.x + switcherX, toolbarPos.y + (toolbarHeight - 28.0f) * 0.5f);
        const ImVec2 trackMax(trackMin.x + switcherTotalW, trackMin.y + 28.0f);
        EditorWidgets::DrawRecessedWell(dl, trackMin, trackMax, 5.0f, false, false);

        float mx = switcherX + kTrackPad;
        const float my = (toolbarHeight - 22.0f) * 0.5f;
        for (size_t i = 0; i < modes.size(); ++i) {
            const bool active = modes[i].Active;
            const ImVec2 bMin(toolbarPos.x + mx, toolbarPos.y + my);
            const ImVec2 bMax(bMin.x + modes[i].Width, bMin.y + 22.0f);
            ImGui::SetCursorPos(ImVec2(mx, my));
            ImGui::PushID(static_cast<int>(modes[i].Mode));
            const bool clicked = ImGui::InvisibleButton("##ModeSeg", ImVec2(modes[i].Width, 22.0f));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            if (active) {
                EditorWidgets::DrawElevatedSurface(dl, bMin, bMax, EditorTheme::BgElevated, 4.0f, false, true, &EditorTheme::BorderStrong);
                dl->AddRectFilled(ImVec2(bMin.x + 8.0f, bMax.y - 2.0f), ImVec2(bMax.x - 8.0f, bMax.y),
                                  EditorTheme::ToU32(EditorTheme::AccentPrimary), 1.0f);
            } else if (hovered) {
                dl->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::BgHover, 0.55f), 4.0f);
            }

            ImFont* f = active ? boldFont : regFont;
            const ImVec2 tSz = f->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, modes[i].Text);
            const float tx = bMin.x + (modes[i].Width - tSz.x - (modes[i].Dirty ? 6.0f : 0.0f)) * 0.5f;
            const float ty = bMin.y + (22.0f - tSz.y) * 0.5f - (active ? 0.5f : 0.0f);
            dl->AddText(f, fontSize, ImVec2(tx, ty),
                        EditorTheme::ToU32(active ? EditorTheme::TextPrimary : (hovered ? EditorTheme::TextPrimary : EditorTheme::TextSecondary)),
                        modes[i].Text);
            if (modes[i].Dirty) {
                dl->AddCircleFilled(ImVec2(bMax.x - 6.0f, bMin.y + 6.0f), 2.5f,
                                    EditorTheme::ToU32(EditorTheme::AccentPrimary));
            }
            if (clicked) {
                if (modes[i].Mode == AnimationStudioMode::Clip) {
                    if (m_Mode != AnimationStudioMode::Clip && m_Mode != AnimationStudioMode::Montage) {
                        SetMode((!m_HasExplicitClipDoc && m_HasExplicitMontageDoc)
                            ? AnimationStudioMode::Montage
                            : AnimationStudioMode::Clip);
                    }
                } else {
                    SetMode(modes[i].Mode);
                }
            }
            mx += modes[i].Width + kModeGap;
        }

        // Far-right shell pane toggles (Shelf, Inspector & Clip Timeline drawer)
        float shellX = switcherX + switcherTotalW + 8.0f;
        const float shellY = (toolbarHeight - 24.0f) * 0.5f;
        if (shellX + shellTogglesW <= toolbarWidth - 2.0f) {
            ImGui::SetCursorPos(ImVec2(shellX, shellY));
            if (EditorWidgets::SegmentedTextButton(
                    "##AnimToggleShelf", nullptr, "Shelf",
                    m_ShowAssetShelf,
                    m_ShowAssetShelf ? "Hide Character Asset Browser" : "Show Character Asset Browser",
                    50.0f, false, false)) {
                m_ShowAssetShelf = !m_ShowAssetShelf;
            }
            shellX += 54.0f;
            ImGui::SetCursorPos(ImVec2(shellX, shellY));
            if (EditorWidgets::SegmentedTextButton(
                    "##AnimToggleInspector", nullptr, "Inspector",
                    m_ShowStudioInspectorPane,
                    m_ShowStudioInspectorPane ? "Hide Context Inspector Pane" : "Show Context Inspector Pane",
                    60.0f, false, false)) {
                m_ShowStudioInspectorPane = !m_ShowStudioInspectorPane;
            }
            shellX += 64.0f;
            if (showTimelineToggle) {
                ImGui::SetCursorPos(ImVec2(shellX, shellY));
                if (EditorWidgets::SegmentedTextButton(
                        "##AnimToggleTimeline", nullptr, "Timeline",
                        m_ShowClipBottomDrawer,
                        m_ShowClipBottomDrawer ? "Collapse Clip Timeline Drawer" : "Expand Clip Timeline Drawer",
                        58.0f, false, false)) {
                    m_ShowClipBottomDrawer = !m_ShowClipBottomDrawer;
                }
            }
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderTransportBar() {
        const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
        if (m_Mode == AnimationStudioMode::Controller) {
            const ControllerLiveTelemetry tel = GetControllerTelemetry();
            const float padX = 10.0f;
            const float railW = std::max(32.0f, availW - padX * 2.0f);
            const ImVec2 scrubPos = ImGui::GetCursorScreenPos();
            constexpr float kBarAreaH = 14.0f;
            const float railX0 = scrubPos.x + padX;
            const float railX1 = railX0 + railW;
            const float railMidY = scrubPos.y + kBarAreaH * 0.5f;
            ImGui::Dummy(ImVec2(availW, kBarAreaH));

            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(ImVec2(railX0, railMidY - 2.0f), ImVec2(railX1, railMidY + 2.0f),
                              EditorTheme::ToU32(EditorTheme::BgInput), 2.0f);
            const float phaseFrac = std::clamp(tel.NormalizedPhase, 0.0f, 1.0f);
            if (tel.HasValidProgram && phaseFrac > 0.004f) {
                dl->AddRectFilled(ImVec2(railX0, railMidY - 2.0f),
                                  ImVec2(railX0 + std::max(4.0f, railW * phaseFrac), railMidY + 2.0f),
                                  EditorTheme::ToU32(EditorTheme::AccentPrimary), 2.0f);
            }

            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + padX, ImGui::GetCursorPosY() + 2.0f));
            const float rowStartY = ImGui::GetCursorPosY();
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::BgHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::BgActive);
            ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);

            if (ImGui::Button(KITE_ICON_ROTATE_CCW "##CtrlResetFSM", ImVec2(26.0f, 24.0f))) {
                if (m_PreviewControllerAnimator) {
                    const bool wasPlaying = m_Playing;
                    ResetPreviewPose();
                    m_Playing = wasPlaying;
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                ImGui::SetTooltip("Reset State Machine to Entry State");
            }
            ImGui::SameLine();
            if (m_Playing) {
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.72f));
                ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
            }
            if (ImGui::Button(m_Playing ? KITE_ICON_PAUSE "##CtrlPlay" : KITE_ICON_PLAY "##CtrlPlay", ImVec2(30.0f, 24.0f))) {
                m_Playing = !m_Playing;
            }
            if (m_Playing) ImGui::PopStyleColor(3);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Play / Pause (Space)");

            char speedBuf[16];
            std::snprintf(speedBuf, sizeof(speedBuf), "%.2gx", m_PlaybackSpeed);
            const float speedBtnW = 42.0f;
            const float rightSpeedX = std::max(padX + 68.0f, availW - padX - speedBtnW);

            if (availW >= 220.0f) {
                char stateBuf[96];
                if (tel.HasValidProgram) {
                    const char* sName = tel.ActiveStateName.empty() ? "-" : tel.ActiveStateName.c_str();
                    std::snprintf(stateBuf, sizeof(stateBuf), "%s  ·  %.0f%%", sName, phaseFrac * 100.0f);
                } else {
                    std::snprintf(stateBuf, sizeof(stateBuf), "Not Compiled");
                }
                ImGui::SameLine(padX + 68.0f);
                ImGui::SetCursorPosY(rowStartY + 5.0f);
                ImGui::TextColored(tel.HasValidProgram ? EditorTheme::TextSecondary : EditorTheme::TextMuted, "%s", stateBuf);
            }

            if (rightSpeedX + speedBtnW <= availW) {
                ImGui::SameLine(rightSpeedX);
                ImGui::SetCursorPosY(rowStartY);
                if (ImGui::Button((std::string(speedBuf) + "##CtrlSpeedPill").c_str(), ImVec2(speedBtnW, 24.0f))) {
                    ImGui::OpenPopup("##CtrlSpeedPopup");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback Speed");
            }
            ImGui::PopStyleColor(4);
            ImGui::PopStyleVar(3);

            if (ImGui::BeginPopup("##CtrlSpeedPopup")) {
                ImGui::TextColored(EditorTheme::TextSecondary, "Playback Speed");
                ImGui::Spacing();
                static constexpr float kPresets[] = { 0.25f, 0.5f, 1.0f, 1.5f, 2.0f };
                for (size_t pi = 0; pi < std::size(kPresets); ++pi) {
                    if (pi > 0) ImGui::SameLine(0.0f, 3.0f);
                    char pLbl[16];
                    std::snprintf(pLbl, sizeof(pLbl), "%.2gx", kPresets[pi]);
                    const bool isCur = std::abs(m_PlaybackSpeed - kPresets[pi]) < 0.01f;
                    if (isCur) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                    if (ImGui::SmallButton(pLbl)) {
                        m_PlaybackSpeed = kPresets[pi];
                        ImGui::CloseCurrentPopup();
                    }
                    if (isCur) ImGui::PopStyleColor();
                }
                ImGui::Spacing();
                EditorWidgets::CleanSliderFloat("##CtrlSpeedSlider", &m_PlaybackSpeed, 0.0f, 3.0f, "%.2fx", 190.0f);
                ImGui::EndPopup();
            }
            return;
        }

        const float duration = GetActiveTransportDuration();
        const float fps = GetActiveTransportFrameRate();
        const float frac = std::clamp(m_PreviewTimeSeconds / duration, 0.0f, 1.0f);

        ImGui::BeginGroup();
        // Row 1: Full-width custom matte scrubber rail
        const ImVec2 scrubPos = ImGui::GetCursorScreenPos();
        constexpr float kScrubH = 14.0f;
        const float padX = 10.0f;
        const float railW = std::max(32.0f, availW - padX * 2.0f);
        const float railX0 = scrubPos.x + padX;
        const float railX1 = railX0 + railW;
        const float railMidY = scrubPos.y + kScrubH * 0.5f;

        ImGui::InvisibleButton("##AnimScrubTrack", ImVec2(availW, kScrubH));
        const bool scrubHovered = ImGui::IsItemHovered();
        const bool scrubActive = ImGui::IsItemActive();
        if (scrubActive) {
            const float f = std::clamp((ImGui::GetIO().MousePos.x - railX0) / railW, 0.0f, 1.0f);
            m_Playing = false;
            SetPreviewTimeSeconds(f * duration);
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float liveFrac = std::clamp(m_PreviewTimeSeconds / duration, 0.0f, 1.0f);
        const float knobX = railX0 + liveFrac * railW;
        const float railHalfH = (scrubHovered || scrubActive) ? 2.5f : 2.0f;
        dl->AddRectFilled(ImVec2(railX0, railMidY - railHalfH), ImVec2(railX1, railMidY + railHalfH),
                          EditorTheme::ToU32(EditorTheme::BgInput), railHalfH);
        if (liveFrac > 0.002f) {
            dl->AddRectFilled(ImVec2(railX0, railMidY - railHalfH), ImVec2(knobX, railMidY + railHalfH),
                              EditorTheme::ToU32(EditorTheme::AccentPrimary), railHalfH);
        }
        const float knobW = (scrubHovered || scrubActive) ? 5.5f : 4.0f;
        const float knobH = (scrubHovered || scrubActive) ? 11.0f : 9.0f;
        dl->AddRectFilled(ImVec2(knobX - knobW * 0.5f, railMidY - knobH * 0.5f),
                          ImVec2(knobX + knobW * 0.5f, railMidY + knobH * 0.5f),
                          EditorTheme::ToU32(scrubActive ? EditorTheme::AccentPrimaryHover : EditorTheme::TextPrimary), 2.5f);
        dl->AddRect(ImVec2(knobX - knobW * 0.5f, railMidY - knobH * 0.5f),
                    ImVec2(knobX + knobW * 0.5f, railMidY + knobH * 0.5f),
                    EditorTheme::ToU32(EditorTheme::BgVoid), 2.5f, 0, 1.0f);

        if (scrubHovered || scrubActive) {
            const float hoverFrac = std::clamp((ImGui::GetIO().MousePos.x - railX0) / railW, 0.0f, 1.0f);
            const float ht = hoverFrac * duration;
            ImGui::SetTooltip("%.3fs (F%d)", ht, static_cast<int>(std::lround(ht * fps)));
        }

        // Row 2: Compact transport controls + adaptive speed pill & timecode
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + padX, ImGui::GetCursorPosY() + 2.0f));
        const float rowStartY = ImGui::GetCursorPosY();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::BgHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::BgActive);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);

        if (ImGui::Button(KITE_ICON_ROTATE_CCW "##AnimResetPose", ImVec2(26.0f, 24.0f))) {
            ResetPreviewPose();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Reset Pose");
        ImGui::SameLine();
        if (ImGui::Button(KITE_ICON_CHEVRON_LEFT "##AnimStepBack", ImVec2(24.0f, 24.0f))) {
            StepFrame(-1);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Previous Frame");
        ImGui::SameLine();
        if (m_Playing) {
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
            ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.72f));
            ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
        }
        if (ImGui::Button(m_Playing ? KITE_ICON_PAUSE "##AnimPlay" : KITE_ICON_PLAY "##AnimPlay", ImVec2(30.0f, 24.0f))) {
            m_Playing = !m_Playing;
        }
        if (m_Playing) ImGui::PopStyleColor(3);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Play / Pause (Space)");
        ImGui::SameLine();
        if (ImGui::Button(KITE_ICON_CHEVRON_RIGHT "##AnimStepForward", ImVec2(24.0f, 24.0f))) {
            StepFrame(1);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Next Frame");
        ImGui::SameLine();
        if (m_Looping) {
            ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
            ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.55f));
            ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
        }
        if (ImGui::Button(KITE_ICON_REFRESH "##AnimLoop", ImVec2(26.0f, 24.0f))) {
            m_Looping = !m_Looping;
        }
        if (m_Looping) ImGui::PopStyleColor(3);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::SetTooltip(m_Looping ? "Looping: ON" : "Looping: OFF");
        }

        // Center subtle active preview clip label (M58-B0.2)
        if (!m_InPlacePreviewClipName.empty() && availW >= 460.0f) {
            const std::string clipLbl = "Preview: " + m_InPlacePreviewClipName;
            ImGui::SameLine(padX + 148.0f);
            ImGui::SetCursorPosY(rowStartY + 5.0f);
            ImGui::TextColored(EditorTheme::AccentPrimaryHover, "%s", clipLbl.c_str());
        }

        // Right-aligned adaptive timecode + speed pill (zero clipping at narrow widths!)
        char speedBuf[16];
        std::snprintf(speedBuf, sizeof(speedBuf), "%.2gx", m_PlaybackSpeed);
        const float speedBtnW = 42.0f;
        const bool showFrameNum = (availW >= 360.0f);
        const bool showDuration = (availW >= 290.0f);
        char timeBuf[64];
        if (showFrameNum) {
            std::snprintf(timeBuf, sizeof(timeBuf), "%.2fs / %.2fs  F%d", m_PreviewTimeSeconds, duration, static_cast<int>(std::lround(m_PreviewTimeSeconds * fps)));
        } else if (showDuration) {
            std::snprintf(timeBuf, sizeof(timeBuf), "%.2f / %.2fs", m_PreviewTimeSeconds, duration);
        } else {
            std::snprintf(timeBuf, sizeof(timeBuf), "%.2fs", m_PreviewTimeSeconds);
        }

        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        const float tcSz = ImGui::GetFontSize() * 0.90f;
        const ImVec2 tcSize = smallFont->CalcTextSizeA(tcSz, FLT_MAX, -1.0f, timeBuf);
        const float rightTotalW = speedBtnW + 8.0f + tcSize.x;
        const float rightX = std::max(padX + 150.0f, availW - padX - rightTotalW);

        if (rightX + tcSize.x + speedBtnW <= availW) {
            ImGui::SameLine(rightX);
            ImGui::SetCursorPosY(rowStartY + (24.0f - tcSize.y) * 0.5f);
            ImGui::PushFont(smallFont);
            ImGui::TextColored(EditorTheme::TextSecondary, "%s", timeBuf);
            ImGui::PopFont();
            ImGui::SameLine(rightX + tcSize.x + 8.0f);
            ImGui::SetCursorPosY(rowStartY);
            if (ImGui::Button((std::string(speedBuf) + "##AnimSpeedPill").c_str(), ImVec2(speedBtnW, 24.0f))) {
                ImGui::OpenPopup("##AnimSpeedPopup");
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Playback Speed");
        }

        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);

        if (ImGui::BeginPopup("##AnimSpeedPopup")) {
            ImGui::TextColored(EditorTheme::TextSecondary, "Playback Speed");
            ImGui::Spacing();
            static constexpr float kPresets[] = { 0.25f, 0.5f, 1.0f, 1.5f, 2.0f };
            for (size_t pi = 0; pi < std::size(kPresets); ++pi) {
                if (pi > 0) ImGui::SameLine(0.0f, 3.0f);
                char pLbl[16];
                std::snprintf(pLbl, sizeof(pLbl), "%.2gx", kPresets[pi]);
                const bool isCur = std::abs(m_PlaybackSpeed - kPresets[pi]) < 0.01f;
                if (isCur) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                if (ImGui::SmallButton(pLbl)) {
                    m_PlaybackSpeed = kPresets[pi];
                    ImGui::CloseCurrentPopup();
                }
                if (isCur) ImGui::PopStyleColor();
            }
            ImGui::Spacing();
            EditorWidgets::CleanSliderFloat("##SpeedSlider", &m_PlaybackSpeed, 0.0f, 3.0f, "%.2fx", 190.0f);
            ImGui::EndPopup();
        }
        (void)frac;
        ImGui::EndGroup();
    }

    void AnimationStudioPanel::RenderSharedPreviewPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kTransportDockH = 48.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimStudioPreviewPane", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), 0.0f);

        const float viewW = std::max(32.0f, width - 2.0f);
        const float viewH = std::max(64.0f, height - kTransportDockH - 2.0f);

        ImGui::SetCursorPos(ImVec2(1.0f, 1.0f));
        SetPreviewSize(static_cast<uint32_t>(viewW), static_cast<uint32_t>(viewH));
        RenderPreviewToTarget();

        const ImVec2 imgSize(viewW, viewH);
        if (RHI::RHIDevice::Get().IsNativeReady() && m_PreviewRHIViewport && m_PreviewRHIViewport->GetImTextureID()) {
            ImGui::Image((ImTextureID)m_PreviewRHIViewport->GetImTextureID(), imgSize);
        } else {
            ImGui::Dummy(imgSize);
        }

        const ImVec2 imgMin = ImGui::GetItemRectMin();
        const ImVec2 imgMax = ImGui::GetItemRectMax();
        const bool viewportImageHovered = ImGui::IsItemHovered();

        const float aspect = imgSize.x / std::max(1.0f, imgSize.y);
        const PerspectiveCamera overlayCam = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);

        // Draw Blender-style bones / axes / names on top of the rendered image (before floating HUD pills!)
        if ((m_ShowBones || m_ShowBoneAxes || m_ShowBoneNames) && m_Skeleton && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            RenderViewportBoneOverlay(
                dl, imgMin, imgMax,
                m_Skeleton.get(), m_PreviewScene.get(), m_PreviewActor,
                GetCurrentPreviewGlobalMatrices(), overlayCam, m_PreviewFocusRadius,
                m_SelectedBoneName, m_HoveredBoneName, false);
        }

        // Whisper-quiet camera navigation hint bottom-left
        if (imgSize.x >= 360.0f && imgSize.y >= 160.0f) {
            ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float hSz = ImGui::GetFontSize() * 0.85f;
            dl->AddText(smallFont, hSz, ImVec2(imgMin.x + 12.0f, imgMax.y - hSz - 8.0f),
                        IM_COL32(220, 224, 232, 105), "RMB Orbit  ·  MMB Pan  ·  Scroll Zoom");
        }

        // Live Event / Sync Marker firing toast pills (bottom-left above nav hint)
        if (!m_FiredClipFeedback.empty() && imgSize.x >= 240.0f && imgSize.y >= 120.0f) {
            ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float fSz = ImGui::GetFontSize() * 0.86f;
            float toastBottomY = imgMax.y - 28.0f;
            for (auto it = m_FiredClipFeedback.rbegin(); it != m_FiredClipFeedback.rend(); ++it) {
                const float alpha = std::clamp(it->RemainingFlashSec / 0.65f, 0.0f, 1.0f);
                char toastBuf[160];
                std::snprintf(toastBuf, sizeof(toastBuf), "%s %s @ %.2fs",
                              it->IsMarker ? KITE_ICON_PIN : KITE_ICON_ZAP,
                              it->Name.c_str(), it->ClipTime);
                const ImVec2 tSz = smallFont->CalcTextSizeA(fSz, FLT_MAX, -1.0f, toastBuf);
                const float pillW = tSz.x + 16.0f;
                const float pillH = tSz.y + 6.0f;
                const ImVec2 p0(imgMin.x + 12.0f, toastBottomY - pillH);
                const ImVec2 p1(p0.x + pillW, toastBottomY);
                const ImVec4 accent = it->IsMarker ? EditorTheme::PlayGreen : EditorTheme::AccentPrimaryHover;
                dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgFloatingHud, 0.90f * alpha)), 4.0f);
                dl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::WithAlpha(accent, 0.80f * alpha)), 4.0f);
                dl->AddText(smallFont, fSz, ImVec2(p0.x + 8.0f, p0.y + 3.0f),
                            EditorTheme::ToU32(EditorTheme::WithAlpha(accent, alpha)), toastBuf);
                toastBottomY -= (pillH + 4.0f);
                if (toastBottomY < imgMin.y + 54.0f) break;
            }
        }

        // --- Floating Top-Left HUD Pill: Preview Mesh Selector ---
        bool hudHovered = false;
        ImGui::SetCursorScreenPos(ImVec2(imgMin.x + 10.0f, imgMin.y + 10.0f));
        const float comboW = std::clamp(imgSize.x - 190.0f, 82.0f, 175.0f);
        const float leftPillRightX = imgMin.x + 10.0f + comboW + 12.0f;
        ImDrawListSplitter leftHudSplit;
        EditorWidgets::BeginFloatingHudPill(leftHudSplit, ImVec2(6.0f, 3.0f));
        {
            const std::string curMeshLabel = m_PreviewMeshPath.empty()
                ? "No Mesh"
                : StripAssetExtension(PathToUtf8(m_PreviewMeshPath.filename()));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, EditorTheme::BgHover);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 2.0f));
            ImGui::SetNextItemWidth(comboW);
            const std::string comboDisplay = std::string(KITE_ICON_BOX " ") + curMeshLabel;
            if (ImGui::BeginCombo("##AnimPreviewMeshCombo", comboDisplay.c_str())) {
                const std::string activeMeshKey = NormalizePathKeyFast(m_PreviewMeshPath);
                for (const auto& candidate : m_CompatibleMeshPaths) {
                    const bool selected = !activeMeshKey.empty() && NormalizePathKeyFast(candidate) == activeMeshKey;
                    const std::string itemName = StripAssetExtension(PathToUtf8(candidate.filename()));
                    if (ImGui::Selectable(itemName.c_str(), selected)) {
                        SetPreviewMeshPath(candidate);
                    }
                }
                ImGui::EndCombo();
            }
            hudHovered |= ImGui::IsItemHovered() || ImGui::IsPopupOpen("##AnimPreviewMeshCombo");
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }
        EditorWidgets::EndFloatingHudPill(leftHudSplit, ImVec2(6.0f, 3.0f), 6.0f);

        // --- Floating Top-Right HUD Pill: Bones / Style / Display Popover / Focus ---
        const bool showStyleInline = (m_ShowBones && imgSize.x >= 420.0f);
        const float rightPillW = showStyleInline ? 168.0f : 98.0f;
        const float rightPillLeftX = (imgSize.x >= 220.0f) ? (imgMax.x - rightPillW - 10.0f) : (imgMax.x - 10.0f);
        if (imgSize.x >= 220.0f) {
            ImGui::SetCursorScreenPos(ImVec2(imgMax.x - rightPillW - 10.0f, imgMin.y + 10.0f));
            ImDrawListSplitter rightHudSplit;
            EditorWidgets::BeginFloatingHudPill(rightHudSplit, ImVec2(4.0f, 3.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));

            if (EditorWidgets::SegmentedIconButton("##HudBonesToggle", EditorIconId::Joint, m_ShowBones,
                                                   "Toggle Skeleton Overlay", ImVec2(26.0f, 22.0f))) {
                m_ShowBones = !m_ShowBones;
            }
            hudHovered |= ImGui::IsItemHovered();

            if (showStyleInline) {
                ImGui::SameLine();
                const char* styleShort[] = { "Octa", "Stick", "Wire" };
                int sIdx = static_cast<int>(m_BoneDisplayStyle);
                ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, EditorTheme::BgHover);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5.0f, 2.0f));
                ImGui::SetNextItemWidth(66.0f);
                if (ImGui::Combo("##HudBoneStyle", &sIdx, styleShort, 3)) {
                    m_BoneDisplayStyle = static_cast<AnimationBoneDisplayStyle>(sIdx);
                }
                hudHovered |= ImGui::IsItemHovered() || ImGui::IsPopupOpen("##HudBoneStyle");
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }

            ImGui::SameLine();
            if (EditorWidgets::HudIconButton("##HudDisplayBtn", KITE_ICON_EYE,
                                             ImGui::IsPopupOpen("##AnimViewportDisplayPopup"),
                                             "Viewport Display & Camera", {}, ImVec2(26.0f, 22.0f))) {
                ImGui::OpenPopup("##AnimViewportDisplayPopup");
            }
            hudHovered |= ImGui::IsItemHovered() || ImGui::IsPopupOpen("##AnimViewportDisplayPopup");

            ImGui::SameLine();
            if (EditorWidgets::HudIconButton("##HudFocusBtn", KITE_ICON_CROSSHAIR, false,
                                             "Frame Character (F)  ·  Focus Bone (Shift+F)", {}, ImVec2(26.0f, 22.0f))) {
                FocusPreviewBounds();
            }
            hudHovered |= ImGui::IsItemHovered();

            ImGui::PopStyleVar();
            EditorWidgets::EndFloatingHudPill(rightHudSplit, ImVec2(4.0f, 3.0f), 6.0f);
        }

        if (ImGui::BeginPopup("##AnimViewportDisplayPopup")) {
            ImGui::TextColored(EditorTheme::TextSecondary, "Bone Display");
            ImGui::Spacing();
            const char* styleNames[] = { "Octahedral", "Stick", "Wire" };
            for (int i = 0; i < 3; ++i) {
                if (i > 0) ImGui::SameLine(0.0f, 3.0f);
                const bool active = (static_cast<int>(m_BoneDisplayStyle) == i);
                if (active) {
                    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentPrimaryHover);
                }
                if (ImGui::SmallButton(styleNames[i])) {
                    m_BoneDisplayStyle = static_cast<AnimationBoneDisplayStyle>(i);
                }
                if (active) ImGui::PopStyleColor(2);
            }
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextSecondary, "Overlays");
            ImGui::Checkbox("Show Bones", &m_ShowBones);
            ImGui::Checkbox("Show Bone Axes", &m_ShowBoneAxes);
            ImGui::Checkbox("Show Bone Names", &m_ShowBoneNames);
            ImGui::Checkbox("Influence AABBs", &m_ShowInfluenceAABBs);
            ImGui::Checkbox("IK & Spring Gizmos", &m_ShowIKAndSpringGizmos);
            if (ImGui::Checkbox("Studio Pedestal", &m_ShowPedestal)) m_PreviewSceneDirty = true;
            ImGui::Checkbox("Wireframe", &m_Wireframe);
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextSecondary, "Camera Presets");
            auto presetBtn = [&](const char* lbl, float yaw, float pitch) {
                if (ImGui::SmallButton(lbl)) {
                    m_CameraYaw = yaw;
                    m_CameraPitch = pitch;
                    m_CameraPanOffset = glm::vec3(0.0f);
                    FocusPreviewBounds();
                }
            };
            presetBtn("3/4", 35.0f, 18.0f); ImGui::SameLine(0.0f, 3.0f);
            presetBtn("Front", 0.0f, 8.0f); ImGui::SameLine(0.0f, 3.0f);
            presetBtn("Side", 90.0f, 8.0f); ImGui::SameLine(0.0f, 3.0f);
            presetBtn("Back", 180.0f, 8.0f); ImGui::SameLine(0.0f, 3.0f);
            presetBtn("Top", 0.0f, 82.0f);
            ImGui::EndPopup();
        }

        // --- Floating Gizmo Mini-HUD (Move/Rotate, Local/World, Snap, Reset) ---
        DrawStudioGizmoMiniHud(imgMin, imgSize, leftPillRightX, rightPillLeftX, hudHovered);

        // --- Interactive 3D Orientation Gizmo (Bottom-Right) ---
        if (imgSize.x >= 260.0f && imgSize.y >= 180.0f) {
            constexpr float kGizmoSize = 64.0f;
            constexpr float kAxisRadius = 22.0f;
            const ImVec2 gCenter(imgMax.x - 42.0f, imgMax.y - 42.0f);
            ImGui::SetCursorScreenPos(ImVec2(gCenter.x - kGizmoSize * 0.5f, gCenter.y - kGizmoSize * 0.5f));
            const bool gizmoClicked = ImGui::InvisibleButton("##AnimViewportAxisGizmo", ImVec2(kGizmoSize, kGizmoSize));
            const bool gizmoHovered = ImGui::IsItemHovered();
            hudHovered |= gizmoHovered;

            const glm::mat3 viewRot = glm::mat3(overlayCam.GetViewMatrix());
            struct AxisDef {
                const char* Label;
                const char* Tooltip;
                glm::vec3 Dir;
                ImVec4 Color;
                bool Positive;
                float SnapYaw;
                float SnapPitch;
            };
            static constexpr AxisDef kAxes[6] = {
                { "X", "Snap View: +X", {  1.0f,  0.0f,  0.0f }, ImVec4(0.88f, 0.32f, 0.30f, 1.0f), true,   90.0f,   0.0f },
                { "X", "Snap View: -X", { -1.0f,  0.0f,  0.0f }, ImVec4(0.62f, 0.25f, 0.24f, 0.72f), false, -90.0f,  0.0f },
                { "Y", "Snap View: +Y", {  0.0f,  1.0f,  0.0f }, ImVec4(0.45f, 0.80f, 0.36f, 1.0f), true,    0.0f,  85.0f },
                { "Y", "Snap View: -Y", {  0.0f, -1.0f,  0.0f }, ImVec4(0.32f, 0.56f, 0.26f, 0.72f), false,   0.0f, -85.0f },
                { "Z", "Snap View: +Z", {  0.0f,  0.0f,  1.0f }, ImVec4(0.30f, 0.58f, 0.92f, 1.0f), true,    0.0f,   0.0f },
                { "Z", "Snap View: -Z", {  0.0f,  0.0f, -1.0f }, ImVec4(0.24f, 0.42f, 0.66f, 0.72f), false, 180.0f,   0.0f }
            };
            struct AxisProj {
                int Index;
                ImVec2 Screen;
                float Depth;
            };
            AxisProj projs[6];
            for (int ai = 0; ai < 6; ++ai) {
                const glm::vec3 v = viewRot * kAxes[ai].Dir;
                projs[ai] = {
                    ai,
                    ImVec2(gCenter.x + v.x * kAxisRadius, gCenter.y - v.y * kAxisRadius),
                    v.z
                };
            }
            std::sort(std::begin(projs), std::end(projs), [](const AxisProj& a, const AxisProj& b) {
                return a.Depth < b.Depth;
            });

            int hoveredAxisIdx = -1;
            if (gizmoHovered) {
                const ImVec2 mp = ImGui::GetIO().MousePos;
                float bestDistSq = 81.0f; // 9px radius
                for (int pi = 5; pi >= 0; --pi) {
                    const float dx = mp.x - projs[pi].Screen.x;
                    const float dy = mp.y - projs[pi].Screen.y;
                    const float dSq = dx * dx + dy * dy;
                    if (dSq <= bestDistSq) {
                        bestDistSq = dSq;
                        hoveredAxisIdx = projs[pi].Index;
                        break;
                    }
                }
            }

            dl->AddCircleFilled(gCenter, 30.0f, IM_COL32(18, 20, 24, gizmoHovered ? 165 : 95), 24);
            if (gizmoHovered) {
                dl->AddCircle(gCenter, 30.0f, IM_COL32(120, 128, 142, 110), 24, 1.0f);
            }

            ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
            const float lblSz = ImGui::GetFontSize() * 0.78f;
            for (int pi = 0; pi < 6; ++pi) {
                const auto& ap = projs[pi];
                const auto& ad = kAxes[ap.Index];
                const bool isAxisHov = (ap.Index == hoveredAxisIdx);
                const ImU32 colU32 = EditorTheme::ToU32(ad.Color);
                if (ad.Positive) {
                    dl->AddLine(gCenter, ap.Screen, colU32, isAxisHov ? 2.4f : 1.8f);
                    dl->AddCircleFilled(ap.Screen, isAxisHov ? 8.5f : 7.5f, colU32, 14);
                    if (isAxisHov) {
                        dl->AddCircle(ap.Screen, 8.5f, IM_COL32(255, 255, 255, 235), 14, 1.4f);
                    }
                    const ImVec2 tSz = boldFont->CalcTextSizeA(lblSz, FLT_MAX, -1.0f, ad.Label);
                    dl->AddText(boldFont, lblSz,
                                ImVec2(ap.Screen.x - tSz.x * 0.5f, ap.Screen.y - tSz.y * 0.5f),
                                IM_COL32(14, 16, 20, 255), ad.Label);
                } else {
                    dl->AddCircleFilled(ap.Screen, isAxisHov ? 6.0f : 5.0f, colU32, 12);
                    dl->AddCircle(ap.Screen, isAxisHov ? 6.0f : 5.0f,
                                  isAxisHov ? IM_COL32(255, 255, 255, 230) : IM_COL32(215, 222, 234, 120),
                                  12, isAxisHov ? 1.4f : 1.0f);
                }
            }

            if (hoveredAxisIdx >= 0) {
                ImGui::SetTooltip("%s", kAxes[hoveredAxisIdx].Tooltip);
                if (gizmoClicked) {
                    m_CameraYaw = kAxes[hoveredAxisIdx].SnapYaw;
                    m_CameraPitch = kAxes[hoveredAxisIdx].SnapPitch;
                    m_CameraPanOffset = glm::vec3(0.0f);
                }
            }
        }

        // --- UE5-Style 3D FK Bone Gizmo (runs after HUD pills so pills always win input) ---
        DrawStudioFKBoneImGuizmo(dl, imgMin, imgMax, overlayCam, hudHovered);

        // --- Viewport Orbit / Pan / Zoom / Bone Picking (blocked when hovering HUD pills or gizmo) ---
        const ImGuiIO& io = ImGui::GetIO();
        m_CameraNavigating = false;
        if (viewportImageHovered && !hudHovered) {
            const bool altDrag = io.KeyAlt && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right) || altDrag) {
                const ImGuiMouseButton btn = altDrag ? ImGuiMouseButton_Left : ImGuiMouseButton_Right;
                const ImVec2 delta = ImGui::GetMouseDragDelta(btn);
                ImGui::ResetMouseDragDelta(btn);
                m_CameraYaw -= delta.x * 0.45f;
                m_CameraPitch = std::clamp(m_CameraPitch + delta.y * 0.45f, -85.0f, 85.0f);
                m_CameraNavigating = true;
                m_ViewportClickDown = false;
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                const ImVec2 delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Middle);
                ImGui::ResetMouseDragDelta(ImGuiMouseButton_Middle);
                m_CameraPanOffset.y += delta.y * 0.005f;
                m_CameraNavigating = true;
                m_ViewportClickDown = false;
            }
            const float wheel = io.MouseWheel;
            if (std::abs(wheel) > 1e-3f) {
                m_CameraZoom = std::clamp(m_CameraZoom * (1.0f - wheel * 0.1f), 0.06f, 5.0f);
            }
        }

        if (viewportImageHovered && !hudHovered && !m_CameraNavigating && !io.KeyAlt &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            const float nx = (io.MousePos.x - imgMin.x) / imgSize.x;
            const float ny = (io.MousePos.y - imgMin.y) / imgSize.y;
            const BonePickResult dblPick = PickPreviewBoneAtNormalized(nx, ny);
            if (dblPick.Hit) {
                m_SelectedBoneName = dblPick.BoneName;
                m_RevealedBoneTrack = dblPick.BoneName;
                m_ScrollToSelectedTrack = true;
                FocusBone(dblPick.BoneName);
                m_ViewportClickDown = false;
                m_ViewportClickMoved = false;
            }
        }

        if (viewportImageHovered && !hudHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt &&
            !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_ViewportClickDown = true;
            m_ViewportClickMoved = false;
            m_ViewportClickStartPos = io.MousePos;
        }
        if (m_ViewportClickDown && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const float dx = io.MousePos.x - m_ViewportClickStartPos.x;
            const float dy = io.MousePos.y - m_ViewportClickStartPos.y;
            if (io.KeyAlt || (dx * dx + dy * dy) >= 16.0f) {
                m_ViewportClickMoved = true;
            }
        }
        if (m_ViewportClickDown && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (!m_ViewportClickMoved && !io.KeyAlt && !m_CameraNavigating && imgSize.x > 1.0f && imgSize.y > 1.0f) {
                const float nx = (io.MousePos.x - imgMin.x) / imgSize.x;
                const float ny = (io.MousePos.y - imgMin.y) / imgSize.y;
                PickAndSelectPreviewBoneAtNormalized(nx, ny);
            }
            m_ViewportClickDown = false;
            m_ViewportClickMoved = false;
        }

        if (viewportImageHovered && !hudHovered && !m_CameraNavigating && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            const float nx = (io.MousePos.x - imgMin.x) / imgSize.x;
            const float ny = (io.MousePos.y - imgMin.y) / imgSize.y;
            const BonePickResult hoverPick = PickPreviewBoneAtNormalized(nx, ny);
            m_HoveredBoneName = hoverPick.Hit ? hoverPick.BoneName : std::string{};
        } else {
            m_HoveredBoneName.clear();
        }

        // --- Bottom Transport Dock ---
        const ImVec2 dockMin(panePos.x + 1.0f, panePos.y + viewH + 1.0f);
        const ImVec2 dockMax(panePos.x + width - 1.0f, panePos.y + height - 1.0f);
        dl->AddRectFilled(dockMin, dockMax, EditorTheme::ToU32(EditorTheme::BgElevated), 6.0f, ImDrawFlags_RoundCornersBottom);
        dl->AddLine(ImVec2(dockMin.x, dockMin.y), ImVec2(dockMax.x, dockMin.y),
                    EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);

        ImGui::SetCursorPos(ImVec2(1.0f, viewH + 3.0f));
        RenderTransportBar();

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::RenderRigMode(float height) {
        const float paneW = ImGui::GetContentRegionAvail().x;
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimRigInspector", ImVec2(paneW, height), false);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + paneW, panePos.y + height), kHeaderH);

        // Header strip
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const char* hdrTitle = "Skeleton & Rig";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdrTitle);
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 12.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdrTitle);

        if (m_Skeleton) {
            char countBuf[32];
            std::snprintf(countBuf, sizeof(countBuf), "%zu / %zu", m_Skeleton->GetBoneCount(), Skeleton::MaxSupportedJoints);
            ImGui::SetCursorPos(ImVec2(std::max(120.0f, paneW - 92.0f), (kHeaderH - 22.0f) * 0.5f));
            DrawStudioMetricPill(nullptr, countBuf, &EditorTheme::TextSecondary);
        }

        ImGui::SetCursorPos(ImVec2(10.0f, kHeaderH + 8.0f));
        ImGui::BeginChild("##AnimRigBodyScroll", ImVec2(std::max(64.0f, paneW - 20.0f), std::max(64.0f, height - kHeaderH - 12.0f)), false);

        if (!m_Skeleton) {
            EditorWidgets::DrawEmptyState(EditorIconId::Joint, "No Skeleton Loaded",
                                          "Open a Skeleton or SkeletalMesh .kiteasset to inspect the rig hierarchy.");
            ImGui::EndChild();
            ImGui::EndChild();
            ImGui::PopStyleColor();
            return;
        }

        const auto& bones = m_Skeleton->GetBones();

        // Search row + Main/All smart filter + Expand/Collapse buttons (M58-B1.1)
        const float searchRowAvail = ImGui::GetContentRegionAvail().x;
        const float btnW = 24.0f;
        const float filterPillW = 76.0f;
        EditorWidgets::SearchInput("##RigBoneSearch", m_RigSearchBuf, sizeof(m_RigSearchBuf),
                                   "Search joints...", std::max(60.0f, searchRowAvail - filterPillW - btnW * 2.0f - 16.0f));
        ImGui::SameLine(0.0f, 4.0f);
        if (EditorWidgets::SegmentedTextButton("##RigFilterMain", nullptr, m_RigMainBonesOnly ? "Main" : "All",
                                               m_RigMainBonesOnly,
                                               m_RigMainBonesOnly ? "Showing main anatomical bones (click for All)" : "Showing all bones (click for Main only)",
                                               filterPillW, false, false)) {
            m_RigMainBonesOnly = !m_RigMainBonesOnly;
        }
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);
        if (ImGui::Button(KITE_ICON_CODICON_EXPAND "##RigExpandAll", ImVec2(btnW, ImGui::GetFrameHeight()))) {
            m_RigTreeExpandCmd = 1;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Expand All");
        ImGui::SameLine(0.0f, 3.0f);
        if (ImGui::Button(KITE_ICON_CODICON_COLLAPSE "##RigCollapseAll", ImVec2(btnW, ImGui::GetFrameHeight()))) {
            m_RigTreeExpandCmd = -1;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Collapse to Roots");
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);

        ImGui::Spacing();

        std::string searchLower = m_RigSearchBuf;
        std::transform(searchLower.begin(), searchLower.end(), searchLower.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        std::vector<std::vector<int>> children(bones.size());
        std::vector<int> roots;
        for (size_t i = 0; i < bones.size(); ++i) {
            const int p = bones[i].ParentID;
            if (p >= 0 && static_cast<size_t>(p) < bones.size()) {
                children[p].push_back(static_cast<int>(i));
            } else {
                roots.push_back(static_cast<int>(i));
            }
        }

        std::vector<uint8_t> subtreeMatches(bones.size(), 1);
        const bool applyFilter = (!searchLower.empty() || m_RigMainBonesOnly);
        if (applyFilter) {
            std::fill(subtreeMatches.begin(), subtreeMatches.end(), 0);
            for (int i = static_cast<int>(bones.size()) - 1; i >= 0; --i) {
                std::string nameLower = bones[i].Name;
                std::transform(nameLower.begin(), nameLower.end(), nameLower.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const bool searchOk = searchLower.empty() || (nameLower.find(searchLower) != std::string::npos);
                const bool mainOk = !m_RigMainBonesOnly || IsMainAnatomicalBone(bones[i].Name);
                bool match = searchOk && mainOk;
                if (!match) {
                    for (int ch : children[i]) {
                        if (subtreeMatches[ch]) { match = true; break; }
                    }
                }
                subtreeMatches[i] = match ? 1 : 0;
            }
        }

        const float treeH = std::clamp(height * 0.34f, 120.0f, 300.0f);
        const ImVec2 treePos = ImGui::GetCursorScreenPos();
        const float treeW = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgInput);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
        ImGui::BeginChild("##RigJointTree", ImVec2(treeW, treeH), true);
        (void)treePos;
        const int expandCmd = m_RigTreeExpandCmd;
        m_RigTreeExpandCmd = 0;

        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        auto drawNode = [&](auto&& self, int boneIdx, int depth) -> void {
            if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= bones.size() || !subtreeMatches[boneIdx]) return;
            const auto& bone = bones[boneIdx];
            const bool selected = (!m_SelectedBoneName.empty() && m_SelectedBoneName == bone.Name);
            const bool hasVisibleChildren = std::any_of(children[boneIdx].begin(), children[boneIdx].end(),
                [&](int c) { return subtreeMatches[c] != 0; });

            if (hasVisibleChildren) {
                if (expandCmd > 0) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
                else if (expandCmd < 0) ImGui::SetNextItemOpen(depth == 0, ImGuiCond_Always);
                else if (!searchLower.empty()) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
                else if (depth < 4) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            }

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
            if (!hasVisibleChildren) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            if (selected) flags |= ImGuiTreeNodeFlags_Selected;

            const std::string nodeId = "##BoneNode_" + std::to_string(boneIdx);
            const bool opened = ImGui::TreeNodeEx(nodeId.c_str(), flags);
            const bool clicked = ImGui::IsItemClicked();
            const bool doubleClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                m_SelectedBoneName = bone.Name;
            }
            if (ImGui::BeginPopupContextItem()) {
                ImGui::TextColored(EditorTheme::TextSecondary, "%s", bone.Name.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Copy Bone Name")) {
                    ImGui::SetClipboardText(bone.Name.c_str());
                    m_StatusBanner = "Copied: " + bone.Name;
                    m_StatusIsError = false;
                }
                if (ImGui::MenuItem("Focus Bone", "Shift+F")) {
                    m_SelectedBoneName = bone.Name;
                    FocusBone(bone.Name);
                }
                const std::string opp = FindOppositeBoneName(bone.Name);
                const std::string oppLabel = opp.empty() ? "Select Opposite Bone" : ("Select Opposite (" + opp + ")");
                if (ImGui::MenuItem(oppLabel.c_str(), nullptr, false, !opp.empty())) {
                    m_SelectedBoneName = opp;
                }
                ImGui::Separator();
                const bool hasSubtreeOv = HasStudioFKBoneOverridesInSubtree(bone.Name);
                if (ImGui::MenuItem("Reset Bone & Children", nullptr, false, hasSubtreeOv)) {
                    ResetStudioBoneAndChildrenOverrides(bone.Name);
                }
                ImGui::EndPopup();
            }
            const ImVec2 itemMin = ImGui::GetItemRectMin();
            const ImVec2 itemMax = ImGui::GetItemRectMax();
            const float midY = (itemMin.y + itemMax.y) * 0.5f;
            ImDrawList* tdl = ImGui::GetWindowDrawList();

            // Colored joint dot + clean bone name + right-aligned muted index
            const float dotX = ImGui::GetCursorScreenPos().x + (hasVisibleChildren ? 0.0f : 0.0f);
            (void)dotX;
            const float labelX = itemMin.x + ImGui::GetTreeNodeToLabelSpacing();
            tdl->AddCircleFilled(ImVec2(labelX + 4.0f, midY), 3.0f, EditorTheme::ToU32(JointDotColor(bone.Name)));
            tdl->AddText(ImVec2(labelX + 13.0f, midY - ImGui::GetFontSize() * 0.5f),
                         EditorTheme::ToU32(selected ? EditorTheme::TextPrimary : EditorTheme::TextPrimary),
                         bone.Name.c_str());

            char idxStr[16];
            std::snprintf(idxStr, sizeof(idxStr), "#%d", boneIdx);
            const float idxSz = ImGui::GetFontSize() * 0.85f;
            const ImVec2 idxDim = smallFont->CalcTextSizeA(idxSz, FLT_MAX, -1.0f, idxStr);
            if (itemMax.x - idxDim.x - 8.0f > labelX + 100.0f) {
                tdl->AddText(smallFont, idxSz, ImVec2(itemMax.x - idxDim.x - 8.0f, midY - idxDim.y * 0.5f),
                             EditorTheme::ToU32(EditorTheme::TextMuted), idxStr);
            }

            if (clicked) {
                m_SelectedBoneName = bone.Name;
            }
            if (doubleClicked) {
                m_SelectedBoneName = bone.Name;
                FocusBone(bone.Name);
            }
            if (hasVisibleChildren && opened) {
                for (int ch : children[boneIdx]) self(self, ch, depth + 1);
                ImGui::TreePop();
            }
        };
        for (int r : roots) drawNode(drawNode, r, 0);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::Spacing();

        // Selected Joint Card
        if (EditorWidgets::BeginComponentCardSvg("SelectedJointCard", "Selected Joint", EditorIconId::Joint, true)) {
            const int selIdx = m_SelectedBoneName.empty() ? 0 : m_Skeleton->FindBoneIndex(m_SelectedBoneName);
            if (selIdx >= 0 && static_cast<size_t>(selIdx) < bones.size()) {
                const auto& b = bones[selIdx];
                BoneTransform bind;
                b.GetBindTransform(bind);
                const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();

                if (EditorWidgets::BeginPropertyGrid("##RigSelJointGrid", 0.36f)) {
                    EditorWidgets::PropertyRow("Bone");
                    ImGui::TextColored(EditorTheme::TextPrimary, "%s", b.Name.c_str());

                    EditorWidgets::PropertyRow("Hierarchy");
                    ImGui::TextColored(EditorTheme::TextSecondary, "Index %d  ·  Parent %d  ·  %zu children",
                                       selIdx, b.ParentID, b.Children.size());

                    EditorWidgets::PropertyRow("Bind Pos");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f, %.3f, %.3f",
                                       bind.Translation.x, bind.Translation.y, bind.Translation.z);

                    EditorWidgets::PropertyRow("Bind Scale");
                    ImGui::TextColored(EditorTheme::TextSecondary, "%.3f, %.3f, %.3f",
                                       bind.Scale.x, bind.Scale.y, bind.Scale.z);

                    if (static_cast<size_t>(selIdx) < globals.size()) {
                        const glm::vec3 gPos(globals[selIdx][3]);
                        EditorWidgets::PropertyRow("Posed Pos");
                        ImGui::TextColored(EditorTheme::TextSecondary, "%.3f, %.3f, %.3f", gPos.x, gPos.y, gPos.z);
                    }
                    EditorWidgets::PropertyRow("Test Pose");
                    const bool isMove = (m_StudioFKGizmoOp == 0);
                    if (isMove) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                    if (ImGui::SmallButton("Move")) m_StudioFKGizmoOp = 0;
                    if (isMove) ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Move Bone (W)");
                    ImGui::SameLine(0.0f, 3.0f);
                    const bool isRotate = (m_StudioFKGizmoOp == 1);
                    if (isRotate) ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::AccentPrimarySoft);
                    if (ImGui::SmallButton("Rotate")) m_StudioFKGizmoOp = 1;
                    if (isRotate) ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Rotate Bone (E)");
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("Reset Bone")) {
                        ResetStudioBoneOverride(b.Name);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("Reset All")) {
                        ResetAllStudioBoneOverrides();
                    }

                    EditorWidgets::PropertyRow("Pose Rot (deg)");
                    glm::vec3 poseRotDeg = GetStudioFKBoneRotationEulerDeg(b.Name);
                    if (EditorWidgets::DrawVec3Control("##RigTestPoseRot", glm::value_ptr(poseRotDeg), 0.0f, 0.5f)) {
                        SetStudioFKBoneRotationEulerDeg(b.Name, poseRotDeg);
                    }

                    if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<SkeletalMeshComponent>()) {
                        const auto& skm = m_PreviewActor.GetComponent<SkeletalMeshComponent>();
                        if (skm.Mesh && static_cast<size_t>(selIdx) < skm.Mesh->GetJointBounds().size()) {
                            const auto& jb = skm.Mesh->GetJointBounds()[selIdx];
                            EditorWidgets::PropertyRow("Bounds");
                            if (jb.Valid) {
                                ImGui::TextColored(EditorTheme::TextSecondary, "[%.2f, %.2f, %.2f] .. [%.2f, %.2f, %.2f]",
                                                   jb.Min.x, jb.Min.y, jb.Min.z, jb.Max.x, jb.Max.y, jb.Max.z);
                            } else {
                                ImGui::TextDisabled("No weighted vertices");
                            }
                        }
                    }
                    EditorWidgets::EndPropertyGrid();
                }
            }
            EditorWidgets::EndComponentCard();
        }

        // Rig Stats & Health Card (cached per skeleton / mesh / joint bounds)
        size_t currentJointBoundsCount = 0;
        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<SkeletalMeshComponent>()) {
            const auto& skm = m_PreviewActor.GetComponent<SkeletalMeshComponent>();
            if (skm.Mesh) {
                currentJointBoundsCount = skm.Mesh->GetJointBounds().size();
            }
        }
        if (m_CachedRigHealthSkeleton != m_Skeleton.get() ||
            m_CachedRigHealthMeshPath != m_PreviewMeshPath ||
            m_CachedRigHealthJointBoundsCount != currentJointBoundsCount) {
            m_CachedRigHealth = ComputeRigHealthReport();
            m_CachedRigHealthSkeleton = m_Skeleton.get();
            m_CachedRigHealthMeshPath = m_PreviewMeshPath;
            m_CachedRigHealthJointBoundsCount = currentJointBoundsCount;
        }
        const RigHealthReport& health = m_CachedRigHealth;
        if (EditorWidgets::BeginComponentCardSvg("RigHealthCard", "Rig Stats & Health",
                                                 health.IsHealthy() ? EditorIconId::Info : EditorIconId::Warning, true)) {
            if (EditorWidgets::BeginPropertyGrid("##RigHealthGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Status");
                char warnCountBuf[32];
                std::snprintf(warnCountBuf, sizeof(warnCountBuf), "%zu warning(s)", health.Warnings.size());
                DrawStudioMetricPill(nullptr, health.IsHealthy() ? "Healthy" : warnCountBuf,
                                     health.IsHealthy() ? &EditorTheme::PlayGreen : &EditorTheme::WarningAmber);

                EditorWidgets::PropertyRow("Height");
                ImGui::TextColored(EditorTheme::TextSecondary, "%.2f m", health.CharacterHeightMeters);

                EditorWidgets::PropertyRow("Bones");
                if (health.HasMeshSkinningData) {
                    ImGui::TextColored(EditorTheme::TextSecondary, "%zu skinned  ·  %zu helper/IK",
                                       health.SkinnedBoneCount, health.HelperOrUnweightedBoneCount);
                } else {
                    ImGui::TextColored(EditorTheme::TextSecondary, "%zu main  ·  %zu helper/IK",
                                       health.SkinnedBoneCount, health.HelperOrUnweightedBoneCount);
                }
                EditorWidgets::EndPropertyGrid();
            }
            if (!health.Warnings.empty()) {
                ImGui::Spacing();
                ImGui::PushTextWrapPos(0.0f);
                for (const auto& w : health.Warnings) {
                    ImGui::TextColored(EditorTheme::WarningAmber, KITE_ICON_WARNING " %s", w.c_str());
                }
                ImGui::PopTextWrapPos();
            }
            EditorWidgets::EndComponentCard();
        }

        // SkeletalMesh & Material Slots Card
        if (EditorWidgets::BeginComponentCardSvg("MeshMaterialsCard", "Mesh & Materials", EditorIconId::Mesh, true)) {
            if (m_PreviewMeshPath.empty()) {
                ImGui::TextDisabled("No preview SkeletalMesh selected.");
            } else if (EditorWidgets::BeginPropertyGrid("##RigMeshMatGrid", 0.36f)) {
                EditorWidgets::PropertyRow("Geometry");
                ImGui::TextColored(EditorTheme::TextSecondary, "%s",
                                   PathToUtf8(PathFromUtf8(m_PreviewMeshDef.GeometryRef).filename()).c_str());

                for (size_t s = 0; s < m_PreviewMeshDef.MaterialSlots.size(); ++s) {
                    const auto& slot = m_PreviewMeshDef.MaterialSlots[s];
                    char rowLbl[48];
                    std::snprintf(rowLbl, sizeof(rowLbl), "Slot %zu (%s)", s, slot.Name.c_str());
                    EditorWidgets::PropertyRow(rowLbl);
                    const std::string matDisp = slot.DefaultMaterialRef.empty()
                        ? "<default>"
                        : StripAssetExtension(PathToUtf8(PathFromUtf8(slot.DefaultMaterialRef).filename()));
                    ImGui::TextColored(EditorTheme::TextSecondary, "%s", matDisp.c_str());
                }
                EditorWidgets::EndPropertyGrid();
            }
            EditorWidgets::EndComponentCard();
        }

        // Morph Targets Preview (cleanly collapsed when mesh has none)
        RenderRigMorphPreviewSection();

        // Socket Preview Card (with header enable toggle!)
        bool socketToggled = m_TestSocketEnabled;
        if (EditorWidgets::BeginComponentCardSvg("SocketPreviewCard", "Socket Preview", EditorIconId::Transform,
                                                 false, nullptr, &socketToggled)) {
            bool changed = (socketToggled != m_TestSocketEnabled);
            m_TestSocketEnabled = socketToggled;
            if (m_TestSocketBoneName.empty() && !bones.empty()) {
                m_TestSocketBoneName = !m_SelectedBoneName.empty() ? m_SelectedBoneName : bones.front().Name;
            }
            if (EditorWidgets::BeginPropertyGrid("##RigSocketGrid", 0.34f)) {
                EditorWidgets::PropertyRow("Target Bone");
                if (ImGui::BeginCombo("##RigSockBone", m_TestSocketBoneName.c_str())) {
                    for (const auto& b : bones) {
                        const bool sel = (b.Name == m_TestSocketBoneName);
                        if (ImGui::Selectable(b.Name.c_str(), sel)) {
                            m_TestSocketBoneName = b.Name;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                EditorWidgets::PropertyRow("Position");
                changed |= EditorWidgets::DrawVec3Control("##RigSockPos", glm::value_ptr(m_TestSocketOffset), 0.0f, 0.01f);
                EditorWidgets::PropertyRow("Rotation");
                changed |= EditorWidgets::DrawVec3Control("##RigSockRot", glm::value_ptr(m_TestSocketRotEuler), 0.0f, 0.5f);
                EditorWidgets::PropertyRow("Scale");
                changed |= EditorWidgets::DrawVec3Control("##RigSockScl", glm::value_ptr(m_TestSocketScale), 0.12f, 0.005f);
                EditorWidgets::EndPropertyGrid();
            }
            if (changed) {
                SyncPreviewSocketProp();
            }
            EditorWidgets::EndComponentCard();
        } else if (socketToggled != m_TestSocketEnabled) {
            m_TestSocketEnabled = socketToggled;
            SyncPreviewSocketProp();
        }

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
