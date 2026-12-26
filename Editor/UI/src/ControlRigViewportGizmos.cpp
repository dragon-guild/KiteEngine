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
#include <Kite/ControlRigStudioPanel.hpp>

#include <ImGuizmo.h>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    constexpr float kTwoPiCR = 6.28318530717958647692f;

    void PushSegmentCR(std::vector<RenderDebugLine>& outLines,
                       const glm::mat4& worldMat,
                       const glm::vec3& a,
                       const glm::vec3& b,
                       const glm::vec4& color) {
        const glm::vec3 wa = glm::vec3(worldMat * glm::vec4(a, 1.0f));
        const glm::vec3 wb = glm::vec3(worldMat * glm::vec4(b, 1.0f));
        outLines.push_back({ nullptr, wa, wb, color });
    }

    void AppendCircleRingCR(std::vector<RenderDebugLine>& outLines,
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
            const float a0 = kTwoPiCR * (static_cast<float>(i) / static_cast<float>(segments));
            const float a1 = kTwoPiCR * (static_cast<float>(i + 1) / static_cast<float>(segments));
            PushSegmentCR(outLines, worldMat, makePt(a0), makePt(a1), color);
        }
    }

    void AppendControlShapeCR(std::vector<RenderDebugLine>& outLines,
                              const glm::mat4& worldMat,
                              RigControlShape shape,
                              float scale,
                              const glm::vec4& color) {
        const float r = std::max(0.01f, scale);
        switch (shape) {
            case RigControlShape::Circle: {
                AppendCircleRingCR(outLines, worldMat, r, 0, color, 32);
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
                    PushSegmentCR(outLines, worldMat, p[e[0]], p[e[1]], color);
                }
                break;
            }
            case RigControlShape::Sphere: {
                AppendCircleRingCR(outLines, worldMat, r, 0, color, 20);
                AppendCircleRingCR(outLines, worldMat, r, 1, color, 20);
                AppendCircleRingCR(outLines, worldMat, r, 2, color, 20);
                break;
            }
            case RigControlShape::Diamond: {
                // UE5-style horizontal waist diamond
                const float h = r * 0.22f;
                const glm::vec3 top(0.0f, h, 0.0f);
                const glm::vec3 bot(0.0f, -h, 0.0f);
                const glm::vec3 ring[4] = {
                    { r, 0.0f, 0.0f }, { 0.0f, 0.0f, r }, { -r, 0.0f, 0.0f }, { 0.0f, 0.0f, -r }
                };
                for (int i = 0; i < 4; ++i) {
                    const glm::vec3& next = ring[(i + 1) % 4];
                    PushSegmentCR(outLines, worldMat, top, ring[i], color);
                    PushSegmentCR(outLines, worldMat, bot, ring[i], color);
                    PushSegmentCR(outLines, worldMat, ring[i], next, color);
                }
                break;
            }
            case RigControlShape::Arrow: {
                // UE5-style flat floor arrow chevron pointing along +Z
                const float hw = r * 0.32f;
                const float aw = r * 0.65f;
                const glm::vec3 pts[7] = {
                    { -hw, 0.0f, -r * 0.85f }, {  hw, 0.0f, -r * 0.85f },
                    {  hw, 0.0f,  r * 0.25f }, {  aw, 0.0f,  r * 0.25f },
                    { 0.0f, 0.0f,  r * 1.10f },
                    { -aw, 0.0f,  r * 0.25f }, { -hw, 0.0f,  r * 0.25f }
                };
                for (int i = 0; i < 7; ++i) {
                    PushSegmentCR(outLines, worldMat, pts[i], pts[(i + 1) % 7], color);
                }
                break;
            }
        }
    }

    glm::mat4 ComposeMatrixTRSCR(const BoneTransform& xf) noexcept {
        return glm::translate(glm::mat4(1.0f), xf.Translation) *
               glm::mat4_cast(glm::normalize(xf.Rotation)) *
               glm::scale(glm::mat4(1.0f), xf.Scale);
    }

    BoneTransform DecomposeMatrixTRSCR(const glm::mat4& m) noexcept {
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

    std::string MirrorControlPairNameCR(const std::string& name) {
        static const std::pair<std::string_view, std::string_view> kPairs[] = {
            { "_L", "_R" }, { "_R", "_L" }, { "_l", "_r" }, { "_r", "_l" },
            { ".L", ".R" }, { ".R", ".L" }, { "Left", "Right" }, { "Right", "Left" }
        };
        for (const auto& [a, b] : kPairs) {
            const size_t p = name.rfind(a);
            if (p != std::string::npos) {
                std::string out = name;
                out.replace(p, a.size(), b);
                return out;
            }
        }
        if (name.ends_with("L")) return name.substr(0, name.size() - 1) + "R";
        if (name.ends_with("R")) return name.substr(0, name.size() - 1) + "L";
        return name;
    }

    BoneTransform MirrorPoseTransformXCR(const BoneTransform& xf) noexcept {
        BoneTransform out = xf;
        out.Translation.x = -out.Translation.x;
        out.Rotation = glm::normalize(glm::quat(xf.Rotation.w, xf.Rotation.x, -xf.Rotation.y, -xf.Rotation.z));
        return out;
    }

} // namespace

    void ControlRigStudioPanel::AppendRigGraphConstraintGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowConstraintLines || !m_Skeleton) return;
        const auto& def = m_Document.GetDefinition();
        if (def.Nodes.empty()) return;

        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 worldMat = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        const float r = std::clamp(m_PreviewViewport.GetFocusRadius() * 0.045f, 0.025f, 0.09f);

        auto jointWorldPos = [&](const std::string& boneName, glm::vec3& outPos) -> bool {
            const int idx = m_Skeleton->FindBoneIndex(boneName);
            if (idx < 0 || static_cast<size_t>(idx) >= globals.size()) return false;
            outPos = glm::vec3(worldMat * globals[static_cast<size_t>(idx)][3]);
            return true;
        };

        for (const auto& node : def.Nodes) {
            if (node.OpCode == RigGraphOpCode::AimConstraint) {
                glm::vec3 originPos(0.0f);
                if (jointWorldPos(node.PrimaryBone, originPos)) {
                    const glm::vec4 cyan(0.25f, 0.90f, 1.0f, 1.0f);
                    glm::vec3 tgt = node.VecA;
                    if (!node.SecondaryBone.empty()) jointWorldPos(node.SecondaryBone, tgt);
                    AppendWireCross(outLines, tgt, r, cyan);
                    outLines.push_back({ nullptr, originPos, tgt, cyan });
                }
            } else if (node.OpCode == RigGraphOpCode::TwoBoneIK) {
                glm::vec3 aPos(0.0f), bPos(0.0f), cPos(0.0f);
                const glm::vec4 gold(1.0f, 0.82f, 0.22f, 1.0f);
                if (jointWorldPos(node.PrimaryBone, aPos) &&
                    jointWorldPos(node.SecondaryBone, bPos) &&
                    jointWorldPos(node.EndBone, cPos)) {
                    outLines.push_back({ nullptr, aPos, bPos, gold });
                    outLines.push_back({ nullptr, bPos, cPos, gold });
                    AppendWireCross(outLines, node.VecA, r * 1.2f, gold);
                }
            } else if (node.OpCode == RigGraphOpCode::TwistDistribute || node.OpCode == RigGraphOpCode::CorrectivePoseDriver) {
                glm::vec3 pA(0.0f), pB(0.0f);
                const glm::vec4 violet(0.75f, 0.45f, 1.0f, 1.0f);
                if (jointWorldPos(node.PrimaryBone, pA)) {
                    AppendWireCross(outLines, pA, r * 0.8f, violet);
                    if (jointWorldPos(node.SecondaryBone, pB)) {
                        outLines.push_back({ nullptr, pA, pB, violet });
                    }
                }
            }
        }
    }

    void ControlRigStudioPanel::AppendRigControlShapeGizmos(std::vector<RenderDebugLine>& outLines) const {
        if (!m_ShowControlGizmos || !m_Skeleton || !m_CompiledRigGraph) return;
        if (m_CompiledRigGraph->Controls.empty()) return;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasEvaluatedPose && m_EvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_EvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }

        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 actorWorld = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);

        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledRigGraph, *m_Skeleton, pose,
                                                       &m_ControlState, actorWorld, ctrlWorlds)) {
            return;
        }

        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < ctrlWorlds.size(); ++i) {
            const auto& c = ctrls[i];
            if (!c.Visible) continue;
            glm::vec4 col = c.ShapeColor;
            float scale = c.ShapeScale;
            if (c.Name == m_SelectedRigControlName) {
                col = glm::vec4(1.0f, 0.78f, 0.25f, 1.0f);
                scale *= 1.15f;
            } else if (c.Name == m_HoveredRigControlName) {
                col = glm::vec4(0.32f, 0.90f, 1.0f, 1.0f);
                scale *= 1.08f;
            }
            AppendControlShapeCR(outLines, ctrlWorlds[i], c.Shape, scale, col);
        }
    }

    bool ControlRigStudioPanel::ProjectControlToNormalized(const std::string& controlName, glm::vec2& outNormXY) const {
        if (!m_Skeleton || !m_CompiledRigGraph || controlName.empty()) return false;
        const int32_t cIdx = m_CompiledRigGraph->FindControlIndex(controlName);
        if (cIdx < 0) return false;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasEvaluatedPose && m_EvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_EvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 actorWorld = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledRigGraph, *m_Skeleton, pose,
                                                       &m_ControlState, actorWorld, ctrlWorlds) ||
            static_cast<size_t>(cIdx) >= ctrlWorlds.size()) {
            return false;
        }

        const uint32_t w = m_PreviewViewport.GetWidth();
        const uint32_t h = m_PreviewViewport.GetHeight();
        const float aspect = (h > 0) ? (static_cast<float>(w) / static_cast<float>(h)) : 1.0f;
        const PerspectiveCamera cam = m_PreviewViewport.BuildCamera(aspect);
        const glm::vec3 wPos = glm::vec3(ctrlWorlds[static_cast<size_t>(cIdx)][3]);
        const glm::vec4 clip = cam.GetViewProjectionMatrix() * glm::vec4(wPos, 1.0f);
        if (clip.w <= 1e-5f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        outNormXY = glm::vec2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        return true;
    }

    ControlRigPickResult ControlRigStudioPanel::PickPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx) const {
        ControlRigPickResult best;
        const uint32_t w = m_PreviewViewport.GetWidth();
        const uint32_t h = m_PreviewViewport.GetHeight();
        if (!m_Skeleton || !m_CompiledRigGraph || w == 0 || h == 0) return best;
        if (m_CompiledRigGraph->Controls.empty()) return best;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasEvaluatedPose && m_EvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_EvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 actorWorld = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledRigGraph, *m_Skeleton, pose,
                                                       &m_ControlState, actorWorld, ctrlWorlds)) {
            return best;
        }

        const float widthF = static_cast<float>(w);
        const float heightF = static_cast<float>(h);
        const float aspect = widthF / std::max(1.0f, heightF);
        const PerspectiveCamera cam = m_PreviewViewport.BuildCamera(aspect);
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const glm::mat4 invVp = glm::inverse(vp);
        const glm::vec2 clickPx(normX * widthF, normY * heightF);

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

        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < ctrlWorlds.size(); ++i) {
            const auto& c = ctrls[i];
            if (!c.Visible) continue;
            const glm::vec3 center = glm::vec3(ctrlWorlds[i][3]);
            const glm::vec4 clip = vp * glm::vec4(center, 1.0f);
            if (clip.w <= 1e-5f) continue;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            const glm::vec2 sp((ndc.x * 0.5f + 0.5f) * widthF, (0.5f - ndc.y * 0.5f) * heightF);
            const float distPx = glm::length(sp - clickPx);

            const float worldAxisScale = std::max({
                glm::length(glm::vec3(ctrlWorlds[i][0])),
                glm::length(glm::vec3(ctrlWorlds[i][1])),
                glm::length(glm::vec3(ctrlWorlds[i][2]))
            });
            const glm::vec3 oc = rayO - center;
            const float b = glm::dot(oc, rayD);
            const float r = std::max(0.03f, c.ShapeScale * worldAxisScale * 0.55f);
            const float disc = b * b - (glm::dot(oc, oc) - r * r);
            const bool sphereHit = (disc >= 0.0f && (-b + std::sqrt(std::max(0.0f, disc))) > 0.0f);

            if (!sphereHit && distPx > pickRadiusPx) continue;
            const float depth = clip.w;
            const bool closerCursor = (distPx < best.DistancePx - 8.0f);
            const bool tiedCursorCloserDepth = (std::abs(distPx - best.DistancePx) <= 8.0f && depth < best.Depth);
            if (!best.Hit || closerCursor || tiedCursorCloserDepth) {
                best.Hit = true;
                best.ControlName = c.Name;
                best.ControlIndex = static_cast<int>(i);
                best.DistancePx = distPx;
                best.Depth = depth;
            }
        }
        return best;
    }

    bool ControlRigStudioPanel::PickAndSelectPreviewControlAtNormalized(float normX, float normY, float pickRadiusPx) {
        const ControlRigPickResult pick = PickPreviewControlAtNormalized(normX, normY, pickRadiusPx);
        if (!pick.Hit) return false;
        m_SelectedRigControlName = pick.ControlName;
        m_SelectedRigNullName.clear();
        m_SelectedRigNodeIdx = -1;
        return true;
    }

    bool ControlRigStudioPanel::ApplyControlWorldEdit(const std::string& controlName, const glm::mat4& newWorldMat) {
        if (!m_Skeleton || !m_CompiledRigGraph || controlName.empty()) return false;
        const int32_t cIdx = m_CompiledRigGraph->FindControlIndex(controlName);
        if (cIdx < 0) return false;

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasEvaluatedPose && m_EvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_EvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        std::vector<glm::mat4> boneGlobals;
        if (!pose.ComputeGlobalMatrices(*m_Skeleton, boneGlobals)) return false;

        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 actorWorld = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        const glm::mat4 newModelMat = glm::inverse(actorWorld) * newWorldMat;

        const auto& cc = m_CompiledRigGraph->Controls[static_cast<size_t>(cIdx)];
        glm::mat4 parentMat(1.0f);
        if (cc.ParentSpace == RigSpaceType::ParentBone && cc.ParentIndex >= 0 &&
            static_cast<size_t>(cc.ParentIndex) < boneGlobals.size()) {
            parentMat = boneGlobals[static_cast<size_t>(cc.ParentIndex)];
        } else if (cc.ParentSpace == RigSpaceType::NullAnchor && cc.ParentIndex >= 0 &&
                   static_cast<size_t>(cc.ParentIndex) < m_CompiledRigGraph->Nulls.size()) {
            const auto& n = m_CompiledRigGraph->Nulls[static_cast<size_t>(cc.ParentIndex)];
            glm::mat4 nParent(1.0f);
            if (n.ParentBoneIndex >= 0 && static_cast<size_t>(n.ParentBoneIndex) < boneGlobals.size()) {
                nParent = boneGlobals[static_cast<size_t>(n.ParentBoneIndex)];
            }
            parentMat = nParent * ComposeMatrixTRSCR(n.OffsetTransform);
        } else if (cc.ParentSpace == RigSpaceType::ParentControl && cc.ParentIndex >= 0) {
            std::vector<glm::mat4> ctrlWorlds;
            if (RigGraphVM::ComputeControlWorldTransforms(*m_CompiledRigGraph, *m_Skeleton, pose,
                                                          &m_ControlState, glm::mat4(1.0f), ctrlWorlds) &&
                static_cast<size_t>(cc.ParentIndex) < ctrlWorlds.size()) {
                parentMat = ctrlWorlds[static_cast<size_t>(cc.ParentIndex)];
            }
        }

        const glm::mat4 refMat = parentMat * ComposeMatrixTRSCR(cc.OffsetTransform);
        const BoneTransform localXf = DecomposeMatrixTRSCR(glm::inverse(refMat) * newModelMat);
        if (!m_ControlState.SetTransform(*m_CompiledRigGraph, controlName, localXf, true)) {
            return false;
        }
        if (m_RigAutoKey) {
            if (const auto* val = m_ControlState.GetValue(*m_CompiledRigGraph, controlName)) {
                m_RigSequence.InsertControlKey(controlName, m_PreviewTimeSeconds, *val);
            }
        }
        UpdatePreviewPose();
        return true;
    }

    void ControlRigStudioPanel::DrawRigControlImGuizmo(ImDrawList* dl,
                                                       const ImVec2& imgMin,
                                                       const ImVec2& imgMax,
                                                       const PerspectiveCamera& cam,
                                                       bool& inOutHudHovered) {
        if (!m_Skeleton || !m_CompiledRigGraph || m_SelectedRigControlName.empty()) return;
        const int32_t cIdx = m_CompiledRigGraph->FindControlIndex(m_SelectedRigControlName);
        if (cIdx < 0 || !m_CompiledRigGraph->Controls[static_cast<size_t>(cIdx)].Visible) return;

        if (!ImGui::GetIO().WantTextInput) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_RigGizmoOperation = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_RigGizmoOperation = 1;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_RigGizmoOperation = 2;
            if (ImGui::IsKeyPressed(ImGuiKey_X, false)) m_RigGizmoWorldSpace = !m_RigGizmoWorldSpace;
        }

        AnimationPose pose(m_Skeleton->GetBoneCount());
        if (m_HasEvaluatedPose && m_EvaluatedPose.Transforms.size() == m_Skeleton->GetBoneCount()) {
            pose = m_EvaluatedPose;
        } else {
            pose.InitFromSkeletonBindPose(*m_Skeleton);
        }
        Scene* scene = m_PreviewViewport.GetScene();
        Entity actor = m_PreviewViewport.GetActor();
        const glm::mat4 actorWorld = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
        std::vector<glm::mat4> ctrlWorlds;
        if (!RigGraphVM::ComputeControlWorldTransforms(*m_CompiledRigGraph, *m_Skeleton, pose,
                                                       &m_ControlState, actorWorld, ctrlWorlds) ||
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
            m_RigGizmoDragStartState = m_ControlState;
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

    bool ControlRigStudioPanel::UndoRigControlPose() {
        if (m_ControlPoseUndoStack.empty()) return false;
        m_ControlPoseRedoStack.push_back(m_ControlState);
        m_ControlState = std::move(m_ControlPoseUndoStack.back());
        m_ControlPoseUndoStack.pop_back();
        UpdatePreviewPose();
        return true;
    }

    bool ControlRigStudioPanel::RedoRigControlPose() {
        if (m_ControlPoseRedoStack.empty()) return false;
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlState = std::move(m_ControlPoseRedoStack.back());
        m_ControlPoseRedoStack.pop_back();
        UpdatePreviewPose();
        return true;
    }

    void ControlRigStudioPanel::ResetSelectedRigControl() {
        if (!m_CompiledRigGraph || m_SelectedRigControlName.empty()) return;
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlPoseRedoStack.clear();
        m_ControlState.ResetControl(*m_CompiledRigGraph, m_SelectedRigControlName);
        UpdatePreviewPose();
    }

    void ControlRigStudioPanel::ResetAllRigControls() {
        if (!m_CompiledRigGraph) return;
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlPoseRedoStack.clear();
        m_ControlState.ResetToDefaults(*m_CompiledRigGraph);
        UpdatePreviewPose();
    }

    void ControlRigStudioPanel::MirrorRigControlPose() {
        if (!m_CompiledRigGraph) return;
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlPoseRedoStack.clear();

        const RigControlStateBuffer snapshot = m_ControlState;
        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < snapshot.Values.size(); ++i) {
            const std::string& name = ctrls[i].Name;
            const std::string pairName = MirrorControlPairNameCR(name);
            const int32_t pairIdx = m_CompiledRigGraph->FindControlIndex(pairName);
            const size_t dstIdx = (pairIdx >= 0) ? static_cast<size_t>(pairIdx) : i;
            if (dstIdx >= m_ControlState.Values.size()) continue;
            RigControlValue mirrored = snapshot.Values[i];
            mirrored.Transform = MirrorPoseTransformXCR(mirrored.Transform);
            m_ControlState.Values[dstIdx] = mirrored;
        }
        UpdatePreviewPose();
    }

    void ControlRigStudioPanel::CopyRigControlPose() {
        m_ControlPoseClipboard.clear();
        if (!m_CompiledRigGraph) return;
        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < m_ControlState.Values.size(); ++i) {
            m_ControlPoseClipboard[ctrls[i].Name] = m_ControlState.Values[i];
        }
    }

    bool ControlRigStudioPanel::PasteRigControlPose() {
        if (!m_CompiledRigGraph || m_ControlPoseClipboard.empty()) return false;
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlPoseRedoStack.clear();
        bool anyApplied = false;
        for (const auto& [name, val] : m_ControlPoseClipboard) {
            const int32_t idx = m_CompiledRigGraph->FindControlIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= m_ControlState.Values.size()) continue;
            m_ControlState.Values[static_cast<size_t>(idx)] = val;
            anyApplied = true;
        }
        if (anyApplied) UpdatePreviewPose();
        return anyApplied;
    }

    bool ControlRigStudioPanel::SaveRigPosePreset(const std::string& name, std::string* outError) {
        if (name.empty()) {
            if (outError) *outError = "Pose preset name cannot be empty.";
            return false;
        }
        if (!m_CompiledRigGraph) {
            if (outError) *outError = "Compile Control Rig before saving pose preset.";
            return false;
        }
        RigPosePresetDefinition preset;
        preset.Name = name;
        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < m_ControlState.Values.size(); ++i) {
            const auto& v = m_ControlState.Values[i];
            preset.Entries.push_back({ ctrls[i].Name, v.Transform, v.Scalar, v.BoolValue });
        }
        return m_Document.Modify("Save Rig Pose Preset", [&](RigGraphDefinition& def) {
            auto it = std::find_if(def.PosePresets.begin(), def.PosePresets.end(),
                                   [&](const RigPosePresetDefinition& p) { return p.Name == name; });
            if (it != def.PosePresets.end()) *it = preset;
            else def.PosePresets.push_back(preset);
            def.SchemaVersion = kRigGraphSchemaVersion;
            return true;
        }, outError);
    }

    bool ControlRigStudioPanel::ApplyRigPosePreset(const std::string& name, std::string* outError) {
        if (!m_CompiledRigGraph) {
            if (outError) *outError = "Compile Control Rig before applying pose preset.";
            return false;
        }
        const auto& presets = m_Document.GetDefinition().PosePresets;
        auto it = std::find_if(presets.begin(), presets.end(),
                               [&](const RigPosePresetDefinition& p) { return p.Name == name; });
        if (it == presets.end()) {
            if (outError) *outError = "Pose preset not found: " + name;
            return false;
        }
        m_ControlPoseUndoStack.push_back(m_ControlState);
        m_ControlPoseRedoStack.clear();
        for (const auto& e : it->Entries) {
            m_ControlState.SetTransform(*m_CompiledRigGraph, e.ControlName, e.Transform, true);
            const int32_t idx = m_CompiledRigGraph->FindControlIndex(e.ControlName);
            if (idx >= 0 && static_cast<size_t>(idx) < m_ControlState.Values.size()) {
                m_ControlState.Values[static_cast<size_t>(idx)].Scalar = e.Scalar;
                m_ControlState.Values[static_cast<size_t>(idx)].BoolValue = e.BoolValue;
            }
        }
        UpdatePreviewPose();
        return true;
    }

    void ControlRigStudioPanel::KeySelectedRigControl(float timeSeconds) {
        if (!m_CompiledRigGraph || m_SelectedRigControlName.empty()) return;
        const auto* val = m_ControlState.GetValue(*m_CompiledRigGraph, m_SelectedRigControlName);
        if (val) m_RigSequence.InsertControlKey(m_SelectedRigControlName, timeSeconds, *val);
    }

    void ControlRigStudioPanel::KeyAllRigControls(float timeSeconds) {
        if (!m_CompiledRigGraph) return;
        const auto& ctrls = m_CompiledRigGraph->Controls;
        for (size_t i = 0; i < ctrls.size() && i < m_ControlState.Values.size(); ++i) {
            m_RigSequence.InsertControlKey(ctrls[i].Name, timeSeconds, m_ControlState.Values[i]);
        }
    }

    bool ControlRigStudioPanel::ImportClipToControlRig(const std::filesystem::path& clipPath, std::string* outError) {
        if (!m_Skeleton || !m_CompiledRigGraph) {
            if (outError) *outError = "Skeleton and compiled Control Rig are required to import clip.";
            return false;
        }
        AnimationClipDefinition clipDef;
        if (!AnimationAssetCodec::LoadAnimationClip(PathToUtf8(clipPath), clipDef, outError)) {
            return false;
        }
        auto runtimeClip = BuildRuntimeClipFromDef(clipDef, m_Skeleton);
        if (!runtimeClip) {
            if (outError) *outError = "Failed building runtime AnimationClip.";
            return false;
        }
        if (!RigGraphBackwardSolver::SolveFromClip(*m_CompiledRigGraph, *m_Skeleton, *runtimeClip,
                                                   clipDef.FrameRate, m_RigSequence, outError)) {
            return false;
        }
        m_PreviewTimeSeconds = 0.0f;
        m_RigSequence.SampleAtTime(0.0f, *m_CompiledRigGraph, m_ControlState);
        UpdatePreviewPose();
        m_StatusMessage = "Imported clip into Control Rig (" + std::to_string(m_RigSequence.Tracks.size()) + " tracks)";
        m_StatusIsError = false;
        return true;
    }

    bool ControlRigStudioPanel::BakeRigSequenceToClip(const std::filesystem::path& outClipPath,
                                                      const RigBakeOptions& opts,
                                                      std::string* outError) {
        if (!m_Skeleton || !m_CompiledRigGraph) {
            if (outError) *outError = "Skeleton and compiled Control Rig are required to bake clip.";
            return false;
        }
        AnimationClipDefinition baked;
        if (!RigGraphClipBaker::BakeToClip(*m_CompiledRigGraph, *m_Skeleton, m_RigSequence, opts, baked, outError)) {
            return false;
        }
        if (!AnimationAssetCodec::SaveAnimationClip(PathToUtf8(outClipPath), baked, outError)) {
            return false;
        }
        AssetManager::GetOrCreateMetadata(outClipPath);
        m_LastBakedClipPath = outClipPath;
        if (m_OnPublished) m_OnPublished(outClipPath);
        m_StatusMessage = "Baked Control Rig clip: " + baked.Name;
        m_StatusIsError = false;
        return true;
    }

    bool ControlRigStudioPanel::BakeAndOpenInAnimationStudio(const std::filesystem::path& outClipPath,
                                                             const RigBakeOptions& opts,
                                                             std::string* outError) {
        if (!BakeRigSequenceToClip(outClipPath, opts, outError)) {
            return false;
        }
        if (m_OnOpenInAnimationStudio) {
            m_OnOpenInAnimationStudio(outClipPath);
        }
        return true;
    }

} // namespace Kite
