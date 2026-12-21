#include "AnimationStudioInternal.hpp"
#include <algorithm>
#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string LowercaseCopy(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    bool MatchesSearch(const std::filesystem::path& path, const std::string& filterLower) {
        if (filterLower.empty()) return true;
        const std::string name = LowercaseCopy(StripAssetExtension(PathToUtf8(path.filename())));
        return name.find(filterLower) != std::string::npos;
    }

} // namespace

    void AnimationStudioPanel::ClearInPlacePreview() {
        m_InPlacePreviewClipPath.clear();
        m_InPlacePreviewClipName.clear();
        m_InPlacePreviewClipDef = {};
        m_InPlacePreviewClipRuntime.reset();
        m_InPlacePreviewProgram.reset();
        m_InPlacePreviewAnimator.reset();
    }

    bool AnimationStudioPanel::PreviewClipInPlace(const std::filesystem::path& clipPath, std::string* outError) {
        if (outError) outError->clear();
        if (clipPath.empty()) {
            ClearInPlacePreview();
            return true;
        }
        const std::filesystem::path resolved = clipPath.is_absolute() ? clipPath : FileSystem::ResolveAssetPath(clipPath);
        AnimationClipDefinition def;
        std::string err;
        if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(resolved), def, &err)) {
            if (outError) *outError = err;
            m_StatusBanner = err.empty() ? "Failed loading clip for preview" : err;
            m_StatusIsError = true;
            return false;
        }
        if (!m_Skeleton) {
            LoadRigFromReference(def.SkeletonRef, PathToUtf8(resolved));
        }
        if (!m_Skeleton) {
            if (outError) *outError = "No skeleton loaded for clip preview.";
            return false;
        }
        auto runtimeClip = BuildRuntimeClipFromDef(def, m_Skeleton);
        if (!runtimeClip) {
            if (outError) *outError = "Failed building runtime clip for preview.";
            return false;
        }
        std::shared_ptr<const CompiledControllerProgram> prog;
        std::shared_ptr<Animator> anim;
        BuildSingleClipPreviewProgramAndAnimator(
            def, m_Skeleton, m_SkeletonDef, m_SkeletonPath, runtimeClip, m_Looping, prog, anim);
        if (!anim) {
            if (outError) *outError = "Failed creating preview animator for clip.";
            return false;
        }

        m_InPlacePreviewClipPath = resolved;
        m_InPlacePreviewClipName = def.Name.empty() ? StripAssetExtension(PathToUtf8(resolved.filename())) : def.Name;
        m_InPlacePreviewClipDef = std::move(def);
        m_InPlacePreviewClipRuntime = std::move(runtimeClip);
        m_InPlacePreviewProgram = std::move(prog);
        m_InPlacePreviewAnimator = std::move(anim);
        m_PreviewTimeSeconds = 0.0f;
        m_Playing = true;

        if (m_PreviewScene && m_PreviewActor && m_PreviewActor.HasComponent<AnimatorComponent>()) {
            auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
            ac.AnimatorInstance = m_InPlacePreviewAnimator;
            ac.AnimatorInstance->Reset();
            ac.AnimatorInstance->Update(0.0f);
            ac.HasPresentationHistory = false;
            ++ac.ExecutedPoseEvalCount;
        }
        m_StatusBanner = "Previewing: " + m_InPlacePreviewClipName;
        m_StatusIsError = false;
        return true;
    }

    void AnimationStudioPanel::RenderAssetShelfPane(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        constexpr float kHeaderH = 34.0f;
        constexpr float kFooterH = 74.0f;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimCharacterAssetShelf", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(dl, panePos, ImVec2(panePos.x + width, panePos.y + height), kHeaderH);

        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const char* hdr = "Character Assets";
        const ImVec2 hSz = boldFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, hdr);
        dl->AddText(boldFont, fontSize, ImVec2(panePos.x + 10.0f, panePos.y + (kHeaderH - hSz.y) * 0.5f),
                    EditorTheme::ToU32(EditorTheme::TextPrimary), hdr);

        ImGui::SetCursorPos(ImVec2(width - 30.0f, (kHeaderH - 22.0f) * 0.5f));
        if (EditorWidgets::HudIconButton("##ShelfRefreshBtn", KITE_ICON_REFRESH, false,
                                         "Rescan compatible rig assets", {}, ImVec2(22.0f, 22.0f))) {
            RefreshCompatibleAssets();
        }

        // Search box
        ImGui::SetCursorPos(ImVec2(8.0f, kHeaderH + 8.0f));
        EditorWidgets::SearchInput("##AnimShelfSearch", m_AssetShelfSearchBuf, sizeof(m_AssetShelfSearchBuf),
                                   "Filter assets...", std::max(64.0f, width - 16.0f));
        const std::string filterLower = LowercaseCopy(m_AssetShelfSearchBuf);

        // Scrollable asset groups
        const float scrollTop = kHeaderH + 38.0f;
        const float scrollH = std::max(40.0f, height - scrollTop - kFooterH - 6.0f);
        ImGui::SetCursorPos(ImVec2(6.0f, scrollTop));
        ImGui::BeginChild("##AnimShelfScroll", ImVec2(std::max(48.0f, width - 12.0f), scrollH), false);

        if (!m_Skeleton) {
            ImGui::Spacing();
            ImGui::TextWrapped("Open a Skeleton or SkeletalMesh to browse compatible assets.");
        } else {
            // --- Meshes ---
            if (ImGui::CollapsingHeader(("Meshes (" + std::to_string(m_CompatibleMeshPaths.size()) + ")").c_str(),
                                        ImGuiTreeNodeFlags_DefaultOpen)) {
                if (m_CompatibleMeshPaths.empty()) {
                    ImGui::TextDisabled("  (none found)");
                }
                for (const auto& p : m_CompatibleMeshPaths) {
                    if (!MatchesSearch(p, filterLower)) continue;
                    const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                    const bool active = PathsReferToSameFile(p, m_PreviewMeshPath);
                    if (ImGui::Selectable((std::string(KITE_ICON_BOX " ") + label + "##mesh_" + label).c_str(), active)) {
                        SetPreviewMeshPath(p);
                    }
                }
            }

            // --- Clips ---
            {
                const std::string hdrLabel = "Clips (" + std::to_string(m_CompatibleClipPaths.size()) + ")###ShelfClips";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewClipShelf")) {
                    ClearInPlacePreview();
                    NewClipDocument("NewClip");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animation Clip");
                if (open) {
                    if (m_CompatibleClipPaths.empty()) {
                        ImGui::TextDisabled("  (no clips)");
                    }
                    for (const auto& p : m_CompatibleClipPaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const bool isPreviewed = PathsReferToSameFile(p, m_InPlacePreviewClipPath);
                        const bool isEditing = m_HasExplicitClipDoc && !m_ClipDoc.GetFilePath().empty() &&
                                               PathsReferToSameFile(p, PathFromUtf8(m_ClipDoc.GetFilePath()));
                        const std::string itemLbl = (isPreviewed ? (std::string(KITE_ICON_PLAY " ") + label) : (std::string(KITE_ICON_FILM " ") + label))
                                                    + "##clip_" + PathToUtf8(p);
                        if (ImGui::Selectable(itemLbl.c_str(), isEditing || isPreviewed, ImGuiSelectableFlags_AllowDoubleClick)) {
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                ClearInPlacePreview();
                                OpenAsset(p);
                            } else {
                                PreviewClipInPlace(p);
                            }
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                            ImGui::SetTooltip("%s\nClick: Preview  |  Double-click: Edit  |  Drag to Animator", label.c_str());
                        }
                        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                            const std::string payloadPath = PathToUtf8(p);
                            ImGui::SetDragDropPayload("ANIM_SHELF_CLIP_PATH", payloadPath.c_str(), payloadPath.size() + 1);
                            ImGui::TextUnformatted(label.c_str());
                            ImGui::EndDragDropSource();
                        }
                    }
                }
            }

            // --- Montages ---
            {
                const std::string hdrLabel = "Montages (" + std::to_string(m_CompatibleMontagePaths.size()) + ")###ShelfMontages";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewMontageShelf")) {
                    ClearInPlacePreview();
                    NewMontageDocument("NewMontage");
                    SetMode(AnimationStudioMode::Montage);
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animation Montage");
                if (open) {
                    if (m_CompatibleMontagePaths.empty()) {
                        ImGui::TextDisabled("  (no montages)");
                    }
                    for (const auto& p : m_CompatibleMontagePaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const bool active = m_HasExplicitMontageDoc && PathsReferToSameFile(p, m_MontagePath);
                        if (ImGui::Selectable((std::string(KITE_ICON_LIST " ") + label + "##mnt_" + PathToUtf8(p)).c_str(), active)) {
                            ClearInPlacePreview();
                            OpenAsset(p);
                        }
                    }
                }
            }

            // --- Controllers ---
            {
                const std::string hdrLabel = "Controllers (" + std::to_string(m_CompatibleControllerPaths.size()) + ")###ShelfCtrls";
                const bool open = ImGui::CollapsingHeader(hdrLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
                ImGui::SameLine(std::max(90.0f, ImGui::GetContentRegionMax().x - 22.0f));
                if (ImGui::SmallButton("+##NewCtrlShelf")) {
                    ClearInPlacePreview();
                    NewControllerDocument("NewController");
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("New Animator Controller");
                if (open) {
                    if (m_CompatibleControllerPaths.empty()) {
                        ImGui::TextDisabled("  (no controllers)");
                    }
                    for (const auto& p : m_CompatibleControllerPaths) {
                        if (!MatchesSearch(p, filterLower)) continue;
                        const std::string label = StripAssetExtension(PathToUtf8(p.filename()));
                        const bool active = m_HasExplicitControllerDoc && !m_ControllerDoc.GetFilePath().empty() &&
                                            PathsReferToSameFile(p, PathFromUtf8(m_ControllerDoc.GetFilePath()));
                        if (ImGui::Selectable((std::string(KITE_ICON_ACTIVITY " ") + label + "##ctrl_" + PathToUtf8(p)).c_str(), active)) {
                            ClearInPlacePreview();
                            OpenAsset(p);
                        }
                    }
                }
            }
        }

        ImGui::EndChild();

        // Bottom pinned Related Tools footer
        const float footerY = height - kFooterH;
        dl->AddLine(ImVec2(panePos.x + 1.0f, panePos.y + footerY),
                    ImVec2(panePos.x + width - 1.0f, panePos.y + footerY),
                    EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);
        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 6.0f));
        ImGui::TextColored(EditorTheme::TextMuted, "Related Tools");

        const float btnW = std::max(48.0f, width - 20.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
        ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);

        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 24.0f));
        if (ImGui::Button("Control Rig Studio", ImVec2(btnW, 21.0f))) {
            if (m_OnOpenControlRig) m_OnOpenControlRig(m_SkeletonPath);
        }
        ImGui::SetCursorPos(ImVec2(10.0f, footerY + 48.0f));
        if (ImGui::Button("Retarget Tool", ImVec2(btnW, 21.0f))) {
            if (m_OnOpenRetarget) m_OnOpenRetarget(m_SkeletonPath);
        }

        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
