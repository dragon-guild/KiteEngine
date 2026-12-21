#include "AnimationStudioInternal.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string LowerName(std::string_view sv) {
        std::string out(sv);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    void DrawStartCardHeader(EditorIconId iconId, const char* title, const char* subtitle, float cardW) {
        const float iconSize = 32.0f;
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
        const float titleSize = ImGui::GetFontSize() * 1.12f;
        const float subSize = smallFont ? (ImGui::GetFontSize() * 0.90f) : ImGui::GetFontSize();
        const float wrapW = std::max(120.0f, cardW - 12.0f);

        const ImVec2 titleSz = (title && *title)
            ? (boldFont ? boldFont->CalcTextSizeA(titleSize, FLT_MAX, -1.0f, title) : ImGui::CalcTextSize(title))
            : ImVec2(0.0f, 0.0f);
        const ImVec2 subSz = (subtitle && *subtitle)
            ? (smallFont ? smallFont->CalcTextSizeA(subSize, wrapW, wrapW, subtitle) : ImGui::CalcTextSize(subtitle))
            : ImVec2(0.0f, 0.0f);

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float centerX = start.x + cardW * 0.5f;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        EditorIconAtlas::Get().DrawCentered(
            dl,
            ImVec2(centerX, start.y + iconSize * 0.5f),
            iconSize,
            iconId,
            EditorTheme::ToU32(EditorTheme::AccentPrimary));

        float curY = start.y + iconSize + 10.0f;
        if (title && *title) {
            dl->AddText(boldFont, titleSize, ImVec2(centerX - titleSz.x * 0.5f, curY),
                        EditorTheme::ToU32(EditorTheme::TextPrimary), title);
            curY += titleSz.y + 6.0f;
        }
        if (subtitle && *subtitle) {
            dl->AddText(smallFont, subSize, ImVec2(centerX - subSz.x * 0.5f, curY),
                        EditorTheme::ToU32(EditorTheme::TextSecondary), subtitle, nullptr, wrapW);
            curY += subSz.y;
        }

        const float headerH = std::max(iconSize, curY - start.y) + 8.0f;
        ImGui::Dummy(ImVec2(cardW, headerH));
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

    void AnimationStudioPanel::ApplyStudioFKBoneOverridesFromBasePose() {
        if (m_Mode != AnimationStudioMode::Rig && m_Mode != AnimationStudioMode::Clip) return;
        if (!m_Skeleton || !m_PreviewScene || !m_PreviewActor || !m_PreviewActor.HasComponent<AnimatorComponent>()) return;

        auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
        if (!m_HasStudioFKBasePose || m_StudioFKBasePose.Transforms.size() != m_Skeleton->GetBoneCount()) {
            if (ac.AnimatorInstance && ac.AnimatorInstance->GetStateMachine()) {
                m_StudioFKBasePose = ac.AnimatorInstance->GetCurrentPose();
            }
            if (m_StudioFKBasePose.Transforms.size() != m_Skeleton->GetBoneCount()) {
                m_StudioFKBasePose.InitFromSkeletonBindPose(*m_Skeleton);
            }
            m_HasStudioFKBasePose = true;
        }

        if (m_StudioFKBoneOverrides.empty()) {
            if (m_Mode == AnimationStudioMode::Rig && !m_InPlacePreviewAnimator) {
                ac.AnimatorInstance.reset();
                ac.HasPresentationHistory = false;
                ++ac.ExecutedPoseEvalCount;
                SyncPreviewSocketProp();
            } else if (ac.AnimatorInstance) {
                const AnimationPose cleanBase = m_StudioFKBasePose;
                ac.AnimatorInstance->ApplyPostEvaluationModifier(
                    [&](AnimationPose& pose, const Skeleton&, const std::vector<size_t>&) {
                        pose = cleanBase;
                        return true;
                    });
                ac.HasPresentationHistory = false;
                ++ac.ExecutedPoseEvalCount;
                SyncPreviewSocketProp();
            }
            return;
        }

        if (!ac.AnimatorInstance) {
            if (!m_StudioFKBindAnimator || m_StudioFKBindAnimator->GetSkeleton() != m_Skeleton) {
                m_StudioFKBindAnimator = std::make_shared<Animator>(m_Skeleton);
            }
            ac.AnimatorInstance = m_StudioFKBindAnimator;
        }

        ac.AnimatorInstance->ApplyPostEvaluationModifier(
            [&](AnimationPose& pose, const Skeleton& skel, const std::vector<size_t>&) {
                pose = m_StudioFKBasePose;
                for (const auto& [name, ov] : m_StudioFKBoneOverrides) {
                    const int idx = skel.FindBoneIndex(name);
                    if (idx < 0 || static_cast<size_t>(idx) >= pose.Transforms.size()) continue;
                    if (ov.HasTranslation) {
                        pose.Transforms[static_cast<size_t>(idx)].Translation += ov.TranslationDelta;
                    }
                    if (ov.HasRotation) {
                        pose.Transforms[static_cast<size_t>(idx)].Rotation =
                            glm::normalize(ov.RotationDelta * pose.Transforms[static_cast<size_t>(idx)].Rotation);
                    }
                }
                return true;
            });
        ac.HasPresentationHistory = false;
        ++ac.ExecutedPoseEvalCount;
        SyncPreviewSocketProp();
    }

    void AnimationStudioPanel::ApplyStudioFKBoneOverridesToActor() {
        if (m_Mode != AnimationStudioMode::Rig && m_Mode != AnimationStudioMode::Clip) return;
        if (!m_Skeleton || !m_PreviewScene || !m_PreviewActor || !m_PreviewActor.HasComponent<AnimatorComponent>()) return;

        auto& ac = m_PreviewActor.GetComponent<AnimatorComponent>();
        if (ac.AnimatorInstance && ac.AnimatorInstance->GetStateMachine()) {
            m_StudioFKBasePose = ac.AnimatorInstance->GetCurrentPose();
            if (m_StudioFKBasePose.Transforms.size() != m_Skeleton->GetBoneCount()) {
                m_StudioFKBasePose.InitFromSkeletonBindPose(*m_Skeleton);
            }
        } else {
            m_StudioFKBasePose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        m_HasStudioFKBasePose = true;

        if (m_StudioFKBoneOverrides.empty()) return;
        ApplyStudioFKBoneOverridesFromBasePose();
    }

    void AnimationStudioPanel::SetStudioFKBoneOverride(const std::string& boneName,
                                                       const glm::vec3& transDelta,
                                                       const glm::quat& rotDelta,
                                                       bool hasTrans,
                                                       bool hasRot) {
        if (boneName.empty()) return;
        if (!hasTrans && !hasRot) {
            m_StudioFKBoneOverrides.erase(boneName);
        } else {
            StudioFKOverride ov;
            ov.TranslationDelta = transDelta;
            ov.RotationDelta = glm::normalize(rotDelta);
            ov.HasTranslation = hasTrans;
            ov.HasRotation = hasRot;
            m_StudioFKBoneOverrides[boneName] = ov;
        }
        ApplyStudioFKBoneOverridesFromBasePose();
    }

    void AnimationStudioPanel::ResetStudioBoneOverride(const std::string& boneName) {
        if (boneName.empty()) return;
        m_StudioFKBoneOverrides.erase(boneName);
        ApplyStudioFKBoneOverridesFromBasePose();
    }

    void AnimationStudioPanel::ResetAllStudioBoneOverrides() {
        m_StudioFKBoneOverrides.clear();
        m_StudioFKDragging = false;
        m_StudioFKDragBone.clear();
        ApplyStudioFKBoneOverridesFromBasePose();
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
        if (m_HasStudioFKBasePose && m_StudioFKBasePose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_StudioFKBasePose;
        } else if (!GetPreviewPose(pose) || pose.Transforms.size() != m_Skeleton->GetBoneCount()) {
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
        if (m_HasStudioFKBasePose && m_StudioFKBasePose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            basePose = m_StudioFKBasePose;
        } else if (!GetPreviewPose(basePose) || basePose.Transforms.size() != m_Skeleton->GetBoneCount()) {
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

        // Pass a unit-scale orthonormal pose to StudioTransformGizmo so CM-scaled rigs (e.g. 0.01) stay crisp.
        const glm::mat4 worldMat = actorWorld * globals[static_cast<size_t>(boneIdx)];
        const glm::vec3 worldPos(worldMat[3]);
        const float wsx = std::max(1e-6f, glm::length(glm::vec3(worldMat[0])));
        const float wsy = std::max(1e-6f, glm::length(glm::vec3(worldMat[1])));
        const float wsz = std::max(1e-6f, glm::length(glm::vec3(worldMat[2])));
        glm::mat3 worldRotM(1.0f);
        worldRotM[0] = glm::vec3(worldMat[0]) / wsx;
        worldRotM[1] = glm::vec3(worldMat[1]) / wsy;
        worldRotM[2] = glm::vec3(worldMat[2]) / wsz;
        const glm::quat worldRot = glm::normalize(glm::quat_cast(worldRotM));

        StudioGizmoParams gizmoParams;
        gizmoParams.Operation = (m_StudioFKGizmoOp == 0) ? StudioGizmoOp::Translate : StudioGizmoOp::Rotate;
        gizmoParams.Space = m_StudioFKGizmoSpace;
        gizmoParams.SnapEnabled = m_StudioFKSnapEnabled;
        gizmoParams.TranslateSnapStep = m_StudioFKTranslateSnapMeters;
        gizmoParams.RotateSnapDegrees = m_StudioFKRotateSnapDeg;
        gizmoParams.ScreenRadiusPx = 76.0f;
        gizmoParams.AllowInput = !inOutHudHovered;

        const StudioGizmoResult res = ManipulateStudioTransformGizmo(
            dl, imgMin, imgMax, cam, worldPos, worldRot, gizmoParams, m_StudioFKGizmoState);
        if (res.Hovered || res.Using) {
            inOutHudHovered = true;
        }

        if (res.Changed) {
            const glm::mat3 newRotM = glm::mat3_cast(glm::normalize(res.NewWorldRot));
            glm::mat4 newWorldMat(1.0f);
            newWorldMat[0] = glm::vec4(newRotM[0] * wsx, 0.0f);
            newWorldMat[1] = glm::vec4(newRotM[1] * wsy, 0.0f);
            newWorldMat[2] = glm::vec4(newRotM[2] * wsz, 0.0f);
            newWorldMat[3] = glm::vec4(res.NewWorldPos, 1.0f);

            const glm::mat4 newLocalMat = glm::inverse(parentWorld) * newWorldMat;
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
        } else if (m_StudioFKDragging && !res.Using) {
            m_StudioFKDragging = false;
            if (m_Mode == AnimationStudioMode::Clip && m_StudioFKAutoKey && !m_StudioFKDragBone.empty()) {
                KeySelectedBoneAtCurrentTime(true);
            }
            m_StudioFKDragBone.clear();
        }
    }

    void AnimationStudioPanel::DrawStudioGizmoMiniHud(const ImVec2& imgMin,
                                                      const ImVec2& imgSize,
                                                      float leftPillRightX,
                                                      float rightPillLeftX,
                                                      bool& inOutHudHovered) {
        if (!m_Skeleton) return;
        if (m_Mode != AnimationStudioMode::Rig &&
            !(m_Mode == AnimationStudioMode::Clip && m_HasExplicitClipDoc)) {
            return;
        }
        if (imgSize.x < 260.0f || imgSize.y < 140.0f) return;

        const bool isMove = (m_StudioFKGizmoOp == 0);
        const bool isLocal = (m_StudioFKGizmoSpace == StudioGizmoSpace::Local);
        char snapStepBuf[24];
        if (isMove) {
            std::snprintf(snapStepBuf, sizeof(snapStepBuf), "%.2fm", m_StudioFKTranslateSnapMeters);
        } else {
            std::snprintf(snapStepBuf, sizeof(snapStepBuf), "%.0f deg", m_StudioFKRotateSnapDeg);
        }

        constexpr float kEstimatedPillW = 248.0f;
        const bool fitsTopRow = (rightPillLeftX - leftPillRightX) >= (kEstimatedPillW + 16.0f);
        const ImVec2 pillPos = fitsTopRow
            ? ImVec2(leftPillRightX + 8.0f, imgMin.y + 10.0f)
            : ImVec2(imgMin.x + 10.0f, imgMin.y + 44.0f);

        ImGui::SetCursorScreenPos(pillPos);
        ImDrawListSplitter miniSplit;
        EditorWidgets::BeginFloatingHudPill(miniSplit, ImVec2(4.0f, 3.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));

        if (EditorWidgets::HudIconButton("##GizmoHudMove", KITE_ICON_MOVE, isMove,
                                         "Move Bone (W)", {}, ImVec2(26.0f, 22.0f))) {
            m_StudioFKGizmoOp = 0;
        }
        inOutHudHovered |= ImGui::IsItemHovered();

        ImGui::SameLine();
        if (EditorWidgets::HudIconButton("##GizmoHudRotate", KITE_ICON_ROTATE, !isMove,
                                         "Rotate Bone (E)", {}, ImVec2(26.0f, 22.0f))) {
            m_StudioFKGizmoOp = 1;
        }
        inOutHudHovered |= ImGui::IsItemHovered();

        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3.0f);
        EditorWidgets::ToolbarSeparator(16.0f);
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);

        const char* spaceLbl = isLocal ? (KITE_ICON_AXIS_3D " Local") : (KITE_ICON_GLOBE " World");
        if (EditorWidgets::SegmentedTextButton("##GizmoHudSpace", nullptr, spaceLbl, false,
                                               "Toggle Coordinate Space: Local / World (Q)", 64.0f, false, false)) {
            m_StudioFKGizmoSpace = isLocal ? StudioGizmoSpace::World : StudioGizmoSpace::Local;
        }
        inOutHudHovered |= ImGui::IsItemHovered();

        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3.0f);
        EditorWidgets::ToolbarSeparator(16.0f);
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);

        if (EditorWidgets::HudIconButton("##GizmoHudSnap", KITE_ICON_MAGNET, m_StudioFKSnapEnabled,
                                         "Toggle Transform Snap", {}, ImVec2(24.0f, 22.0f))) {
            m_StudioFKSnapEnabled = !m_StudioFKSnapEnabled;
        }
        inOutHudHovered |= ImGui::IsItemHovered();

        ImGui::SameLine();
        if (EditorWidgets::SegmentedTextButton("##GizmoHudSnapStep", nullptr, snapStepBuf, m_StudioFKSnapEnabled,
                                               isMove ? "Cycle Move Snap (0.01 / 0.05 / 0.10m)"
                                                      : "Cycle Rotate Snap (5 / 15 / 45 deg)",
                                               52.0f, false, false)) {
            if (isMove) {
                if (m_StudioFKTranslateSnapMeters < 0.03f) m_StudioFKTranslateSnapMeters = 0.05f;
                else if (m_StudioFKTranslateSnapMeters < 0.08f) m_StudioFKTranslateSnapMeters = 0.10f;
                else m_StudioFKTranslateSnapMeters = 0.01f;
            } else {
                if (m_StudioFKRotateSnapDeg < 10.0f) m_StudioFKRotateSnapDeg = 15.0f;
                else if (m_StudioFKRotateSnapDeg < 30.0f) m_StudioFKRotateSnapDeg = 45.0f;
                else m_StudioFKRotateSnapDeg = 5.0f;
            }
        }
        inOutHudHovered |= ImGui::IsItemHovered();

        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3.0f);
        EditorWidgets::ToolbarSeparator(16.0f);
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);

        const bool hasOverrides = HasAnyStudioFKBoneOverrides();
        ImGui::BeginDisabled(!hasOverrides);
        if (EditorWidgets::HudIconButton("##GizmoHudReset", KITE_ICON_ROTATE_CCW, false,
                                         "Reset All Test Pose Overrides", {}, ImVec2(24.0f, 22.0f))) {
            ResetAllStudioBoneOverrides();
        }
        inOutHudHovered |= ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
        ImGui::EndDisabled();

        ImGui::PopStyleVar();
        EditorWidgets::EndFloatingHudPill(miniSplit, ImVec2(4.0f, 3.0f), 6.0f);
    }

    void AnimationStudioPanel::RenderAnimationsEmptyState(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimEmptyStartCard", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* outerDl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(outerDl, panePos, ImVec2(panePos.x + width, panePos.y + height), 0.0f);

        const float cardW = std::clamp(width - 64.0f, 320.0f, 560.0f);
        const float cardH = std::min(std::max(160.0f, height - 48.0f), 420.0f);
        const float cardX = std::max(16.0f, (width - cardW) * 0.5f);
        const float cardY = std::max(24.0f, (height - cardH) * 0.36f);
        const ImVec2 cardMin(panePos.x + cardX, panePos.y + cardY);
        const ImVec2 cardMax(cardMin.x + cardW, cardMin.y + cardH);

        outerDl->AddRectFilled(cardMin, cardMax, EditorTheme::ToU32(EditorTheme::BgElevated), 8.0f);
        outerDl->AddRect(cardMin, cardMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), 8.0f, 0, 1.0f);

        const float pad = 20.0f;
        const float innerW = std::max(120.0f, cardW - pad * 2.0f);
        const float innerH = std::max(80.0f, cardH - pad * 2.0f);
        ImGui::SetCursorPos(ImVec2(cardX + pad, cardY + pad));
        ImGui::BeginChild("##AnimStartCardInner", ImVec2(innerW, innerH), false);

        DrawStartCardHeader(
            EditorIconId::Animation,
            "No Animation Open",
            "Pick an existing Clip or Montage below, or create a new animation for this skeleton.",
            innerW);
        ImGui::Spacing();

        const float gap = 8.0f;
        const float idealW1 = 172.0f;
        const float idealW2 = 148.0f;
        const float btnScale = (idealW1 + gap + idealW2 > innerW)
            ? std::max(0.5f, (innerW - gap) / (idealW1 + idealW2))
            : 1.0f;
        const float btnW1 = std::floor(idealW1 * btnScale);
        const float btnW2 = std::floor(idealW2 * btnScale);
        const float btnRowW = btnW1 + gap + btnW2;
        ImGui::SetCursorPosX(std::max(0.0f, (innerW - btnRowW) * 0.5f));
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS "  New Animation Clip", EditorTheme::AccentPrimary, ImVec2(btnW1, 30.0f))) {
            ClearInPlacePreview();
            NewClipDocument("NewClip");
        }
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button(KITE_ICON_PLUS "  New Montage", ImVec2(btnW2, 30.0f))) {
            ClearInPlacePreview();
            NewMontageDocument("NewMontage");
            SetMode(AnimationStudioMode::Montage);
        }

        ImGui::Spacing();
        ImGui::Spacing();
        ImGui::TextColored(EditorTheme::TextSecondary, "Compatible Assets on this Skeleton");
        ImGui::Separator();

        const float listH = std::max(48.0f, ImGui::GetContentRegionAvail().y);
        ImGui::BeginChild("##AnimCompatAssets", ImVec2(innerW, listH), false);
        if (m_CompatibleClipPaths.empty() && m_CompatibleMontagePaths.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextMuted, "No clips or montages found on this skeleton yet.");
        } else {
            auto drawAssetRow = [&](const std::filesystem::path& p, const char* icon, const char* badge, int rowIdx) {
                ImGui::PushID(rowIdx);
                const float rowW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
                const std::string stem = StripAssetExtension(PathToUtf8(p.filename()));
                const std::string lbl = std::string(icon) + "  " + stem;
                const bool clicked = ImGui::Selectable(lbl.c_str(), false, 0, ImVec2(rowW, 26.0f));
                const ImVec2 rowMax = ImGui::GetItemRectMax();
                const ImVec2 rowMin = ImGui::GetItemRectMin();
                const char* openText = "Open";
                const std::string rightTag = std::string(badge) + "  ·  " + openText;
                const ImVec2 tagSz = ImGui::CalcTextSize(rightTag.c_str());
                const ImU32 tagCol = ImGui::IsItemHovered()
                    ? EditorTheme::ToU32(EditorTheme::AccentPrimary)
                    : EditorTheme::ToU32(EditorTheme::TextMuted);
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(rowMax.x - tagSz.x - 8.0f, rowMin.y + (rowMax.y - rowMin.y - tagSz.y) * 0.5f),
                    tagCol, rightTag.c_str());
                if (clicked) {
                    ClearInPlacePreview();
                    OpenAsset(p);
                }
                ImGui::PopID();
            };

            int rowIdx = 0;
            for (const auto& p : m_CompatibleClipPaths) {
                drawAssetRow(p, KITE_ICON_FILM, "Clip", rowIdx++);
            }
            for (const auto& p : m_CompatibleMontagePaths) {
                drawAssetRow(p, KITE_ICON_LIST, "Montage", rowIdx++);
            }
        }
        ImGui::EndChild();

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    bool AnimationStudioPanel::NewLocomotionStarterController(const std::string& name, std::string* outError) {
        if (outError) outError->clear();
        NewControllerDocument(name.empty() ? "LocomotionController" : name);

        auto findMatchingClipRef = [&](std::string_view token) -> std::string {
            for (const auto& p : m_CompatibleClipPaths) {
                const std::string stemLower = LowerName(StripAssetExtension(PathToUtf8(p.filename())));
                if (stemLower.find(token) != std::string::npos) {
                    return ToPreferredAssetRef(p);
                }
            }
            return {};
        };

        ParameterDefinition pSpeed;
        pSpeed.Id = "param_speed";
        pSpeed.Name = "Speed";
        pSpeed.Type = AnimatorParameterType::Float;
        pSpeed.Default = 0.0f;

        ParameterDefinition pGrounded;
        pGrounded.Id = "param_grounded";
        pGrounded.Name = "IsGrounded";
        pGrounded.Type = AnimatorParameterType::Bool;
        pGrounded.Default = true;

        std::string err;
        bool ok = true;
        ok &= AddControllerParameter(pSpeed, &err);
        ok &= AddControllerParameter(pGrounded, &err);

        auto makeState = [&](const char* id, const char* stateName, const char* matchToken, const glm::vec2& pos) {
            StateDefinition s;
            s.Id = id;
            s.Name = stateName;
            s.NodeType = AnimationNodeType::Clip;
            s.MotionAssetRef = findMatchingClipRef(matchToken);
            s.Loop = true;
            s.SpeedMultiplier = 1.0f;
            s.GraphPosition = pos;
            return s;
        };

        ok &= AddControllerState(makeState("st_idle", "Idle", "idle", { 80.0f, 140.0f }), &err);
        ok &= AddControllerState(makeState("st_walk", "Walk", "walk", { 340.0f, 140.0f }), &err);
        ok &= AddControllerState(makeState("st_run",  "Run",  "run",  { 600.0f, 140.0f }), &err);
        ok &= SetControllerEntryState("st_idle", &err);

        auto makeTrans = [&](const char* id, const char* from, const char* to, ConditionOperator op, float threshold) {
            TransitionDefinition t;
            t.Id = id;
            t.FromState = from;
            t.ToState = to;
            t.CrossfadeSeconds = 0.18f;
            t.BlendMode = TransitionBlendMode::Inertialize;
            ConditionDefinition cond;
            cond.Parameter = "param_speed";
            cond.Operator = op;
            cond.Operand = threshold;
            t.AllConditions.push_back(cond);
            return t;
        };

        ok &= AddControllerTransition(makeTrans("tr_idle_walk", "st_idle", "st_walk", ConditionOperator::Greater, 0.1f), &err);
        ok &= AddControllerTransition(makeTrans("tr_walk_idle", "st_walk", "st_idle", ConditionOperator::LessOrEqual, 0.1f), &err);
        ok &= AddControllerTransition(makeTrans("tr_walk_run",  "st_walk", "st_run",  ConditionOperator::Greater, 3.5f), &err);
        ok &= AddControllerTransition(makeTrans("tr_run_walk",  "st_run",  "st_walk", ConditionOperator::LessOrEqual, 3.5f), &err);

        if (!ok && outError) *outError = err;
        m_StatusBanner = ok ? "Created Locomotion Starter Controller" : (err.empty() ? "Failed creating starter controller" : err);
        m_StatusIsError = !ok;
        return ok;
    }

    void AnimationStudioPanel::RenderAnimatorEmptyState(float width, float height) {
        const ImVec2 panePos = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimCtrlEmptyStartCard", ImVec2(width, height), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* outerDl = ImGui::GetWindowDrawList();
        DrawStudioPaneShell(outerDl, panePos, ImVec2(panePos.x + width, panePos.y + height), 0.0f);

        const float cardW = std::clamp(width - 64.0f, 320.0f, 560.0f);
        const float cardH = std::min(std::max(160.0f, height - 48.0f), 420.0f);
        const float cardX = std::max(16.0f, (width - cardW) * 0.5f);
        const float cardY = std::max(24.0f, (height - cardH) * 0.36f);
        const ImVec2 cardMin(panePos.x + cardX, panePos.y + cardY);
        const ImVec2 cardMax(cardMin.x + cardW, cardMin.y + cardH);

        outerDl->AddRectFilled(cardMin, cardMax, EditorTheme::ToU32(EditorTheme::BgElevated), 8.0f);
        outerDl->AddRect(cardMin, cardMax, EditorTheme::ToU32(EditorTheme::BorderSubtle), 8.0f, 0, 1.0f);

        const float pad = 20.0f;
        const float innerW = std::max(120.0f, cardW - pad * 2.0f);
        const float innerH = std::max(80.0f, cardH - pad * 2.0f);
        ImGui::SetCursorPos(ImVec2(cardX + pad, cardY + pad));
        ImGui::BeginChild("##AnimCtrlStartCardInner", ImVec2(innerW, innerH), false);

        DrawStartCardHeader(
            EditorIconId::Controller,
            "No Animator Controller Open",
            "Start with a ready-made Idle/Walk/Run state machine, a blank controller, or open an existing asset.",
            innerW);
        ImGui::Spacing();

        const float gap = 8.0f;
        const float idealW1 = 248.0f;
        const float idealW2 = 142.0f;
        const float btnScale = (idealW1 + gap + idealW2 > innerW)
            ? std::max(0.5f, (innerW - gap) / (idealW1 + idealW2))
            : 1.0f;
        const float btnW1 = std::floor(idealW1 * btnScale);
        const float btnW2 = std::floor(idealW2 * btnScale);
        const float btnRowW = btnW1 + gap + btnW2;
        ImGui::SetCursorPosX(std::max(0.0f, (innerW - btnRowW) * 0.5f));
        if (EditorWidgets::AccentButton(KITE_ICON_PLUS "  Locomotion Starter (Idle/Walk/Run)", EditorTheme::AccentPrimary, ImVec2(btnW1, 30.0f))) {
            ClearInPlacePreview();
            NewLocomotionStarterController("LocomotionController");
        }
        ImGui::SameLine(0.0f, gap);
        if (ImGui::Button(KITE_ICON_PLUS "  Blank Controller", ImVec2(btnW2, 30.0f))) {
            ClearInPlacePreview();
            NewControllerDocument("NewController");
        }

        ImGui::Spacing();
        ImGui::Spacing();
        ImGui::TextColored(EditorTheme::TextSecondary, "Compatible Controllers on this Skeleton");
        ImGui::Separator();

        const float listH = std::max(48.0f, ImGui::GetContentRegionAvail().y);
        ImGui::BeginChild("##AnimCtrlCompatAssets", ImVec2(innerW, listH), false);
        if (m_CompatibleControllerPaths.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(EditorTheme::TextMuted, "No controllers found on this skeleton yet.");
        } else {
            for (size_t i = 0; i < m_CompatibleControllerPaths.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                const auto& p = m_CompatibleControllerPaths[i];
                const float rowW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
                const std::string lbl = std::string(KITE_ICON_ACTIVITY "  ") + StripAssetExtension(PathToUtf8(p.filename()));
                const bool clicked = ImGui::Selectable(lbl.c_str(), false, 0, ImVec2(rowW, 26.0f));
                const ImVec2 rowMax = ImGui::GetItemRectMax();
                const ImVec2 rowMin = ImGui::GetItemRectMin();
                const char* openText = "Open";
                const ImVec2 tagSz = ImGui::CalcTextSize(openText);
                const ImU32 tagCol = ImGui::IsItemHovered()
                    ? EditorTheme::ToU32(EditorTheme::AccentPrimary)
                    : EditorTheme::ToU32(EditorTheme::TextMuted);
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(rowMax.x - tagSz.x - 8.0f, rowMin.y + (rowMax.y - rowMin.y - tagSz.y) * 0.5f),
                    tagCol, openText);
                if (clicked) {
                    ClearInPlacePreview();
                    OpenAsset(p);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Kite
