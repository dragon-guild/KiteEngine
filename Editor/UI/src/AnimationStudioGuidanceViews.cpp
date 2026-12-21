#include "AnimationStudioInternal.hpp"
#include <ImGuizmo.h>
#include <algorithm>
#include <cctype>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string LowerName(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

} // namespace

    bool AnimationStudioPanel::IsMainAnatomicalBone(std::string_view boneName) {
        const std::string low = LowerName(boneName);
        if (low.empty()) return false;
        if (low.rfind("ik_", 0) == 0 || low.rfind("vb_", 0) == 0 || low.find("_ik") != std::string::npos ||
            low.rfind("fbx_node", 0) == 0 || low.rfind("skm_", 0) == 0 ||
            low == "interaction" || low == "center_of_mass") {
            return false;
        }
        if (low.find("twist") != std::string::npos || low.find("corrective") != std::string::npos ||
            low.find("helper") != std::string::npos || low.find("_bicep") != std::string::npos ||
            low.find("_tricep") != std::string::npos || low.find("_pec") != std::string::npos ||
            low.find("_lat") != std::string::npos || low.find("_out") != std::string::npos) {
            return false;
        }
        return true;
    }

    void AnimationStudioPanel::SetStudioFKBoneOverride(const std::string& boneName,
                                                       const glm::vec3& transDelta,
                                                       const glm::quat& rotDelta,
                                                       bool hasTrans,
                                                       bool hasRot) {
        if (boneName.empty()) return;
        if (!hasTrans && !hasRot) {
            m_StudioFKBoneOverrides.erase(boneName);
            return;
        }
        StudioFKOverride ov;
        ov.TranslationDelta = transDelta;
        ov.RotationDelta = glm::normalize(rotDelta);
        ov.HasTranslation = hasTrans;
        ov.HasRotation = hasRot;
        m_StudioFKBoneOverrides[boneName] = ov;
    }

    void AnimationStudioPanel::ResetStudioBoneOverride(const std::string& boneName) {
        if (boneName.empty()) return;
        m_StudioFKBoneOverrides.erase(boneName);
    }

    void AnimationStudioPanel::ResetAllStudioBoneOverrides() {
        m_StudioFKBoneOverrides.clear();
        m_StudioFKDragging = false;
        m_StudioFKDragBone.clear();
    }

    bool AnimationStudioPanel::KeySelectedBoneAtCurrentTime(bool autoKey, std::string* outError) {
        if (outError) outError->clear();
        if (!m_Skeleton || m_SelectedBoneName.empty()) {
            if (outError) *outError = "Select a bone to insert a keyframe.";
            return false;
        }
        const int boneIdx = m_Skeleton->FindBoneIndex(m_SelectedBoneName);
        if (boneIdx < 0) {
            if (outError) *outError = "Selected bone not found on skeleton.";
            return false;
        }
        if (!m_HasExplicitClipDoc) {
            NewClipDocument("NewClip");
        }

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (!GetPreviewPose(pose) || pose.Transforms.size() != m_Skeleton->GetBoneCount()) {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        BoneTransform targetXf = pose.Transforms[static_cast<size_t>(boneIdx)];
        const auto ovIt = m_StudioFKBoneOverrides.find(m_SelectedBoneName);
        if (ovIt != m_StudioFKBoneOverrides.end()) {
            if (ovIt->second.HasTranslation) targetXf.Translation += ovIt->second.TranslationDelta;
            if (ovIt->second.HasRotation) targetXf.Rotation = glm::normalize(ovIt->second.RotationDelta * targetXf.Rotation);
        }

        const float t = SnapTimeIfEnabled(m_PreviewTimeSeconds);
        bool ok = true;
        if (m_StudioFKGizmoOp == 0 || !autoKey) {
            ok &= InsertPositionKey(m_SelectedBoneName, t, targetXf.Translation, outError);
        }
        if (m_StudioFKGizmoOp == 1 || !autoKey) {
            ok &= InsertRotationKey(m_SelectedBoneName, t, targetXf.Rotation, outError);
        }
        if (ok) {
            m_StudioFKBoneOverrides.erase(m_SelectedBoneName);
            m_ClipPreviewRev = 0;
            UpdateClipPreviewPose(t);
            m_StatusBanner = "Keyed bone: " + m_SelectedBoneName;
            m_StatusIsError = false;
        }
        return ok;
    }

    void AnimationStudioPanel::DrawStudioFKBoneImGuizmo(ImDrawList* dl,
                                                        const ImVec2& imgMin,
                                                        const ImVec2& imgMax,
                                                        const PerspectiveCamera& cam,
                                                        bool& inOutHudHovered) {
        if (m_Mode != AnimationStudioMode::Rig && m_Mode != AnimationStudioMode::Clip) {
            m_StudioFKDragging = false;
            return;
        }
        if (!m_StudioFKGizmoEnabled || !dl || !m_Skeleton || m_SelectedBoneName.empty()) {
            m_StudioFKDragging = false;
            return;
        }
        if (m_Mode == AnimationStudioMode::Clip && !m_HasExplicitClipDoc) {
            m_StudioFKDragging = false;
            return;
        }
        const int boneIdx = m_Skeleton->FindBoneIndex(m_SelectedBoneName);
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= m_Skeleton->GetBoneCount()) {
            m_StudioFKDragging = false;
            return;
        }

        AnimationPose basePose(m_Skeleton->GetBoneCount());
        if (!GetPreviewPose(basePose) || basePose.Transforms.size() != m_Skeleton->GetBoneCount()) {
            basePose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        AnimationPose posed = basePose;
        for (const auto& [name, ov] : m_StudioFKBoneOverrides) {
            const int idx = m_Skeleton->FindBoneIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= posed.Transforms.size()) continue;
            if (ov.HasTranslation) posed.Transforms[static_cast<size_t>(idx)].Translation += ov.TranslationDelta;
            if (ov.HasRotation) {
                posed.Transforms[static_cast<size_t>(idx)].Rotation =
                    glm::normalize(ov.RotationDelta * posed.Transforms[static_cast<size_t>(idx)].Rotation);
            }
        }
        std::vector<glm::mat4> globals;
        if (!posed.ComputeGlobalMatrices(*m_Skeleton, globals) || static_cast<size_t>(boneIdx) >= globals.size()) {
            return;
        }

        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const auto* bone = m_Skeleton->GetBone(boneIdx);
        const glm::mat4 parentWorld = (bone && bone->ParentID >= 0 && static_cast<size_t>(bone->ParentID) < globals.size())
            ? (actorWorld * globals[static_cast<size_t>(bone->ParentID)])
            : actorWorld;

        glm::mat4 editMat = actorWorld * globals[static_cast<size_t>(boneIdx)];
        const glm::mat4 view = cam.GetViewMatrix();
        const glm::mat4 proj = cam.GetProjectionMatrix();

        ImGuizmo::SetDrawlist(dl);
        ImGuizmo::SetRect(imgMin.x, imgMin.y,
                          std::max(1.0f, imgMax.x - imgMin.x),
                          std::max(1.0f, imgMax.y - imgMin.y));
        const ImGuizmo::OPERATION op = (m_StudioFKGizmoOp == 0) ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
        const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                                  op, ImGuizmo::LOCAL, glm::value_ptr(editMat));
        const bool usingGizmo = ImGuizmo::IsUsing();
        if (usingGizmo || ImGuizmo::IsOver()) {
            inOutHudHovered = true;
        }

        if (changed) {
            const glm::mat4 newLocalMat = glm::inverse(parentWorld) * editMat;
            BoneTransform newLocal;
            newLocal.Translation = glm::vec3(newLocalMat[3]);
            const glm::vec3 sx(newLocalMat[0]), sy(newLocalMat[1]), sz(newLocalMat[2]);
            newLocal.Scale = glm::vec3(glm::length(sx), glm::length(sy), glm::length(sz));
            glm::mat3 rotM(1.0f);
            if (newLocal.Scale.x > 1e-6f) rotM[0] = sx / newLocal.Scale.x;
            if (newLocal.Scale.y > 1e-6f) rotM[1] = sy / newLocal.Scale.y;
            if (newLocal.Scale.z > 1e-6f) rotM[2] = sz / newLocal.Scale.z;
            newLocal.Rotation = glm::normalize(glm::quat_cast(rotM));

            const BoneTransform& baseLocal = basePose.Transforms[static_cast<size_t>(boneIdx)];
            StudioFKOverride ov = m_StudioFKBoneOverrides[m_SelectedBoneName];
            if (m_StudioFKGizmoOp == 0) {
                ov.TranslationDelta = newLocal.Translation - baseLocal.Translation;
                ov.HasTranslation = (glm::length(ov.TranslationDelta) > 1e-5f);
            } else {
                ov.RotationDelta = glm::normalize(newLocal.Rotation * glm::inverse(glm::normalize(baseLocal.Rotation)));
                ov.HasRotation = (std::abs(ov.RotationDelta.w) < 0.99999f);
            }
            SetStudioFKBoneOverride(m_SelectedBoneName, ov.TranslationDelta, ov.RotationDelta, ov.HasTranslation, ov.HasRotation);
            m_StudioFKDragging = true;
            m_StudioFKDragBone = m_SelectedBoneName;
            m_StudioFKLastLocal = newLocal;
        } else if (m_StudioFKDragging && !usingGizmo) {
            m_StudioFKDragging = false;
            if (m_Mode == AnimationStudioMode::Clip && m_StudioFKAutoKey && !m_StudioFKDragBone.empty()) {
                KeySelectedBoneAtCurrentTime(true);
            }
            m_StudioFKDragBone.clear();
        }
    }

    void AnimationStudioPanel::RenderAnimationsEmptyState(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimEmptyStartCard", ImVec2(width, height), false);
        DrawStudioPaneShell(ImGui::GetWindowDrawList(), panePos, ImVec2(panePos.x + width, panePos.y + height), 0.0f);

        const float cardW = std::min(520.0f, std::max(280.0f, width - 48.0f));
        const float startX = std::max(24.0f, (width - cardW) * 0.5f);
        const float startY = std::max(28.0f, height * 0.14f);

        ImGui::SetCursorPos(ImVec2(startX, startY));
        ImGui::BeginGroup();
        EditorWidgets::DrawEmptyState(
            EditorIconId::Animation,
            "No Animation Open",
            "Pick an existing Clip or Montage below, or create a new animation for this skeleton.");
        ImGui::Spacing();

        ImGui::SetCursorPosX(startX + (cardW - 316.0f) * 0.5f);
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS "  New Animation Clip", EditorTheme::AccentPrimary, ImVec2(154.0f, 30.0f))) {
            ClearInPlacePreview();
            NewClipDocument("NewClip");
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (ImGui::Button(KITE_ICON_PLUS "  New Montage", ImVec2(154.0f, 30.0f))) {
            ClearInPlacePreview();
            NewMontageDocument("NewMontage");
            SetMode(AnimationStudioMode::Montage);
        }

        if (!m_CompatibleClipPaths.empty() || !m_CompatibleMontagePaths.empty()) {
            ImGui::Spacing();
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextSecondary, "Compatible Assets on this Skeleton");
            ImGui::Separator();
            const size_t maxShow = 6;
            size_t shown = 0;
            for (const auto& p : m_CompatibleClipPaths) {
                if (shown++ >= maxShow) break;
                const std::string lbl = std::string(KITE_ICON_FILM "  ") + StripAssetExtension(PathToUtf8(p.filename())) + "  [Clip]";
                if (ImGui::Selectable(lbl.c_str(), false, 0, ImVec2(cardW, 24.0f))) {
                    ClearInPlacePreview();
                    OpenAsset(p);
                }
            }
            for (const auto& p : m_CompatibleMontagePaths) {
                if (shown++ >= maxShow + 3) break;
                const std::string lbl = std::string(KITE_ICON_LIST "  ") + StripAssetExtension(PathToUtf8(p.filename())) + "  [Montage]";
                if (ImGui::Selectable(lbl.c_str(), false, 0, ImVec2(cardW, 24.0f))) {
                    ClearInPlacePreview();
                    OpenAsset(p);
                }
            }
        }
        ImGui::EndGroup();

        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
