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

        glm::vec3 GetBoneBaseColor(const std::string& nameLower, bool isSourceViewport) {
            switch (GetBoneSide(nameLower)) {
                case BoneSide::Left:  return glm::vec3(0.32f, 0.76f, 0.96f);
                case BoneSide::Right: return glm::vec3(0.96f, 0.54f, 0.38f);
                case BoneSide::Center:
                default:
                    return isSourceViewport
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
            glm::vec3 V[6]; // 0=Head, 1=Tail, 2..5=Ring
            float HalfWidth = 0.0f;
            float Length = 0.0f;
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
            out.HalfWidth = hw;
            out.Length = len;
            return true;
        }

        // 12 edges of an octahedron (4 head->ring, 4 ring->tail, 4 ring loop)
        constexpr int kOctaEdges[12][2] = {
            {0, 2}, {0, 3}, {0, 4}, {0, 5},
            {2, 1}, {3, 1}, {4, 1}, {5, 1},
            {2, 3}, {3, 4}, {4, 5}, {5, 2}
        };

        // 8 outward-oriented faces of the octahedron (CCW when viewed from outside)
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

        void AppendStudioFloorGrid(std::vector<RenderDebugLine>& outLines) {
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

                // Line parallel to X (constant Z = p)
                outLines.push_back({ nullptr, glm::vec3(-kHalf, kY, p), glm::vec3(kHalf, kY, p), isAxis ? axisXCol : lineCol });
                // Line parallel to Z (constant X = p)
                outLines.push_back({ nullptr, glm::vec3(p, kY, -kHalf), glm::vec3(p, kY, kHalf), isAxis ? axisZCol : lineCol });
            }
        }

        void AppendSkeletonDebugLines(std::vector<RenderDebugLine>& outLines,
                                      const Skeleton* skel,
                                      const Scene* scene,
                                      Entity actor,
                                      const std::vector<glm::mat4>& globals,
                                      float focusRadius,
                                      bool showBones,
                                      bool showAABBs,
                                      const std::string& selectedBone,
                                      const std::string& hoveredBone,
                                      const glm::vec4& defaultColor) {
            if (!skel) return;
            const glm::mat4 worldMat = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
            const auto& bones = skel->GetBones();

            if (showBones) {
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

                const float markerRadius = std::clamp(focusRadius * 0.02f, 0.012f, 0.045f);
                for (size_t i = 0; i < count; ++i) {
                    const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                    const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
                    const glm::vec4 col = selected
                        ? glm::vec4(1.0f, 0.70f, 0.14f, 1.0f)
                        : (hovered ? glm::vec4(1.0f, 0.94f, 0.42f, 1.0f)
                                   : glm::vec4(GetBoneBaseColor(lowerNames[i], defaultColor.r > defaultColor.b), isHelper[i] ? 0.55f : 0.95f));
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
                    AppendOctahedronWireLines(outLines, positions[pIdx], positions[i], focusRadius,
                                              isHelper[i], selected || hovered, col);
                    if (!isHelper[i] && !hasNonHelperChild[i]) {
                        const glm::vec3 d = positions[i] - positions[pIdx];
                        const float parentLen = glm::length(d);
                        if (parentLen > 1e-4f) {
                            const float tipLen = std::clamp(parentLen * 0.40f, focusRadius * 0.02f, focusRadius * 0.085f);
                            const glm::vec3 tip = positions[i] + (d / parentLen) * tipLen;
                            AppendOctahedronWireLines(outLines, positions[i], tip, focusRadius,
                                                      false, selected || hovered, col);
                        }
                    }
                }
            }
            if (showAABBs && scene && actor && actor.HasComponent<SkeletalMeshComponent>()) {
                const auto& skm = actor.GetComponent<SkeletalMeshComponent>();
                if (skm.Mesh) {
                    const auto bounds = skm.Mesh->GetJointBounds();
                    for (size_t i = 0; i < bounds.size() && i < globals.size() && i < bones.size(); ++i) {
                        if (!bounds[i].Valid) continue;
                        const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                        const glm::vec4 col = selected ? glm::vec4(1.0f, 0.55f, 0.15f, 1.0f) : glm::vec4(0.45f, 0.70f, 0.35f, 0.7f);
                        AppendWireAABB(outLines, worldMat * globals[i], bounds[i].Min, bounds[i].Max, col);
                    }
                }
            }
        }
    }

    void AnimationStudioPanel::RenderViewportBoneOverlay(ImDrawList* drawList,
                                                         const ImVec2& imgMin,
                                                         const ImVec2& imgMax,
                                                         const Skeleton* skel,
                                                         const Scene* scene,
                                                         Entity actor,
                                                         const std::vector<glm::mat4>& globals,
                                                         const PerspectiveCamera& camera,
                                                         float focusRadius,
                                                         const std::string& selectedBone,
                                                         const std::string& hoveredBone,
                                                         bool isSourceViewport) const {
        if (!drawList || !skel) return;
        const float imgW = imgMax.x - imgMin.x;
        const float imgH = imgMax.y - imgMin.y;
        if (imgW <= 1.0f || imgH <= 1.0f) return;

        const auto& bones = skel->GetBones();
        const size_t count = std::min(bones.size(), globals.size());
        if (count == 0) return;

        const glm::mat4 worldMat = (scene && actor) ? scene->GetWorldTransform(actor) : glm::mat4(1.0f);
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
            size_t OwnerIdx = 0;
            bool IsHelper = false;
            bool Selected = false;
            bool Hovered = false;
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
            const glm::vec3 baseCol = selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[i], isSourceViewport));

            if (isContainer[pIdx]) {
                BoneSegment seg;
                seg.Head = positions[pIdx];
                seg.Tail = positions[i];
                seg.OwnerIdx = i;
                seg.IsHelper = true;
                seg.Selected = selected;
                seg.Hovered = hovered;
                seg.Color = baseCol;
                const glm::vec3 mid = 0.5f * (seg.Head + seg.Tail);
                seg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                seg.IsRootAnchor = true;
                segments.push_back(seg);
                continue;
            }

            {
                BoneSegment seg;
                seg.Head = positions[pIdx];
                seg.Tail = positions[i];
                seg.OwnerIdx = i;
                seg.IsHelper = isHelper[i];
                seg.Selected = selected;
                seg.Hovered = hovered;
                seg.Color = baseCol;
                const glm::vec3 mid = 0.5f * (seg.Head + seg.Tail);
                seg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                segments.push_back(seg);
            }

            // Synthesize a short Blender-style tip bone for anatomical leaf joints (e.g. head, ball_l/r, fingers)
            if (!isHelper[i] && !hasNonHelperChild[i]) {
                const glm::vec3 d = positions[i] - positions[pIdx];
                const float parentLen = glm::length(d);
                if (parentLen > 1e-4f) {
                    const float tipLen = std::clamp(parentLen * 0.40f, focusRadius * 0.02f, focusRadius * 0.085f);
                    BoneSegment tipSeg;
                    tipSeg.Head = positions[i];
                    tipSeg.Tail = positions[i] + (d / parentLen) * tipLen;
                    tipSeg.OwnerIdx = i;
                    tipSeg.IsHelper = false;
                    tipSeg.Selected = selected;
                    tipSeg.Hovered = hovered;
                    tipSeg.Color = baseCol;
                    const glm::vec3 mid = 0.5f * (tipSeg.Head + tipSeg.Tail);
                    tipSeg.MidDistSq = glm::dot(mid - camPos, mid - camPos);
                    segments.push_back(tipSeg);
                }
            }
        }

        // Depth-sort back-to-front (largest distance first)
        std::sort(segments.begin(), segments.end(), [](const BoneSegment& a, const BoneSegment& b) {
            if (a.Selected != b.Selected) return !a.Selected; // draw selected last (on top)
            if (a.Hovered != b.Hovered) return !a.Hovered;
            return a.MidDistSq > b.MidDistSq;
        });

        drawList->PushClipRect(imgMin, imgMax, true);

        const ImU32 darkOutline = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.90f));
        const ImU32 softOutline = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.49f));
        const ImU32 selectedBorder = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::AccentPrimaryHover, 0.96f));
        const ImU32 hoveredBorder = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BrandAmberLight, 0.96f));

        if (m_ShowBones) {
        // Draw subtle dashed root anchor lines + floor diamond
        for (const auto& seg : segments) {
            if (!seg.IsRootAnchor) continue;
            ImVec2 s0, s1;
            float d0 = 0.0f, d1 = 0.0f;
            if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;

            // Floor diamond at root joint
            const float r = 5.5f;
            const ImVec2 diamond[4] = {
                ImVec2(s0.x, s0.y - r),
                ImVec2(s0.x + r, s0.y),
                ImVec2(s0.x, s0.y + r),
                ImVec2(s0.x - r, s0.y)
            };
            drawList->AddPolyline(diamond, 4, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.75f)), ImDrawFlags_Closed, 2.4f);
            drawList->AddPolyline(diamond, 4, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::InfoBlue, 0.75f)), ImDrawFlags_Closed, 1.2f);

            // Dashed translucent anchor line from root to pelvis
            const float dx = s1.x - s0.x;
            const float dy = s1.y - s0.y;
            const float pxLen = std::sqrt(dx * dx + dy * dy);
            if (pxLen > 2.0f) {
                const int steps = std::clamp(static_cast<int>(pxLen / 10.0f), 2, 24);
                const ImU32 anchorCol = IM_COL32(170, 195, 220, seg.Selected ? 210 : 110);
                for (int k = 0; k < steps; k += 2) {
                    const float t0 = static_cast<float>(k) / static_cast<float>(steps);
                    const float t1 = std::min(1.0f, static_cast<float>(k + 1) / static_cast<float>(steps));
                    drawList->AddLine(
                        ImVec2(s0.x + dx * t0, s0.y + dy * t0),
                        ImVec2(s0.x + dx * t1, s0.y + dy * t1),
                        anchorCol, 1.2f);
                }
            }
        }

        if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Octahedral) {
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                OctahedronVerts oct;
                if (!BuildOctahedron(seg.Head, seg.Tail, focusRadius, seg.IsHelper, seg.Selected || seg.Hovered, oct)) {
                    continue;
                }
                ImVec2 sp[6];
                float sd[6];
                bool allOk = true;
                for (int v = 0; v < 6; ++v) {
                    if (!projectPoint(oct.V[v], sp[v], sd[v])) {
                        allOk = false;
                        break;
                    }
                }
                if (!allOk) continue;

                const float fillAlpha = seg.Selected ? 0.86f : (seg.Hovered ? 0.78f : (seg.IsHelper ? 0.26f : 0.62f));
                const ImU32 edgeCol = seg.Selected ? selectedBorder
                                    : (seg.Hovered ? hoveredBorder : (seg.IsHelper ? softOutline : darkOutline));
                const float edgeThickness = (seg.Selected || seg.Hovered) ? 2.0f : (seg.IsHelper ? 1.0f : 1.35f);

                struct FaceDraw {
                    int Indices[3];
                    float DistSq;
                    ImU32 Fill;
                };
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
                    faces[faceCount++] = {
                        { kOctaFaces[f][0], kOctaFaces[f][1], kOctaFaces[f][2] },
                        dSq,
                        ToImU32(seg.Color * shade, fillAlpha)
                    };
                }
                std::sort(faces, faces + faceCount, [](const FaceDraw& a, const FaceDraw& b) {
                    return a.DistSq > b.DistSq;
                });
                for (int f = 0; f < faceCount; ++f) {
                    drawList->AddTriangleFilled(
                        sp[faces[f].Indices[0]],
                        sp[faces[f].Indices[1]],
                        sp[faces[f].Indices[2]],
                        faces[f].Fill);
                }
                for (const auto& e : kOctaEdges) {
                    drawList->AddLine(sp[e[0]], sp[e[1]], edgeCol, edgeThickness);
                }
            }
        } else if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Stick) {
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                ImVec2 s0, s1;
                float d0 = 0.0f, d1 = 0.0f;
                if (!projectPoint(seg.Head, s0, d0) || !projectPoint(seg.Tail, s1, d1)) continue;
                const float outerW = seg.Selected ? 5.5f : (seg.Hovered ? 5.0f : (seg.IsHelper ? 2.6f : 4.0f));
                const float innerW = seg.Selected ? 3.2f : (seg.Hovered ? 2.8f : (seg.IsHelper ? 1.2f : 2.1f));
                const float alpha = seg.Selected ? 1.0f : (seg.Hovered ? 0.96f : (seg.IsHelper ? 0.45f : 0.92f));
                drawList->AddLine(s0, s1, seg.IsHelper ? softOutline : darkOutline, outerW);
                drawList->AddLine(s0, s1, ToImU32(seg.Color, alpha), innerW);
            }
        } else { // Wire
            for (const auto& seg : segments) {
                if (seg.IsRootAnchor) continue;
                OctahedronVerts oct;
                if (!BuildOctahedron(seg.Head, seg.Tail, focusRadius, seg.IsHelper, seg.Selected || seg.Hovered, oct)) {
                    continue;
                }
                ImVec2 sp[6];
                float sd[6];
                bool allOk = true;
                for (int v = 0; v < 6; ++v) {
                    if (!projectPoint(oct.V[v], sp[v], sd[v])) {
                        allOk = false;
                        break;
                    }
                }
                if (!allOk) continue;
                const float alpha = seg.Selected ? 1.0f : (seg.Hovered ? 0.95f : (seg.IsHelper ? 0.40f : 0.85f));
                const float outerW = (seg.Selected || seg.Hovered) ? 2.8f : (seg.IsHelper ? 1.6f : 2.2f);
                const float innerW = (seg.Selected || seg.Hovered) ? 1.6f : (seg.IsHelper ? 0.9f : 1.25f);
                const ImU32 innerCol = ToImU32(seg.Color, alpha);
                for (const auto& e : kOctaEdges) {
                    drawList->AddLine(sp[e[0]], sp[e[1]], seg.IsHelper ? softOutline : darkOutline, outerW);
                    drawList->AddLine(sp[e[0]], sp[e[1]], innerCol, innerW);
                }
            }
        }

        // Depth-sorted joint spheres (drawn on top of bone bodies)
        struct JointDraw {
            size_t Index;
            float DistSq;
            bool Selected;
            bool Hovered;
            bool IsHelper;
        };
        std::vector<JointDraw> joints;
        joints.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!visible[i] || isContainer[i]) continue;
            const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
            const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
            if (isVirtualIK[i] && !selected && !hovered) continue;
            joints.push_back({
                i,
                distSq[i],
                selected,
                hovered,
                isHelper[i]
            });
        }
        std::sort(joints.begin(), joints.end(), [](const JointDraw& a, const JointDraw& b) {
            if (a.Selected != b.Selected) return !a.Selected;
            if (a.Hovered != b.Hovered) return !a.Hovered;
            return a.DistSq > b.DistSq;
        });

        for (const auto& j : joints) {
            const float dist = std::sqrt(std::max(j.DistSq, 1e-4f));
            const float approxPx = (focusRadius * 0.018f / dist) * (imgH * 0.9f);
            float radius = std::clamp(approxPx, 2.5f, 6.0f);
            if (j.IsHelper) radius *= 0.72f;
            if (j.Selected) radius = std::max(radius * 1.35f, 4.5f);
            else if (j.Hovered) radius = std::max(radius * 1.25f, 4.0f);

            const glm::vec3 baseCol = j.Selected
                ? glm::vec3(1.0f, 0.70f, 0.14f)
                : (j.Hovered ? glm::vec3(1.0f, 0.94f, 0.42f) : GetBoneBaseColor(lowerNames[j.Index], isSourceViewport));
            const float alpha = j.Selected ? 1.0f : (j.Hovered ? 0.96f : (j.IsHelper ? 0.48f : 0.90f));
            const ImVec2 c = screenPos[j.Index];

            if (m_BoneDisplayStyle == AnimationBoneDisplayStyle::Wire) {
                drawList->AddCircle(c, radius, darkOutline, 12, 2.4f);
                drawList->AddCircle(c, radius, ToImU32(baseCol, alpha), 12, 1.3f);
            } else {
                drawList->AddCircleFilled(c, radius, ToImU32(baseCol * 0.92f, alpha), 12);
                drawList->AddCircle(c, radius, j.Selected ? selectedBorder : (j.Hovered ? hoveredBorder : darkOutline), 12,
                                    (j.Selected || j.Hovered) ? 1.8f : 1.15f);
                if (!j.IsHelper && radius >= 2.8f) {
                    drawList->AddCircleFilled(
                        ImVec2(c.x - radius * 0.30f, c.y - radius * 0.30f),
                        std::max(1.0f, radius * 0.28f),
                        EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::TextOnAccent, 0.75f)), 8);
                }
            }
        }
        } // end if (m_ShowBones)

        // Local bone axes triad overlay (RGB = X/Y/Z)
        if (m_ShowBoneAxes) {
            ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float axisLblSz = ImGui::GetFontSize() * 0.76f;
            const ImU32 colX = EditorTheme::ToU32(EditorTheme::AxisX);
            const ImU32 colY = EditorTheme::ToU32(EditorTheme::AxisY);
            const ImU32 colZ = EditorTheme::ToU32(EditorTheme::AxisZ);

            for (size_t i = 0; i < count; ++i) {
                if (!visible[i] || isContainer[i]) continue;
                const bool selected = (!selectedBone.empty() && bones[i].Name == selectedBone);
                const bool hovered = (!hoveredBone.empty() && bones[i].Name == hoveredBone);
                if (m_RigMainBonesOnly && (isVirtualIK[i] || isHelper[i]) && !selected && !hovered) {
                    continue;
                }
                const glm::mat4 m = worldMat * globals[i];
                const glm::vec3 origin = glm::vec3(m[3]);
                const glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
                const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);

                float span = focusRadius * 0.12f;
                const int parentIdx = bones[i].ParentID;
                if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < count) {
                    const float pDist = glm::length(positions[i] - positions[static_cast<size_t>(parentIdx)]);
                    if (std::isfinite(pDist) && pDist > 1e-4f) span = pDist;
                }
                const float axisLen = selected
                    ? std::clamp(focusRadius * 0.09f, 0.04f, 0.16f)
                    : std::clamp(span * 0.35f, focusRadius * 0.025f, focusRadius * 0.065f);
                const float thick = selected ? 2.2f : 1.4f;

                ImVec2 sOrigin;
                float dOrigin = 0.0f;
                if (!projectPoint(origin, sOrigin, dOrigin)) continue;

                auto drawAxis = [&](const glm::vec3& colVec, float colLen, ImU32 col, const char* lbl) {
                    if (colLen <= 1e-6f) return;
                    const glm::vec3 dir = colVec / colLen;
                    ImVec2 sTip;
                    float dTip = 0.0f;
                    if (!projectPoint(origin + dir * axisLen, sTip, dTip)) return;
                    drawList->AddLine(sOrigin, sTip, col, thick);
                    if (selected) {
                        const ImVec2 tSz = smallFont->CalcTextSizeA(axisLblSz, FLT_MAX, -1.0f, lbl);
                        drawList->AddText(smallFont, axisLblSz,
                                          ImVec2(sTip.x - tSz.x * 0.5f + 5.0f, sTip.y - tSz.y * 0.5f - 4.0f),
                                          col, lbl);
                    }
                };
                drawAxis(c0, l0, colX, "X");
                drawAxis(c1, l1, colY, "Y");
                drawAxis(c2, l2, colZ, "Z");
            }
        }

        // Floating bone name pills for hovered & selected bones
        std::vector<ImVec4> placedLabelRects;
        auto rectOverlaps = [](const ImVec4& a, const ImVec4& b, float margin) {
            return !(a.z + margin < b.x || b.z + margin < a.x || a.w + margin < b.y || b.w + margin < a.y);
        };

        auto drawBonePill = [&](const std::string& name, bool isSelected) {
            if (name.empty()) return;
            const int idx = skel->FindBoneIndex(name);
            if (idx < 0 || static_cast<size_t>(idx) >= count || !visible[static_cast<size_t>(idx)]) return;
            const ImVec2 anchor = screenPos[static_cast<size_t>(idx)];
            const ImVec2 textSize = ImGui::CalcTextSize(name.c_str());
            const float padX = 6.0f;
            const float padY = 3.0f;
            ImVec2 boxMin(anchor.x + 11.0f, anchor.y - textSize.y * 0.5f - padY);
            ImVec2 boxMax(boxMin.x + textSize.x + padX * 2.0f, boxMin.y + textSize.y + padY * 2.0f);
            if (boxMax.x > imgMax.x - 4.0f) {
                const float w = boxMax.x - boxMin.x;
                boxMin.x = anchor.x - 11.0f - w;
                boxMax.x = boxMin.x + w;
            }
            boxMin.y = std::clamp(boxMin.y, imgMin.y + 4.0f, imgMax.y - (textSize.y + padY * 2.0f) - 4.0f);
            boxMax.y = boxMin.y + textSize.y + padY * 2.0f;

            drawList->AddRectFilled(boxMin, boxMax, EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.86f)), 4.0f);
            drawList->AddRect(boxMin, boxMax,
                              isSelected ? EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.92f))
                                         : EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BrandAmberLight, 0.84f)),
                              4.0f, 0, 1.2f);
            drawList->AddText(ImVec2(boxMin.x + padX, boxMin.y + padY),
                              isSelected ? EditorTheme::ToU32(EditorTheme::AccentPrimaryHover)
                                         : EditorTheme::ToU32(EditorTheme::BrandAmberLight),
                              name.c_str());
            placedLabelRects.push_back(ImVec4(boxMin.x, boxMin.y, boxMax.x, boxMax.y));
        };

        if (!hoveredBone.empty() && hoveredBone != selectedBone) {
            drawBonePill(hoveredBone, false);
        }
        if (!selectedBone.empty()) {
            drawBonePill(selectedBone, true);
        }

        // Non-overlapping Show Bone Names overlay (nearest-to-camera priority)
        if (m_ShowBoneNames) {
            ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : ImGui::GetFont();
            const float lblSz = ImGui::GetFontSize() * 0.78f;
            const ImU32 bgCol = EditorTheme::ToU32(EditorTheme::WithAlpha(EditorTheme::BgVoid, 0.72f));
            const ImU32 txtCol = EditorTheme::ToU32(EditorTheme::TextSecondary);

            std::vector<size_t> candidates;
            candidates.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                if (!visible[i] || isContainer[i]) continue;
                if (m_RigMainBonesOnly && (isVirtualIK[i] || isHelper[i])) continue;
                if (bones[i].Name == selectedBone || bones[i].Name == hoveredBone) continue;
                candidates.push_back(i);
            }
            std::sort(candidates.begin(), candidates.end(), [&](size_t a, size_t b) {
                return distSq[a] < distSq[b];
            });

            for (size_t idx : candidates) {
                const ImVec2 anchor = screenPos[idx];
                const char* name = bones[idx].Name.c_str();
                const ImVec2 tSz = smallFont->CalcTextSizeA(lblSz, FLT_MAX, -1.0f, name);
                const float padX = 4.0f;
                const float padY = 1.5f;
                ImVec2 bMin(anchor.x + 8.0f, anchor.y - tSz.y * 0.5f - padY);
                ImVec2 bMax(bMin.x + tSz.x + padX * 2.0f, bMin.y + tSz.y + padY * 2.0f);
                if (bMin.x < imgMin.x + 2.0f || bMax.x > imgMax.x - 2.0f ||
                    bMin.y < imgMin.y + 2.0f || bMax.y > imgMax.y - 2.0f) {
                    continue;
                }
                const ImVec4 candRect(bMin.x, bMin.y, bMax.x, bMax.y);
                bool overlaps = false;
                for (const auto& existing : placedLabelRects) {
                    if (rectOverlaps(candRect, existing, 2.0f)) {
                        overlaps = true;
                        break;
                    }
                }
                if (overlaps) continue;
                drawList->AddRectFilled(bMin, bMax, bgCol, 3.0f);
                drawList->AddText(smallFont, lblSz, ImVec2(bMin.x + padX, bMin.y + padY), txtCol, name);
                placedLabelRects.push_back(candRect);
            }
        }

        drawList->PopClipRect();
    }


    void AnimationStudioPanel::ComputePreviewDebugLines(std::vector<RenderDebugLine>& outLines) const {
        if (m_ShowPedestal) {
            AppendStudioFloorGrid(outLines);
        }
        if (!m_Skeleton) return;
        const std::vector<glm::mat4> globals = GetCurrentPreviewGlobalMatrices();
        const bool emit3DBones = (m_ShowBones && m_ImGuiLayer == nullptr);
        AppendSkeletonDebugLines(
            outLines, m_Skeleton.get(), m_PreviewScene.get(), m_PreviewActor, globals,
            m_PreviewFocusRadius, emit3DBones, m_ShowInfluenceAABBs,
            m_SelectedBoneName, m_HoveredBoneName, glm::vec4(0.25f, 0.85f, 0.95f, 1.0f));

        if (m_ShowBoneAxes && m_ImGuiLayer == nullptr) {
            const glm::mat4 worldMat = (m_PreviewScene && m_PreviewActor)
                ? m_PreviewScene->GetWorldTransform(m_PreviewActor)
                : glm::mat4(1.0f);
            const auto& bones = m_Skeleton->GetBones();
            const size_t count = std::min(bones.size(), globals.size());
            const float axisLen = std::clamp(m_PreviewFocusRadius * 0.06f, 0.03f, 0.14f);
            for (size_t i = 0; i < count; ++i) {
                const std::string low = ToLowerAscii(bones[i].Name);
                if (IsRootContainerBone(low)) continue;
                if (m_RigMainBonesOnly && (IsVirtualOrIKBone(low) || IsHelperOrTwistBone(low))) continue;
                const glm::mat4 m = worldMat * globals[i];
                const float lx = glm::length(glm::vec3(m[0]));
                const float ly = glm::length(glm::vec3(m[1]));
                const float lz = glm::length(glm::vec3(m[2]));
                if (lx <= 1e-6f || ly <= 1e-6f || lz <= 1e-6f) continue;
                glm::mat4 ortho(1.0f);
                ortho[0] = glm::vec4(glm::vec3(m[0]) / lx, 0.0f);
                ortho[1] = glm::vec4(glm::vec3(m[1]) / ly, 0.0f);
                ortho[2] = glm::vec4(glm::vec3(m[2]) / lz, 0.0f);
                ortho[3] = m[3];
                AppendWireTriad(outLines, ortho, axisLen);
            }
        }

        if (m_TestSocketEnabled) {
            glm::mat4 socketWorld(1.0f);
            if (GetPreviewSocketWorldTransform(socketWorld)) {
                AppendWireTriad(outLines, socketWorld, std::clamp(m_PreviewFocusRadius * 0.12f, 0.08f, 0.25f));
            }
        }
        AppendPreviewIKAndSpringGizmos(outLines);
        AppendPreviewMotionMatchingGizmos(outLines);
    }

} // namespace Kite
