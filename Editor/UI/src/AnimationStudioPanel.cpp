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

namespace Kite {
namespace AnimationStudioInternal {
    bool ConfigureHeadlessPreviewTargets(
        std::shared_ptr<RHI::RHIViewTargets>& targets,
        uint32_t width,
        uint32_t height,
        const SceneRenderSettings& settings,
        const RenderVolumetricFog* authoredFog,
        const RenderDDGIProbeGrid* authoredDDGI) {
        const auto resolved = RenderBackendPolicy::FromDevice(RHI::RHIDevice::Get().GetCapabilities())
            .ResolveSettings(settings);
        const RenderVolumetricFog* activeFog = (resolved.EnableVolumetricFog && authoredFog && authoredFog->Enabled)
            ? authoredFog : nullptr;
        const auto effective = ViewTargetContract::ResolveEffectiveSettings(resolved, false, true, activeFog);
        ViewTargetContract::ViewTargetPolicyInput targetInput;
        targetInput.Width = width;
        targetInput.Height = height;
        targetInput.ColorFormat = RHI::RHITextureFormat::RGBA8_UNORM;
        targetInput.DepthFormat = RHI::RHITextureFormat::D32_FLOAT;
        targetInput.EnableDepth = true;
        targetInput.OwnPrimary = true;
        targetInput.IsSubCapture = false;
        targetInput.WantsSubsurface = false;
        targetInput.VolumetricFog = activeFog;
        targetInput.DDGIProbeGrid = (effective.EnableDDGI && authoredDDGI && authoredDDGI->Enabled)
            ? authoredDDGI : nullptr;
        const RHI::RHIViewTargetDesc targetDesc = ViewTargetContract::BuildViewTargetDesc(effective, targetInput);
        if (!targets || !targets->IsValid() || targets->GetDesc() != targetDesc) {
            auto candidate = std::make_shared<RHI::RHIViewTargets>();
            if (!candidate->Configure(targetDesc)) {
                return false;
            }
            targets = std::move(candidate);
        }
        return true;
    }

    SceneRenderSettings BuildStudioPreviewSettings(const SceneRenderSettings& hostSettings,
                                                   bool hasHostSettings,
                                                   bool matchHost,
                                                   bool wireframe) {
        SceneRenderSettings s;
        if (matchHost && hasHostSettings) {
            s = hostSettings;
        }
        s.Wireframe = wireframe;
        s.EnableShadows = false;
        s.EnableSkybox = false;
        s.EnableSSR = false;
        s.EnablePlanarReflections = false;
        s.EnableGTAO = false;
        s.EnableContactShadows = false;
        s.EnableBloom = false;
        s.EnableVolumetricFog = false;
        s.EnableDDGI = false;
        s.EnableTAA = false;
        s.EnableFXAA = true;
        s.EnableAutoExposure = false;
        s.EnableVirtualShadowMaps = false;
        s.EnableSubsurfaceScattering = false;
        s.MSAASamples = 1;
        s.PhysicsDepthBias = 0.0f;
        s.ClearColor = glm::vec4(0.070f, 0.072f, 0.078f, 1.0f);
        return s;
    }

    std::filesystem::path ResolveRefToAbsolute(const std::string& ref, const std::string& ownerPath) {
        if (ref.empty()) return {};
        const std::string resolved = ResolveAnimationReference(ref, ownerPath);
        if (!resolved.empty()) return PathFromUtf8(resolved);
        return FileSystem::ResolveAssetPath(PathFromUtf8(ref));
    }

    std::shared_ptr<AnimationClip> BuildRuntimeClipFromDef(const AnimationClipDefinition& def,
                                                           const std::shared_ptr<const Skeleton>& skeleton) {
        auto clip = std::make_shared<AnimationClip>(
            def.Name.empty() ? "PreviewClip" : def.Name,
            std::max(0.001f, def.Duration),
            def.FrameRate > 0.0f ? def.FrameRate : 30.0f);
        for (const auto& ch : def.Channels) {
            clip->AddChannel(ch);
        }
        clip->SetEvents(def.Events);
        clip->SetSyncMarkers(def.SyncMarkers);
        clip->SetRootMotion(def.RootMotion);
        clip->SetCurves(def.Curves);
        std::vector<std::string> errs;
        clip->RebuildDerivedData(skeleton.get(), &errs);
        return clip;
    }

    void BuildSingleClipPreviewProgramAndAnimator(
        const AnimationClipDefinition& def,
        const std::shared_ptr<const Skeleton>& skel,
        const SkeletonDefinition& skelDef,
        const std::filesystem::path& skelPath,
        const std::shared_ptr<const AnimationClip>& runtimeClip,
        bool looping,
        std::shared_ptr<const CompiledControllerProgram>& outProgram,
        std::shared_ptr<Animator>& outAnimator) {
        outProgram.reset();
        outAnimator.reset();
        if (!skel || !runtimeClip) return;

        std::string skelRef = def.SkeletonRef;
        if (skelRef.empty() && !skelPath.empty()) {
            if (!FileSystem::MakeAssetReference(skelPath, skelRef)) {
                skelRef = PathToUtf8(skelPath);
            }
        }
        if (skelRef.empty()) skelRef = "studio_preview_skel";

        AnimatorControllerDefinition singleCtrl;
        singleCtrl.SchemaVersion = 1;
        singleCtrl.Id = "studio_clip_preview_ctrl";
        singleCtrl.Name = "StudioClipPreview";
        singleCtrl.SkeletonRef = skelRef;
        singleCtrl.CompatibilitySignature = !skelDef.CompatibilitySignature.empty()
            ? skelDef.CompatibilitySignature
            : SkeletonDefinition::ComputeSignature(skel->GetBones());

        StateDefinition st;
        st.Id = "studio_clip_state";
        st.Name = "PreviewClip";
        st.NodeType = AnimationNodeType::Clip;
        st.MotionAssetRef = "__studio_preview_clip__";
        st.SpeedMultiplier = 1.0f;
        st.Loop = looping;
        singleCtrl.EntryStateId = st.Id;
        singleCtrl.States.push_back(st);

        std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> clips;
        clips["__studio_preview_clip__"] = runtimeClip;
        std::string diag;
        outProgram = CompiledControllerProgram::Compile(singleCtrl, skel, clips, &diag);
        if (!outProgram) return;

        auto sm = std::make_shared<AnimationStateMachine>("StudioClipSM");
        sm->BindCompiledProgram(outProgram);
        outAnimator = std::make_shared<Animator>(skel);
        outAnimator->SetStateMachine(sm);
    }

    std::string NormalizeRetargetJointName(std::string_view raw) {
        const size_t colon = raw.rfind(':');
        if (colon != std::string_view::npos) {
            raw.remove_prefix(colon + 1);
        }
        std::string low;
        low.reserve(raw.size());
        for (const char ch : raw) {
            const unsigned char uc = static_cast<unsigned char>(ch);
            if (std::isalnum(uc)) {
                low.push_back(static_cast<char>(std::tolower(uc)));
            }
        }
        if (low.size() > 3 && (low.rfind("src", 0) == 0 || low.rfind("tgt", 0) == 0)) {
            low.erase(0, 3);
        } else if (low.size() > 6 && (low.rfind("source", 0) == 0 || low.rfind("target", 0) == 0)) {
            low.erase(0, 6);
        }
        return low;
    }

    int DetectJointSide(std::string_view raw) {
        std::string low;
        low.reserve(raw.size());
        for (const char ch : raw) {
            low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
        if (low.find("left") != std::string::npos || low.ends_with("_l") || low.ends_with(".l") ||
            low.rfind("l_", 0) == 0 || (low.size() >= 2 && low.back() == 'l' && std::isupper(static_cast<unsigned char>(raw.back())))) {
            return -1;
        }
        if (low.find("right") != std::string::npos || low.ends_with("_r") || low.ends_with(".r") ||
            low.rfind("r_", 0) == 0 || (low.size() >= 2 && low.back() == 'r' && std::isupper(static_cast<unsigned char>(raw.back())))) {
            return 1;
        }
        return 0;
    }

    RetargetChainRole InferRetargetChainRole(std::string_view raw) {
        const std::string norm = NormalizeRetargetJointName(raw);
        const int side = DetectJointSide(raw);
        if (norm.find("root") != std::string::npos || norm.find("hips") != std::string::npos ||
            norm.find("pelvis") != std::string::npos) {
            return RetargetChainRole::Root;
        }
        if (norm.find("spine") != std::string::npos || norm.find("chest") != std::string::npos ||
            norm.find("torso") != std::string::npos) {
            return RetargetChainRole::Spine;
        }
        if (norm.find("head") != std::string::npos || norm.find("neck") != std::string::npos) {
            return RetargetChainRole::Head;
        }
        if (norm.find("arm") != std::string::npos || norm.find("shoulder") != std::string::npos ||
            norm.find("clavicle") != std::string::npos || norm.find("hand") != std::string::npos ||
            norm.find("wrist") != std::string::npos || norm.find("elbow") != std::string::npos) {
            if (side < 0) return RetargetChainRole::ArmLeft;
            if (side > 0) return RetargetChainRole::ArmRight;
            return RetargetChainRole::Auxiliary;
        }
        if (norm.find("leg") != std::string::npos || norm.find("thigh") != std::string::npos ||
            norm.find("calf") != std::string::npos || norm.find("shin") != std::string::npos ||
            norm.find("foot") != std::string::npos || norm.find("toe") != std::string::npos ||
            norm.find("knee") != std::string::npos || norm.find("ankle") != std::string::npos) {
            if (side < 0) return RetargetChainRole::LegLeft;
            if (side > 0) return RetargetChainRole::LegRight;
            return RetargetChainRole::Auxiliary;
        }
        return RetargetChainRole::Auxiliary;
    }

    const char* RetargetStrictnessLabel(RetargetTransformStrictness s) noexcept {
        return s == RetargetTransformStrictness::StrictRotationOnly
            ? "StrictRotationOnly"
            : "PreserveTargetOffsets";
    }

    const char* RetargetRootPolicyLabel(RetargetRootTranslationPolicy p) noexcept {
        switch (p) {
            case RetargetRootTranslationPolicy::InPlace:             return "InPlace";
            case RetargetRootTranslationPolicy::TransferScaled:      return "TransferScaled";
            case RetargetRootTranslationPolicy::TransferProportional:return "TransferProportional";
        }
        return "TransferProportional";
    }

    const char* RetargetChainRoleLabel(RetargetChainRole r) noexcept {
        switch (r) {
            case RetargetChainRole::None:      return "None";
            case RetargetChainRole::Root:      return "Root";
            case RetargetChainRole::Spine:     return "Spine";
            case RetargetChainRole::Head:      return "Head";
            case RetargetChainRole::ArmLeft:   return "ArmLeft";
            case RetargetChainRole::ArmRight:  return "ArmRight";
            case RetargetChainRole::LegLeft:   return "LegLeft";
            case RetargetChainRole::LegRight:  return "LegRight";
            case RetargetChainRole::Auxiliary: return "Auxiliary";
        }
        return "None";
    }

    void AppendWireAABB(std::vector<RenderDebugLine>& outLines,
                        const glm::mat4& xform,
                        const glm::vec3& bMin,
                        const glm::vec3& bMax,
                        const glm::vec4& color) {
        const glm::vec3 c[8] = {
            glm::vec3(bMin.x, bMin.y, bMin.z),
            glm::vec3(bMax.x, bMin.y, bMin.z),
            glm::vec3(bMax.x, bMax.y, bMin.z),
            glm::vec3(bMin.x, bMax.y, bMin.z),
            glm::vec3(bMin.x, bMin.y, bMax.z),
            glm::vec3(bMax.x, bMin.y, bMax.z),
            glm::vec3(bMax.x, bMax.y, bMax.z),
            glm::vec3(bMin.x, bMax.y, bMax.z)
        };
        glm::vec3 w[8];
        for (int i = 0; i < 8; ++i) {
            w[i] = glm::vec3(xform * glm::vec4(c[i], 1.0f));
        }
        static constexpr int kEdges[12][2] = {
            {0,1},{1,2},{2,3},{3,0},
            {4,5},{5,6},{6,7},{7,4},
            {0,4},{1,5},{2,6},{3,7}
        };
        for (const auto& e : kEdges) {
            outLines.push_back({ nullptr, w[e[0]], w[e[1]], color });
        }
    }

    void AppendWireCross(std::vector<RenderDebugLine>& outLines,
                         const glm::vec3& center,
                         float halfExtent,
                         const glm::vec4& color) {
        outLines.push_back({ nullptr, center - glm::vec3(halfExtent, 0, 0), center + glm::vec3(halfExtent, 0, 0), color });
        outLines.push_back({ nullptr, center - glm::vec3(0, halfExtent, 0), center + glm::vec3(0, halfExtent, 0), color });
        outLines.push_back({ nullptr, center - glm::vec3(0, 0, halfExtent), center + glm::vec3(0, 0, halfExtent), color });
    }

    void AppendWireTriad(std::vector<RenderDebugLine>& outLines,
                         const glm::mat4& xform,
                         float axisLen) {
        const glm::vec3 origin = glm::vec3(xform[3]);
        const glm::vec3 axX = glm::vec3(xform * glm::vec4(axisLen, 0, 0, 1));
        const glm::vec3 axY = glm::vec3(xform * glm::vec4(0, axisLen, 0, 1));
        const glm::vec3 axZ = glm::vec3(xform * glm::vec4(0, 0, axisLen, 1));
        outLines.push_back({ nullptr, origin, axX, glm::vec4(0.95f, 0.25f, 0.25f, 1.0f) });
        outLines.push_back({ nullptr, origin, axY, glm::vec4(0.25f, 0.95f, 0.25f, 1.0f) });
        outLines.push_back({ nullptr, origin, axZ, glm::vec4(0.25f, 0.55f, 0.95f, 1.0f) });
    }

    SegmentDist2D DistancePointToSegment2D(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b) {
        const glm::vec2 ab = b - a;
        const float lenSq = glm::dot(ab, ab);
        if (!std::isfinite(lenSq) || lenSq <= 1e-8f) {
            return { glm::length(p - a), 0.0f };
        }
        const float t = std::clamp(glm::dot(p - a, ab) / lenSq, 0.0f, 1.0f);
        const glm::vec2 closest = a + ab * t;
        return { glm::length(p - closest), t };
    }

    bool IsFiniteVec3(const glm::vec3& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool IsValidQuat(const glm::quat& q) {
        return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
               glm::dot(q, q) >= 1e-6f;
    }

    const char* InterpolationLabel(AnimationInterpolation mode) noexcept {
        switch (mode) {
            case AnimationInterpolation::Step:        return "Step";
            case AnimationInterpolation::Linear:      return "Linear";
            case AnimationInterpolation::CubicSpline: return "CubicSpline";
            case AnimationInterpolation::StepNext:    return "StepNext";
        }
        return "Linear";
    }

    std::vector<DopeSheetRow> BuildDopeSheetRows(const AnimationClipDefinition& def) {
        std::vector<DopeSheetRow> rows;
        rows.push_back({ ClipTrackKind::Event, "Events", "Events" });
        rows.push_back({ ClipTrackKind::SyncMarker, "SyncMarkers", "SyncMarkers" });
        rows.push_back({ ClipTrackKind::MotionWarp, "MotionWarp", "MotionWarp" });
        rows.push_back({ ClipTrackKind::PoseSearchWindow, "PoseSearchWindow", "PoseSearchWindow" });
        for (const auto& curve : def.Curves) {
            rows.push_back({ ClipTrackKind::FloatCurve, curve.Name, "Curve: " + curve.Name });
        }
        for (const auto& ch : def.Channels) {
            rows.push_back({ ClipTrackKind::Position, ch.BoneName, ch.BoneName + " [Pos]" });
            rows.push_back({ ClipTrackKind::Rotation, ch.BoneName, ch.BoneName + " [Rot]" });
            rows.push_back({ ClipTrackKind::Scale,    ch.BoneName, ch.BoneName + " [Scale]" });
        }
        return rows;
    }

    AnimationChannel* FindMutableChannel(AnimationClipDefinition& def, const std::string& boneName) {
        for (auto& ch : def.Channels) {
            if (ch.BoneName == boneName) return &ch;
        }
        return nullptr;
    }

    const AnimationChannel* FindConstChannel(const AnimationClipDefinition& def, const std::string& boneName) {
        for (const auto& ch : def.Channels) {
            if (ch.BoneName == boneName) return &ch;
        }
        return nullptr;
    }

    AnimationFloatCurve* FindMutableCurve(AnimationClipDefinition& def, const std::string& curveName) {
        for (auto& c : def.Curves) {
            if (c.Name == curveName || c.Id == curveName) return &c;
        }
        return nullptr;
    }

    const AnimationFloatCurve* FindConstCurve(const AnimationClipDefinition& def, const std::string& curveName) {
        for (const auto& c : def.Curves) {
            if (c.Name == curveName || c.Id == curveName) return &c;
        }
        return nullptr;
    }

    bool TryGetClipKeyTime(const AnimationClipDefinition& def, const ClipKeyRef& ref, float& outTime) {
        switch (ref.TrackKind) {
            case ClipTrackKind::Event:
                if (ref.KeyIndex >= def.Events.size()) return false;
                outTime = def.Events[ref.KeyIndex].Time;
                return true;
            case ClipTrackKind::SyncMarker:
                if (ref.KeyIndex >= def.SyncMarkers.size()) return false;
                outTime = def.SyncMarkers[ref.KeyIndex].Time;
                return true;
            case ClipTrackKind::MotionWarp:
                if (ref.KeyIndex >= def.MotionWarpWindows.size()) return false;
                outTime = def.MotionWarpWindows[ref.KeyIndex].StartTime;
                return true;
            case ClipTrackKind::PoseSearchWindow:
                if (ref.KeyIndex >= def.PoseSearchWindows.size()) return false;
                outTime = def.PoseSearchWindows[ref.KeyIndex].StartTime;
                return true;
            case ClipTrackKind::FloatCurve: {
                const auto* c = FindConstCurve(def, ref.TrackName);
                if (!c || ref.KeyIndex >= c->Keys.size()) return false;
                outTime = c->Keys[ref.KeyIndex].TimeStamp;
                return true;
            }
            case ClipTrackKind::Position: {
                const auto* ch = FindConstChannel(def, ref.TrackName);
                if (!ch || ref.KeyIndex >= ch->Positions.size()) return false;
                outTime = ch->Positions[ref.KeyIndex].TimeStamp;
                return true;
            }
            case ClipTrackKind::Rotation: {
                const auto* ch = FindConstChannel(def, ref.TrackName);
                if (!ch || ref.KeyIndex >= ch->Rotations.size()) return false;
                outTime = ch->Rotations[ref.KeyIndex].TimeStamp;
                return true;
            }
            case ClipTrackKind::Scale: {
                const auto* ch = FindConstChannel(def, ref.TrackName);
                if (!ch || ref.KeyIndex >= ch->Scales.size()) return false;
                outTime = ch->Scales[ref.KeyIndex].TimeStamp;
                return true;
            }
        }
        return false;
    }

    const char* ParamTypeLabel(AnimatorParameterType t) noexcept {
        switch (t) {
            case AnimatorParameterType::Float:   return "Float";
            case AnimatorParameterType::Int:     return "Int";
            case AnimatorParameterType::Bool:    return "Bool";
            case AnimatorParameterType::Trigger: return "Trigger";
        }
        return "Float";
    }

    const char* StateNodeTypeLabel(AnimationNodeType t) noexcept {
        switch (t) {
            case AnimationNodeType::Clip:           return "Clip";
            case AnimationNodeType::BlendSpace1D:   return "BlendSpace1D";
            case AnimationNodeType::BlendSpace2D:   return "BlendSpace2D";
            case AnimationNodeType::MotionMatching: return "MotionMatching";
        }
        return "Clip";
    }

    const char* BlendModeLabel(TransitionBlendMode m) noexcept {
        return (m == TransitionBlendMode::Inertialize) ? "Inertialize" : "Crossfade";
    }

    const char* ConditionOpLabel(ConditionOperator op) noexcept {
        switch (op) {
            case ConditionOperator::AlwaysTrue:     return "AlwaysTrue";
            case ConditionOperator::Greater:        return ">";
            case ConditionOperator::Less:           return "<";
            case ConditionOperator::GreaterOrEqual: return ">=";
            case ConditionOperator::LessOrEqual:    return "<=";
            case ConditionOperator::Equal:          return "==";
            case ConditionOperator::NotEqual:       return "!=";
            case ConditionOperator::IsTrue:         return "IsTrue";
            case ConditionOperator::IsFalse:        return "IsFalse";
            case ConditionOperator::Triggered:      return "Triggered";
        }
        return "AlwaysTrue";
    }

    const char* LayerModeLabel(AnimationLayerMode m) noexcept {
        return (m == AnimationLayerMode::Additive) ? "Additive" : "Override";
    }

    std::string ToPreferredAssetRef(const std::filesystem::path& p) {
        std::string ref;
        if (FileSystem::MakeAssetReference(p, ref) && !ref.empty()) {
            return ref;
        }
        return PathToUtf8(p);
    }

    std::string StripAssetExtension(std::string_view filename) {
        static constexpr std::string_view kExt = ".kiteasset";
        if (filename.size() > kExt.size() &&
            filename.substr(filename.size() - kExt.size()) == kExt) {
            return std::string(filename.substr(0, filename.size() - kExt.size()));
        }
        return std::string(filename);
    }

    void DrawStudioPaneShell(ImDrawList* dl, ImVec2 min, ImVec2 max, float headerHeight) {
        if (!dl) return;
        const float rounding = 6.0f;
        EditorWidgets::DrawElevatedSurface(
            dl, min, max, EditorTheme::BgPanel, rounding, true, true, &EditorTheme::BorderSubtle);
        if (headerHeight > 0.0f && (max.y - min.y) > headerHeight + 2.0f) {
            dl->AddRectFilled(
                ImVec2(min.x + 1.0f, min.y + 1.0f),
                ImVec2(max.x - 1.0f, min.y + headerHeight),
                EditorTheme::ToU32(EditorTheme::BgElevated),
                rounding, ImDrawFlags_RoundCornersTop);
            dl->AddLine(
                ImVec2(min.x + 1.0f, min.y + headerHeight),
                ImVec2(max.x - 1.0f, min.y + headerHeight),
                EditorTheme::ToU32(EditorTheme::BorderSubtle), 1.0f);
        }
    }

    bool DrawVerticalSplitter(const char* id, float& ratioInOut, float totalWidth,
                              float minLeftPx, float minRightPx, float height) {
        const float hitW = 6.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(id, ImVec2(hitW, std::max(16.0f, height)));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (hovered || active) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        bool changed = false;
        if (active && totalWidth > (minLeftPx + minRightPx + hitW)) {
            const float dx = ImGui::GetIO().MouseDelta.x;
            if (std::abs(dx) > 0.01f) {
                const float usable = totalWidth - hitW;
                const float newLeft = std::clamp(ratioInOut * usable + dx, minLeftPx, usable - minRightPx);
                ratioInOut = std::clamp(newLeft / usable, 0.1f, 0.9f);
                changed = true;
            }
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float cx = std::floor(p0.x + hitW * 0.5f) + 0.5f;
        const ImU32 col = (hovered || active)
            ? EditorTheme::ToU32(EditorTheme::AccentPrimary, active ? 0.95f : 0.72f)
            : EditorTheme::ToU32(EditorTheme::BorderSubtle, 0.75f);
        const float thick = (hovered || active) ? 2.0f : 1.0f;
        dl->AddLine(ImVec2(cx, p0.y + 6.0f), ImVec2(cx, p0.y + height - 6.0f), col, thick);
        return changed;
    }

    bool DrawHorizontalSplitter(const char* id, float& ratioInOut, float totalHeight,
                                float minTopPx, float minBottomPx, float width) {
        const float hitH = 6.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(id, ImVec2(std::max(16.0f, width), hitH));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (hovered || active) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        }
        bool changed = false;
        if (active && totalHeight > (minTopPx + minBottomPx + hitH)) {
            const float dy = ImGui::GetIO().MouseDelta.y;
            if (std::abs(dy) > 0.01f) {
                const float usable = totalHeight - hitH;
                const float newTop = std::clamp(ratioInOut * usable + dy, minTopPx, usable - minBottomPx);
                ratioInOut = std::clamp(newTop / usable, 0.1f, 0.9f);
                changed = true;
            }
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float cy = std::floor(p0.y + hitH * 0.5f) + 0.5f;
        const ImU32 col = (hovered || active)
            ? EditorTheme::ToU32(EditorTheme::AccentPrimary, active ? 0.95f : 0.72f)
            : EditorTheme::ToU32(EditorTheme::BorderSubtle, 0.75f);
        const float thick = (hovered || active) ? 2.0f : 1.0f;
        dl->AddLine(ImVec2(p0.x + 6.0f, cy), ImVec2(p0.x + width - 6.0f, cy), col, thick);
        return changed;
    }

    bool DrawUnderlineTabStrip(const char* id, const StudioTabItem* items, size_t count,
                               int& activeIndexInOut, float height) {
        if (!items || count == 0) return false;
        bool changed = false;
        ImGui::PushID(id);
        ImFont* boldFont = ImGuiLayer::GetBoldFont() ? ImGuiLayer::GetBoldFont() : ImGui::GetFont();
        ImFont* regFont = ImGuiLayer::GetRegularFont() ? ImGuiLayer::GetRegularFont() : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (size_t i = 0; i < count; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, 4.0f);
            const bool active = (static_cast<int>(i) == activeIndexInOut);
            const char* label = items[i].Label ? items[i].Label : "";
            const char* icon = items[i].Icon;
            ImFont* f = active ? boldFont : regFont;
            const ImVec2 labelSz = f->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, label);
            const ImVec2 iconSz = (icon && *icon) ? regFont->CalcTextSizeA(fontSize, FLT_MAX, -1.0f, icon) : ImVec2(0.0f, 0.0f);
            const float padX = 9.0f;
            const float iconGap = (icon && *icon) ? 5.0f : 0.0f;
            const float dirtySpace = items[i].Dirty ? 8.0f : 0.0f;
            const float tabW = std::ceil(padX * 2.0f + iconSz.x + iconGap + labelSz.x + dirtySpace);

            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + tabW, p0.y + height);
            ImGui::PushID(static_cast<int>(i));
            const bool clicked = ImGui::InvisibleButton("##tab", ImVec2(tabW, height));
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            if (hovered && !active) {
                dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 4.0f), ImVec2(p1.x - 2.0f, p1.y - 4.0f),
                                  EditorTheme::ToU32(EditorTheme::BgHover, 0.55f), 4.0f);
            }

            float curX = p0.x + padX;
            const float midY = (p0.y + p1.y) * 0.5f;
            const ImU32 textCol = active
                ? EditorTheme::ToU32(EditorTheme::TextPrimary)
                : EditorTheme::ToU32(hovered ? EditorTheme::TextPrimary : EditorTheme::TextSecondary);
            if (icon && *icon) {
                dl->AddText(regFont, fontSize, ImVec2(curX, midY - iconSz.y * 0.5f),
                            active ? EditorTheme::ToU32(EditorTheme::AccentPrimary) : textCol, icon);
                curX += iconSz.x + iconGap;
            }
            dl->AddText(f, fontSize, ImVec2(curX, midY - labelSz.y * 0.5f), textCol, label);
            if (items[i].Dirty) {
                dl->AddCircleFilled(ImVec2(p1.x - padX + 2.0f, midY - 3.0f), 2.5f,
                                    EditorTheme::ToU32(EditorTheme::AccentPrimary));
            }
            if (active) {
                dl->AddRectFilled(ImVec2(p0.x + 6.0f, p1.y - 2.0f), ImVec2(p1.x - 6.0f, p1.y),
                                  EditorTheme::ToU32(EditorTheme::AccentPrimary), 1.0f);
            }
            if (clicked && activeIndexInOut != static_cast<int>(i)) {
                activeIndexInOut = static_cast<int>(i);
                changed = true;
            }
        }
        ImGui::PopID();
        return changed;
    }

    void DrawStudioMetricPill(const char* label, const char* value, const ImVec4* accent) {
        ImFont* regFont = ImGuiLayer::GetRegularFont() ? ImGuiLayer::GetRegularFont() : ImGui::GetFont();
        ImFont* smallFont = ImGuiLayer::GetSmallFont() ? ImGuiLayer::GetSmallFont() : regFont;
        const float valSz = ImGui::GetFontSize();
        const float lblSz = smallFont ? (valSz * 0.88f) : valSz;
        const ImVec2 lSize = (label && *label) ? smallFont->CalcTextSizeA(lblSz, FLT_MAX, -1.0f, label) : ImVec2(0.0f, 0.0f);
        const ImVec2 vSize = (value && *value) ? regFont->CalcTextSizeA(valSz, FLT_MAX, -1.0f, value) : ImVec2(0.0f, 0.0f);
        const float padX = 7.0f;
        const float gap = (lSize.x > 0.0f && vSize.x > 0.0f) ? 4.0f : 0.0f;
        const float h = 22.0f;
        const float w = padX * 2.0f + lSize.x + gap + vSize.x;

        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + w, p0.y + h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), 4.0f);
        dl->AddRect(p0, p1, EditorTheme::ToU32(EditorTheme::BorderSubtle), 4.0f);
        float cx = p0.x + padX;
        const float midY = (p0.y + p1.y) * 0.5f;
        if (label && *label) {
            dl->AddText(smallFont, lblSz, ImVec2(cx, midY - lSize.y * 0.5f),
                        EditorTheme::ToU32(EditorTheme::TextMuted), label);
            cx += lSize.x + gap;
        }
        if (value && *value) {
            dl->AddText(regFont, valSz, ImVec2(cx, midY - vSize.y * 0.5f),
                        EditorTheme::ToU32(accent ? *accent : EditorTheme::TextPrimary), value);
        }
        ImGui::Dummy(ImVec2(w, h));
    }

    void DrawMiniProgressBar(float fraction, float height, const ImVec4& fillColor) {
        const float w = std::max(24.0f, ImGui::GetContentRegionAvail().x);
        const float h = std::max(3.0f, height);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + w, p0.y + h);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float r = h * 0.5f;
        dl->AddRectFilled(p0, p1, EditorTheme::ToU32(EditorTheme::BgInput), r);
        const float clamped = std::clamp(fraction, 0.0f, 1.0f);
        if (clamped > 0.005f) {
            dl->AddRectFilled(p0, ImVec2(p0.x + std::max(h, w * clamped), p1.y),
                              EditorTheme::ToU32(fillColor), r);
        }
        ImGui::Dummy(ImVec2(w, h));
    }
} // namespace AnimationStudioInternal

using namespace Kite::AnimationStudioInternal;

    void AnimationStudioPanel::RenderWorkspaceContents() {
        const ImGuiIO& io = ImGui::GetIO();
        if (!io.WantTextInput && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) {
            if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S)) {
                SaveAllDocuments();
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
                SaveActiveDocument();
            } else if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)) {
                if (m_Mode == AnimationStudioMode::Clip && m_ClipDoc.Undo()) {
                    RepairClipKeySelection();
                    m_ClipPreviewRev = 0;
                    UpdateClipPreviewPose(m_PreviewTimeSeconds);
                } else if (m_Mode == AnimationStudioMode::Controller && m_ControllerDoc.Undo()) {
                    RefreshControllerAfterUndoRedo();
                } else if (m_Mode == AnimationStudioMode::Montage) {
                    UndoMontage();
                }
            } else if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Y) || (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z)))) {
                if (m_Mode == AnimationStudioMode::Clip && m_ClipDoc.Redo()) {
                    RepairClipKeySelection();
                    m_ClipPreviewRev = 0;
                    UpdateClipPreviewPose(m_PreviewTimeSeconds);
                } else if (m_Mode == AnimationStudioMode::Controller && m_ControllerDoc.Redo()) {
                    RefreshControllerAfterUndoRedo();
                } else if (m_Mode == AnimationStudioMode::Montage) {
                    RedoMontage();
                }
            } else if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
                m_Playing = !m_Playing;
            } else if (ImGui::IsKeyPressed(ImGuiKey_F)) {
                if (io.KeyShift && !m_SelectedBoneName.empty()) {
                    FocusSelectedBone();
                } else {
                    FocusPreviewBounds();
                }
            } else if (!io.KeyCtrl && !io.KeyAlt &&
                       (m_Mode == AnimationStudioMode::Rig || m_Mode == AnimationStudioMode::Clip) &&
                       ImGui::IsKeyPressed(ImGuiKey_W)) {
                m_StudioFKGizmoOp = 0;
            } else if (!io.KeyCtrl && !io.KeyAlt &&
                       (m_Mode == AnimationStudioMode::Rig || m_Mode == AnimationStudioMode::Clip) &&
                       ImGui::IsKeyPressed(ImGuiKey_E)) {
                m_StudioFKGizmoOp = 1;
            } else if (!io.KeyCtrl && !io.KeyAlt &&
                       (m_Mode == AnimationStudioMode::Rig || m_Mode == AnimationStudioMode::Clip) &&
                       ImGui::IsKeyPressed(ImGuiKey_Q)) {
                m_StudioFKGizmoSpace = (m_StudioFKGizmoSpace == StudioGizmoSpace::Local)
                    ? StudioGizmoSpace::World
                    : StudioGizmoSpace::Local;
            } else if (m_Mode == AnimationStudioMode::Clip) {
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                    CopySelectedKeys();
                } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) && m_Clipboard.HasData()) {
                    const std::string target = !m_SelectedBoneName.empty() ? m_SelectedBoneName : m_ActiveCurveName;
                    PasteKeys(m_Clipboard.Kind, target, SnapTimeIfEnabled(m_PreviewTimeSeconds));
                } else if (ImGui::IsKeyPressed(ImGuiKey_Delete) && !m_SelectedKeys.empty()) {
                    DeleteSelectedKeys();
                } else if (ImGui::IsKeyPressed(ImGuiKey_K) && !m_SelectedBoneName.empty()) {
                    KeySelectedBoneAtCurrentTime(false);
                }
            }
        }

        RenderToolbar();
        ImGui::Dummy(ImVec2(0.0f, 4.0f));

        const float totalAvailW = ImGui::GetContentRegionAvail().x;
        const float availH = std::max(140.0f, ImGui::GetContentRegionAvail().y);
        constexpr float kSplitterPx = 6.0f;
        const bool showShelf = m_ShowAssetShelf && totalAvailW >= 780.0f;
        const float shelfW = showShelf ? std::clamp(m_AssetShelfWidth, 175.0f, std::min(300.0f, totalAvailW * 0.28f)) : 0.0f;
        const float availW = showShelf ? std::max(260.0f, totalAvailW - shelfW - kSplitterPx) : totalAvailW;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::BeginChild("##AnimStudioBodyHost", ImVec2(totalAvailW, availH), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

        if (showShelf) {
            RenderAssetShelfPane(shelfW, availH);
            ImGui::SameLine(0.0f, 0.0f);
            float shelfRatio = shelfW / std::max(1.0f, totalAvailW - kSplitterPx);
            if (DrawVerticalSplitter("##AnimShelfSplit", shelfRatio, totalAvailW, 175.0f, 400.0f, availH)) {
                m_AssetShelfWidth = std::clamp(shelfRatio * (totalAvailW - kSplitterPx), 175.0f, 300.0f);
            }
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
            ImGui::BeginChild("##AnimStudioMainArea", ImVec2(availW, availH), false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        }

        if (m_Mode == AnimationStudioMode::Clip && !m_HasExplicitClipDoc) {
            RenderAnimationsEmptyState(availW, availH);
        } else if (m_Mode == AnimationStudioMode::Clip && availH >= 320.0f) {
            constexpr float kCollapsedDrawerH = 30.0f;
            if (!m_ShowClipBottomDrawer) {
                const float topH = std::max(150.0f, availH - kCollapsedDrawerH - 4.0f);
                if (m_ShowStudioInspectorPane) {
                    const float usableTopW = std::max(200.0f, availW - kSplitterPx);
                    const float previewW = std::clamp(usableTopW * m_PreviewSplitRatio, 260.0f, std::max(260.0f, usableTopW - 250.0f));
                    RenderSharedPreviewPane(previewW, topH);
                    ImGui::SameLine(0.0f, 0.0f);
                    DrawVerticalSplitter("##ClipTopSplit", m_PreviewSplitRatio, availW, 260.0f, 250.0f, topH);
                    ImGui::SameLine(0.0f, 0.0f);
                    RenderClipMode(topH);
                } else {
                    RenderSharedPreviewPane(availW, topH);
                }
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                const ImVec2 barPos = ImGui::GetCursorScreenPos();
                ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgPanel);
                ImGui::BeginChild("##AnimClipDrawerCollapsed", ImVec2(availW, kCollapsedDrawerH), false,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                EditorWidgets::DrawElevatedSurface(ImGui::GetWindowDrawList(), barPos,
                                                   ImVec2(barPos.x + availW, barPos.y + kCollapsedDrawerH),
                                                   EditorTheme::BgPanel, 4.0f, false, true, &EditorTheme::BorderSubtle);
                ImGui::SetCursorPos(ImVec2(10.0f, 7.0f));
                ImGui::TextColored(EditorTheme::TextSecondary, "Timeline Drawer (Collapsed)");
                ImGui::SameLine(std::max(210.0f, availW - 86.0f));
                ImGui::SetCursorPosY(2.0f);
                if (EditorWidgets::SegmentedTextButton("##ExpandClipDrawer", nullptr, "Expand", false,
                                                       "Expand Clip Timeline Drawer", 76.0f, false, false)) {
                    m_ShowClipBottomDrawer = true;
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else {
            const float minTopH = 150.0f;
            const float minBottomH = 150.0f;
            const float usableH = std::max(100.0f, availH - kSplitterPx);
            const float bottomH = std::clamp(usableH * m_ClipTimelineRatio, minBottomH, std::max(minBottomH, usableH - minTopH));
            const float topH = std::max(minTopH, usableH - bottomH);

            if (m_ShowStudioInspectorPane) {
                const float usableTopW = std::max(200.0f, availW - kSplitterPx);
                const float previewW = std::clamp(usableTopW * m_PreviewSplitRatio, 260.0f, std::max(260.0f, usableTopW - 250.0f));

                RenderSharedPreviewPane(previewW, topH);
                ImGui::SameLine(0.0f, 0.0f);
                DrawVerticalSplitter("##ClipTopSplit", m_PreviewSplitRatio, availW, 260.0f, 250.0f, topH);
                ImGui::SameLine(0.0f, 0.0f);
                RenderClipMode(topH);
            } else {
                RenderSharedPreviewPane(availW, topH);
            }

            // Draggable horizontal splitter between viewport and timeline (invert delta logic by editing top ratio)
            float topRatio = 1.0f - m_ClipTimelineRatio;
            if (DrawHorizontalSplitter("##ClipTimelineSplit", topRatio, availH, minTopH, minBottomH, availW)) {
                m_ClipTimelineRatio = std::clamp(1.0f - topRatio, 0.18f, 0.65f);
            }

            const ImVec2 timelinePos = ImGui::GetCursorScreenPos();
            const float timelineW = ImGui::GetContentRegionAvail().x;
            constexpr float kHeaderH = 34.0f;
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
            ImGui::BeginChild("##AnimClipTimelineContainer", ImVec2(timelineW, bottomH), false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            DrawStudioPaneShell(ImGui::GetWindowDrawList(), timelinePos,
                                ImVec2(timelinePos.x + timelineW, timelinePos.y + bottomH), kHeaderH);
            {
                // Clean 34px timeline header bar
                ImGui::SetCursorPos(ImVec2(8.0f, 2.0f));
                int sub = static_cast<int>(m_ClipSubView);
                static const StudioTabItem kTimelineTabs[] = {
                    { "Split",      KITE_ICON_COLUMNS, false },
                    { "Dope Sheet", KITE_ICON_LIST,    false },
                    { "Curves",     KITE_ICON_ACTIVITY,false }
                };
                if (DrawUnderlineTabStrip("##ClipSubViewTabs", kTimelineTabs, 3, sub, 30.0f)) {
                    m_ClipSubView = static_cast<ClipEditorSubView>(sub);
                }

                ImGui::SameLine(0.0f, 10.0f);
                ImGui::SetCursorPosY(9.0f);
                EditorWidgets::ToolbarSeparator(18.0f);
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::SetCursorPosY(6.0f);
                EditorWidgets::SearchInput("##TimelineSearch", m_TimelineSearchBuf, sizeof(m_TimelineSearchBuf), "Filter tracks...", 132.0f);
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::SetCursorPosY(6.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
                ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);
                if (ImGui::Button(KITE_ICON_CODICON_EXPAND "##DopeExpandAll", ImVec2(24.0f, 22.0f))) {
                    ExpandAllDopeBones();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Expand All Bone Tracks");
                ImGui::SameLine(0.0f, 2.0f);
                if (ImGui::Button(KITE_ICON_CODICON_COLLAPSE "##DopeCollapseAll", ImVec2(24.0f, 22.0f))) {
                    CollapseAllDopeBones();
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Collapse All Bone Tracks");
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar(2);

                // Compact track-group visibility filter pills
                if (timelineW > 980.0f) {
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::SetCursorPosY(4.0f);
                    if (EditorWidgets::SegmentedTextButton("##FilterBones", nullptr, "Bones", m_TimelineShowBones, "Show/Hide Bone Tracks", 44.0f, false, false))
                        m_TimelineShowBones = !m_TimelineShowBones;
                    ImGui::SameLine(0.0f, 2.0f);
                    if (EditorWidgets::SegmentedTextButton("##FilterCurves", nullptr, "Curves", m_TimelineShowCurves, "Show/Hide Float Curve Tracks", 48.0f, false, false))
                        m_TimelineShowCurves = !m_TimelineShowCurves;
                    ImGui::SameLine(0.0f, 2.0f);
                    if (EditorWidgets::SegmentedTextButton("##FilterEvents", nullptr, "Events", m_TimelineShowEvents, "Show/Hide Event Tracks", 48.0f, false, false))
                        m_TimelineShowEvents = !m_TimelineShowEvents;
                    ImGui::SameLine(0.0f, 2.0f);
                    if (EditorWidgets::SegmentedTextButton("##FilterMarkers", nullptr, "Markers", m_TimelineShowMarkers, "Show/Hide Sync Marker Tracks", 52.0f, false, false))
                        m_TimelineShowMarkers = !m_TimelineShowMarkers;
                    ImGui::SameLine(0.0f, 2.0f);
                    if (EditorWidgets::SegmentedTextButton("##FilterWarp", nullptr, "Warp", m_TimelineShowMotionWarp, "Show/Hide Motion Warp Tracks", 40.0f, false, false))
                        m_TimelineShowMotionWarp = !m_TimelineShowMotionWarp;
                }

                if (!m_IsolatedTrack.empty() && timelineW > 900.0f) {
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::SetCursorPosY(4.0f);
                    const std::string isoLbl = "Iso: " + m_IsolatedTrack + " x";
                    if (EditorWidgets::SegmentedTextButton("##ClearIsoTrack", nullptr, isoLbl.c_str(), true,
                                                           "Click to clear track isolation",
                                                           std::clamp(ImGui::CalcTextSize(isoLbl.c_str()).x + 14.0f, 68.0f, 150.0f),
                                                           false, false)) {
                        ClearIsolatedTrack();
                    }
                }

                ImGui::SameLine(0.0f, 8.0f);
                ImGui::SetCursorPosY(6.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, m_TimelineSnap ? EditorTheme::AccentPrimarySoft : EditorTheme::BgElevated);
                ImGui::PushStyleColor(ImGuiCol_Border, m_TimelineSnap ? EditorTheme::WithAlpha(EditorTheme::AccentPrimary, 0.55f) : EditorTheme::BorderSubtle);
                ImGui::PushStyleColor(ImGuiCol_Text, m_TimelineSnap ? EditorTheme::AccentPrimaryHover : EditorTheme::TextSecondary);
                if (ImGui::Button(KITE_ICON_MAGNET "##DopeSnapBtn", ImVec2(26.0f, 24.0f))) {
                    m_TimelineSnap = !m_TimelineSnap;
                }
                ImGui::PopStyleColor(3);
                ImGui::PopStyleVar(2);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                    ImGui::SetTooltip(m_TimelineSnap ? "Frame Snap: ON" : "Frame Snap: OFF");
                }

                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetCursorPosY(6.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, 0.0f));
                if (ImGui::Button(KITE_ICON_ZOOM_OUT "##DopeZoomOut", ImVec2(24.0f, 24.0f))) {
                    m_TimelineZoom = std::clamp(m_TimelineZoom - 0.25f, 0.5f, 6.0f);
                }
                ImGui::SameLine();
                char zoomBuf[16];
                std::snprintf(zoomBuf, sizeof(zoomBuf), "%.1fx", m_TimelineZoom);
                if (ImGui::Button(zoomBuf, ImVec2(42.0f, 24.0f))) {
                    m_TimelineZoom = 1.0f;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Reset Zoom (1.0x)");
                ImGui::SameLine();
                if (ImGui::Button(KITE_ICON_ZOOM_IN "##DopeZoomIn", ImVec2(24.0f, 24.0f))) {
                    m_TimelineZoom = std::clamp(m_TimelineZoom + 0.25f, 0.5f, 6.0f);
                }
                ImGui::PopStyleVar(2);

                // Right-aligned authoring & edit tools
                const float rightClusterW = 326.0f;
                if (timelineW > 790.0f) {
                    ImGui::SameLine(timelineW - rightClusterW - 8.0f);
                } else {
                    ImGui::SameLine(0.0f, 10.0f);
                }
                ImGui::SetCursorPosY(6.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::BgElevated);
                ImGui::PushStyleColor(ImGuiCol_Border, EditorTheme::BorderSubtle);
                if (ImGui::Button(KITE_ICON_PLUS " Event##Bar", ImVec2(64.0f, 24.0f))) {
                    AnimationEventDefinition ev;
                    ev.Id = GenerateAnimationId();
                    ev.Name = m_NewEventNameBuf[0] ? m_NewEventNameBuf : "Event";
                    ev.Time = SnapTimeIfEnabled(m_PreviewTimeSeconds);
                    InsertEvent(ev);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::Button(KITE_ICON_PLUS " Marker##Bar", ImVec2(68.0f, 24.0f))) {
                    SyncMarkerDefinition mk;
                    mk.Id = GenerateAnimationId();
                    mk.Name = m_NewMarkerNameBuf[0] ? m_NewMarkerNameBuf : "Sync";
                    mk.Time = SnapTimeIfEnabled(m_PreviewTimeSeconds);
                    InsertSyncMarker(mk);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::Button(KITE_ICON_PLUS " Warp##Bar", ImVec2(58.0f, 24.0f))) {
                    MotionWarpWindowDefinition mw;
                    mw.Id = GenerateAnimationId();
                    mw.WindowName = "WarpWindow";
                    mw.WarpTargetName = "Target";
                    mw.StartTime = SnapTimeIfEnabled(m_PreviewTimeSeconds);
                    mw.EndTime = std::min(std::max(0.05f, m_ClipDoc.GetDefinition().Duration), mw.StartTime + 0.25f);
                    AddClipMotionWarpWindow(mw);
                }
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::BeginDisabled(m_SelectedKeys.empty());
                if (ImGui::Button(KITE_ICON_COPY "##ClipCopyKeys", ImVec2(26.0f, 24.0f))) CopySelectedKeys();
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
                    ImGui::SetTooltip("Copy Keys (Ctrl+C)");
                }
                ImGui::SameLine(0.0f, 3.0f);
                ImGui::BeginDisabled(!m_Clipboard.HasData());
                if (ImGui::Button(KITE_ICON_CLIPBOARD "##ClipPasteKeys", ImVec2(26.0f, 24.0f))) {
                    const std::string target = (m_Clipboard.Kind == ClipTrackKind::FloatCurve)
                        ? m_ActiveCurveName
                        : (!m_SelectedKeys.empty() ? m_SelectedKeys.front().TrackName : m_SelectedBoneName);
                    PasteKeys(m_Clipboard.Kind, target, SnapTimeIfEnabled(m_PreviewTimeSeconds));
                }
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
                    ImGui::SetTooltip("Paste Keys (Ctrl+V)");
                }
                ImGui::SameLine(0.0f, 3.0f);
                ImGui::BeginDisabled(m_SelectedKeys.empty());
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::WithAlpha(EditorTheme::StopRed, 0.28f));
                if (ImGui::Button(KITE_ICON_TRASH "##ClipDeleteKeys", ImVec2(26.0f, 24.0f))) DeleteSelectedKeys();
                ImGui::PopStyleColor();
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort)) {
                    ImGui::SetTooltip("Delete Keys (Del)");
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar(2);
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetCursorPosY(4.0f);
                if (EditorWidgets::SegmentedTextButton("##CollapseClipDrawer", nullptr, KITE_ICON_CHEVRON_DOWN, false,
                                                       "Collapse Timeline Drawer", 24.0f, false, false)) {
                    m_ShowClipBottomDrawer = false;
                }

                ImGui::SetCursorPos(ImVec2(1.0f, kHeaderH));
                const float areaH = std::max(80.0f, bottomH - kHeaderH - 2.0f);
                const float areaW = std::max(120.0f, timelineW - 2.0f);
                if (m_ClipSubView == ClipEditorSubView::Split && areaW >= 460.0f) {
                    const float usableDopeW = std::max(100.0f, areaW - kSplitterPx);
                    const float dopeW = std::clamp(usableDopeW * m_ClipDopeSplitRatio, 240.0f, std::max(240.0f, usableDopeW - 200.0f));
                    RenderClipDopeSheet(dopeW, areaH);
                    ImGui::SameLine(0.0f, 0.0f);
                    DrawVerticalSplitter("##ClipDopeSplit", m_ClipDopeSplitRatio, areaW, 240.0f, 200.0f, areaH);
                    ImGui::SameLine(0.0f, 0.0f);
                    RenderClipFloatCurveEditor(areaH);
                } else if (m_ClipSubView == ClipEditorSubView::FloatCurves) {
                    RenderClipFloatCurveEditor(areaH);
                } else {
                    RenderClipDopeSheet(areaW, areaH);
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            }
        } else if (m_Mode == AnimationStudioMode::Controller && !m_HasExplicitControllerDoc) {
            RenderAnimatorEmptyState(availW, availH);
        } else if (m_Mode == AnimationStudioMode::Controller && availW >= 820.0f && availH >= 320.0f) {
            const float usableW = std::max(300.0f, availW - kSplitterPx * (m_ShowStudioInspectorPane ? 2.0f : 1.0f));
            const float leftW = std::clamp(usableW * m_CtrlLeftRatio, 250.0f, std::max(250.0f, usableW * 0.42f));
            const float rightW = m_ShowStudioInspectorPane
                ? std::clamp(usableW * m_CtrlRightRatio, 260.0f, std::max(260.0f, usableW * 0.42f))
                : 0.0f;
            const float centerW = std::max(240.0f, usableW - leftW - rightW);

            const float usableLeftH = std::max(140.0f, availH - kSplitterPx);
            const float previewH = std::clamp(usableLeftH * m_CtrlPreviewHeightRatio, 180.0f, std::max(180.0f, usableLeftH - 120.0f));
            const float telH = std::max(110.0f, usableLeftH - previewH);

            ImGui::BeginGroup();
            RenderSharedPreviewPane(leftW, previewH);
            DrawHorizontalSplitter("##CtrlLeftVertSplit", m_CtrlPreviewHeightRatio, availH, 180.0f, 120.0f, leftW);
            const ImVec2 telPos = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
            ImGui::BeginChild("##AnimControllerTelemetryLeft", ImVec2(leftW, telH), false);
            DrawStudioPaneShell(ImGui::GetWindowDrawList(), telPos, ImVec2(telPos.x + leftW, telPos.y + telH), 32.0f);
            RenderControllerTelemetrySection();
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::EndGroup();

            ImGui::SameLine(0.0f, 0.0f);
            DrawVerticalSplitter("##CtrlSplitLeft", m_CtrlLeftRatio, usableW + kSplitterPx, 250.0f, 500.0f, availH);
            ImGui::SameLine(0.0f, 0.0f);
            if (m_ControllerGraphSubMode == ControllerGraphSubMode::PoseGraph) {
                RenderControllerPoseGraphPane(centerW, availH);
            } else {
                RenderControllerFSMGraphPane(centerW, availH);
            }
            if (m_ShowStudioInspectorPane) {
                ImGui::SameLine(0.0f, 0.0f);
                float rightInvRatio = 1.0f - m_CtrlRightRatio;
                if (DrawVerticalSplitter("##CtrlSplitRight", rightInvRatio, usableW + kSplitterPx, 500.0f, 260.0f, availH)) {
                    m_CtrlRightRatio = std::clamp(1.0f - rightInvRatio, 0.18f, 0.42f);
                }
                ImGui::SameLine(0.0f, 0.0f);
                RenderControllerAuthoringPane(availH);
            }
        } else {
            if (!m_ShowStudioInspectorPane) {
                RenderSharedPreviewPane(availW, availH);
            } else {
                const float usableW = std::max(200.0f, availW - kSplitterPx);
                const float previewW = std::clamp(usableW * m_PreviewSplitRatio, 260.0f, std::max(260.0f, usableW - 260.0f));
                RenderSharedPreviewPane(previewW, availH);
                ImGui::SameLine(0.0f, 0.0f);
                DrawVerticalSplitter("##StudioMainSplit", m_PreviewSplitRatio, availW, 260.0f, 260.0f, availH);
                ImGui::SameLine(0.0f, 0.0f);

                switch (m_Mode) {
                    case AnimationStudioMode::Rig:        RenderRigMode(availH); break;
                    case AnimationStudioMode::Clip:       RenderClipMode(availH); break;
                    case AnimationStudioMode::Controller: RenderControllerMode(availH); break;
                    case AnimationStudioMode::Montage:    RenderMontageMode(availH); break;
                }
            }
        }

        if (showShelf) {
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    void AnimationStudioPanel::OnImGuiRender(bool* p_open) {
        if (p_open && !*p_open) {
            m_IsOpen = false;
            return;
        }
        m_IsOpen = true;

        std::string title = "Animation Studio - " + GetWorkspaceTitle();
        if (IsDirty()) title += "*";
        title += "###AnimationStudio";

        ImGui::SetNextWindowSize(ImVec2(1280.0f, 760.0f), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title.c_str(), p_open)) {
            RenderWorkspaceContents();
        }
        ImGui::End();
    }

    void AnimationStudioPanel::RenderWorkspaceView(const ImVec2& pos, const ImVec2& size, std::string_view windowID) {
        m_IsOpen = true;

        std::string title = "##AnimationStudioWorkspace";
        if (!windowID.empty()) {
            title.push_back('_');
            title.append(windowID);
        }

        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(ImVec2(std::max(1.0f, size.x), std::max(1.0f, size.y)));
        if (const ImGuiViewport* mainVp = ImGui::GetMainViewport()) {
            ImGui::SetNextWindowViewport(mainVp->ID);
        }

        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDocking |
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoSavedSettings;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgVoid);
        if (ImGui::Begin(title.c_str(), nullptr, flags)) {
            RenderWorkspaceContents();
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

} // namespace Kite
