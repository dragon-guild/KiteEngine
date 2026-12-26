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

#include <Kite/RigGraph.hpp>
#include <cmath>

namespace Kite::RigGraphDetail {

    inline bool IsFiniteVec3(const glm::vec3& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    inline bool IsFiniteQuat(const glm::quat& q) noexcept {
        return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
    }

    inline bool IsFiniteTransform(const BoneTransform& xf) noexcept {
        return IsFiniteVec3(xf.Translation) && IsFiniteQuat(xf.Rotation) && IsFiniteVec3(xf.Scale);
    }

    inline glm::quat SafeNormalizeQuat(const glm::quat& q) noexcept {
        const float len2 = glm::dot(q, q);
        if (!std::isfinite(len2) || len2 < 1e-12f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        return q * (1.0f / std::sqrt(len2));
    }

    inline int32_t FindCurveIndex(const RigGraphExecutionContext& ctx, const std::string& name) noexcept {
        if (!ctx.CurveNames || name.empty()) return -1;
        for (size_t i = 0; i < ctx.CurveNames->size(); ++i) {
            if ((*ctx.CurveNames)[i] == name) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    RigControlValue ResolveControlValue(const RigGraphProgram& program,
                                        int32_t ctrlIdx,
                                        const RigControlStateBuffer* mutableState,
                                        const RigControlStateBuffer* readOnlyState) noexcept;

    void ComputeNullAndControlModelGlobals(const RigGraphProgram& program,
                                           const std::vector<glm::mat4>& boneGlobals,
                                           const RigControlStateBuffer* mutableState,
                                           const RigControlStateBuffer* readOnlyState,
                                           std::vector<glm::mat4>& outNullGlobals,
                                           std::vector<glm::mat4>& outControlGlobals);

    glm::mat4 ComputeSpaceMatrix(int32_t spaceIndex,
                                 const std::vector<glm::mat4>& boneGlobals,
                                 const std::vector<glm::mat4>& nullGlobals) noexcept;

    glm::vec3 SafeNormalizeVec3(const glm::vec3& v, const glm::vec3& fallback) noexcept;
    glm::quat SafeRotationBetween(const glm::vec3& fromRaw, const glm::vec3& toRaw) noexcept;
    BoneTransform ComputeParentModelTransform(const Skeleton& rig,
                                              size_t boneIndex,
                                              const std::vector<glm::mat4>& globals) noexcept;
    bool EnsureBoneGlobals(const Skeleton& rig,
                           const AnimationPose& pose,
                           RigGraphScratch& scratch,
                           const RigGraphExecutionContext& ctx);
    glm::quat ExtractTwistAroundAxis(const glm::quat& relRotRaw,
                                     const glm::vec3& axisRaw,
                                     float& outAngleRad,
                                     glm::quat* outSwing = nullptr) noexcept;

    bool ExecuteAimConstraint(const CompiledRigOp& op,
                              const Skeleton& rig,
                              AnimationPose& ioPose,
                              RigGraphScratch& scratch,
                              const RigGraphExecutionContext& ctx,
                              const char*& outError);

    bool ExecuteTwoBoneIK(const CompiledRigOp& op,
                          const Skeleton& rig,
                          AnimationPose& ioPose,
                          RigGraphScratch& scratch,
                          const RigGraphExecutionContext& ctx,
                          const char*& outError);

    bool ExecuteHingeConstraint(const CompiledRigOp& op,
                                const Skeleton& rig,
                                AnimationPose& ioPose,
                                RigGraphScratch& scratch,
                                const RigGraphExecutionContext& ctx,
                                const char*& outError);

    bool ExecuteComposeTransform(const CompiledRigOp& op,
                                 RigGraphScratch& scratch,
                                 const char*& outError);

    bool ExecuteDecomposeTransform(const CompiledRigOp& op,
                                   RigGraphScratch& scratch,
                                   const char*& outError);

    bool ExecuteMakeVec3(const CompiledRigOp& op,
                         RigGraphScratch& scratch,
                         const char*& outError);

    bool ExecuteBreakVec3(const CompiledRigOp& op,
                          RigGraphScratch& scratch,
                          const char*& outError);

    bool ExecuteCCDIK(const CompiledRigOp& op,
                      const Skeleton& rig,
                      AnimationPose& ioPose,
                      RigGraphScratch& scratch,
                      const RigGraphExecutionContext& ctx,
                      const char*& outError);

    bool ExecuteWorldTrace(const CompiledRigOp& op,
                           RigGraphScratch& scratch,
                           const RigGraphExecutionContext& ctx,
                           const char*& outError);

    bool ExecuteReadSceneEntity(const CompiledRigOp& op,
                                RigGraphScratch& scratch,
                                const RigGraphExecutionContext& ctx,
                                const char*& outError);

} // namespace Kite::RigGraphDetail
