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

#include <Kite/Export.hpp>
#include <Kite/AnimationDefinition.hpp>
#include <Kite/AnimationPose.hpp>
#include <Kite/Skeleton.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    enum class MirrorAxis : uint32_t {
        X = 0,
        Y = 1,
        Z = 2
    };

    struct MirrorBonePair {
        std::string LeftBone;
        std::string RightBone;
    };

    struct MirrorDataTableDefinition {
        uint32_t SchemaVersion = 1u;
        AnimationId Id;
        std::string Name = "MirrorDataTable";
        std::string SkeletonRef;
        std::string CompatibilitySignature;
        MirrorAxis Axis = MirrorAxis::X;
        std::vector<MirrorBonePair> BonePairs;

        KITE_API bool Validate(std::vector<std::string>* outErrors = nullptr) const;
    };

    /// Compiled symmetric L<->R bone mirror table supporting zero-alloc runtime
    /// and bake-time pose mirroring across arbitrary joint bind orientations.
    class MirrorDataTable {
    public:
        MirrorDataTable() = default;

        KITE_API static MirrorDataTableDefinition AutoGeneratePairs(
            const Skeleton& rig,
            MirrorAxis axis = MirrorAxis::X,
            const std::string& name = "AutoMirrorTable");

        KITE_API static std::shared_ptr<MirrorDataTable> Compile(
            const MirrorDataTableDefinition& def,
            const Skeleton& rig,
            std::string* outError = nullptr);

        /// Mirrors srcPose into outMirroredPose with zero heap allocations
        /// (outMirroredPose must be pre-sized to rig bone count; safe when &srcPose != &outMirroredPose).
        KITE_API void MirrorPose(const AnimationPose& srcPose,
                                 AnimationPose& outMirroredPose) const noexcept;

        MirrorAxis GetAxis() const noexcept { return m_Axis; }
        size_t GetBoneCount() const noexcept { return m_MirrorIndex.size(); }
        size_t GetPairedBoneCount() const noexcept { return m_PairedCount; }
        const std::string& GetName() const noexcept { return m_Name; }
        const std::string& GetCompatibilitySignature() const noexcept { return m_CompatibilitySignature; }

    private:
        std::string m_Name;
        std::string m_CompatibilitySignature;
        MirrorAxis m_Axis = MirrorAxis::X;
        size_t m_PairedCount = 0u;

        std::vector<int32_t> m_MirrorIndex;
        std::vector<int32_t> m_ParentIds;
        std::vector<BoneTransform> m_BindPose;
        std::vector<glm::quat> m_BindGlobalRot;
        std::vector<glm::quat> m_BindParentGlobalRotInv;
        std::vector<size_t> m_EvalOrder;
        mutable std::vector<glm::mat4> m_ScratchSrcGlobals;
        mutable std::vector<glm::quat> m_ScratchMirroredGlobalRot;
        mutable std::vector<glm::vec3> m_ScratchMirroredGlobalPos;
        mutable std::vector<glm::vec3> m_ScratchMirroredGlobalScale;
    };

    KITE_API const char* MirrorAxisToString(MirrorAxis axis) noexcept;
    KITE_API MirrorAxis MirrorAxisFromString(std::string_view s) noexcept;

} // namespace Kite
