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
