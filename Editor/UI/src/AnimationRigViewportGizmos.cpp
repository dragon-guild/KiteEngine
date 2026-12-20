#include "AnimationStudioInternal.hpp"
#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    constexpr float kTwoPi = 6.28318530717958647692f;

    void PushSegment(std::vector<RenderDebugLine>& outLines,
                     const glm::mat4& worldMat,
                     const glm::vec3& a,
                     const glm::vec3& b,
                     const glm::vec4& color) {
        const glm::vec3 wa = glm::vec3(worldMat * glm::vec4(a, 1.0f));
        const glm::vec3 wb = glm::vec3(worldMat * glm::vec4(b, 1.0f));
        outLines.push_back({ nullptr, wa, wb, color });
    }

    void AppendCircleRing(std::vector<RenderDebugLine>& outLines,
                          const glm::mat4& worldMat,
                          float radius,
                          int axisMode, // 0 = XZ, 1 = XY, 2 = YZ
                          const glm::vec4& color,
                          int segments = 24) {
        auto makePt = [&](float ang) -> glm::vec3 {
            const float c = std::cos(ang) * radius;
            const float s = std::sin(ang) * radius;
            if (axisMode == 0) return glm::vec3(c, 0.0f, s);
            if (axisMode == 1) return glm::vec3(c, s, 0.0f);
            return glm::vec3(0.0f, c, s);
        };
        for (int i = 0; i < segments; ++i) {
            const float a0 = kTwoPi * (static_cast<float>(i) / static_cast<float>(segments));
            const float a1 = kTwoPi * (static_cast<float>(i + 1) / static_cast<float>(segments));
            PushSegment(outLines, worldMat, makePt(a0), makePt(a1), color);
        }
    }

    void AppendControlShape(std::vector<RenderDebugLine>& outLines,
                            const glm::mat4& worldMat,
                            RigControlShape shape,
                            float scale,
                            const glm::vec4& color) {
        const float r = std::max(0.01f, scale);
        switch (shape) {
            case RigControlShape::Circle: {
                AppendCircleRing(outLines, worldMat, r, 0, color, 24);
                break;
            }
            case RigControlShape::Box: {
                const glm::vec3 p[8] = {
                    { -r, -r, -r }, {  r, -r, -r }, {  r,  r, -r }, { -r,  r, -r },
                    { -r, -r,  r }, {  r, -r,  r }, {  r,  r,  r }, { -r,  r,  r }
                };
                static const int kEdges[12][2] = {
                    {0,1},{1,2},{2,3},{3,0},
                    {4,5},{5,6},{6,7},{7,4},
                    {0,4},{1,5},{2,6},{3,7}
                };
                for (const auto& e : kEdges) {
                    PushSegment(outLines, worldMat, p[e[0]], p[e[1]], color);
                }
                break;
            }
            case RigControlShape::Sphere: {
                AppendCircleRing(outLines, worldMat, r, 0, color, 20);
                AppendCircleRing(outLines, worldMat, r, 1, color, 20);
                AppendCircleRing(outLines, worldMat, r, 2, color, 20);
                break;
            }
            case RigControlShape::Diamond: {
                const glm::vec3 top(0.0f, r, 0.0f);
                const glm::vec3 bot(0.0f, -r, 0.0f);
                const glm::vec3 ring[4] = {
                    { r, 0.0f, 0.0f }, { 0.0f, 0.0f, r }, { -r, 0.0f, 0.0f }, { 0.0f, 0.0f, -r }
                };
                for (int i = 0; i < 4; ++i) {
                    const glm::vec3& next = ring[(i + 1) % 4];
                    PushSegment(outLines, worldMat, top, ring[i], color);
                    PushSegment(outLines, worldMat, bot, ring[i], color);
                    PushSegment(outLines, worldMat, ring[i], next, color);
                }
                break;
            }
            case RigControlShape::Arrow: {
                const glm::vec3 tail(0.0f, 0.0f, -r);
                const glm::vec3 tip(0.0f, 0.0f, r * 1.4f);
                const glm::vec3 headBase(0.0f, 0.0f, r * 0.7f);
                const float w = r * 0.45f;
                PushSegment(outLines, worldMat, tail, tip, color);
                PushSegment(outLines, worldMat, tip, headBase + glm::vec3( w, 0.0f, 0.0f), color);
                PushSegment(outLines, worldMat, tip, headBase + glm::vec3(-w, 0.0f, 0.0f), color);
                PushSegment(outLines, worldMat, tip, headBase + glm::vec3(0.0f,  w, 0.0f), color);
                PushSegment(outLines, worldMat, tip, headBase + glm::vec3(0.0f, -w, 0.0f), color);
                break;
            }
        }
    }

} // namespace

    void AnimationStudioPanel::AppendRigControlShapeGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowIKAndSpringGizmos || !m_Skeleton || !m_CompiledPreviewRigGraph) return;
        if (m_CompiledPreviewRigGraph->Controls.empty()) return;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasRigGraphEvaluatedPose && m_RigGraphEvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_RigGraphEvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }

        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);

        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledPreviewRigGraph, *m_Skeleton, pose,
                                                       &m_PreviewRigControlState, actorWorld, ctrlWorlds)) {
            return;
        }

        const auto& ctrls = m_CompiledPreviewRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < ctrlWorlds.size(); ++i) {
            const auto& c = ctrls[i];
            if (!c.Visible) continue;
            glm::vec4 col = c.ShapeColor;
            float scale = c.ShapeScale;
            if (c.Name == m_SelectedRigControlName) {
                col = glm::vec4(1.0f, 0.78f, 0.25f, 1.0f); // Warm Amber selected
                scale *= 1.15f;
            } else if (c.Name == m_HoveredRigControlName) {
                col = glm::vec4(0.32f, 0.90f, 1.0f, 1.0f); // Cyan hover
                scale *= 1.08f;
            }
            AppendControlShape(outLines, ctrlWorlds[i], c.Shape, scale, col);
        }
    }

    bool AnimationStudioPanel::ProjectControlToNormalized(const std::string& controlName, glm::vec2& outNormXY) const {
        if (!m_Skeleton || !m_CompiledPreviewRigGraph || controlName.empty()) return false;
        const int32_t cIdx = m_CompiledPreviewRigGraph->FindControlIndex(controlName);
        if (cIdx < 0) return false;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasRigGraphEvaluatedPose && m_RigGraphEvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_RigGraphEvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledPreviewRigGraph, *m_Skeleton, pose,
                                                       &m_PreviewRigControlState, actorWorld, ctrlWorlds) ||
            static_cast<size_t>(cIdx) >= ctrlWorlds.size()) {
            return false;
        }

        const float aspect = (m_PreviewHeight > 0)
            ? (static_cast<float>(m_PreviewWidth) / static_cast<float>(m_PreviewHeight))
            : 1.0f;
        const PerspectiveCamera cam = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);
        const glm::vec3 wPos = glm::vec3(ctrlWorlds[static_cast<size_t>(cIdx)][3]);
        const glm::vec4 clip = cam.GetViewProjectionMatrix() * glm::vec4(wPos, 1.0f);
        if (clip.w <= 1e-5f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        outNormXY = glm::vec2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        return true;
    }

    ControlPickResult AnimationStudioPanel::PickPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx) const {
        ControlPickResult best;
        if (!m_Skeleton || !m_CompiledPreviewRigGraph || m_PreviewWidth == 0 || m_PreviewHeight == 0) return best;
        if (m_CompiledPreviewRigGraph->Controls.empty()) return best;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasRigGraphEvaluatedPose && m_RigGraphEvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_RigGraphEvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledPreviewRigGraph, *m_Skeleton, pose,
                                                       &m_PreviewRigControlState, actorWorld, ctrlWorlds)) {
            return best;
        }

        const float widthF = static_cast<float>(m_PreviewWidth);
        const float heightF = static_cast<float>(m_PreviewHeight);
        const float aspect = widthF / std::max(1.0f, heightF);
        const PerspectiveCamera cam = BuildPreviewCamera(aspect, m_PreviewFocusCenter, m_PreviewFocusRadius);
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const glm::mat4 invVp = glm::inverse(vp);
        const glm::vec2 clickPx(normX * widthF, normY * heightF);

        // Compute world-space ray for sphere intersection alongside screen-space radius test.
        const float ndcX = normX * 2.0f - 1.0f;
        const float ndcY = 1.0f - normY * 2.0f;
        glm::vec4 nearW = invVp * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
        glm::vec4 farW  = invVp * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
        glm::vec3 rayO(0.0f), rayD(0.0f, 0.0f, -1.0f);
        if (std::abs(nearW.w) > 1e-6f && std::abs(farW.w) > 1e-6f) {
            nearW /= nearW.w;
            farW  /= farW.w;
            rayO = glm::vec3(nearW);
            const glm::vec3 dir = glm::vec3(farW - nearW);
            const float len = glm::length(dir);
            if (len > 1e-6f) rayD = dir / len;
        }

        const auto& ctrls = m_CompiledPreviewRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < ctrlWorlds.size(); ++i) {
            const auto& c = ctrls[i];
            if (!c.Visible) continue;
            const glm::vec3 center = glm::vec3(ctrlWorlds[i][3]);
            const glm::vec4 clip = vp * glm::vec4(center, 1.0f);
            if (clip.w <= 1e-5f) continue;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            const glm::vec2 sp((ndc.x * 0.5f + 0.5f) * widthF, (0.5f - ndc.y * 0.5f) * heightF);
            const float distPx = glm::length(sp - clickPx);

            // Ray-sphere test against ShapeScale
            const glm::vec3 oc = rayO - center;
            const float b = glm::dot(oc, rayD);
            const float r = std::max(0.03f, c.ShapeScale);
            const float disc = b * b - (glm::dot(oc, oc) - r * r);
            const bool sphereHit = (disc >= 0.0f && (-b + std::sqrt(std::max(0.0f, disc))) > 0.0f);

            if (!sphereHit && distPx > pickRadiusPx) continue;
            const float depth = clip.w;
            if (!best.Hit || depth < best.Depth - 1e-3f || (std::abs(depth - best.Depth) <= 1e-3f && distPx < best.DistancePx)) {
                best.Hit = true;
                best.ControlName = c.Name;
                best.ControlIndex = static_cast<int>(i);
                best.DistancePx = distPx;
                best.Depth = depth;
            }
        }
        return best;
    }

    bool AnimationStudioPanel::PickAndSelectPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx) {
        const ControlPickResult pick = PickPreviewControlAtNormalized(normX, normY, pickRadiusPx);
        if (!pick.Hit) return false;
        m_SelectedRigControlName = pick.ControlName;
        m_SelectedRigNullName.clear();
        m_SelectedRigNodeIdx = -1;
        return true;
    }

    BoneTransform DecomposeMatrixTRSLocal(const glm::mat4& m) noexcept {
        BoneTransform out;
        out.Translation = glm::vec3(m[3]);
        const glm::vec3 sx = glm::vec3(m[0]);
        const glm::vec3 sy = glm::vec3(m[1]);
        const glm::vec3 sz = glm::vec3(m[2]);
        out.Scale = glm::vec3(glm::length(sx), glm::length(sy), glm::length(sz));
        glm::mat3 rot(1.0f);
        if (out.Scale.x > 1e-6f) rot[0] = sx / out.Scale.x;
        if (out.Scale.y > 1e-6f) rot[1] = sy / out.Scale.y;
        if (out.Scale.z > 1e-6f) rot[2] = sz / out.Scale.z;
        out.Rotation = glm::normalize(glm::quat_cast(rot));
        return out;
    }

    bool AnimationStudioPanel::ApplyControlWorldEdit(const std::string& controlName, const glm::mat4& newWorldMat) {
        if (!m_Skeleton || !m_CompiledPreviewRigGraph || controlName.empty()) return false;
        const int32_t cIdx = m_CompiledPreviewRigGraph->FindControlIndex(controlName);
        if (cIdx < 0) return false;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasRigGraphEvaluatedPose && m_RigGraphEvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_RigGraphEvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        std::vector<glm::mat4> boneGlobals;
        if (!pose.ComputeGlobalMatrices(*m_Skeleton, boneGlobals)) return false;

        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        const glm::mat4 newModelMat = glm::inverse(actorWorld) * newWorldMat;

        const auto& cc = m_CompiledPreviewRigGraph->Controls[static_cast<size_t>(cIdx)];
        glm::mat4 parentMat(1.0f);
        if (cc.ParentSpace == RigSpaceType::ParentBone && cc.ParentIndex >= 0 &&
            static_cast<size_t>(cc.ParentIndex) < boneGlobals.size()) {
            parentMat = boneGlobals[static_cast<size_t>(cc.ParentIndex)];
        } else if (cc.ParentSpace == RigSpaceType::NullAnchor && cc.ParentIndex >= 0 &&
                   static_cast<size_t>(cc.ParentIndex) < m_CompiledPreviewRigGraph->Nulls.size()) {
            const auto& n = m_CompiledPreviewRigGraph->Nulls[static_cast<size_t>(cc.ParentIndex)];
            glm::mat4 nParent(1.0f);
            if (n.ParentBoneIndex >= 0 && static_cast<size_t>(n.ParentBoneIndex) < boneGlobals.size()) {
                nParent = boneGlobals[static_cast<size_t>(n.ParentBoneIndex)];
            }
            parentMat = nParent * n.OffsetTransform.ToMatrix();
        } else if (cc.ParentSpace == RigSpaceType::ParentControl && cc.ParentIndex >= 0) {
            std::vector<glm::mat4> ctrlWorlds;
            if (RigGraphVM::ComputeControlWorldTransforms(*m_CompiledPreviewRigGraph, *m_Skeleton, pose,
                                                          &m_PreviewRigControlState, glm::mat4(1.0f), ctrlWorlds) &&
                static_cast<size_t>(cc.ParentIndex) < ctrlWorlds.size()) {
                parentMat = ctrlWorlds[static_cast<size_t>(cc.ParentIndex)];
            }
        }

        const glm::mat4 refMat = parentMat * cc.OffsetTransform.ToMatrix();
        const BoneTransform localXf = DecomposeMatrixTRSLocal(glm::inverse(refMat) * newModelMat);
        if (!m_PreviewRigControlState.SetTransform(*m_CompiledPreviewRigGraph, controlName, localXf, true)) {
            return false;
        }
        UpdateRigGraphPreviewPose();
        return true;
    }

    bool AnimationStudioPanel::UndoRigControlPose() {
        if (m_ControlPoseUndoStack.empty()) return false;
        m_ControlPoseRedoStack.push_back(m_PreviewRigControlState);
        m_PreviewRigControlState = std::move(m_ControlPoseUndoStack.back());
        m_ControlPoseUndoStack.pop_back();
        UpdateRigGraphPreviewPose();
        return true;
    }

    bool AnimationStudioPanel::RedoRigControlPose() {
        if (m_ControlPoseRedoStack.empty()) return false;
        m_ControlPoseUndoStack.push_back(m_PreviewRigControlState);
        m_PreviewRigControlState = std::move(m_ControlPoseRedoStack.back());
        m_ControlPoseRedoStack.pop_back();
        UpdateRigGraphPreviewPose();
        return true;
    }

    void AnimationStudioPanel::DrawRigControlImGuizmo(ImDrawList* dl,
                                                      const ImVec2& imgMin,
                                                      const ImVec2& imgMax,
                                                      const PerspectiveCamera& cam,
                                                      bool& inOutHudHovered) {
        if (m_Mode != AnimationStudioMode::RigGraph || !m_Skeleton || !m_CompiledPreviewRigGraph) return;
        if (m_SelectedRigControlName.empty()) return;
        const int32_t cIdx = m_CompiledPreviewRigGraph->FindControlIndex(m_SelectedRigControlName);
        if (cIdx < 0 || !m_CompiledPreviewRigGraph->Controls[static_cast<size_t>(cIdx)].Visible) return;

        // Keyboard hotkeys when viewport isn't typing into a text input.
        if (!ImGui::GetIO().WantTextInput) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_RigGizmoOperation = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_RigGizmoOperation = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_RigGizmoOperation = 2;
            if (ImGui::IsKeyPressed(ImGuiKey_X, false)) m_RigGizmoWorldSpace = !m_RigGizmoWorldSpace;
        }

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasRigGraphEvaluatedPose && m_RigGraphEvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_RigGraphEvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        const glm::mat4 actorWorld = (m_PreviewScene && m_PreviewActor)
            ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
            : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledPreviewRigGraph, *m_Skeleton, pose,
                                                       &m_PreviewRigControlState, actorWorld, ctrlWorlds) ||
            static_cast<size_t>(cIdx) >= ctrlWorlds.size()) {
            return;
        }

        ImGuizmo::SetDrawlist(dl);
        ImGuizmo::SetRect(imgMin.x, imgMin.y, std::max(1.0f, imgMax.x - imgMin.x), std::max(1.0f, imgMax.y - imgMin.y));
        const ImGuizmo::OPERATION op = (m_RigGizmoOperation == 1) ? ImGuizmo::ROTATE
                                     : (m_RigGizmoOperation == 2) ? ImGuizmo::SCALE
                                                                  : ImGuizmo::TRANSLATE;
        const ImGuizmo::MODE mode = m_RigGizmoWorldSpace ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        glm::mat4 editMat = ctrlWorlds[static_cast<size_t>(cIdx)];
        const glm::mat4 view = cam.GetViewMatrix();
        const glm::mat4 proj = cam.GetProjectionMatrix();

        const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                                  op, mode, glm::value_ptr(editMat));
        const bool usingGizmo = ImGuizmo::IsUsing();
        const bool overGizmo = ImGuizmo::IsOver();
        if (usingGizmo || overGizmo) {
            inOutHudHovered = true;
        }

        if (usingGizmo && !m_RigGizmoDragging) {
            m_RigGizmoDragging = true;
            m_RigGizmoDragStartState = m_PreviewRigControlState;
        }
        if (changed) {
            ApplyControlWorldEdit(m_SelectedRigControlName, editMat);
        }
        if (!usingGizmo && m_RigGizmoDragging) {
            m_RigGizmoDragging = false;
            m_ControlPoseUndoStack.push_back(m_RigGizmoDragStartState);
            if (m_ControlPoseUndoStack.size() > 64u) {
                m_ControlPoseUndoStack.erase(m_ControlPoseUndoStack.begin());
            }
            m_ControlPoseRedoStack.clear();
        }
    }

} // namespace Kite
