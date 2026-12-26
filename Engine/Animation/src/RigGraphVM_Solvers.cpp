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

#include "RigGraphVMInternal.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace Kite::RigGraphDetail {

namespace {
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    float NormalizeAngleRad(float a) noexcept {
        while (a > kPi) a -= kTwoPi;
        while (a < -kPi) a += kTwoPi;
        return a;
    }

    glm::vec3 PickAnyPerpendicular(const glm::vec3& dir) noexcept {
        glm::vec3 ortho = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), dir);
        if (glm::dot(ortho, ortho) < 1e-6f) {
            ortho = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), dir);
        }
        return SafeNormalizeVec3(ortho, glm::vec3(1.0f, 0.0f, 0.0f));
    }
} // namespace

    glm::vec3 SafeNormalizeVec3(const glm::vec3& v, const glm::vec3& fallback) noexcept {
        const float len2 = glm::dot(v, v);
        if (!std::isfinite(len2) || len2 < 1e-12f) {
            return fallback;
        }
        return v * (1.0f / std::sqrt(len2));
    }

    glm::quat SafeRotationBetween(const glm::vec3& fromRaw, const glm::vec3& toRaw) noexcept {
        const glm::vec3 from = SafeNormalizeVec3(fromRaw, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 to = SafeNormalizeVec3(toRaw, from);
        const float d = std::clamp(glm::dot(from, to), -1.0f, 1.0f);
        if (d > 1.0f - 1e-6f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        if (d < -1.0f + 1e-6f) {
            glm::vec3 ortho = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), from);
            if (glm::dot(ortho, ortho) < 1e-6f) {
                ortho = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), from);
            }
            return glm::angleAxis(kPi, SafeNormalizeVec3(ortho, glm::vec3(0.0f, 1.0f, 0.0f)));
        }
        const glm::vec3 axis = glm::cross(from, to);
        const float s = std::sqrt((1.0f + d) * 2.0f);
        const float invS = 1.0f / s;
        return SafeNormalizeQuat(glm::quat(s * 0.5f, axis.x * invS, axis.y * invS, axis.z * invS));
    }

    BoneTransform ComputeParentModelTransform(const Skeleton& rig,
                                              size_t boneIndex,
                                              const std::vector<glm::mat4>& globals) noexcept {
        const auto& bones = rig.GetBones();
        if (boneIndex >= bones.size()) return BoneTransform{};
        const int32_t pIdx = bones[boneIndex].ParentID;
        if (pIdx >= 0 && static_cast<size_t>(pIdx) < globals.size()) {
            return BoneTransform::FromMatrix(globals[static_cast<size_t>(pIdx)]);
        }
        return BoneTransform{};
    }

    bool EnsureBoneGlobals(const Skeleton& rig,
                           const AnimationPose& pose,
                           RigGraphScratch& scratch,
                           const RigGraphExecutionContext& ctx) {
        if (!scratch.GlobalsDirty) return true;
        const size_t boneCount = rig.GetBoneCount();
        const bool ok = (ctx.EvalOrder && ctx.EvalOrder->size() == boneCount)
            ? pose.ComputeGlobalMatricesWithOrder(rig, *ctx.EvalOrder, scratch.ModelGlobals)
            : pose.ComputeGlobalMatrices(rig, scratch.ModelGlobals);
        if (ok) {
            scratch.GlobalsDirty = false;
            scratch.ControlsDirty = true;
        }
        return ok;
    }

    glm::quat ExtractTwistAroundAxis(const glm::quat& relRotRaw,
                                     const glm::vec3& axisRaw,
                                     float& outAngleRad,
                                     glm::quat* outSwing) noexcept {
        glm::quat relRot = SafeNormalizeQuat(relRotRaw);
        if (relRot.w < 0.0f) relRot = -relRot;
        const glm::vec3 axis = SafeNormalizeVec3(axisRaw, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::vec3 rVec(relRot.x, relRot.y, relRot.z);
        const glm::vec3 proj = glm::dot(rVec, axis) * axis;
        glm::quat twistQ(relRot.w, proj.x, proj.y, proj.z);
        const float len2 = glm::dot(twistQ, twistQ);
        if (len2 > 1e-10f) {
            twistQ = SafeNormalizeQuat(twistQ);
            outAngleRad = NormalizeAngleRad(
                2.0f * std::atan2(glm::dot(glm::vec3(twistQ.x, twistQ.y, twistQ.z), axis), twistQ.w));
        } else {
            twistQ = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            outAngleRad = 0.0f;
        }
        if (outSwing) {
            *outSwing = SafeNormalizeQuat(relRot * glm::inverse(twistQ));
        }
        return twistQ;
    }

    bool ExecuteAimConstraint(const CompiledRigOp& op,
                              const Skeleton& rig,
                              AnimationPose& ioPose,
                              RigGraphScratch& scratch,
                              const RigGraphExecutionContext& ctx,
                              const char*& outError) {
        const size_t boneCount = rig.GetBoneCount();
        const bool validPrimary = (op.BoneIndex >= 0 && static_cast<size_t>(op.BoneIndex) < boneCount);
        const bool validSecondary = (op.SecondaryBoneIndex >= 0 && static_cast<size_t>(op.SecondaryBoneIndex) < boneCount);
        if (!validPrimary) {
            if (!op.AllowMissingOptional) {
                outError = "AimConstraint invalid bone";
                return false;
            }
            return true;
        }

        EnsureBoneGlobals(rig, ioPose, scratch, ctx);
        const size_t bIdx = static_cast<size_t>(op.BoneIndex);
        const uint16_t dst = op.DstReg;
        const BoneTransform curModel = BoneTransform::FromMatrix(scratch.ModelGlobals[bIdx]);
        const glm::vec3 targetPos = validSecondary
            ? (glm::vec3(scratch.ModelGlobals[static_cast<size_t>(op.SecondaryBoneIndex)][3]) + op.VecA)
            : ((op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
                ? scratch.VecRegs[op.SrcRegA]
                : op.VecA);
        const glm::vec3 toTarget = targetPos - curModel.Translation;
        if (!IsFiniteVec3(toTarget) || glm::dot(toTarget, toTarget) < 1e-10f) return true;

        const glm::vec3 aimDir = SafeNormalizeVec3(toTarget, glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 localAim = SafeNormalizeVec3(op.VecB, glm::vec3(0.0f, 0.0f, 1.0f));
        const bool useUpAxis = (glm::dot(op.VecC, op.VecC) > 1e-8f) || (op.SrcRegB != 0xFFFFu);

        glm::quat targetModelRot;
        bool computedUpBasis = false;
        if (useUpAxis) {
            const glm::vec3 localUpRaw = (glm::dot(op.VecC, op.VecC) > 1e-8f)
                ? SafeNormalizeVec3(op.VecC, glm::vec3(0.0f, 1.0f, 0.0f))
                : glm::vec3(0.0f, 1.0f, 0.0f);
            glm::vec3 localUp = localUpRaw - localAim * glm::dot(localUpRaw, localAim);
            if (glm::dot(localUp, localUp) >= 1e-6f) {
                localUp = SafeNormalizeVec3(localUp, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::vec3 localSide = glm::cross(localAim, localUp);

                const glm::vec3 worldUpRef = (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.VecRegs.size())
                    ? SafeNormalizeVec3(scratch.VecRegs[op.SrcRegB], glm::vec3(0.0f, 1.0f, 0.0f))
                    : SafeNormalizeVec3(SafeNormalizeQuat(op.QuatA) * glm::vec3(0.0f, 1.0f, 0.0f),
                                        glm::vec3(0.0f, 1.0f, 0.0f));
                glm::vec3 targetUp = worldUpRef - aimDir * glm::dot(worldUpRef, aimDir);
                if (glm::dot(targetUp, targetUp) < 1e-6f) {
                    const glm::vec3 curWorldUp = curModel.Rotation * localUp;
                    targetUp = curWorldUp - aimDir * glm::dot(curWorldUp, aimDir);
                    if (glm::dot(targetUp, targetUp) < 1e-6f) {
                        targetUp = PickAnyPerpendicular(aimDir);
                    }
                }
                targetUp = SafeNormalizeVec3(targetUp, glm::vec3(0.0f, 1.0f, 0.0f));
                const glm::vec3 targetSide = glm::cross(aimDir, targetUp);

                const glm::mat3 localBasis(localAim, localUp, localSide);
                const glm::mat3 targetBasis(aimDir, targetUp, targetSide);
                targetModelRot = SafeNormalizeQuat(glm::quat_cast(targetBasis * glm::transpose(localBasis)));
                computedUpBasis = IsFiniteQuat(targetModelRot);
            }
        }
        if (!computedUpBasis) {
            const glm::vec3 curWorldFwd = curModel.Rotation * localAim;
            const glm::quat deltaWorld = SafeRotationBetween(curWorldFwd, aimDir);
            targetModelRot = SafeNormalizeQuat(deltaWorld * curModel.Rotation);
        }

        const BoneTransform parentModel = ComputeParentModelTransform(rig, bIdx, scratch.ModelGlobals);
        const glm::quat targetLocalRot = SafeNormalizeQuat(glm::inverse(parentModel.Rotation) * targetModelRot);
        const float w = std::clamp(op.Weight, 0.0f, 1.0f);
        ioPose.Transforms[bIdx].Rotation = SafeNormalizeQuat(
            glm::slerp(SafeNormalizeQuat(ioPose.Transforms[bIdx].Rotation), targetLocalRot, w));
        scratch.QuatRegs[dst] = ioPose.Transforms[bIdx].Rotation;
        scratch.TransformRegs[dst] = ioPose.Transforms[bIdx];
        scratch.GlobalsDirty = true;
        return true;
    }

    bool ExecuteTwoBoneIK(const CompiledRigOp& op,
                          const Skeleton& rig,
                          AnimationPose& ioPose,
                          RigGraphScratch& scratch,
                          const RigGraphExecutionContext& ctx,
                          const char*& outError) {
        const size_t boneCount = rig.GetBoneCount();
        const bool validPrimary = (op.BoneIndex >= 0 && static_cast<size_t>(op.BoneIndex) < boneCount);
        const bool validSecondary = (op.SecondaryBoneIndex >= 0 && static_cast<size_t>(op.SecondaryBoneIndex) < boneCount);
        const bool validEnd = (op.EndBoneIndex >= 0 && static_cast<size_t>(op.EndBoneIndex) < boneCount);
        if (!validPrimary || !validSecondary || !validEnd) {
            if (!op.AllowMissingOptional) {
                outError = "TwoBoneIK requires 3 valid bones";
                return false;
            }
            return true;
        }

        EnsureBoneGlobals(rig, ioPose, scratch, ctx);
        const size_t aIdx = static_cast<size_t>(op.BoneIndex);
        const size_t bIdx = static_cast<size_t>(op.SecondaryBoneIndex);
        const size_t cIdx = static_cast<size_t>(op.EndBoneIndex);
        const uint16_t dst = op.DstReg;

        const glm::vec3 aPos = glm::vec3(scratch.ModelGlobals[aIdx][3]);
        const glm::vec3 bPos = glm::vec3(scratch.ModelGlobals[bIdx][3]);
        const glm::vec3 cPos = glm::vec3(scratch.ModelGlobals[cIdx][3]);
        const glm::vec3 targetPos = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegA] : op.VecA;
        const glm::vec3 polePos = (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegB] : op.VecB;

        const float lenAB = glm::length(bPos - aPos);
        const float lenBC = glm::length(cPos - bPos);
        if (lenAB < 1e-4f || lenBC < 1e-4f) return true;

        const glm::vec3 aToT = targetPos - aPos;
        const float dist = std::clamp(glm::length(aToT), std::abs(lenAB - lenBC) + 1e-4f, (lenAB + lenBC) - 1e-4f);
        if (dist < 1e-4f) return true;

        const glm::vec3 dirAT = aToT / glm::max(1e-5f, glm::length(aToT));
        const float cosAngleA = std::clamp(
            (lenAB * lenAB + dist * dist - lenBC * lenBC) / (2.0f * lenAB * dist), -1.0f, 1.0f);
        glm::vec3 bendNormal = glm::cross(dirAT, SafeNormalizeVec3(polePos - aPos, glm::vec3(0.0f, 0.0f, 1.0f)));
        if (glm::dot(bendNormal, bendNormal) < 1e-6f) {
            bendNormal = glm::cross(dirAT, glm::vec3(1.0f, 0.0f, 0.0f));
        }
        bendNormal = SafeNormalizeVec3(bendNormal, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::vec3 perpDir = SafeNormalizeVec3(glm::cross(bendNormal, dirAT), glm::vec3(0.0f, 1.0f, 0.0f));
        const float sinAngleA = std::sqrt(std::max(0.0f, 1.0f - cosAngleA * cosAngleA));
        const glm::vec3 newBPos = aPos + (dirAT * cosAngleA + perpDir * sinAngleA) * lenAB;

        const bool stabilizeTwist = (op.ScalarC >= 0.5f) && (glm::dot(op.VecC, op.VecC) > 1e-8f);
        auto computeStabilizedModelRot = [&](const glm::quat& curModelRot,
                                             const glm::vec3& curBoneDir,
                                             const glm::vec3& targetBoneDir,
                                             const glm::vec3& localHingeRaw) -> glm::quat {
            const glm::vec3 localPrimary = SafeNormalizeVec3(
                glm::inverse(curModelRot) * curBoneDir, glm::vec3(1.0f, 0.0f, 0.0f));
            const glm::vec3 localHinge = SafeNormalizeVec3(
                localHingeRaw - localPrimary * glm::dot(localHingeRaw, localPrimary),
                PickAnyPerpendicular(localPrimary));
            const glm::vec3 localThird = glm::cross(localPrimary, localHinge);

            const glm::vec3 targetPrimary = SafeNormalizeVec3(targetBoneDir, dirAT);
            const glm::vec3 targetHinge = SafeNormalizeVec3(
                bendNormal - targetPrimary * glm::dot(bendNormal, targetPrimary),
                PickAnyPerpendicular(targetPrimary));
            const glm::vec3 targetThird = glm::cross(targetPrimary, targetHinge);

            const glm::mat3 localBasis(localPrimary, localHinge, localThird);
            const glm::mat3 targetBasis(targetPrimary, targetHinge, targetThird);
            const glm::quat targetModelRot = SafeNormalizeQuat(
                glm::quat_cast(targetBasis * glm::transpose(localBasis)));
            if (!IsFiniteQuat(targetModelRot)) {
                return SafeNormalizeQuat(SafeRotationBetween(curBoneDir, targetBoneDir) * curModelRot);
            }
            return targetModelRot;
        };

        const float w = std::clamp(op.Weight, 0.0f, 1.0f);
        const BoneTransform parentA = ComputeParentModelTransform(rig, aIdx, scratch.ModelGlobals);
        const glm::quat curModelA = BoneTransform::FromMatrix(scratch.ModelGlobals[aIdx]).Rotation;
        const glm::quat targetModelA = stabilizeTwist
            ? computeStabilizedModelRot(curModelA, bPos - aPos, newBPos - aPos, op.VecC)
            : SafeNormalizeQuat(SafeRotationBetween(bPos - aPos, newBPos - aPos) * curModelA);
        const glm::quat targetLocalA = SafeNormalizeQuat(glm::inverse(parentA.Rotation) * targetModelA);
        ioPose.Transforms[aIdx].Rotation = SafeNormalizeQuat(
            glm::slerp(SafeNormalizeQuat(ioPose.Transforms[aIdx].Rotation), targetLocalA, w));

        scratch.GlobalsDirty = true;
        EnsureBoneGlobals(rig, ioPose, scratch, ctx);
        const glm::vec3 updatedB = glm::vec3(scratch.ModelGlobals[bIdx][3]);
        const glm::vec3 updatedC = glm::vec3(scratch.ModelGlobals[cIdx][3]);
        const BoneTransform parentB = ComputeParentModelTransform(rig, bIdx, scratch.ModelGlobals);
        const glm::quat curModelB = BoneTransform::FromMatrix(scratch.ModelGlobals[bIdx]).Rotation;
        const glm::vec3 localHingeB = SafeNormalizeVec3(SafeNormalizeQuat(op.QuatB) * op.VecC, op.VecC);
        const glm::quat targetModelB = stabilizeTwist
            ? computeStabilizedModelRot(curModelB, updatedC - updatedB, targetPos - updatedB, localHingeB)
            : SafeNormalizeQuat(SafeRotationBetween(updatedC - updatedB, targetPos - updatedB) * curModelB);
        const glm::quat targetLocalB = SafeNormalizeQuat(glm::inverse(parentB.Rotation) * targetModelB);
        ioPose.Transforms[bIdx].Rotation = SafeNormalizeQuat(
            glm::slerp(SafeNormalizeQuat(ioPose.Transforms[bIdx].Rotation), targetLocalB, w));
        scratch.GlobalsDirty = true;

        if (op.ScalarA > 1e-4f) {
            EnsureBoneGlobals(rig, ioPose, scratch, ctx);
            glm::quat targetEndModelRot;
            if (op.SrcRegC != 0xFFFFu && op.SrcRegC < scratch.QuatRegs.size()) {
                targetEndModelRot = SafeNormalizeQuat(scratch.QuatRegs[op.SrcRegC]);
            } else if (op.ScalarB >= 0.5f && op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.QuatRegs.size()) {
                targetEndModelRot = SafeNormalizeQuat(scratch.QuatRegs[op.SrcRegA]);
            } else {
                targetEndModelRot = SafeNormalizeQuat(op.QuatA);
            }
            const BoneTransform parentC = ComputeParentModelTransform(rig, cIdx, scratch.ModelGlobals);
            const glm::quat targetLocalC = SafeNormalizeQuat(glm::inverse(parentC.Rotation) * targetEndModelRot);
            const float endRotW = std::clamp(op.ScalarA, 0.0f, 1.0f) * w;
            ioPose.Transforms[cIdx].Rotation = SafeNormalizeQuat(
                glm::slerp(SafeNormalizeQuat(ioPose.Transforms[cIdx].Rotation), targetLocalC, endRotW));
            scratch.QuatRegs[dst] = ioPose.Transforms[cIdx].Rotation;
            scratch.GlobalsDirty = true;
        }

        scratch.VecRegs[dst] = targetPos;
        return true;
    }

    bool ExecuteHingeConstraint(const CompiledRigOp& op,
                                const Skeleton& rig,
                                AnimationPose& ioPose,
                                RigGraphScratch& scratch,
                                const RigGraphExecutionContext& ctx,
                                const char*& outError) {
        const size_t boneCount = rig.GetBoneCount();
        if (op.BoneIndex < 0 || static_cast<size_t>(op.BoneIndex) >= boneCount) {
            if (!op.AllowMissingOptional) {
                outError = "HingeConstraint invalid bone";
                return false;
            }
            return true;
        }

        const size_t bIdx = static_cast<size_t>(op.BoneIndex);
        const uint16_t dst = op.DstReg;
        const glm::vec3 axis = SafeNormalizeVec3(op.VecB, glm::vec3(1.0f, 0.0f, 0.0f));
        glm::quat bindRot(1.0f, 0.0f, 0.0f, 0.0f);
        if (ctx.BindPoseTransforms && bIdx < ctx.BindPoseTransforms->size()) {
            bindRot = SafeNormalizeQuat((*ctx.BindPoseTransforms)[bIdx].Rotation);
        }
        const glm::quat curLocalRot = SafeNormalizeQuat(ioPose.Transforms[bIdx].Rotation);
        const glm::quat relRot = SafeNormalizeQuat(glm::inverse(bindRot) * curLocalRot);

        float angleRad = 0.0f;
        glm::quat swingQ(1.0f, 0.0f, 0.0f, 0.0f);
        ExtractTwistAroundAxis(relRot, axis, angleRad, &swingQ);

        const float loDeg = std::min(op.ClampMin, op.ClampMax);
        const float hiDeg = std::max(op.ClampMin, op.ClampMax);
        const float clampedRad = glm::radians(std::clamp(glm::degrees(angleRad), loDeg, hiDeg));

        const float swingFrac = std::clamp(op.ScalarC, 0.0f, 1.0f);
        const glm::quat keptSwing = (swingFrac > 1e-5f)
            ? SafeNormalizeQuat(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), swingQ, swingFrac))
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat clampedTwist = SafeNormalizeQuat(glm::angleAxis(clampedRad, axis));
        const glm::quat targetLocalRot = SafeNormalizeQuat(bindRot * keptSwing * clampedTwist);
        if (!IsFiniteQuat(targetLocalRot)) {
            outError = "HingeConstraint produced non-finite rotation";
            return false;
        }

        const float w = std::clamp(op.Weight, 0.0f, 1.0f);
        ioPose.Transforms[bIdx].Rotation = SafeNormalizeQuat(glm::slerp(curLocalRot, targetLocalRot, w));
        scratch.ScalarRegs[dst] = clampedRad;
        scratch.QuatRegs[dst] = ioPose.Transforms[bIdx].Rotation;
        scratch.TransformRegs[dst] = ioPose.Transforms[bIdx];
        scratch.GlobalsDirty = true;
        return true;
    }

    bool ExecuteComposeTransform(const CompiledRigOp& op,
                                 RigGraphScratch& scratch,
                                 const char*& outError) {
        BoneTransform xf;
        xf.Translation = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegA] : op.VecA;
        xf.Rotation = SafeNormalizeQuat((op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.QuatRegs.size())
            ? scratch.QuatRegs[op.SrcRegB] : op.QuatA);
        xf.Scale = (op.SrcRegC != 0xFFFFu && op.SrcRegC < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegC]
            : ((glm::dot(op.VecC, op.VecC) > 1e-8f) ? op.VecC : glm::vec3(1.0f));
        if (!IsFiniteTransform(xf)) {
            outError = "ComposeTransform produced non-finite transform";
            return false;
        }
        const uint16_t dst = op.DstReg;
        scratch.TransformRegs[dst] = xf;
        scratch.VecRegs[dst] = xf.Translation;
        scratch.QuatRegs[dst] = xf.Rotation;
        scratch.ScalarRegs[dst] = xf.Scale.x;
        return true;
    }

    bool ExecuteDecomposeTransform(const CompiledRigOp& op,
                                   RigGraphScratch& scratch,
                                   const char*& outError) {
        const BoneTransform xf = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size())
            ? scratch.TransformRegs[op.SrcRegA] : BoneTransform{};
        if (!IsFiniteTransform(xf)) {
            outError = "DecomposeTransform input transform is non-finite";
            return false;
        }
        const glm::vec3 outVec = (op.ScalarA >= 0.5f) ? xf.Scale : xf.Translation;
        const int compIdx = std::clamp(static_cast<int>(std::lround(op.ScalarB)), 0, 2);
        const uint16_t dst = op.DstReg;
        scratch.TransformRegs[dst] = xf;
        scratch.VecRegs[dst] = outVec;
        scratch.QuatRegs[dst] = SafeNormalizeQuat(xf.Rotation);
        scratch.ScalarRegs[dst] = outVec[compIdx];
        return true;
    }

    bool ExecuteMakeVec3(const CompiledRigOp& op,
                         RigGraphScratch& scratch,
                         const char*& outError) {
        const float x = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.ScalarRegs.size())
            ? scratch.ScalarRegs[op.SrcRegA] : op.VecA.x;
        const float y = (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.ScalarRegs.size())
            ? scratch.ScalarRegs[op.SrcRegB] : op.VecA.y;
        const float z = (op.SrcRegC != 0xFFFFu && op.SrcRegC < scratch.ScalarRegs.size())
            ? scratch.ScalarRegs[op.SrcRegC] : op.VecA.z;
        const glm::vec3 v(x, y, z);
        if (!IsFiniteVec3(v)) {
            outError = "MakeVec3 produced non-finite vector";
            return false;
        }
        const uint16_t dst = op.DstReg;
        scratch.VecRegs[dst] = v;
        scratch.ScalarRegs[dst] = glm::length(v);
        return true;
    }

    bool ExecuteBreakVec3(const CompiledRigOp& op,
                          RigGraphScratch& scratch,
                          const char*& outError) {
        const glm::vec3 v = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegA] : op.VecA;
        if (!IsFiniteVec3(v)) {
            outError = "BreakVec3 input vector is non-finite";
            return false;
        }
        const int sel = std::clamp(static_cast<int>(std::lround(op.ScalarA)), 0, 3);
        const uint16_t dst = op.DstReg;
        scratch.VecRegs[dst] = v;
        scratch.ScalarRegs[dst] = (sel < 3) ? v[sel] : glm::length(v);
        return true;
    }

    bool ExecuteCCDIK(const CompiledRigOp& op,
                      const Skeleton& rig,
                      AnimationPose& ioPose,
                      RigGraphScratch& scratch,
                      const RigGraphExecutionContext& ctx,
                      const char*& outError) {
        if (op.ChainBoneIndices.size() < 2u) return true;
        const size_t boneCount = rig.GetBoneCount();
        const size_t k = std::min<size_t>(op.ChainBoneIndices.size(), 32u);
        for (size_t i = 0; i < k; ++i) {
            const int32_t idx = op.ChainBoneIndices[i];
            if (idx < 0 || static_cast<size_t>(idx) >= boneCount) {
                if (!op.AllowMissingOptional) {
                    outError = "CCDIK chain contains invalid bone";
                    return false;
                }
                return true;
            }
        }

        const glm::vec3 targetPos = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegA] : op.VecA;
        if (!IsFiniteVec3(targetPos)) {
            outError = "CCDIK target position is non-finite";
            return false;
        }

        std::array<glm::quat, 32> initLocalRots{};
        for (size_t i = 0; i < k; ++i) {
            initLocalRots[i] = SafeNormalizeQuat(
                ioPose.Transforms[static_cast<size_t>(op.ChainBoneIndices[i])].Rotation);
        }

        const float baseLimitDeg = (op.ScalarA > 1e-3f) ? op.ScalarA : op.ConeAngleDegrees;
        const float baseLimitRad = glm::radians(std::clamp(baseLimitDeg, 1.0f, 180.0f));
        const bool startFromTail = (op.ScalarB >= 0.5f);
        const uint32_t maxIters = std::clamp(op.Iterations, 1u, 32u);
        const size_t endIdx = static_cast<size_t>(op.ChainBoneIndices[k - 1]);

        for (uint32_t it = 0; it < maxIters; ++it) {
            EnsureBoneGlobals(rig, ioPose, scratch, ctx);
            if (glm::length(glm::vec3(scratch.ModelGlobals[endIdx][3]) - targetPos) < 1e-4f) {
                break;
            }
            for (size_t step = 0; step + 1 < k; ++step) {
                const size_t i = startFromTail ? (k - 2 - step) : step;
                EnsureBoneGlobals(rig, ioPose, scratch, ctx);
                const size_t curB = static_cast<size_t>(op.ChainBoneIndices[i]);
                const glm::vec3 curPos = glm::vec3(scratch.ModelGlobals[curB][3]);
                const glm::vec3 effPos = glm::vec3(scratch.ModelGlobals[endIdx][3]);
                const glm::vec3 toEff = effPos - curPos;
                const glm::vec3 toTgt = targetPos - curPos;
                if (glm::dot(toEff, toEff) < 1e-8f || glm::dot(toTgt, toTgt) < 1e-8f) continue;

                const glm::quat deltaW = SafeRotationBetween(toEff, toTgt);
                const BoneTransform parentXf = ComputeParentModelTransform(rig, curB, scratch.ModelGlobals);
                const glm::quat curModelR = BoneTransform::FromMatrix(scratch.ModelGlobals[curB]).Rotation;
                glm::quat targetLocalR = SafeNormalizeQuat(glm::inverse(parentXf.Rotation) * (deltaW * curModelR));

                if (i == 0 && baseLimitRad < 3.1415f) {
                    const float cosHalf = std::clamp(std::abs(glm::dot(initLocalRots[0], targetLocalR)), 0.0f, 1.0f);
                    const float angleRad = 2.0f * std::acos(cosHalf);
                    if (angleRad > baseLimitRad && angleRad > 1e-5f) {
                        const float t = baseLimitRad / angleRad;
                        targetLocalR = SafeNormalizeQuat(glm::slerp(initLocalRots[0], targetLocalR, t));
                    }
                }
                ioPose.Transforms[curB].Rotation = targetLocalR;
                scratch.GlobalsDirty = true;
            }
        }

        const float w = std::clamp(op.Weight, 0.0f, 1.0f);
        if (w < 0.9999f) {
            for (size_t i = 0; i + 1 < k; ++i) {
                const size_t curB = static_cast<size_t>(op.ChainBoneIndices[i]);
                ioPose.Transforms[curB].Rotation = SafeNormalizeQuat(
                    glm::slerp(initLocalRots[i], SafeNormalizeQuat(ioPose.Transforms[curB].Rotation), w));
            }
            scratch.GlobalsDirty = true;
        }
        EnsureBoneGlobals(rig, ioPose, scratch, ctx);
        scratch.VecRegs[op.DstReg] = glm::vec3(scratch.ModelGlobals[endIdx][3]);
        return true;
    }

    bool ExecuteWorldTrace(const CompiledRigOp& op,
                           RigGraphScratch& scratch,
                           const RigGraphExecutionContext& ctx,
                           const char*& outError) {
        const glm::vec3 startModel = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
            ? scratch.VecRegs[op.SrcRegA] : op.VecA;
        const glm::vec3 dirModel = SafeNormalizeVec3(
            (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.VecRegs.size())
                ? scratch.VecRegs[op.SrcRegB] : op.VecB,
            glm::vec3(0.0f, -1.0f, 0.0f));
        if (!IsFiniteVec3(startModel) || !IsFiniteVec3(dirModel)) {
            outError = "WorldTrace input vector is non-finite";
            return false;
        }
        const float maxDist = (op.ScalarA > 1e-4f) ? op.ScalarA : 3.0f;
        const float radius = std::max(0.0f, op.ScalarB);
        const float upOffset = op.ScalarC;
        const glm::vec3 traceOriginModel = startModel - dirModel * upOffset;

        glm::vec3 hitPosModel = startModel;
        glm::vec3 hitNormModel(0.0f, 1.0f, 0.0f);
        bool didHit = false;

        if (ctx.WorldTraceFn) {
            const glm::mat3 actorLin(ctx.ActorWorldMatrix);
            const glm::vec3 startWorld = glm::vec3(ctx.ActorWorldMatrix * glm::vec4(traceOriginModel, 1.0f));
            const glm::vec3 dirWorld = SafeNormalizeVec3(actorLin * dirModel, glm::vec3(0.0f, -1.0f, 0.0f));
            RigWorldTraceHit hit{};
            if (ctx.WorldTraceFn(startWorld, dirWorld, maxDist, radius, hit) && hit.Hit &&
                IsFiniteVec3(hit.PositionWorld) && IsFiniteVec3(hit.NormalWorld)) {
                const glm::mat4 invActor = glm::inverse(ctx.ActorWorldMatrix);
                hitPosModel = glm::vec3(invActor * glm::vec4(hit.PositionWorld, 1.0f));
                hitNormModel = SafeNormalizeVec3(glm::transpose(actorLin) * hit.NormalWorld,
                                                 glm::vec3(0.0f, 1.0f, 0.0f));
                didHit = true;
            }
        }

        const glm::quat tiltQ = SafeRotationBetween(glm::vec3(0.0f, 1.0f, 0.0f), hitNormModel);
        const uint16_t dst = op.DstReg;
        scratch.TransformRegs[dst] = BoneTransform{ hitPosModel, tiltQ, glm::vec3(1.0f) };
        scratch.QuatRegs[dst] = tiltQ;
        scratch.VecRegs[dst] = (op.ScalarD >= 0.5f) ? hitNormModel : hitPosModel;
        scratch.ScalarRegs[dst] = didHit ? 1.0f : 0.0f;
        return true;
    }

    bool ExecuteReadSceneEntity(const CompiledRigOp& op,
                                RigGraphScratch& scratch,
                                const RigGraphExecutionContext& ctx,
                                const char*& outError) {
        (void)outError;
        BoneTransform xf;
        xf.Translation = op.VecA;
        xf.Rotation = SafeNormalizeQuat(op.QuatA);
        xf.Scale = glm::vec3(1.0f);
        bool found = false;
        if (ctx.SceneEntityLookupFn && !op.TargetName.empty()) {
            BoneTransform resolved{};
            if (ctx.SceneEntityLookupFn(op.TargetName, resolved) && IsFiniteTransform(resolved)) {
                xf = resolved;
                found = true;
            }
        }
        const uint16_t dst = op.DstReg;
        scratch.TransformRegs[dst] = xf;
        scratch.VecRegs[dst] = xf.Translation;
        scratch.QuatRegs[dst] = SafeNormalizeQuat(xf.Rotation);
        scratch.ScalarRegs[dst] = found ? 1.0f : 0.0f;
        return true;
    }

} // namespace Kite::RigGraphDetail
