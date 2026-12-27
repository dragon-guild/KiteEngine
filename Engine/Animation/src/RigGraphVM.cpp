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

namespace Kite {

namespace {

    constexpr float kEpsilon = 1e-6f;
    constexpr float kPi = 3.14159265358979323846f;

    bool IsFiniteVec3(const glm::vec3& v) noexcept {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }

    bool IsFiniteQuat(const glm::quat& q) noexcept {
        return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
    }

    bool IsFiniteTransform(const BoneTransform& xf) noexcept {
        return IsFiniteVec3(xf.Translation) && IsFiniteQuat(xf.Rotation) && IsFiniteVec3(xf.Scale);
    }

    glm::quat SafeNormalize(const glm::quat& q) noexcept {
        const float len2 = glm::dot(q, q);
        if (!std::isfinite(len2) || len2 < 1e-12f) {
            return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
        return q * (1.0f / std::sqrt(len2));
    }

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
        return SafeNormalize(glm::quat(s * 0.5f, axis.x * invS, axis.y * invS, axis.z * invS));
    }

    int32_t FindCurveIndex(const RigGraphExecutionContext& ctx, const std::string& name) noexcept {
        if (!ctx.CurveNames || name.empty()) return -1;
        for (size_t i = 0; i < ctx.CurveNames->size(); ++i) {
            if ((*ctx.CurveNames)[i] == name) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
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

} // namespace

    void RigGraphScratch::EnsureCapacity(uint32_t regCount,
                                         size_t boneCount,
                                         size_t springCount,
                                         size_t controlCount,
                                         size_t nullCount) {
        const size_t neededRegs = std::max<size_t>(1u, regCount);
        if (ScalarRegs.size() < neededRegs) ScalarRegs.resize(neededRegs, 0.0f);
        if (VecRegs.size() < neededRegs) VecRegs.resize(neededRegs, glm::vec3(0.0f));
        if (QuatRegs.size() < neededRegs) QuatRegs.resize(neededRegs, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        if (TransformRegs.size() < neededRegs) TransformRegs.resize(neededRegs, BoneTransform{});
        if (ModelGlobals.size() != boneCount) ModelGlobals.resize(boneCount, glm::mat4(1.0f));
        if (SnapshotPose.size() != boneCount) SnapshotPose.resize(boneCount);
        if (ControlModelGlobals.size() != controlCount) ControlModelGlobals.resize(controlCount, glm::mat4(1.0f));
        if (NullModelGlobals.size() != nullCount) NullModelGlobals.resize(nullCount, glm::mat4(1.0f));
        if (SpringStates.size() < springCount) SpringStates.resize(springCount);
    }

    uint64_t RigGraphScratch::GetMemoryUsageBytes() const noexcept {
        return static_cast<uint64_t>(ScalarRegs.capacity()) * sizeof(float) +
               static_cast<uint64_t>(VecRegs.capacity()) * sizeof(glm::vec3) +
               static_cast<uint64_t>(QuatRegs.capacity()) * sizeof(glm::quat) +
               static_cast<uint64_t>(TransformRegs.capacity()) * sizeof(BoneTransform) +
               static_cast<uint64_t>(ModelGlobals.capacity()) * sizeof(glm::mat4) +
               static_cast<uint64_t>(SnapshotPose.capacity()) * sizeof(BoneTransform) +
               static_cast<uint64_t>(ControlModelGlobals.capacity()) * sizeof(glm::mat4) +
               static_cast<uint64_t>(NullModelGlobals.capacity()) * sizeof(glm::mat4) +
               static_cast<uint64_t>(SpringStates.capacity()) * sizeof(SpringBoneState);
    }

    bool RigGraphVM::Execute(const RigGraphProgram& program,
                             const Skeleton& rig,
                             AnimationPose& ioPose,
                             RigGraphScratch& scratch,
                             const RigGraphExecutionContext& ctx,
                             std::string* outDiagnostic) {
        if (outDiagnostic) outDiagnostic->clear();
        const size_t boneCount = rig.GetBoneCount();
        if (boneCount == 0 || ioPose.Transforms.size() != boneCount) {
            if (outDiagnostic) *outDiagnostic = "RigGraphVM pose/skeleton size mismatch";
            return false;
        }
        if (program.Ops.size() > kRigGraphHardOpLimit) {
            if (outDiagnostic) *outDiagnostic = "RigGraphVM op count exceeds hard limit";
            return false;
        }

        scratch.EnsureCapacity(program.RegisterCount, boneCount, program.SpringSlotCount,
                               program.Controls.size(), program.Nulls.size());
        if (ctx.PersistentSpringStates != nullptr && ctx.PersistentSpringStates->size() < program.SpringSlotCount) {
            ctx.PersistentSpringStates->resize(program.SpringSlotCount);
        }
        for (size_t b = 0; b < boneCount; ++b) {
            scratch.SnapshotPose[b] = ioPose.Transforms[b];
        }
        scratch.GlobalsDirty = true;
        scratch.ControlsDirty = true;

        auto ensureGlobals = [&]() -> bool {
            if (!scratch.GlobalsDirty) return true;
            const bool ok = (ctx.EvalOrder && ctx.EvalOrder->size() == boneCount)
                ? ioPose.ComputeGlobalMatricesWithOrder(rig, *ctx.EvalOrder, scratch.ModelGlobals)
                : ioPose.ComputeGlobalMatrices(rig, scratch.ModelGlobals);
            if (ok) {
                scratch.GlobalsDirty = false;
                scratch.ControlsDirty = true;
            }
            return ok;
        };

        auto ensureControls = [&]() -> bool {
            if (!ensureGlobals()) return false;
            if (!scratch.ControlsDirty) return true;
            RigGraphDetail::ComputeNullAndControlModelGlobals(program, scratch.ModelGlobals,
                                                              ctx.ControlState, ctx.ReadOnlyControlState,
                                                              scratch.NullModelGlobals, scratch.ControlModelGlobals);
            scratch.ControlsDirty = false;
            return true;
        };

        auto rollbackNonFinite = [&](const std::string& reason) -> bool {
            for (size_t b = 0; b < boneCount; ++b) {
                ioPose.Transforms[b] = scratch.SnapshotPose[b];
            }
            if (outDiagnostic) *outDiagnostic = reason;
            return false;
        };

        const size_t opCount = program.Ops.size();
        for (size_t step = 0; step < opCount; ++step) {
            const auto& op = program.Ops[step];
            const uint16_t dst = op.DstReg;
            const bool validPrimary = (op.BoneIndex >= 0 && static_cast<size_t>(op.BoneIndex) < boneCount);
            const bool validSecondary = (op.SecondaryBoneIndex >= 0 && static_cast<size_t>(op.SecondaryBoneIndex) < boneCount);
            const bool validEnd = (op.EndBoneIndex >= 0 && static_cast<size_t>(op.EndBoneIndex) < boneCount);

            switch (op.OpCode) {
                case RigGraphOpCode::GetBoneLocal: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("GetBoneLocal invalid bone");
                        break;
                    }
                    const BoneTransform& xf = ioPose.Transforms[static_cast<size_t>(op.BoneIndex)];
                    scratch.TransformRegs[dst] = xf;
                    scratch.VecRegs[dst] = xf.Translation;
                    scratch.QuatRegs[dst] = xf.Rotation;
                    scratch.ScalarRegs[dst] = xf.Scale.x;
                    break;
                }
                case RigGraphOpCode::GetBoneModel: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("GetBoneModel invalid bone");
                        break;
                    }
                    ensureGlobals();
                    const BoneTransform modelXf = BoneTransform::FromMatrix(scratch.ModelGlobals[static_cast<size_t>(op.BoneIndex)]);
                    scratch.TransformRegs[dst] = modelXf;
                    scratch.VecRegs[dst] = modelXf.Translation;
                    scratch.QuatRegs[dst] = modelXf.Rotation;
                    scratch.ScalarRegs[dst] = modelXf.Scale.x;
                    break;
                }
                case RigGraphOpCode::SetBoneLocal: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("SetBoneLocal invalid bone");
                        break;
                    }
                    BoneTransform targetXf;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                        targetXf = scratch.TransformRegs[op.SrcRegA];
                    } else {
                        targetXf.Translation = op.VecA;
                        targetXf.Rotation = SafeNormalize(op.QuatA);
                        targetXf.Scale = (glm::dot(op.VecC, op.VecC) > 1e-8f) ? op.VecC : glm::vec3(1.0f);
                    }
                    if (!IsFiniteTransform(targetXf)) {
                        return rollbackNonFinite("RigGraphVM SetBoneLocal produced non-finite transform");
                    }
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    auto& cur = ioPose.Transforms[static_cast<size_t>(op.BoneIndex)];
                    cur = BoneTransform::Blend(cur, targetXf, w);
                    scratch.TransformRegs[dst] = cur;
                    scratch.GlobalsDirty = true;
                    break;
                }
                case RigGraphOpCode::SetBoneModel: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("SetBoneModel invalid bone");
                        break;
                    }
                    ensureGlobals();
                    BoneTransform targetModel;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                        targetModel = scratch.TransformRegs[op.SrcRegA];
                    } else {
                        targetModel.Translation = op.VecA;
                        targetModel.Rotation = SafeNormalize(op.QuatA);
                        targetModel.Scale = (glm::dot(op.VecC, op.VecC) > 1e-8f) ? op.VecC : glm::vec3(1.0f);
                    }
                    if (!IsFiniteTransform(targetModel)) {
                        return rollbackNonFinite("RigGraphVM SetBoneModel produced non-finite transform");
                    }
                    const size_t bIdx = static_cast<size_t>(op.BoneIndex);
                    if (op.ScalarA >= 0.5f) {
                        targetModel.Scale = BoneTransform::FromMatrix(scratch.ModelGlobals[bIdx]).Scale;
                    }
                    const BoneTransform parentModel = ComputeParentModelTransform(
                        rig, bIdx, scratch.ModelGlobals);
                    const glm::mat4 localMat = glm::inverse(parentModel.ToMatrix()) * targetModel.ToMatrix();
                    BoneTransform targetLocal = BoneTransform::FromMatrix(localMat);
                    if (op.ScalarA >= 0.5f) {
                        targetLocal.Scale = ioPose.Transforms[bIdx].Scale;
                    }
                    if (!IsFiniteTransform(targetLocal)) {
                        return rollbackNonFinite("RigGraphVM SetBoneModel local decomposition non-finite");
                    }
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    auto& cur = ioPose.Transforms[bIdx];
                    cur = BoneTransform::Blend(cur, targetLocal, w);
                    scratch.TransformRegs[dst] = cur;
                    scratch.GlobalsDirty = true;
                    break;
                }
                case RigGraphOpCode::PropagateChildrenFK: {
                    scratch.GlobalsDirty = true;
                    ensureGlobals();
                    if (validPrimary) {
                        scratch.TransformRegs[dst] = BoneTransform::FromMatrix(
                            scratch.ModelGlobals[static_cast<size_t>(op.BoneIndex)]);
                    }
                    break;
                }
                case RigGraphOpCode::AimConstraint: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteAimConstraint(op, rig, ioPose, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "AimConstraint failed");
                    }
                    break;
                }
                case RigGraphOpCode::ParentConstraint: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("ParentConstraint invalid bone");
                        break;
                    }
                    ensureGlobals();
                    BoneTransform parentSrcModel;
                    if (validSecondary) {
                        parentSrcModel = BoneTransform::FromMatrix(
                            scratch.ModelGlobals[static_cast<size_t>(op.SecondaryBoneIndex)]);
                    } else if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                        parentSrcModel = scratch.TransformRegs[op.SrcRegA];
                    } else {
                        break;
                    }
                    const size_t bIdx = static_cast<size_t>(op.BoneIndex);
                    const BoneTransform curModel = BoneTransform::FromMatrix(scratch.ModelGlobals[bIdx]);
                    BoneTransform targetModel;
                    targetModel.Translation = parentSrcModel.Translation + parentSrcModel.Rotation * op.VecA;
                    targetModel.Rotation = SafeNormalize(parentSrcModel.Rotation * SafeNormalize(op.QuatA));
                    targetModel.Scale = (op.ScalarA >= 0.5f) ? curModel.Scale : parentSrcModel.Scale;
                    if (op.ScalarC >= 0.5f && op.ScalarC < 1.5f) {
                        targetModel.Rotation = curModel.Rotation;
                    } else if (op.ScalarC >= 1.5f) {
                        targetModel.Translation = curModel.Translation;
                    }

                    const BoneTransform ownParentModel = ComputeParentModelTransform(rig, bIdx, scratch.ModelGlobals);
                    BoneTransform targetLocal = BoneTransform::FromMatrix(
                        glm::inverse(ownParentModel.ToMatrix()) * targetModel.ToMatrix());
                    if (op.ScalarA >= 0.5f) {
                        targetLocal.Scale = ioPose.Transforms[bIdx].Scale;
                    }
                    if (!IsFiniteTransform(targetLocal)) {
                        return rollbackNonFinite("ParentConstraint non-finite transform");
                    }
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    ioPose.Transforms[bIdx] = BoneTransform::Blend(ioPose.Transforms[bIdx], targetLocal, w);
                    scratch.TransformRegs[dst] = ioPose.Transforms[bIdx];
                    scratch.GlobalsDirty = true;
                    break;
                }
                case RigGraphOpCode::TwistDistribute: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("TwistDistribute invalid bone");
                        break;
                    }
                    const size_t slaveIdx = static_cast<size_t>(op.BoneIndex);
                    const size_t driverIdx = validSecondary ? static_cast<size_t>(op.SecondaryBoneIndex) : slaveIdx;
                    const glm::quat driverRot = SafeNormalize(ioPose.Transforms[driverIdx].Rotation);
                    glm::quat driverBindRot(1.0f, 0.0f, 0.0f, 0.0f);
                    if (ctx.BindPoseTransforms && driverIdx < ctx.BindPoseTransforms->size()) {
                        driverBindRot = SafeNormalize((*ctx.BindPoseTransforms)[driverIdx].Rotation);
                    }
                    glm::quat relRot = SafeNormalize(driverRot * glm::inverse(driverBindRot));
                    if (relRot.w < 0.0f) relRot = -relRot;

                    const glm::vec3 twistAxis = SafeNormalizeVec3(op.VecB, glm::vec3(1.0f, 0.0f, 0.0f));
                    const glm::vec3 rVec(relRot.x, relRot.y, relRot.z);
                    const glm::vec3 proj = glm::dot(rVec, twistAxis) * twistAxis;
                    glm::quat twistQ(relRot.w, proj.x, proj.y, proj.z);
                    const float len2 = glm::dot(twistQ, twistQ);
                    float twistAngle = 0.0f;
                    if (len2 > 1e-10f) {
                        twistQ = SafeNormalize(twistQ);
                        twistAngle = 2.0f * std::atan2(
                            glm::dot(glm::vec3(twistQ.x, twistQ.y, twistQ.z), twistAxis),
                            twistQ.w);
                    }
                    const float frac = op.Weight * op.ScalarB;
                    const glm::quat distributedTwist = glm::angleAxis(twistAngle * frac, twistAxis);
                    glm::quat slaveBase = SafeNormalize(ioPose.Transforms[slaveIdx].Rotation);
                    ioPose.Transforms[slaveIdx].Rotation = SafeNormalize(distributedTwist * slaveBase);
                    scratch.ScalarRegs[dst] = twistAngle * frac;
                    scratch.QuatRegs[dst] = ioPose.Transforms[slaveIdx].Rotation;
                    scratch.TransformRegs[dst] = ioPose.Transforms[slaveIdx];
                    scratch.GlobalsDirty = true;
                    break;
                }
                case RigGraphOpCode::CorrectivePoseDriver: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("CorrectivePoseDriver invalid driver bone");
                        break;
                    }
                    const size_t driverIdx = static_cast<size_t>(op.BoneIndex);
                    const glm::quat curRot = SafeNormalize(ioPose.Transforms[driverIdx].Rotation);
                    const glm::quat targetRot = SafeNormalize(op.QuatA);
                    const float cosHalf = std::clamp(std::abs(glm::dot(curRot, targetRot)), 0.0f, 1.0f);
                    const float angleRad = 2.0f * std::acos(cosHalf);
                    const float coneRad = glm::radians(std::max(1e-3f, op.ConeAngleDegrees));
                    const float t = std::clamp(1.0f - (angleRad / coneRad), 0.0f, 1.0f);
                    const float rbfWeight = (t * t * (3.0f - 2.0f * t)) * std::clamp(op.Weight, 0.0f, 1.0f);

                    scratch.ScalarRegs[dst] = rbfWeight;
                    if (!op.TargetName.empty() && ctx.Curves) {
                        const int32_t cIdx = FindCurveIndex(ctx, op.TargetName);
                        if (cIdx >= 0 && static_cast<size_t>(cIdx) < ctx.Curves->size()) {
                            (*ctx.Curves)[static_cast<size_t>(cIdx)] = rbfWeight;
                        }
                    }
                    if (validSecondary && rbfWeight > 1e-6f) {
                        auto& corrXf = ioPose.Transforms[static_cast<size_t>(op.SecondaryBoneIndex)];
                        corrXf.Translation += op.VecA * rbfWeight;
                        const glm::quat corrDelta = SafeNormalize(
                            glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), SafeNormalize(op.QuatB), rbfWeight));
                        corrXf.Rotation = SafeNormalize(corrDelta * SafeNormalize(corrXf.Rotation));
                        scratch.GlobalsDirty = true;
                    }
                    break;
                }
                case RigGraphOpCode::TwoBoneIK: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteTwoBoneIK(op, rig, ioPose, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "TwoBoneIK failed");
                    }
                    break;
                }
                case RigGraphOpCode::FABRIK: {
                    if (op.ChainBoneIndices.size() < 2u) break;
                    bool chainValid = true;
                    for (int32_t idx : op.ChainBoneIndices) {
                        if (idx < 0 || static_cast<size_t>(idx) >= boneCount) {
                            chainValid = false;
                            break;
                        }
                    }
                    if (!chainValid) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("FABRIK chain contains invalid bone");
                        break;
                    }
                    ensureGlobals();
                    const size_t k = op.ChainBoneIndices.size();
                    std::array<glm::vec3, 32> pts{};
                    std::array<float, 32> lens{};
                    const size_t clampedK = std::min<size_t>(k, 32u);
                    for (size_t i = 0; i < clampedK; ++i) {
                        pts[i] = glm::vec3(scratch.ModelGlobals[static_cast<size_t>(op.ChainBoneIndices[i])][3]);
                    }
                    for (size_t i = 0; i + 1 < clampedK; ++i) {
                        lens[i] = glm::max(1e-4f, glm::length(pts[i + 1] - pts[i]));
                    }
                    const glm::vec3 rootOrigin = pts[0];
                    const glm::vec3 targetPos = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
                        ? scratch.VecRegs[op.SrcRegA] : op.VecA;
                    const uint32_t iters = std::clamp(op.Iterations, 1u, 32u);
                    for (uint32_t it = 0; it < iters; ++it) {
                        pts[clampedK - 1] = targetPos;
                        for (size_t i = clampedK - 1; i-- > 0;) {
                            const glm::vec3 dir = SafeNormalizeVec3(pts[i] - pts[i + 1], glm::vec3(0.0f, 1.0f, 0.0f));
                            pts[i] = pts[i + 1] + dir * lens[i];
                        }
                        pts[0] = rootOrigin;
                        for (size_t i = 0; i + 1 < clampedK; ++i) {
                            const glm::vec3 dir = SafeNormalizeVec3(pts[i + 1] - pts[i], glm::vec3(0.0f, 1.0f, 0.0f));
                            pts[i + 1] = pts[i] + dir * lens[i];
                        }
                    }
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    for (size_t i = 0; i + 1 < clampedK; ++i) {
                        const size_t curB = static_cast<size_t>(op.ChainBoneIndices[i]);
                        const size_t nxtB = static_cast<size_t>(op.ChainBoneIndices[i + 1]);
                        ensureGlobals();
                        const glm::vec3 curStart = glm::vec3(scratch.ModelGlobals[curB][3]);
                        const glm::vec3 curNext = glm::vec3(scratch.ModelGlobals[nxtB][3]);
                        const glm::quat deltaW = SafeRotationBetween(curNext - curStart, pts[i + 1] - curStart);
                        const BoneTransform pXf = ComputeParentModelTransform(rig, curB, scratch.ModelGlobals);
                        const glm::quat curModelR = BoneTransform::FromMatrix(scratch.ModelGlobals[curB]).Rotation;
                        const glm::quat targetLocalR = SafeNormalize(glm::inverse(pXf.Rotation) * (deltaW * curModelR));
                        ioPose.Transforms[curB].Rotation = SafeNormalize(
                            glm::slerp(SafeNormalize(ioPose.Transforms[curB].Rotation), targetLocalR, w));
                        scratch.GlobalsDirty = true;
                    }
                    scratch.VecRegs[dst] = pts[clampedK - 1];
                    break;
                }
                case RigGraphOpCode::FBIKPelvisConstraint: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("FBIKPelvisConstraint invalid pelvis bone");
                        break;
                    }
                    ensureGlobals();
                    float minFootDelta = 0.0f;
                    bool anyFoot = false;
                    for (int32_t effIdx : op.ChainBoneIndices) {
                        if (effIdx < 0 || static_cast<size_t>(effIdx) >= boneCount) continue;
                        const float effY = scratch.ModelGlobals[static_cast<size_t>(effIdx)][3].y;
                        const float d = effY - op.ScalarA;
                        minFootDelta = anyFoot ? std::min(minFootDelta, d) : d;
                        anyFoot = true;
                    }
                    if (anyFoot) {
                        const float maxOff = std::abs(op.ClampMax);
                        const float offsetY = std::clamp(minFootDelta, -maxOff, maxOff) * std::clamp(op.Weight, 0.0f, 1.0f);
                        ioPose.Transforms[static_cast<size_t>(op.BoneIndex)].Translation.y += offsetY;
                        scratch.ScalarRegs[dst] = offsetY;
                        scratch.GlobalsDirty = true;
                    }
                    break;
                }
                case RigGraphOpCode::SpringStep: {
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("SpringStep invalid bone");
                        break;
                    }
                    const size_t bIdx = static_cast<size_t>(op.BoneIndex);
                    const uint32_t slotIdx = op.Iterations;
                    auto& springStates = (ctx.PersistentSpringStates != nullptr)
                        ? *ctx.PersistentSpringStates
                        : scratch.SpringStates;
                    if (slotIdx >= springStates.size()) break;
                    auto& st = springStates[slotIdx];
                    const float dt = std::clamp(ctx.FixedDt, 0.0f, 0.05f);
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    if (op.ScalarA >= 0.5f) {
                        // Model-space unconditionally stable semi-implicit damped spring (matches UE5 RigUnit_SpringInterpVectorV2).
                        ensureGlobals();
                        const glm::vec3 goalPos = (op.ScalarC >= 0.5f && op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
                            ? scratch.VecRegs[op.SrcRegA]
                            : glm::vec3(scratch.ModelGlobals[bIdx][3]);
                        if (!st.Initialized || dt <= 1e-6f) {
                            st.Position = goalPos;
                            st.Velocity = glm::vec3(0.0f);
                            st.Initialized = true;
                        } else {
                            const float k = std::max(0.0f, op.SpringStiffness);
                            const float c = std::max(0.0f, op.SpringDamping);
                            const float denom = 1.0f + dt * c + dt * dt * k;
                            st.Velocity = (st.Velocity + dt * k * (goalPos - st.Position)) / denom;
                            st.Position += st.Velocity * dt;
                        }
                        if (!IsFiniteVec3(st.Position) || !IsFiniteVec3(st.Velocity)) {
                            return rollbackNonFinite("SpringStep produced non-finite spring state");
                        }
                        if (op.ClampMax > 1e-4f) {
                            const glm::vec3 delta = st.Position - goalPos;
                            const float dist = glm::length(delta);
                            if (dist > op.ClampMax) {
                                st.Position = goalPos + delta * (op.ClampMax / dist);
                            }
                        }
                        const glm::vec3 blendedModelPos = glm::mix(goalPos, st.Position, w);
                        const int32_t pIdx = rig.GetBones()[bIdx].ParentID;
                        const glm::mat4 parentMat = (pIdx >= 0 && static_cast<size_t>(pIdx) < scratch.ModelGlobals.size())
                            ? scratch.ModelGlobals[static_cast<size_t>(pIdx)]
                            : glm::mat4(1.0f);
                        ioPose.Transforms[bIdx].Translation = glm::vec3(
                            glm::inverse(parentMat) * glm::vec4(blendedModelPos, 1.0f));
                        scratch.VecRegs[dst] = blendedModelPos;
                        scratch.GlobalsDirty = true;
                        break;
                    }
                    const glm::vec3 goalPos = ioPose.Transforms[bIdx].Translation;
                    if (!st.Initialized || dt <= 1e-6f) {
                        st.Position = goalPos;
                        st.Velocity = glm::vec3(0.0f);
                        st.Initialized = true;
                    } else {
                        const glm::vec3 force = (goalPos - st.Position) * op.SpringStiffness - st.Velocity * op.SpringDamping;
                        st.Velocity += force * dt;
                        st.Position += st.Velocity * dt;
                    }
                    if (!IsFiniteVec3(st.Position) || !IsFiniteVec3(st.Velocity)) {
                        return rollbackNonFinite("SpringStep produced non-finite spring state");
                    }
                    ioPose.Transforms[bIdx].Translation = glm::mix(goalPos, st.Position, w);
                    scratch.VecRegs[dst] = ioPose.Transforms[bIdx].Translation;
                    scratch.GlobalsDirty = true;
                    break;
                }
                case RigGraphOpCode::MathScalar: {
                    const float a = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                    const float b = (op.SrcRegB != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegB] : op.ScalarB;
                    const float c = (op.SrcRegC != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegC] : op.ScalarC;
                    float res = a;
                    switch (op.MathOp) {
                        case RigMathSubOp::Add: res = a + b; break;
                        case RigMathSubOp::Sub: res = a - b; break;
                        case RigMathSubOp::Mul: res = a * b; break;
                        case RigMathSubOp::Div: res = (std::abs(b) > kEpsilon) ? (a / b) : 0.0f; break;
                        case RigMathSubOp::Min: res = std::min(a, b); break;
                        case RigMathSubOp::Max: res = std::max(a, b); break;
                        case RigMathSubOp::Abs: res = std::abs(a); break;
                        case RigMathSubOp::Sin: res = std::sin(a); break;
                        case RigMathSubOp::Cos: res = std::cos(a); break;
                        case RigMathSubOp::Sqrt: res = std::sqrt(std::max(0.0f, a)); break;
                        case RigMathSubOp::Lerp: res = std::lerp(a, b, std::clamp(c, 0.0f, 1.0f)); break;
                        case RigMathSubOp::Atan2: res = std::atan2(a, b); break;
                        default: res = a; break;
                    }
                    if (!std::isfinite(res)) {
                        return rollbackNonFinite("RigGraphVM MathScalar produced non-finite result");
                    }
                    scratch.ScalarRegs[dst] = res;
                    break;
                }
                case RigGraphOpCode::MathVec3: {
                    const glm::vec3 a = (op.SrcRegA != 0xFFFFu) ? scratch.VecRegs[op.SrcRegA] : op.VecA;
                    const glm::vec3 b = (op.SrcRegB != 0xFFFFu) ? scratch.VecRegs[op.SrcRegB] : op.VecB;
                    const float c = (op.SrcRegC != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegC] : op.ScalarC;
                    glm::vec3 res = a;
                    switch (op.MathOp) {
                        case RigMathSubOp::Add: res = a + b; break;
                        case RigMathSubOp::Sub: res = a - b; break;
                        case RigMathSubOp::Mul: res = a * b; break;
                        case RigMathSubOp::Normalize: res = SafeNormalizeVec3(a, glm::vec3(0.0f, 1.0f, 0.0f)); break;
                        case RigMathSubOp::Cross: res = glm::cross(a, b); break;
                        case RigMathSubOp::Lerp: res = glm::mix(a, b, std::clamp(c, 0.0f, 1.0f)); break;
                        case RigMathSubOp::Dot: scratch.ScalarRegs[dst] = glm::dot(a, b); break;
                        case RigMathSubOp::Length: {
                            const float len = glm::length(a);
                            if (!std::isfinite(len)) {
                                return rollbackNonFinite("RigGraphVM MathVec3 Length produced non-finite result");
                            }
                            scratch.ScalarRegs[dst] = len;
                            res = a;
                            break;
                        }
                        case RigMathSubOp::ProjectOnPlane: {
                            const glm::vec3 n = SafeNormalizeVec3(b, glm::vec3(0.0f, 1.0f, 0.0f));
                            res = a - n * glm::dot(a, n);
                            break;
                        }
                        default: res = a; break;
                    }
                    if (!IsFiniteVec3(res)) {
                        return rollbackNonFinite("RigGraphVM MathVec3 produced non-finite result");
                    }
                    scratch.VecRegs[dst] = res;
                    break;
                }
                case RigGraphOpCode::MathQuat: {
                    const glm::quat qa = (op.SrcRegA != 0xFFFFu) ? SafeNormalize(scratch.QuatRegs[op.SrcRegA]) : SafeNormalize(op.QuatA);
                    const glm::quat qb = (op.SrcRegB != 0xFFFFu) ? SafeNormalize(scratch.QuatRegs[op.SrcRegB]) : SafeNormalize(op.QuatB);
                    const float c = (op.SrcRegC != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegC] : op.ScalarC;
                    glm::quat res = qa;
                    switch (op.MathOp) {
                        case RigMathSubOp::Mul: res = SafeNormalize(qa * qb); break;
                        case RigMathSubOp::Slerp: res = SafeNormalize(glm::slerp(qa, qb, std::clamp(c, 0.0f, 1.0f))); break;
                        case RigMathSubOp::Inverse: res = SafeNormalize(glm::inverse(qa)); break;
                        case RigMathSubOp::FromAxisAngle: {
                            const float angle = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.ScalarRegs.size())
                                ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                            const glm::vec3 axisSrc = (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.VecRegs.size())
                                ? scratch.VecRegs[op.SrcRegB] : op.VecA;
                            const glm::vec3 axis = SafeNormalizeVec3(axisSrc, glm::vec3(0.0f, 1.0f, 0.0f));
                            res = SafeNormalize(glm::angleAxis(angle, axis));
                            break;
                        }
                        case RigMathSubOp::ToEulerDeg: {
                            const glm::vec3 eulerDeg = glm::degrees(glm::eulerAngles(qa));
                            if (!IsFiniteVec3(eulerDeg)) {
                                return rollbackNonFinite("RigGraphVM MathQuat ToEulerDeg produced non-finite result");
                            }
                            scratch.VecRegs[dst] = eulerDeg;
                            res = qa;
                            break;
                        }
                        case RigMathSubOp::FromEulerDeg: {
                            const glm::vec3 deg = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
                                ? scratch.VecRegs[op.SrcRegA] : op.VecA;
                            res = SafeNormalize(glm::quat(glm::radians(deg)));
                            break;
                        }
                        case RigMathSubOp::ExtractAxisAngle: {
                            const glm::vec3 axisSrc = (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.VecRegs.size())
                                ? scratch.VecRegs[op.SrcRegB] : op.VecA;
                            float twistAngle = 0.0f;
                            res = RigGraphDetail::ExtractTwistAroundAxis(qa, axisSrc, twistAngle);
                            scratch.ScalarRegs[dst] = twistAngle;
                            break;
                        }
                        case RigMathSubOp::Normalize:
                        default: res = qa; break;
                    }
                    if (!IsFiniteQuat(res)) {
                        return rollbackNonFinite("RigGraphVM MathQuat produced non-finite result");
                    }
                    scratch.QuatRegs[dst] = res;
                    break;
                }
                case RigGraphOpCode::Clamp: {
                    const float lo = std::min(op.ClampMin, op.ClampMax);
                    const float hi = std::max(op.ClampMin, op.ClampMax);
                    const float v = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                    scratch.ScalarRegs[dst] = std::clamp(v, lo, hi);
                    if (op.SrcRegA != 0xFFFFu) {
                        scratch.VecRegs[dst] = glm::clamp(scratch.VecRegs[op.SrcRegA], glm::vec3(lo), glm::vec3(hi));
                    }
                    break;
                }
                case RigGraphOpCode::Remap: {
                    const float v = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarC;
                    const float span = op.ScalarB - op.ScalarA;
                    const float t = (std::abs(span) > kEpsilon) ? std::clamp((v - op.ScalarA) / span, 0.0f, 1.0f) : 0.0f;
                    scratch.ScalarRegs[dst] = std::lerp(op.ClampMin, op.ClampMax, t);
                    break;
                }
                case RigGraphOpCode::CurveEval: {
                    const int32_t cIdx = FindCurveIndex(ctx, op.TargetName);
                    const float raw = (cIdx >= 0 && ctx.Curves && static_cast<size_t>(cIdx) < ctx.Curves->size())
                        ? (*ctx.Curves)[static_cast<size_t>(cIdx)] : 0.0f;
                    scratch.ScalarRegs[dst] = raw * op.Weight + op.ScalarA;
                    break;
                }
                case RigGraphOpCode::WriteCurve: {
                    const float val = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                    if (!std::isfinite(val)) {
                        return rollbackNonFinite("RigGraphVM WriteCurve attempted non-finite value");
                    }
                    scratch.ScalarRegs[dst] = val;
                    if (ctx.Curves) {
                        const int32_t cIdx = FindCurveIndex(ctx, op.TargetName);
                        if (cIdx >= 0 && static_cast<size_t>(cIdx) < ctx.Curves->size()) {
                            (*ctx.Curves)[static_cast<size_t>(cIdx)] = val;
                        }
                    }
                    break;
                }
                case RigGraphOpCode::GetControl: {
                    if (op.ControlIndex < 0 || static_cast<size_t>(op.ControlIndex) >= program.Controls.size()) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("GetControl invalid control");
                        break;
                    }
                    ensureControls();
                    const size_t cIdx = static_cast<size_t>(op.ControlIndex);
                    const RigControlValue cv = RigGraphDetail::ResolveControlValue(program, op.ControlIndex, ctx.ControlState, ctx.ReadOnlyControlState);
                    const BoneTransform modelXf = BoneTransform::FromMatrix(scratch.ControlModelGlobals[cIdx]);
                    if (!IsFiniteTransform(modelXf)) {
                        return rollbackNonFinite("GetControl produced non-finite transform");
                    }
                    scratch.TransformRegs[dst] = modelXf;
                    scratch.VecRegs[dst] = modelXf.Translation;
                    scratch.QuatRegs[dst] = modelXf.Rotation;
                    scratch.ScalarRegs[dst] = (program.Controls[cIdx].ValueType == RigControlValueType::Bool)
                        ? (cv.BoolValue ? 1.0f : 0.0f)
                        : cv.Scalar;
                    break;
                }
                case RigGraphOpCode::SetControl: {
                    if (op.ControlIndex < 0 || static_cast<size_t>(op.ControlIndex) >= program.Controls.size()) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("SetControl invalid control");
                        break;
                    }
                    const size_t cIdx = static_cast<size_t>(op.ControlIndex);
                    const auto& cc = program.Controls[cIdx];
                    BoneTransform targetModel;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                        targetModel = scratch.TransformRegs[op.SrcRegA];
                    } else {
                        targetModel.Translation = op.VecA;
                        targetModel.Rotation = SafeNormalize(op.QuatA);
                        targetModel.Scale = (glm::dot(op.VecC, op.VecC) > 1e-8f) ? op.VecC : glm::vec3(1.0f);
                    }
                    if (!IsFiniteTransform(targetModel)) {
                        return rollbackNonFinite("SetControl produced non-finite transform");
                    }
                    if (ctx.ControlState) {
                        ensureControls();
                        glm::mat4 parentMat(1.0f);
                        if (cc.ParentSpace == RigSpaceType::ParentBone && cc.ParentIndex >= 0 &&
                            static_cast<size_t>(cc.ParentIndex) < scratch.ModelGlobals.size()) {
                            parentMat = scratch.ModelGlobals[static_cast<size_t>(cc.ParentIndex)];
                        } else if (cc.ParentSpace == RigSpaceType::ParentControl && cc.ParentIndex >= 0 &&
                                   static_cast<size_t>(cc.ParentIndex) < scratch.ControlModelGlobals.size()) {
                            parentMat = scratch.ControlModelGlobals[static_cast<size_t>(cc.ParentIndex)];
                        } else if (cc.ParentSpace == RigSpaceType::NullAnchor && cc.ParentIndex >= 0 &&
                                   static_cast<size_t>(cc.ParentIndex) < scratch.NullModelGlobals.size()) {
                            parentMat = scratch.NullModelGlobals[static_cast<size_t>(cc.ParentIndex)];
                        }
                        const glm::mat4 refMat = parentMat * cc.OffsetTransform.ToMatrix();
                        const BoneTransform localXf = BoneTransform::FromMatrix(glm::inverse(refMat) * targetModel.ToMatrix());
                        const BoneTransform clamped = RigControlStateBuffer::ClampTransformToLimits(localXf, cc.Limits);
                        if (ctx.ControlState->Values.size() != program.Controls.size()) {
                            ctx.ControlState->InitializeFromProgram(program);
                        }
                        auto& outVal = ctx.ControlState->Values[cIdx];
                        if (cc.ValueType == RigControlValueType::Float) {
                            const float sc = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                            outVal.Scalar = cc.Limits.ClampScalar ? std::clamp(sc, cc.Limits.MinScalar, cc.Limits.MaxScalar) : sc;
                        } else if (cc.ValueType == RigControlValueType::Bool) {
                            const float sc = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                            outVal.BoolValue = (sc >= 0.5f);
                        } else {
                            outVal.Transform = BoneTransform::Blend(outVal.Transform, clamped, std::clamp(op.Weight, 0.0f, 1.0f));
                        }
                        outVal.HasOverride = true;
                        scratch.ControlsDirty = true;
                    }
                    scratch.TransformRegs[dst] = targetModel;
                    scratch.VecRegs[dst] = targetModel.Translation;
                    scratch.QuatRegs[dst] = targetModel.Rotation;
                    break;
                }
                case RigGraphOpCode::SpaceSwitch: {
                    ensureControls();
                    BoneTransform srcXf;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                        srcXf = scratch.TransformRegs[op.SrcRegA];
                    } else {
                        srcXf.Translation = op.VecA;
                        srcXf.Rotation = SafeNormalize(op.QuatA);
                    }
                    const glm::mat4 srcSpace = RigGraphDetail::ComputeSpaceMatrix(op.SpaceIndex, scratch.ModelGlobals, scratch.NullModelGlobals);
                    glm::mat4 dstSpace(1.0f);
                    if (validSecondary) {
                        dstSpace = scratch.ModelGlobals[static_cast<size_t>(op.SecondaryBoneIndex)];
                    } else if (op.ControlIndex >= 0 && static_cast<size_t>(op.ControlIndex) < scratch.ControlModelGlobals.size()) {
                        dstSpace = scratch.ControlModelGlobals[static_cast<size_t>(op.ControlIndex)];
                    }
                    const glm::mat4 inModelMat = srcSpace * srcXf.ToMatrix();
                    const glm::mat4 inDstMat = glm::inverse(dstSpace) * inModelMat;
                    const BoneTransform outDstXf = BoneTransform::FromMatrix(inDstMat);
                    if (!IsFiniteTransform(outDstXf)) {
                        return rollbackNonFinite("SpaceSwitch produced non-finite transform");
                    }
                    const BoneTransform blended = BoneTransform::Blend(srcXf, outDstXf, std::clamp(op.Weight, 0.0f, 1.0f));
                    scratch.TransformRegs[dst] = blended;
                    scratch.VecRegs[dst] = blended.Translation;
                    scratch.QuatRegs[dst] = blended.Rotation;
                    break;
                }
                case RigGraphOpCode::TransformMul: {
                    BoneTransform a, b;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) a = scratch.TransformRegs[op.SrcRegA];
                    else { a.Translation = op.VecA; a.Rotation = SafeNormalize(op.QuatA); }
                    if (op.SrcRegB != 0xFFFFu && op.SrcRegB < scratch.TransformRegs.size()) b = scratch.TransformRegs[op.SrcRegB];
                    else { b.Translation = op.VecB; b.Rotation = SafeNormalize(op.QuatB); }
                    const BoneTransform res = BoneTransform::FromMatrix(a.ToMatrix() * b.ToMatrix());
                    if (!IsFiniteTransform(res)) {
                        return rollbackNonFinite("TransformMul produced non-finite transform");
                    }
                    scratch.TransformRegs[dst] = res;
                    scratch.VecRegs[dst] = res.Translation;
                    scratch.QuatRegs[dst] = res.Rotation;
                    break;
                }
                case RigGraphOpCode::TransformInverse: {
                    BoneTransform a;
                    if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) a = scratch.TransformRegs[op.SrcRegA];
                    else { a.Translation = op.VecA; a.Rotation = SafeNormalize(op.QuatA); }
                    const BoneTransform res = BoneTransform::FromMatrix(glm::inverse(a.ToMatrix()));
                    if (!IsFiniteTransform(res)) {
                        return rollbackNonFinite("TransformInverse produced non-finite transform");
                    }
                    scratch.TransformRegs[dst] = res;
                    scratch.VecRegs[dst] = res.Translation;
                    scratch.QuatRegs[dst] = res.Rotation;
                    break;
                }
                case RigGraphOpCode::FullBodyIK: {
                    // Multi-effector damped solver: ChainBoneIndices = chain root..end (or Primary/Secondary/End),
                    // pulls end effector toward target (SrcRegA or VecA) with optional pelvis compensation (ScalarA weight).
                    if (!validPrimary) {
                        if (!op.AllowMissingOptional) return rollbackNonFinite("FullBodyIK invalid root/pelvis bone");
                        break;
                    }
                    ensureGlobals();
                    const glm::vec3 targetPos = (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.VecRegs.size())
                        ? scratch.VecRegs[op.SrcRegA] : op.VecA;
                    const float w = std::clamp(op.Weight, 0.0f, 1.0f);
                    const float pelvisWeight = std::clamp(op.ScalarA, 0.0f, 1.0f);

                    std::array<int32_t, 32> chain{};
                    size_t chainLen = 0;
                    if (!op.ChainBoneIndices.empty()) {
                        for (int32_t idx : op.ChainBoneIndices) {
                            if (idx >= 0 && static_cast<size_t>(idx) < boneCount && chainLen < 32u) {
                                chain[chainLen++] = idx;
                            }
                        }
                    } else {
                        if (validPrimary && chainLen < 32u) chain[chainLen++] = op.BoneIndex;
                        if (validSecondary && chainLen < 32u) chain[chainLen++] = op.SecondaryBoneIndex;
                        if (validEnd && chainLen < 32u) chain[chainLen++] = op.EndBoneIndex;
                    }
                    if (chainLen < 2u) break;

                    const size_t rootIdx = static_cast<size_t>(chain[0]);
                    const size_t endIdx = static_cast<size_t>(chain[chainLen - 1]);
                    const glm::vec3 startEndPos = glm::vec3(scratch.ModelGlobals[endIdx][3]);
                    if (pelvisWeight > 1e-4f) {
                        const glm::vec3 delta = (targetPos - startEndPos) * (pelvisWeight * w);
                        const float maxOff = (op.ClampMax > 1e-4f) ? op.ClampMax : 0.35f;
                        const float len = glm::length(delta);
                        const glm::vec3 clampedDelta = (len > maxOff) ? (delta * (maxOff / len)) : delta;
                        ioPose.Transforms[rootIdx].Translation += clampedDelta;
                        scratch.GlobalsDirty = true;
                        ensureGlobals();
                    }

                    const uint32_t iters = std::clamp(op.Iterations, 1u, 24u);
                    for (uint32_t it = 0; it < iters; ++it) {
                        for (size_t i = chainLen - 1; i-- > 0;) {
                            ensureGlobals();
                            const size_t curB = static_cast<size_t>(chain[i]);
                            const glm::vec3 curPos = glm::vec3(scratch.ModelGlobals[curB][3]);
                            const glm::vec3 effPos = glm::vec3(scratch.ModelGlobals[endIdx][3]);
                            const glm::vec3 toEff = effPos - curPos;
                            const glm::vec3 toTgt = targetPos - curPos;
                            if (glm::dot(toEff, toEff) < 1e-8f || glm::dot(toTgt, toTgt) < 1e-8f) continue;
                            const glm::quat stepW = SafeRotationBetween(toEff, toTgt);
                            const glm::quat curModelR = BoneTransform::FromMatrix(scratch.ModelGlobals[curB]).Rotation;
                            const BoneTransform pXf = ComputeParentModelTransform(rig, curB, scratch.ModelGlobals);
                            const glm::quat tgtLocalR = SafeNormalize(glm::inverse(pXf.Rotation) * (stepW * curModelR));
                            ioPose.Transforms[curB].Rotation = SafeNormalize(
                                glm::slerp(SafeNormalize(ioPose.Transforms[curB].Rotation), tgtLocalR, w * 0.65f));
                            scratch.GlobalsDirty = true;
                        }
                    }
                    ensureGlobals();
                    scratch.VecRegs[dst] = glm::vec3(scratch.ModelGlobals[endIdx][3]);
                    break;
                }
                case RigGraphOpCode::ComposeTransform: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteComposeTransform(op, scratch, err)) {
                        return rollbackNonFinite(err ? err : "ComposeTransform failed");
                    }
                    break;
                }
                case RigGraphOpCode::DecomposeTransform: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteDecomposeTransform(op, scratch, err)) {
                        return rollbackNonFinite(err ? err : "DecomposeTransform failed");
                    }
                    break;
                }
                case RigGraphOpCode::MakeVec3: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteMakeVec3(op, scratch, err)) {
                        return rollbackNonFinite(err ? err : "MakeVec3 failed");
                    }
                    break;
                }
                case RigGraphOpCode::BreakVec3: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteBreakVec3(op, scratch, err)) {
                        return rollbackNonFinite(err ? err : "BreakVec3 failed");
                    }
                    break;
                }
                case RigGraphOpCode::HingeConstraint: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteHingeConstraint(op, rig, ioPose, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "HingeConstraint failed");
                    }
                    break;
                }
                case RigGraphOpCode::CCDIK: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteCCDIK(op, rig, ioPose, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "CCDIK failed");
                    }
                    break;
                }
                case RigGraphOpCode::WorldTrace: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteWorldTrace(op, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "WorldTrace failed");
                    }
                    break;
                }
                case RigGraphOpCode::ReadSceneEntity: {
                    const char* err = nullptr;
                    if (!RigGraphDetail::ExecuteReadSceneEntity(op, scratch, ctx, err)) {
                        return rollbackNonFinite(err ? err : "ReadSceneEntity failed");
                    }
                    break;
                }
            }
        }

        for (size_t b = 0; b < boneCount; ++b) {
            if (!IsFiniteTransform(ioPose.Transforms[b])) {
                return rollbackNonFinite("RigGraphVM post-execution non-finite transform");
            }
        }
        return true;
    }

} // namespace Kite
