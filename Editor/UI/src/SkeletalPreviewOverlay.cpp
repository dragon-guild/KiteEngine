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
#include <Kite/SkeletalPreviewViewport.hpp>
#include <ImGuizmo.h>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace Kite {
using namespace Kite::AnimationStudioInternal;

namespace {

    std::string ToLowerAscii(std::string_view s) {
        std::string out(s);
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    bool IsRootContainerBone(const std::string& nameLower) {
        return nameLower == "root" ||
               nameLower == "armature" ||
               nameLower.rfind("fbx_node", 0) == 0 ||
               nameLower.rfind("skm_", 0) == 0;
    }

    bool IsVirtualOrIKBone(const std::string& nameLower) {
        return nameLower.rfind("ik_", 0) == 0 ||
               nameLower.rfind("vb_", 0) == 0 ||
               nameLower.find("_ik") != std::string::npos ||
               nameLower == "interaction" ||
               nameLower == "center_of_mass";
    }

    bool IsHelperOrTwistBone(const std::string& nameLower) {
        return nameLower.find("twist") != std::string::npos ||
               nameLower.find("corrective") != std::string::npos ||
               nameLower.find("helper") != std::string::npos ||
               nameLower.find("_bicep") != std::string::npos ||
               nameLower.find("_tricep") != std::string::npos ||
               nameLower.find("_pec") != std::string::npos ||
               nameLower.find("_lat") != std::string::npos ||
               nameLower.find("_out") != std::string::npos;
    }

    enum class BoneSide : uint8_t { Center = 0, Left = 1, Right = 2 };

    BoneSide GetBoneSide(const std::string& nameLower) {
        auto endsWith = [&](std::string_view suffix) {
            return nameLower.size() >= suffix.size() &&
                   nameLower.compare(nameLower.size() - suffix.size(), suffix.size(), suffix) == 0;
        };
        if (endsWith("_l") || endsWith(".l") || endsWith("_left") ||
            nameLower.find("_l_") != std::string::npos ||
            nameLower.find(".l.") != std::string::npos ||
            nameLower.find("left") != std::string::npos) {
            return BoneSide::Left;
        }
        if (endsWith("_r") || endsWith(".r") || endsWith("_right") ||
            nameLower.find("_r_") != std::string::npos ||
            nameLower.find(".r.") != std::string::npos ||
            nameLower.find("right") != std::string::npos) {
            return BoneSide::Right;
        }
        return BoneSide::Center;
    }

    glm::vec3 GetBoneBaseColor(const std::string& nameLower, bool sourceTint) {
        switch (GetBoneSide(nameLower)) {
            case BoneSide::Left:  return glm::vec3(0.32f, 0.76f, 0.96f);
            case BoneSide::Right: return glm::vec3(0.96f, 0.54f, 0.38f);
            case BoneSide::Center:
            default:
                return sourceTint
                    ? glm::vec3(0.94f, 0.78f, 0.52f)
                    : glm::vec3(0.84f, 0.88f, 0.93f);
        }
    }

    ImU32 ToImU32(const glm::vec3& rgb, float alpha) {
        return IM_COL32(
            static_cast<int>(std::clamp(rgb.r, 0.0f, 1.0f) * 255.0f + 0.5f),
            static_cast<int>(std::clamp(rgb.g, 0.0f, 1.0f) * 255.0f + 0.5f),
            static_cast<int>(std::clamp(rgb.b, 0.0f, 1.0f) * 255.0f + 0.5f),
            static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f));
    }

    struct OctahedronVerts {
        glm::vec3 V[6];
    };

    bool BuildOctahedron(const glm::vec3& head,
                         const glm::vec3& tail,
                         float focusRadius,
                         bool isHelper,
                         bool highlighted,
                         OctahedronVerts& out) {
        const glm::vec3 delta = tail - head;
        const float len = glm::length(delta);
        if (!std::isfinite(len) || len <= 1e-4f) return false;
        const glm::vec3 dir = delta / len;
        const glm::vec3 refUp = (std::abs(glm::dot(dir, glm::vec3(0.0f, 1.0f, 0.0f))) > 0.92f)
            ? glm::vec3(0.0f, 0.0f, 1.0f)
            : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 right = glm::normalize(glm::cross(refUp, dir));
        const glm::vec3 up = glm::normalize(glm::cross(dir, right));

        float hw = std::clamp(len * 0.115f, focusRadius * 0.004f, focusRadius * 0.032f);
        if (isHelper) hw *= 0.55f;
        if (highlighted) hw *= 1.22f;

        const glm::vec3 ringCenter = head + dir * (len * 0.16f);
        out.V[0] = head;
        out.V[1] = tail;
        out.V[2] = ringCenter + right * hw;
        out.V[3] = ringCenter + up * hw;
        out.V[4] = ringCenter - right * hw;
        out.V[5] = ringCenter - up * hw;
        return true;
    }

    constexpr int kOctaEdges[12][2] = {
        {0, 2}, {0, 3}, {0, 4}, {0, 5},
        {2, 1}, {3, 1}, {4, 1}, {5, 1},
        {2, 3}, {3, 4}, {4, 5}, {5, 2}
    };

    constexpr int kOctaFaces[8][3] = {
        {0, 3, 2}, {0, 4, 3}, {0, 5, 4}, {0, 2, 5},
        {1, 2, 3}, {1, 3, 4}, {1, 4, 5}, {1, 5, 2}
    };

    void AppendOctahedronWireLines(std::vector<RenderDebugLine>& outLines,
                                   const glm::vec3& head,
                                   const glm::vec3& tail,
                                   float focusRadius,
                                   bool isHelper,
                                   bool highlighted,
                                   const glm::vec4& col) {
        OctahedronVerts oct;
        if (!BuildOctahedron(head, tail, focusRadius, isHelper, highlighted, oct)) return;
        for (const auto& e : kOctaEdges) {
            outLines.push_back({ nullptr, oct.V[e[0]], oct.V[e[1]], col });
        }
    }

    void AppendFloorGrid(std::vector<RenderDebugLine>& outLines) {
        constexpr float kHalf = 2.5f;
        constexpr float kStep = 0.5f;
        constexpr float kY = 0.001f;
        const glm::vec4 majorCol(0.040f, 0.044f, 0.052f, 0.58f);
        const glm::vec4 minorCol(0.060f, 0.064f, 0.072f, 0.35f);
        const glm::vec4 axisXCol(0.550f, 0.140f, 0.130f, 0.68f);
        const glm::vec4 axisZCol(0.130f, 0.280f, 0.550f, 0.68f);

        for (int i = -5; i <= 5; ++i) {
            const float p = static_cast<float>(i) * kStep;
            const bool isAxis = (i == 0);
            const bool isMajor = ((i % 2) == 0);
            const glm::vec4 lineCol = isMajor ? majorCol : minorCol;
            outLines.push_back({ nullptr, glm::vec3(-kHalf, kY, p), glm::vec3(kHalf, kY, p), isAxis ? axisXCol : lineCol });
            outLines.push_back({ nullptr, glm::vec3(p, kY, -kHalf), glm::vec3(p, kY, kHalf), isAxis ? axisZCol : lineCol });
        }
    }

} // namespace

    void SkeletalPreviewViewport::ComputeDebugLines(std::vector<RenderDebugLine>& outLines,
                                                    const std::vector<glm::mat4>& globals,
                                                    const std::string& selectedBone,
                                                    const std::string& hoveredBone) const {
        if (m_ShowPedestal) {
            AppendFloorGrid(outLines);
        }
        if (!m_Skeleton) return;

        const glm::mat4 worldMat = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
        const auto& bones = m_Skeleton->GetBones();
        const bool emit3DBones = (m_ShowBones && m_ImGuiLayer == nullptr);

        if (emit3DBones) {
            const size_t count = std::min(bones.size(), globals.size());
            std::vector<std::string> lowerNames(count);
            std::vector<bool> isContainer(count, false);
            std::vector<bool> isVirtualIK(count, false);
            std::vector<bool> isHelper(count, false);
            std::vector<bool> hasNonHelperChild(count, false);
            std::vector<glm::vec3> positions(count, glm::vec3(0.0f));
            for (size_t i = 0; i < count; ++i) {
                lowerNames[i] = ToLowerAscii(bones[i].Name);
                isContainer[i] = IsRootContainerBone(lowerNames[i]);
                isVirtualIK[i] = IsVirtualOrIKBone(lowerNames[i]);
                isHelper[i] = IsHelperOrTwistBone(lowerNames[i]);
                positions[i] = glm::vec3(worldMat * globals[i][3]);
            }
            for (size_t i = 0; i < count; ++i) {
                const int p = bones[i].ParentID;
                if (p >= 0 && static_cast<size_t>(p) < count && !isHelper[i] && !isContainer[i] && !isVirtualIK[i]) {
                    hasNonHelperChild[static_cast<size_t>(p)] = true;
                }
            }
            const float markerRadius = std::clamp(m_FocusRadius * 0.02f, 0.012f, 0.045f);
            for (size_t i = 0; i < count; ++i) {
                const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
                const glm::vec4 col = selected
                    ? glm::vec4(1.0f, 0.70f, 0.14f, 1.0f)
                    : (hovered ? glm::vec4(1.0f, 0.94f, 0.42f, 1.0f)
                               : glm::vec4(GetBoneBaseColor(lowerNames[i], m_SourceTint), isHelper[i] ? 0.55f : 0.95f));
                const int parentIdx = bones[i].ParentID;
                if (parentIdx < 0 || static_cast<size_t>(parentIdx) >= count) {
                    if (!isVirtualIK[i] || selected || hovered) {
                        AppendWireCross(outLines, positions[i], markerRadius, col);
                    }
                    continue;
                }
                const size_t pIdx = static_cast<size_t>(parentIdx);
                if (isContainer[i] || isVirtualIK[i] || isVirtualIK[pIdx]) continue;
                if (isContainer[pIdx]) {
                    AppendWireCross(outLines, positions[pIdx], markerRadius, glm::vec4(0.65f, 0.72f, 0.80f, 0.7f));
                    outLines.push_back({ nullptr, positions[pIdx], positions[i], glm::vec4(0.65f, 0.72f, 0.80f, 0.6f) });
                    continue;
                }
                AppendOctahedronWireLines(outLines, positions[pIdx], positions[i], m_FocusRadius,
                                          isHelper[i], selected || hovered, col);
                if (!isHelper[i] && !hasNonHelperChild[i]) {
                    const glm::vec3 d = positions[i] - positions[pIdx];
                    const float parentLen = glm::length(d);
                    if (parentLen > 1e-4f) {
                        const float tipLen = std::clamp(parentLen * 0.40f, m_FocusRadius * 0.02f, m_FocusRadius * 0.085f);
                        AppendOctahedronWireLines(outLines, positions[i], positions[i] + (d / parentLen) * tipLen,
                                                  m_FocusRadius, false, selected || hovered, col);
                    }
                }
            }
        }

        if (m_ShowInfluenceAABBs && m_Scene && m_Actor && m_Actor.HasComponent<SkeletalMeshComponent>()) {
            const auto& skm = m_Actor.GetComponent<SkeletalMeshComponent>();
            if (skm.Mesh) {
                const auto bounds = skm.Mesh->GetJointBounds();
                for (size_t i = 0; i < bounds.size() && i < globals.size() && i < bones.size(); ++i) {
                    if (!bounds[i].Valid) continue;
                    const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                    const glm::vec4 col = selected
                        ? glm::vec4(1.0f, 0.55f, 0.15f, 1.0f)
                        : glm::vec4(0.45f, 0.70f, 0.35f, 0.7f);
                    AppendWireAABB(outLines, worldMat * globals[i], bounds[i].Min, bounds[i].Max, col);
                }
            }
        }

        if (m_Socket.Enabled) {
            glm::mat4 socketWorld(1.0f);
            if (GetSocketWorldTransform(socketWorld, globals)) {
                AppendWireTriad(outLines, socketWorld, std::clamp(m_FocusRadius * 0.12f, 0.08f, 0.25f));
            }
        }
    }

    bool SkeletalPreviewViewport::ProjectBoneToNormalized(const std::string& boneName,
                                                          const std::vector<glm::mat4>& globals,
                                                          glm::vec2& outNormXY) const {
        if (!m_Skeleton || boneName.empty()) return false;
        const int boneIdx = m_Skeleton->FindBoneIndex(boneName);
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= globals.size()) return false;

        const glm::mat4 worldMat = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
        const glm::vec3 wPos = glm::vec3(worldMat * globals[static_cast<size_t>(boneIdx)][3]);
        const float aspect = (m_Height > 0) ? (static_cast<float>(m_Width) / static_cast<float>(m_Height)) : 1.0f;
        const PerspectiveCamera cam = BuildCamera(aspect);
        const glm::vec4 clip = cam.GetViewProjectionMatrix() * glm::vec4(wPos, 1.0f);
        if (clip.w <= 1e-5f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        outNormXY = glm::vec2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
        return true;
    }

    SkeletalBonePickResult SkeletalPreviewViewport::PickBoneAtNormalized(float normX,
                                                                         float normY,
                                                                         const std::vector<glm::mat4>& globals,
                                                                         float pickRadiusPx) const {
        SkeletalBonePickResult best;
        if (!m_Skeleton || m_Width == 0 || m_Height == 0) return best;
        const auto& bones = m_Skeleton->GetBones();
        if (globals.size() < bones.size()) return best;

        const glm::mat4 worldMat = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
        const float widthF = static_cast<float>(m_Width);
        const float heightF = static_cast<float>(m_Height);
        const PerspectiveCamera cam = BuildCamera(widthF / std::max(1.0f, heightF));
        const glm::mat4 vp = cam.GetViewProjectionMatrix();
        const glm::vec2 clickPx(normX * widthF, normY * heightF);

        struct ProjectedJoint {
            bool Visible = false;
            glm::vec2 ScreenPx{ 0.0f };
            float Depth = 1e9f;
        };
        std::vector<ProjectedJoint> proj(bones.size());
        for (size_t i = 0; i < bones.size(); ++i) {
            const glm::vec3 wPos = glm::vec3(worldMat * globals[i][3]);
            const glm::vec4 clip = vp * glm::vec4(wPos, 1.0f);
            if (clip.w <= 1e-5f) continue;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            proj[i].Visible = true;
            proj[i].ScreenPx = glm::vec2((ndc.x * 0.5f + 0.5f) * widthF, (0.5f - ndc.y * 0.5f) * heightF);
            proj[i].Depth = ndc.z;
        }

        float bestScore = pickRadiusPx + 1e3f;
        float bestDepth = 1e9f;
        auto consider = [&](int boneIdx, float distPx, float bias, float depth) {
            if (distPx > pickRadiusPx) return;
            const float score = distPx + bias;
            const bool strictlyBetter = (score + 1e-3f < bestScore);
            const bool tieBreak = (std::abs(score - bestScore) <= 1e-3f &&
                (depth + 1e-4f < bestDepth || (std::abs(depth - bestDepth) <= 1e-4f && boneIdx > best.BoneIndex)));
            if (!best.Hit || strictlyBetter || tieBreak) {
                best.Hit = true;
                best.BoneIndex = boneIdx;
                best.BoneName = bones[static_cast<size_t>(boneIdx)].Name;
                best.ScreenDistancePx = distPx;
                bestScore = score;
                bestDepth = depth;
            }
        };

        for (size_t i = 0; i < bones.size(); ++i) {
            if (!proj[i].Visible) continue;
            consider(static_cast<int>(i), glm::length(clickPx - proj[i].ScreenPx), 0.0f, proj[i].Depth);
            const int parentIdx = bones[i].ParentID;
            if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < bones.size() && proj[static_cast<size_t>(parentIdx)].Visible) {
                const SegmentDist2D seg = DistancePointToSegment2D(
                    clickPx, proj[static_cast<size_t>(parentIdx)].ScreenPx, proj[i].ScreenPx);
                const float interpDepth = glm::mix(proj[static_cast<size_t>(parentIdx)].Depth, proj[i].Depth, seg.T);
                const int segOwner = (seg.T < 0.25f) ? parentIdx : static_cast<int>(i);
                consider(segOwner, seg.DistancePx, 0.75f, interpDepth);
            }
        }
        return best;
    }

    void SkeletalPreviewViewport::RenderBoneOverlay(ImDrawList* drawList,
                                                    const ImVec2& imgMin,
                                                    const ImVec2& imgMax,
                                                    const std::vector<glm::mat4>& globals,
                                                    const PerspectiveCamera& camera,
                                                    const std::string& selectedBone,
                                                    const std::string& hoveredBone,
                                                    const std::string& externalHighlightBone) const {
        if (!drawList || !m_Skeleton) return;
        const float imgW = imgMax.x - imgMin.x;
        const float imgH = imgMax.y - imgMin.y;
        if (imgW <= 1.0f || imgH <= 1.0f) return;

        const auto& bones = m_Skeleton->GetBones();
        const size_t count = std::min(bones.size(), globals.size());
        if (count == 0) return;

        const glm::mat4 worldMat = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
        const glm::mat4 vp = camera.GetViewProjectionMatrix();
        const glm::vec3 camPos = camera.GetPosition();
        const glm::mat4 invView = glm::inverse(camera.GetViewMatrix());
        const glm::vec3 camRight = glm::normalize(glm::vec3(invView[0]));
        const glm::vec3 camUp = glm::normalize(glm::vec3(invView[1]));

        auto projectPoint = [&](const glm::vec3& wPos, ImVec2& outScreen, float& outDistSq) -> bool {
            const glm::vec4 clip = vp * glm::vec4(wPos, 1.0f);
            if (!std::isfinite(clip.w) || clip.w <= 1e-5f) return false;
            const glm::vec3 ndc = glm::vec3(clip) / clip.w;
            if (!std::isfinite(ndc.x) || !std::isfinite(ndc.y)) return false;
            outScreen = ImVec2(
                imgMin.x + (ndc.x * 0.5f + 0.5f) * imgW,
                imgMin.y + (0.5f - ndc.y * 0.5f) * imgH);
            const glm::vec3 diff = wPos - camPos;
            outDistSq = glm::dot(diff, diff);
            return true;
        };

        std::vector<std::string> lowerNames(count);
        std::vector<bool> isContainer(count, false);
        std::vector<bool> isVirtualIK(count, false);
        std::vector<bool> isHelper(count, false);
        std::vector<bool> hasNonHelperChild(count, false);
        std::vector<glm::vec3> positions(count, glm::vec3(0.0f));
        std::vector<ImVec2> screenPos(count, ImVec2(0.0f, 0.0f));
        std::vector<float> distSq(count, 0.0f);
        std::vector<bool> visible(count, false);

        for (size_t i = 0; i < count; ++i) {
            lowerNames[i] = ToLowerAscii(bones[i].Name);
            isContainer[i] = IsRootContainerBone(lowerNames[i]);
            isVirtualIK[i] = IsVirtualOrIKBone(lowerNames[i]);
            isHelper[i] = IsHelperOrTwistBone(lowerNames[i]);
            positions[i] = glm::vec3(worldMat * globals[i][3]);
            visible[i] = projectPoint(positions[i], screenPos[i], distSq[i]);
        }
        for (size_t i = 0; i < count; ++i) {
            const int p = bones[i].ParentID;
            if (p >= 0 && static_cast<size_t>(p) < count && !isHelper[i] && !isContainer[i] && !isVirtualIK[i]) {
                hasNonHelperChild[static_cast<size_t>(p)] = true;
            }
        }

        struct BoneSegment {
            glm::vec3 Head{ 0.0f };
            glm::vec3 Tail{ 0.0f };
            bool IsHelper = false;
            bool Selected = false;
            bool Hovered = false;
            bool ExternalHi = false;
            glm::vec3 Color{ 0.84f, 0.88f, 0.93f };
            float MidDistSq = 0.0f;
            bool IsRootAnchor = false;
        };

        std::vector<BoneSegment> segments;
        segments.reserve(count + 16);

        for (size_t i = 0; i < count; ++i) {
            const int parentIdx = bones[i].ParentID;
            if (parentIdx < 0 || static_cast<size_t>(parentIdx) >= count) continue;
            const size_t pIdx = static_cast<size_t>(parentIdx);
            if (isContainer[i] || isVirtualIK[i] || isVirtualIK[pIdx]) continue;

            const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
            const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
            const bool extHi = (!externalHighlightBone.empty() && bones[i].Name == externalHighlightBone);
            const glm::vec3 baseCol = selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (extHi ? glm::vec3(0.30f, 0.95f, 0.88f)
                         : (hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[i], m_SourceTint)));

            BoneSegment seg;
            seg.Head = positions[pIdx];
            seg.Tail = positions[i];
            seg.IsHelper = isContainer[pIdx] ? true : isHelper[i];
            seg.Selected = selected;
            seg.Hovered = hovered;
            seg.ExternalHi = extHi;
            seg.Color = baseCol;
            seg.MidDistSq = glm::dot(0.5f * (seg.Head + seg.Tail) - camPos, 0.5f * (seg.Head + seg.Tail) - camPos);
            seg.IsRootAnchor = isContainer[pIdx];
            segments.push_back(seg);

            if (!seg.IsRootAnchor && !isHelper[i] && !hasNonHelperChild[i]) {
                const glm::vec3 d = positions[i] - positions[pIdx];
                const float parentLen = glm::length(d);
                if (parentLen > 1e-4f) {
                    const float tipLen = std::clamp(parentLen * 0.40f, m_FocusRadius * 0.02f, m_FocusRadius * 0.085f);
                    BoneSegment tipSeg = seg;
                    tipSeg.Head = positions[i];
                    tipSeg.Tail = positions[i] + (d / parentLen) * tipLen;
                    tipSeg.IsHelper = false;
                    tipSeg.MidDistSq = glm::dot(0.5f * (tipSeg.Head + tipSeg.Tail) - camPos, 0.5f * (tipSeg.Head + tipSeg.Tail) - camPos);
                    segments.push_back(tipSeg);
                }
            }
        }

        std::sort(segments.begin(), segments.end(), [](const BoneSegment& a, const BoneSegment& b) {
            if (a.Selected != b.Selected) return !a.Selected;
            if (a.ExternalHi != b.ExternalHi) return !a.ExternalHi;
            if (a.Hovered != b.Hovered) return !a.Hovered;
            return a.MidDistSq > b.MidDistSq;
        });

        drawList->PushClipRect(imgMin, imgMax, true);

        const ImU32 darkOutline = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.90f));
        const ImU32 softOutline = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.49f));
        const ImU32 selectedBorder = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::AccentPrimaryHover, 0.96f));
        const ImU32 hoveredBorder = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BrandAmberLight, 0.96f));
        const ImU32 extBorder = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::CompileCyan, 0.96f));

        for (const auto& seg : segments) {
            if (seg.IsRootAnchor) {
                ImVec2 s0, s1;
                float d0 = 0.0f, d1 = 0.0f;
                if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;
                const float r = 5.5f;
                const ImVec2 diamond[4] = {
                    ImVec2(s0.x, s0.y - r), ImVec2(s0.x + r, s0.y),
                    ImVec2(s0.x, s0.y + r), ImVec2(s0.x - r, s0.y)
                };
                drawList->AddPolyline(diamond, 4, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.75f)), ImDrawFlags_Closed, 2.4f);
                drawList->AddPolyline(diamond, 4, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::InfoBlue, 0.75f)), ImDrawFlags_Closed, 1.2f);
                continue;
            }
            const bool hi = seg.Selected || seg.Hovered || seg.ExternalHi;
            if (m_BoneDisplayStyle == SkeletalBoneDisplayStyle::Stick) {
                ImVec2 s0, s1;
                float d0 = 0.0f, d1 = 0.0f;
                if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;
                drawList->AddLine(s0, s1, seg.IsHelper ? softOutline : darkOutline, hi ? 5.2f : (seg.IsHelper ? 2.6f : 4.0f));
                drawList->AddLine(s0, s1, ToImU32(seg.Color, hi ? 1.0f : (seg.IsHelper ? 0.45f : 0.92f)), hi ? 3.0f : (seg.IsHelper ? 1.2f : 2.1f));
                continue;
            }

            OctahedronVerts oct;
            if (!BuildOctahedron(seg.Head, seg.Tail, m_FocusRadius, seg.IsHelper, hi, oct)) continue;
            ImVec2 sp[6];
            float sd[6];
            bool allOk = true;
            for (int v = 0; v < 6; ++v) {
                if (!projectPoint(oct.V[v], sp[v], sd[v])) { allOk = false; break; }
            }
            if (!allOk) continue;

            if (m_BoneDisplayStyle == SkeletalBoneDisplayStyle::Wire) {
                const ImU32 innerCol = ToImU32(seg.Color, hi ? 1.0f : (seg.IsHelper ? 0.40f : 0.85f));
                for (const auto& e : kOctaEdges) {
                    drawList->AddLine(sp[e[0]], sp[e[1]], seg.IsHelper ? softOutline : darkOutline, hi ? 2.8f : 2.0f);
                    drawList->AddLine(sp[e[0]], sp[e[1]], innerCol, hi ? 1.6f : 1.2f);
                }
                continue;
            }

            const float fillAlpha = seg.Selected ? 0.86f : (seg.ExternalHi ? 0.80f : (seg.Hovered ? 0.78f : (seg.IsHelper ? 0.26f : 0.62f)));
            const ImU32 edgeCol = seg.Selected ? selectedBorder : (seg.ExternalHi ? extBorder : (seg.Hovered ? hoveredBorder : (seg.IsHelper ? softOutline : darkOutline)));
            const float edgeThick = hi ? 2.0f : (seg.IsHelper ? 1.0f : 1.35f);
            struct FaceDraw { int Indices[3]; float DistSq; ImU32 Fill; };
            FaceDraw faces[8];
            int faceCount = 0;
            for (int f = 0; f < 8; ++f) {
                const glm::vec3& a = oct.V[kOctaFaces[f][0]];
                const glm::vec3& b = oct.V[kOctaFaces[f][1]];
                const glm::vec3& c = oct.V[kOctaFaces[f][2]];
                const glm::vec3 centroid = (a + b + c) * (1.0f / 3.0f);
                const glm::vec3 toCam = camPos - centroid;
                const float dSq = glm::dot(toCam, toCam);
                if (dSq <= 1e-8f) continue;
                glm::vec3 n = glm::cross(b - a, c - a);
                const float nLen = glm::length(n);
                if (nLen <= 1e-8f) continue;
                n /= nLen;
                const glm::vec3 viewDir = toCam * (1.0f / std::sqrt(dSq));
                if (glm::dot(n, viewDir) <= 0.0f) continue;
                const glm::vec3 lightDir = glm::normalize(camRight * 0.35f + camUp * 0.55f + viewDir * 0.75f);
                const float shade = 0.52f + 0.48f * std::clamp(glm::dot(n, lightDir), 0.0f, 1.0f);
                faces[faceCount++] = { { kOctaFaces[f][0], kOctaFaces[f][1], kOctaFaces[f][2] }, dSq, ToImU32(seg.Color * shade, fillAlpha) };
            }
            std::sort(faces, faces + faceCount, [](const FaceDraw& a, const FaceDraw& b) { return a.DistSq > b.DistSq; });
            for (int f = 0; f < faceCount; ++f) {
                drawList->AddTriangleFilled(sp[faces[f].Indices[0]], sp[faces[f].Indices[1]], sp[faces[f].Indices[2]], faces[f].Fill);
            }
            for (const auto& e : kOctaEdges) {
                drawList->AddLine(sp[e[0]], sp[e[1]], edgeCol, edgeThick);
            }
        }

        // Joint markers
        for (size_t i = 0; i < count; ++i) {
            if (!visible[i] || isContainer[i]) continue;
            const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
            const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
            const bool extHi = (!externalHighlightBone.empty() && bones[i].Name == externalHighlightBone);
            if (isVirtualIK[i] && !selected && !hovered && !extHi) continue;
            const float dist = std::sqrt(std::max(distSq[i], 1e-4f));
            float radius = std::clamp((m_FocusRadius * 0.018f / dist) * (imgH * 0.9f), 2.5f, 6.0f);
            if (isHelper[i]) radius *= 0.72f;
            if (selected || extHi) radius = std::max(radius * 1.35f, 4.5f);
            else if (hovered) radius = std::max(radius * 1.25f, 4.0f);
            const glm::vec3 col = selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (extHi ? glm::vec3(0.30f, 0.95f, 0.88f)
                         : (hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[i], m_SourceTint)));
            const float alpha = (selected || extHi) ? 1.0f : (hovered ? 0.96f : (isHelper[i] ? 0.48f : 0.90f));
            drawList->AddCircleFilled(screenPos[i], radius, ToImU32(col * 0.92f, alpha), 12);
            drawList->AddCircle(screenPos[i], radius, selected ? selectedBorder : (extHi ? extBorder : (hovered ? hoveredBorder : darkOutline)), 12,
                                (selected || hovered || extHi) ? 1.8f : 1.15f);
        }

        auto drawPill = [&](const std::string& name, ImU32 borderCol, ImU32 textCol) {
            if (name.empty()) return;
            const int idx = m_Skeleton->FindBoneIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= count || !visible[static_cast<size_t>(idx)]) return;
            const ImVec2 anchor = screenPos[static_cast<size_t>(idx)];
            const ImVec2 textSize = ImGui::CalcTextSize(name.c_str());
            const float padX = 6.0f, padY = 3.0f;
            ImVec2 bMin(anchor.x + 11.0f, anchor.y - textSize.y * 0.5f - padY);
            ImVec2 bMax(bMin.x + textSize.x + padX * 2.0f, bMin.y + textSize.y + padY * 2.0f);
            if (bMax.x > imgMax.x - 4.0f) {
                const float w = bMax.x - bMin.x;
                bMin.x = anchor.x - 11.0f - w;
                bMax.x = bMin.x + w;
            }
            bMin.y = std::clamp(bMin.y, imgMin.y + 4.0f, imgMax.y - (textSize.y + padY * 2.0f) - 4.0f);
            bMax.y = bMin.y + textSize.y + padY * 2.0f;
            drawList->AddRectFilled(bMin, bMax, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.86f)), 4.0f);
            drawList->AddRect(bMin, bMax, borderCol, 4.0f, 0, 1.2f);
            drawList->AddText(ImVec2(bMin.x + padX, bMin.y + padY), textCol, name.c_str());
        };

        if (!externalHighlightBone.empty() && externalHighlightBone != selectedBone) {
            drawPill(externalHighlightBone, extBorder, EditorTheme::ToU32(EditorTheme::CompileCyan));
        }
        if (!hoveredBone.empty() && hoveredBone != selectedBone && hoveredBone != externalHighlightBone) {
            drawPill(hoveredBone, hoveredBorder, EditorTheme::ToU32(EditorTheme::BrandAmberLight));
        }
        if (!selectedBone.empty()) {
            drawPill(selectedBone, selectedBorder, EditorTheme::ToU32(EditorTheme::AccentPrimaryHover));
        }

        drawList->PopClipRect();
    }

    bool SkeletalPreviewViewport::RenderViewportPane(const char* id,
                                                     float width,
                                                     float height,
                                                     const std::vector<glm::mat4>& globals,
                                                     const std::vector<RenderDebugLine>& extraDebugLines,
                                                     std::string& inOutSelectedBone,
                                                     std::string& inOutHoveredBone,
                                                     bool allowBonePick,
                                                     const std::string& externalHighlightBone,
                                                     bool suppressNavigation) {
        bool selectionChanged = false;
        const float safeW = std::max(64.0f, width);
        const float safeH = std::max(64.0f, height);

        SetSize(static_cast<uint32_t>(safeW), static_cast<uint32_t>(safeH));
        RenderToTarget(globals, extraDebugLines, inOutSelectedBone, inOutHoveredBone,
                       ImGui::GetCurrentContext() ? std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f) : 0.0f);

        ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgInput);
        ImGui::BeginChild(id, ImVec2(safeW, safeH), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        const ImVec2 imgMin = ImGui::GetCursorScreenPos();
        const ImVec2 imgSize = ImGui::GetContentRegionAvail();
        const ImVec2 imgMax(imgMin.x + imgSize.x, imgMin.y + imgSize.y);

        if (m_RHIViewport && m_RHIViewport->IsValid()) {
            const uint64_t texId = m_RHIViewport->GetImTextureID();
            if (texId != 0) {
                ImGui::Image(static_cast<ImTextureID>(texId), imgSize, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
            } else {
                ImGui::Dummy(imgSize);
            }
        } else {
            ImGui::Dummy(imgSize);
        }

        const bool vpHovered = ImGui::IsItemHovered() && !suppressNavigation;
        ImGuiIO& io = ImGui::GetIO();
        bool camChanged = false;

        if (vpHovered) {
            if (std::abs(io.MouseWheel) > 1e-4f) {
                m_Camera.Zoom = std::clamp(m_Camera.Zoom * (1.0f - io.MouseWheel * 0.1f), 0.25f, 4.0f);
                camChanged = true;
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                m_CameraNavigating = true;
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && allowBonePick) {
                m_ClickDown = true;
                m_ClickMoved = false;
                m_ClickStartPos = io.MousePos;
            }
        }

        if (m_CameraNavigating) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                if (std::abs(io.MouseDelta.x) > 0.01f || std::abs(io.MouseDelta.y) > 0.01f) {
                    m_Camera.YawDeg -= io.MouseDelta.x * 0.45f;
                    m_Camera.PitchDeg = std::clamp(m_Camera.PitchDeg + io.MouseDelta.y * 0.35f, -85.0f, 85.0f);
                    camChanged = true;
                }
            } else {
                m_CameraNavigating = false;
            }
        } else if (vpHovered && ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            const float aspect = imgSize.x / std::max(1.0f, imgSize.y);
            const PerspectiveCamera cam = BuildCamera(aspect);
            const glm::mat4 invView = glm::inverse(cam.GetViewMatrix());
            const glm::vec3 camRight = glm::normalize(glm::vec3(invView[0]));
            const glm::vec3 camUp = glm::normalize(glm::vec3(invView[1]));
            const float panScale = m_FocusRadius * m_Camera.Zoom * 0.0025f;
            if (std::abs(io.MouseDelta.x) > 0.01f || std::abs(io.MouseDelta.y) > 0.01f) {
                m_Camera.PanOffset -= camRight * (io.MouseDelta.x * panScale);
                m_Camera.PanOffset += camUp * (io.MouseDelta.y * panScale);
                camChanged = true;
            }
        }

        if (m_ClickDown && allowBonePick) {
            const float dx = io.MousePos.x - m_ClickStartPos.x;
            const float dy = io.MousePos.y - m_ClickStartPos.y;
            if ((dx * dx + dy * dy) > 16.0f) {
                m_ClickMoved = true;
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (!m_ClickMoved && imgSize.x > 1.0f && imgSize.y > 1.0f) {
                    const float nx = (io.MousePos.x - imgMin.x) / imgSize.x;
                    const float ny = (io.MousePos.y - imgMin.y) / imgSize.y;
                    const SkeletalBonePickResult pick = PickBoneAtNormalized(nx, ny, globals, 14.0f);
                    if (pick.Hit && pick.BoneName != inOutSelectedBone) {
                        inOutSelectedBone = pick.BoneName;
                        selectionChanged = true;
                    }
                }
                m_ClickDown = false;
            }
        }

        if (vpHovered && allowBonePick && m_ShowBones && !m_CameraNavigating && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            const float nx = (io.MousePos.x - imgMin.x) / imgSize.x;
            const float ny = (io.MousePos.y - imgMin.y) / imgSize.y;
            const SkeletalBonePickResult pick = PickBoneAtNormalized(nx, ny, globals, 12.0f);
            inOutHoveredBone = pick.Hit ? pick.BoneName : std::string{};
        } else if (!vpHovered) {
            inOutHoveredBone.clear();
        }

        if (camChanged && m_OnCameraChanged) {
            m_OnCameraChanged(m_Camera);
        }

        if (m_ShowBones && m_Skeleton) {
            const float aspect = imgSize.x / std::max(1.0f, imgSize.y);
            const PerspectiveCamera cam = BuildCamera(aspect);
            RenderBoneOverlay(ImGui::GetWindowDrawList(), imgMin, imgMax, globals, cam,
                              inOutSelectedBone, inOutHoveredBone, externalHighlightBone);
        }

        ImGui::EndChild();
        ImGui::PopStyleColor();
        return selectionChanged;
    }

    void SkeletalPreviewViewport::SetFKBoneOverride(const std::string& boneName, const FKBoneOverride& ov) {
        if (boneName.empty()) return;
        if (!ov.HasTranslation && !ov.HasRotation) {
            m_FKBoneOverrides.erase(boneName);
            return;
        }
        m_FKBoneOverrides[boneName] = ov;
    }

    const FKBoneOverride* SkeletalPreviewViewport::GetFKBoneOverride(const std::string& boneName) const {
        const auto it = m_FKBoneOverrides.find(boneName);
        return (it != m_FKBoneOverrides.end()) ? &it->second : nullptr;
    }

    void SkeletalPreviewViewport::ResetBoneOverride(const std::string& boneName) {
        if (boneName.empty()) return;
        m_FKBoneOverrides.erase(boneName);
    }

    void SkeletalPreviewViewport::ResetAllBoneOverrides() {
        m_FKBoneOverrides.clear();
        m_FKGizmoDragging = false;
        m_FKGizmoDragBone.clear();
    }

    void SkeletalPreviewViewport::ApplyFKOverridesToPose(AnimationPose& inOutPose) const {
        if (!m_Skeleton || m_FKBoneOverrides.empty()) return;
        const size_t boneCount = std::min(m_Skeleton->GetBoneCount(), inOutPose.Transforms.size());
        for (const auto& [name, ov] : m_FKBoneOverrides) {
            const int idx = m_Skeleton->FindBoneIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= boneCount) continue;
            BoneTransform& xf = inOutPose.Transforms[static_cast<size_t>(idx)];
            if (ov.HasTranslation) {
                xf.Translation += ov.TranslationDelta;
            }
            if (ov.HasRotation) {
                xf.Rotation = glm::normalize(ov.RotationDelta * xf.Rotation);
            }
        }
    }

    bool SkeletalPreviewViewport::ComputePosedGlobalsWithOverrides(const AnimationPose& basePose,
                                                                   std::vector<glm::mat4>& outGlobals) const {
        if (!m_Skeleton || m_Skeleton->GetBoneCount() == 0) {
            outGlobals.clear();
            return false;
        }
        AnimationPose posed = basePose;
        if (posed.Transforms.size() != m_Skeleton->GetBoneCount()) {
            posed.InitFromSkeletonBindPose(*m_Skeleton);
        }
        ApplyFKOverridesToPose(posed);
        return posed.ComputeGlobalMatrices(*m_Skeleton, outGlobals);
    }

    void SkeletalPreviewViewport::DrawFKBoneImGuizmo(ImDrawList* dl,
                                                     const ImVec2& imgMin,
                                                     const ImVec2& imgMax,
                                                     const PerspectiveCamera& cam,
                                                     const std::string& selectedBone,
                                                     const AnimationPose& basePose,
                                                     bool& inOutHudHovered) {
        if (!m_FKGizmoEnabled || !dl || !m_Skeleton || selectedBone.empty()) {
            m_FKGizmoDragging = false;
            return;
        }
        const int boneIdx = m_Skeleton->FindBoneIndex(selectedBone);
        if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= m_Skeleton->GetBoneCount()) {
            m_FKGizmoDragging = false;
            return;
        }

        AnimationPose posed = basePose;
        if (posed.Transforms.size() != m_Skeleton->GetBoneCount()) {
            posed.InitFromSkeletonBindPose(*m_Skeleton);
        }
        ApplyFKOverridesToPose(posed);

        std::vector<glm::mat4> globals;
        if (!posed.ComputeGlobalMatrices(*m_Skeleton, globals) || static_cast<size_t>(boneIdx) >= globals.size()) {
            return;
        }

        const glm::mat4 actorWorld = (m_Scene && m_Actor) ? m_Scene->GetWorldTransform(m_Actor) : glm::mat4(1.0f);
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
        const ImGuizmo::OPERATION op = (m_FKGizmoOperation == 0) ? ImGuizmo::TRANSLATE : ImGuizmo::ROTATE;
        const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                                                  op, ImGuizmo::LOCAL, glm::value_ptr(editMat));
        const bool usingGizmo = ImGuizmo::IsUsing();
        const bool overGizmo = ImGuizmo::IsOver();
        if (usingGizmo || overGizmo) {
            inOutHudHovered = true;
        }

        if (changed) {
            const glm::mat4 newLocalMat = glm::inverse(parentWorld) * editMat;
            BoneTransform newLocal;
            newLocal.Translation = glm::vec3(newLocalMat[3]);
            const glm::vec3 sx = glm::vec3(newLocalMat[0]);
            const glm::vec3 sy = glm::vec3(newLocalMat[1]);
            const glm::vec3 sz = glm::vec3(newLocalMat[2]);
            newLocal.Scale = glm::vec3(glm::length(sx), glm::length(sy), glm::length(sz));
            glm::mat3 rotM(1.0f);
            if (newLocal.Scale.x > 1e-6f) rotM[0] = sx / newLocal.Scale.x;
            if (newLocal.Scale.y > 1e-6f) rotM[1] = sy / newLocal.Scale.y;
            if (newLocal.Scale.z > 1e-6f) rotM[2] = sz / newLocal.Scale.z;
            newLocal.Rotation = glm::normalize(glm::quat_cast(rotM));

            BoneTransform baseLocal;
            if (static_cast<size_t>(boneIdx) < basePose.Transforms.size()) {
                baseLocal = basePose.Transforms[static_cast<size_t>(boneIdx)];
            } else if (bone) {
                bone->GetBindTransform(baseLocal);
            }

            FKBoneOverride ov;
            const glm::vec3 tDelta = newLocal.Translation - baseLocal.Translation;
            const glm::quat rDelta = glm::normalize(newLocal.Rotation * glm::inverse(glm::normalize(baseLocal.Rotation)));
            if (m_FKGizmoOperation == 0) {
                ov = m_FKBoneOverrides[selectedBone];
                ov.TranslationDelta = tDelta;
                ov.HasTranslation = (glm::length(tDelta) > 1e-5f);
            } else {
                ov = m_FKBoneOverrides[selectedBone];
                ov.RotationDelta = rDelta;
                ov.HasRotation = (std::abs(rDelta.w) < 0.99999f);
            }
            SetFKBoneOverride(selectedBone, ov);

            m_FKGizmoDragging = true;
            m_FKGizmoDragBone = selectedBone;
            m_FKGizmoLastLocal = newLocal;
        } else if (m_FKGizmoDragging && !usingGizmo) {
            m_FKGizmoDragging = false;
            if (m_OnFKPoseCommitted && !m_FKGizmoDragBone.empty()) {
                m_OnFKPoseCommitted(m_FKGizmoDragBone, m_FKGizmoLastLocal);
            }
            m_FKGizmoDragBone.clear();
        }
    }

} // namespace Kite
