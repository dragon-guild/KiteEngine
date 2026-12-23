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

#pragma once

#include <Kite/AnimationStudioPanel.hpp>
#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationSceneBinding.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/AssetManager.hpp>
#include <Kite/Components.hpp>
#include <Kite/LightingComponents.hpp>
#include <Kite/AnimationComponents.hpp>
#include <Kite/EditorIcons.hpp>
#include <Kite/EditorTheme.hpp>
#include <Kite/EditorWidgets.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/ImGuiLayer.hpp>
#include <Kite/Path.hpp>
#include <Kite/PlatformUtils.hpp>
#include <Kite/RenderBackendPolicy.hpp>
#include <Kite/RenderContracts.hpp>
#include <Kite/SceneExtraction.hpp>
#include <Kite/Window.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Kite::AnimationStudioInternal {

    inline constexpr float kKeyTimeCollisionEps = 1e-4f;

    struct SegmentDist2D {
        float DistancePx = 1e9f;
        float T = 0.0f;
    };

    struct DopeSheetRow {
        ClipTrackKind Kind = ClipTrackKind::Position;
        std::string TrackName;
        std::string Label;
    };

    bool ConfigureHeadlessPreviewTargets(
        std::shared_ptr<RHI::RHIViewTargets>& targets,
        uint32_t width,
        uint32_t height,
        const SceneRenderSettings& settings,
        const RenderVolumetricFog* authoredFog,
        const RenderDDGIProbeGrid* authoredDDGI);

    SceneRenderSettings BuildStudioPreviewSettings(const SceneRenderSettings& hostSettings,
                                                   bool hasHostSettings,
                                                   bool matchHost,
                                                   bool wireframe);

    std::filesystem::path ResolveRefToAbsolute(const std::string& ref, const std::string& ownerPath);

    std::shared_ptr<AnimationClip> BuildRuntimeClipFromDef(const AnimationClipDefinition& def,
                                                           const std::shared_ptr<const Skeleton>& skeleton);

    void BuildSingleClipPreviewProgramAndAnimator(
        const AnimationClipDefinition& def,
        const std::shared_ptr<const Skeleton>& skel,
        const SkeletonDefinition& skelDef,
        const std::filesystem::path& skelPath,
        const std::shared_ptr<const AnimationClip>& runtimeClip,
        bool looping,
        std::shared_ptr<const CompiledControllerProgram>& outProgram,
        std::shared_ptr<Animator>& outAnimator);

    std::string NormalizeRetargetJointName(std::string_view raw);
    int DetectJointSide(std::string_view raw);
    RetargetChainRole InferRetargetChainRole(std::string_view raw);
    const char* RetargetStrictnessLabel(RetargetTransformStrictness s) noexcept;
    const char* RetargetRootPolicyLabel(RetargetRootTranslationPolicy p) noexcept;
    const char* RetargetChainRoleLabel(RetargetChainRole r) noexcept;

    void AppendWireAABB(std::vector<RenderDebugLine>& outLines,
                        const glm::mat4& xform,
                        const glm::vec3& bMin,
                        const glm::vec3& bMax,
                        const glm::vec4& color);
    void AppendWireCross(std::vector<RenderDebugLine>& outLines,
                         const glm::vec3& center,
                         float halfExtent,
                         const glm::vec4& color);
    void AppendWireTriad(std::vector<RenderDebugLine>& outLines,
                         const glm::mat4& xform,
                         float axisLen);

    SegmentDist2D DistancePointToSegment2D(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b);
    bool IsFiniteVec3(const glm::vec3& v);
    bool IsValidQuat(const glm::quat& q);
    const char* InterpolationLabel(AnimationInterpolation mode) noexcept;
    std::vector<DopeSheetRow> BuildDopeSheetRows(const AnimationClipDefinition& def);

    AnimationChannel* FindMutableChannel(AnimationClipDefinition& def, const std::string& boneName);
    const AnimationChannel* FindConstChannel(const AnimationClipDefinition& def, const std::string& boneName);
    AnimationFloatCurve* FindMutableCurve(AnimationClipDefinition& def, const std::string& curveName);
    const AnimationFloatCurve* FindConstCurve(const AnimationClipDefinition& def, const std::string& curveName);

    template<typename T>
    inline bool HasTimeCollision(const std::vector<Keyframe<T>>& keys, float t, size_t skipIndex = size_t(-1)) {
        for (size_t i = 0; i < keys.size(); ++i) {
            if (i == skipIndex) continue;
            if (std::abs(keys[i].TimeStamp - t) <= kKeyTimeCollisionEps) return true;
        }
        return false;
    }

    bool TryGetClipKeyTime(const AnimationClipDefinition& def, const ClipKeyRef& ref, float& outTime);

    template<typename KeyT>
    inline void EraseKeysBySortedIndices(std::vector<KeyT>& vec, std::vector<size_t> indicesDesc) {
        std::sort(indicesDesc.begin(), indicesDesc.end(), std::greater<size_t>());
        indicesDesc.erase(std::unique(indicesDesc.begin(), indicesDesc.end()), indicesDesc.end());
        for (size_t idx : indicesDesc) {
            if (idx < vec.size()) {
                vec.erase(vec.begin() + static_cast<ptrdiff_t>(idx));
            }
        }
    }

    const char* ParamTypeLabel(AnimatorParameterType t) noexcept;
    const char* StateNodeTypeLabel(AnimationNodeType t) noexcept;
    const char* BlendModeLabel(TransitionBlendMode m) noexcept;
    const char* ConditionOpLabel(ConditionOperator op) noexcept;
    const char* LayerModeLabel(AnimationLayerMode m) noexcept;
    std::string ToPreferredAssetRef(const std::filesystem::path& p);

    // Deterministic tagged canvas node IDs for Animator FSM & PoseGraph canvases (zero side-tables).
    inline constexpr uint64_t kCanvasNodeAnyState    = 1ULL;
    inline constexpr uint64_t kCanvasNodeSubEntry    = 2ULL;
    inline constexpr uint64_t kCanvasNodeSubExit     = 3ULL;
    inline constexpr uint64_t kCanvasNodePoseRootSM  = 10ULL;
    inline constexpr uint64_t kCanvasNodePoseOutput  = 11ULL;
    inline constexpr uint64_t kCanvasTagMask         = 0xF0000000ULL;
    inline constexpr uint64_t kCanvasIndexMask       = 0x0FFFFFFFULL;
    inline constexpr uint64_t kCanvasTagState        = 0x10000000ULL;
    inline constexpr uint64_t kCanvasTagAlias        = 0x20000000ULL;
    inline constexpr uint64_t kCanvasTagConduit      = 0x30000000ULL;
    inline constexpr uint64_t kCanvasTagSubMachine   = 0x40000000ULL;
    inline constexpr uint64_t kCanvasTagPoseNode     = 0x50000000ULL;

    enum class CanvasNodeKind : uint8_t {
        Invalid = 0,
        AnyState,
        SubEntry,
        SubExit,
        State,
        StateAlias,
        Conduit,
        SubStateMachine,
        PoseRootSM,
        PoseOutput,
        PoseGraphNode
    };

    inline constexpr uint64_t EncodeCanvasStateId(size_t index) noexcept { return kCanvasTagState | static_cast<uint64_t>(index); }
    inline constexpr uint64_t EncodeCanvasAliasId(size_t index) noexcept { return kCanvasTagAlias | static_cast<uint64_t>(index); }
    inline constexpr uint64_t EncodeCanvasConduitId(size_t index) noexcept { return kCanvasTagConduit | static_cast<uint64_t>(index); }
    inline constexpr uint64_t EncodeCanvasSubMachineId(size_t index) noexcept { return kCanvasTagSubMachine | static_cast<uint64_t>(index); }
    inline constexpr uint64_t EncodeCanvasPoseNodeId(size_t index) noexcept { return kCanvasTagPoseNode | static_cast<uint64_t>(index); }

    inline bool DecodeCanvasNodeId(uint64_t nid, CanvasNodeKind& outKind, size_t& outIndex) noexcept {
        outIndex = 0;
        if (nid == kCanvasNodeAnyState)   { outKind = CanvasNodeKind::AnyState;   return true; }
        if (nid == kCanvasNodeSubEntry)   { outKind = CanvasNodeKind::SubEntry;   return true; }
        if (nid == kCanvasNodeSubExit)    { outKind = CanvasNodeKind::SubExit;    return true; }
        if (nid == kCanvasNodePoseRootSM) { outKind = CanvasNodeKind::PoseRootSM; return true; }
        if (nid == kCanvasNodePoseOutput) { outKind = CanvasNodeKind::PoseOutput; return true; }
        const uint64_t tag = nid & kCanvasTagMask;
        const uint64_t idx = nid & kCanvasIndexMask;
        if (tag == kCanvasTagState)      { outKind = CanvasNodeKind::State;           outIndex = static_cast<size_t>(idx); return true; }
        if (tag == kCanvasTagAlias)      { outKind = CanvasNodeKind::StateAlias;      outIndex = static_cast<size_t>(idx); return true; }
        if (tag == kCanvasTagConduit)    { outKind = CanvasNodeKind::Conduit;         outIndex = static_cast<size_t>(idx); return true; }
        if (tag == kCanvasTagSubMachine) { outKind = CanvasNodeKind::SubStateMachine; outIndex = static_cast<size_t>(idx); return true; }
        if (tag == kCanvasTagPoseNode)   { outKind = CanvasNodeKind::PoseGraphNode;   outIndex = static_cast<size_t>(idx); return true; }
        outKind = CanvasNodeKind::Invalid;
        return false;
    }

    inline AnimationId ResolveCanvasNodeAnimId(const AnimatorControllerDefinition& def, uint64_t nid) {
        CanvasNodeKind kind = CanvasNodeKind::Invalid;
        size_t idx = 0;
        if (!DecodeCanvasNodeId(nid, kind, idx)) return {};
        switch (kind) {
            case CanvasNodeKind::State:
                return (idx < def.States.size()) ? def.States[idx].Id : AnimationId{};
            case CanvasNodeKind::StateAlias:
                return (idx < def.StateAliases.size()) ? def.StateAliases[idx].Id : AnimationId{};
            case CanvasNodeKind::Conduit:
                return (idx < def.Conduits.size()) ? def.Conduits[idx].Id : AnimationId{};
            case CanvasNodeKind::SubStateMachine:
                return (idx < def.SubStateMachines.size()) ? def.SubStateMachines[idx].Id : AnimationId{};
            case CanvasNodeKind::PoseGraphNode:
                return (idx < def.PoseGraphNodes.size()) ? def.PoseGraphNodes[idx].Id : AnimationId{};
            default:
                return {};
        }
    }

    inline std::string ResolveControllerNodeName(const AnimatorControllerDefinition& def, const AnimationId& id) {
        if (id.empty()) return "?";
        if (const auto* s = def.FindState(id)) return s->Name;
        if (const auto* a = def.FindStateAlias(id)) return a->Name;
        if (const auto* c = def.FindConduit(id)) return c->Name;
        if (const auto* sub = def.FindSubStateMachine(id)) return sub->Name;
        return "?";
    }

    // Shared Matte Graphite & Warm Amber Studio UI Helpers
    struct StudioTabItem {
        const char* Label = "";
        const char* Icon = nullptr;
        bool Dirty = false;
    };

    void DrawStudioPaneShell(ImDrawList* dl, ImVec2 min, ImVec2 max, float headerHeight = 0.0f);
    bool DrawVerticalSplitter(const char* id, float& ratioInOut, float totalWidth, float minLeftPx, float minRightPx, float height);
    bool DrawHorizontalSplitter(const char* id, float& ratioInOut, float totalHeight, float minTopPx, float minBottomPx, float width);
    bool DrawUnderlineTabStrip(const char* id, const StudioTabItem* items, size_t count, int& activeIndexInOut, float height = 30.0f);
    void DrawStudioMetricPill(const char* label, const char* value, const ImVec4* accent = nullptr);
    void DrawMiniProgressBar(float fraction, float height, const ImVec4& fillColor);
    std::string StripAssetExtension(std::string_view filename);
    std::string NormalizePathKeyFast(const std::filesystem::path& p);

    struct ScannedRigAssets {
        std::vector<std::filesystem::path> AllSkeletons;
        std::vector<std::filesystem::path> Meshes;
        std::vector<std::filesystem::path> Clips;
        std::vector<std::filesystem::path> Montages;
        std::vector<std::filesystem::path> Controllers;
        std::vector<std::filesystem::path> RigGraphs;
        std::vector<std::filesystem::path> PoseDatabases;
    };

    void ScanCompatibleRigAssetsSinglePass(const std::filesystem::path& skelPath,
                                           const std::string& rigSig,
                                           ScannedRigAssets& outAssets,
                                           bool matchAllWhenNoSkeleton = false);

    void ScanRetargetRigAssetsSinglePass(const std::filesystem::path& srcSkelPath,
                                         const std::string& srcRigSig,
                                         const std::filesystem::path& tgtSkelPath,
                                         const std::string& tgtRigSig,
                                         std::vector<std::filesystem::path>& outAllSkeletons,
                                         std::vector<std::filesystem::path>& outSrcMeshes,
                                         std::vector<std::filesystem::path>& outSrcClips,
                                         std::vector<std::filesystem::path>& outTgtMeshes);

} // namespace Kite::AnimationStudioInternal
