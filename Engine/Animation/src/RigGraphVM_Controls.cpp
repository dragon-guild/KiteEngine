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

namespace Kite {

namespace RigGraphDetail {

    RigControlValue ResolveControlValue(const RigGraphProgram& program,
                                        int32_t ctrlIdx,
                                        const RigControlStateBuffer* mutableState,
                                        const RigControlStateBuffer* readOnlyState) noexcept {
        RigControlValue out;
        if (ctrlIdx < 0 || static_cast<size_t>(ctrlIdx) >= program.Controls.size()) return out;
        const auto& cc = program.Controls[static_cast<size_t>(ctrlIdx)];
        out.Transform = cc.DefaultTransform;
        out.Scalar = cc.DefaultScalar;
        out.BoolValue = cc.DefaultBool;
        const RigControlStateBuffer* buf = mutableState ? mutableState : readOnlyState;
        if (buf && static_cast<size_t>(ctrlIdx) < buf->Values.size()) {
            const auto& v = buf->Values[static_cast<size_t>(ctrlIdx)];
            if (v.HasOverride) {
                out = v;
            }
        }
        return out;
    }

    void ComputeNullAndControlModelGlobals(const RigGraphProgram& program,
                                           const std::vector<glm::mat4>& boneGlobals,
                                           const RigControlStateBuffer* mutableState,
                                           const RigControlStateBuffer* readOnlyState,
                                           std::vector<glm::mat4>& outNullGlobals,
                                           std::vector<glm::mat4>& outControlGlobals) {
        outNullGlobals.resize(program.Nulls.size(), glm::mat4(1.0f));
        for (size_t i = 0; i < program.Nulls.size(); ++i) {
            const auto& n = program.Nulls[i];
            glm::mat4 parentMat(1.0f);
            if (n.ParentBoneIndex >= 0 && static_cast<size_t>(n.ParentBoneIndex) < boneGlobals.size()) {
                parentMat = boneGlobals[static_cast<size_t>(n.ParentBoneIndex)];
            }
            outNullGlobals[i] = parentMat * n.OffsetTransform.ToMatrix();
        }

        const size_t ctrlCount = program.Controls.size();
        outControlGlobals.resize(ctrlCount, glm::mat4(1.0f));
        auto evalOne = [&](uint32_t idx) {
            if (idx >= ctrlCount) return;
            const auto& c = program.Controls[idx];
            glm::mat4 parentMat(1.0f);
            switch (c.ParentSpace) {
                case RigSpaceType::RigModel:
                    parentMat = glm::mat4(1.0f);
                    break;
                case RigSpaceType::ParentBone:
                    if (c.ParentIndex >= 0 && static_cast<size_t>(c.ParentIndex) < boneGlobals.size()) {
                        parentMat = boneGlobals[static_cast<size_t>(c.ParentIndex)];
                    }
                    break;
                case RigSpaceType::ParentControl:
                    if (c.ParentIndex >= 0 && static_cast<size_t>(c.ParentIndex) < outControlGlobals.size()) {
                        parentMat = outControlGlobals[static_cast<size_t>(c.ParentIndex)];
                    }
                    break;
                case RigSpaceType::NullAnchor:
                    if (c.ParentIndex >= 0 && static_cast<size_t>(c.ParentIndex) < outNullGlobals.size()) {
                        parentMat = outNullGlobals[static_cast<size_t>(c.ParentIndex)];
                    }
                    break;
            }
            const RigControlValue cv = ResolveControlValue(program, static_cast<int32_t>(idx), mutableState, readOnlyState);
            const BoneTransform clamped = RigControlStateBuffer::ClampTransformToLimits(cv.Transform, c.Limits);
            outControlGlobals[idx] = parentMat * c.OffsetTransform.ToMatrix() * clamped.ToMatrix();
        };

        if (program.ControlEvalOrder.size() == ctrlCount) {
            for (uint32_t idx : program.ControlEvalOrder) evalOne(idx);
        } else {
            for (size_t i = 0; i < ctrlCount; ++i) evalOne(static_cast<uint32_t>(i));
        }
    }

    glm::mat4 ComputeSpaceMatrix(int32_t spaceIndex,
                                 const std::vector<glm::mat4>& boneGlobals,
                                 const std::vector<glm::mat4>& nullGlobals) noexcept {
        if (spaceIndex >= 0 && static_cast<size_t>(spaceIndex) < nullGlobals.size()) {
            return nullGlobals[static_cast<size_t>(spaceIndex)];
        }
        if (spaceIndex <= -2) {
            const int32_t boneIdx = -(spaceIndex + 2);
            if (boneIdx >= 0 && static_cast<size_t>(boneIdx) < boneGlobals.size()) {
                return boneGlobals[static_cast<size_t>(boneIdx)];
            }
        }
        return glm::mat4(1.0f);
    }

} // namespace RigGraphDetail

    BoneTransform RigControlStateBuffer::ClampTransformToLimits(const BoneTransform& xf,
                                                                const RigControlLimits& limits) noexcept {
        BoneTransform out = xf;
        if (!RigGraphDetail::IsFiniteTransform(out)) {
            return BoneTransform{};
        }
        if (limits.ClampTranslation) {
            out.Translation = glm::clamp(out.Translation, limits.MinTranslation, limits.MaxTranslation);
        }
        if (limits.ClampRotationEulerDeg) {
            const glm::vec3 eulerDeg = glm::degrees(glm::eulerAngles(RigGraphDetail::SafeNormalizeQuat(out.Rotation)));
            const glm::vec3 clampedDeg = glm::clamp(eulerDeg, limits.MinRotationDeg, limits.MaxRotationDeg);
            out.Rotation = RigGraphDetail::SafeNormalizeQuat(glm::quat(glm::radians(clampedDeg)));
        }
        if (limits.ClampScale) {
            out.Scale = glm::clamp(out.Scale, limits.MinScale, limits.MaxScale);
        }
        out.Rotation = RigGraphDetail::SafeNormalizeQuat(out.Rotation);
        return out;
    }

    void RigControlStateBuffer::InitializeFromProgram(const RigGraphProgram& program) {
        Values.resize(program.Controls.size());
        ResetToDefaults(program);
    }

    void RigControlStateBuffer::ResetToDefaults(const RigGraphProgram& program) {
        if (Values.size() != program.Controls.size()) {
            Values.resize(program.Controls.size());
        }
        for (size_t i = 0; i < program.Controls.size(); ++i) {
            const auto& cc = program.Controls[i];
            Values[i].Transform = cc.DefaultTransform;
            Values[i].Scalar = cc.DefaultScalar;
            Values[i].BoolValue = cc.DefaultBool;
            Values[i].HasOverride = false;
        }
    }

    bool RigControlStateBuffer::SetTransform(const RigGraphProgram& program,
                                             std::string_view name,
                                             const BoneTransform& xf,
                                             bool clampToLimits) {
        const int32_t idx = program.FindControlIndex(name);
        if (idx < 0 || !RigGraphDetail::IsFiniteTransform(xf)) return false;
        if (Values.size() != program.Controls.size()) {
            InitializeFromProgram(program);
        }
        const auto& cc = program.Controls[static_cast<size_t>(idx)];
        Values[static_cast<size_t>(idx)].Transform = clampToLimits ? ClampTransformToLimits(xf, cc.Limits) : xf;
        Values[static_cast<size_t>(idx)].HasOverride = true;
        return true;
    }

    bool RigControlStateBuffer::SetScalar(const RigGraphProgram& program,
                                          std::string_view name,
                                          float value,
                                          bool clampToLimits) {
        const int32_t idx = program.FindControlIndex(name);
        if (idx < 0 || !std::isfinite(value)) return false;
        if (Values.size() != program.Controls.size()) {
            InitializeFromProgram(program);
        }
        const auto& cc = program.Controls[static_cast<size_t>(idx)];
        Values[static_cast<size_t>(idx)].Scalar = cc.Limits.ClampScalar && clampToLimits
            ? std::clamp(value, cc.Limits.MinScalar, cc.Limits.MaxScalar)
            : value;
        Values[static_cast<size_t>(idx)].HasOverride = true;
        return true;
    }

    bool RigControlStateBuffer::SetBool(const RigGraphProgram& program,
                                        std::string_view name,
                                        bool value) {
        const int32_t idx = program.FindControlIndex(name);
        if (idx < 0) return false;
        if (Values.size() != program.Controls.size()) {
            InitializeFromProgram(program);
        }
        Values[static_cast<size_t>(idx)].BoolValue = value;
        Values[static_cast<size_t>(idx)].HasOverride = true;
        return true;
    }

    bool RigControlStateBuffer::ResetControl(const RigGraphProgram& program, std::string_view name) {
        const int32_t idx = program.FindControlIndex(name);
        if (idx < 0 || static_cast<size_t>(idx) >= Values.size()) return false;
        const auto& cc = program.Controls[static_cast<size_t>(idx)];
        Values[static_cast<size_t>(idx)].Transform = cc.DefaultTransform;
        Values[static_cast<size_t>(idx)].Scalar = cc.DefaultScalar;
        Values[static_cast<size_t>(idx)].BoolValue = cc.DefaultBool;
        Values[static_cast<size_t>(idx)].HasOverride = false;
        return true;
    }

    const RigControlValue* RigControlStateBuffer::GetValue(const RigGraphProgram& program,
                                                           std::string_view name) const noexcept {
        const int32_t idx = program.FindControlIndex(name);
        if (idx < 0 || static_cast<size_t>(idx) >= Values.size()) return nullptr;
        return &Values[static_cast<size_t>(idx)];
    }

    bool RigGraphVM::ExecuteBackward(const RigGraphProgram& program,
                                     const Skeleton& rig,
                                     const AnimationPose& inPose,
                                     RigControlStateBuffer& outControls,
                                     RigGraphScratch& scratch,
                                     const RigGraphExecutionContext& ctx,
                                     std::string* outDiagnostic) {
        if (outDiagnostic) outDiagnostic->clear();
        const size_t boneCount = rig.GetBoneCount();
        if (boneCount == 0 || inPose.Transforms.size() != boneCount) {
            if (outDiagnostic) *outDiagnostic = "RigGraphVM::ExecuteBackward pose/skeleton size mismatch";
            return false;
        }
        if (outControls.Values.size() != program.Controls.size()) {
            outControls.InitializeFromProgram(program);
        }

        scratch.EnsureCapacity(program.BackwardRegisterCount, boneCount,
                               program.BackwardSpringSlotCount,
                               program.Controls.size(), program.Nulls.size());
        const bool okG = (ctx.EvalOrder && ctx.EvalOrder->size() == boneCount)
            ? inPose.ComputeGlobalMatricesWithOrder(rig, *ctx.EvalOrder, scratch.ModelGlobals)
            : inPose.ComputeGlobalMatrices(rig, scratch.ModelGlobals);
        if (!okG) {
            if (outDiagnostic) *outDiagnostic = "RigGraphVM::ExecuteBackward failed computing bone globals";
            return false;
        }
        scratch.GlobalsDirty = false;
        RigGraphDetail::ComputeNullAndControlModelGlobals(program, scratch.ModelGlobals, &outControls, nullptr,
                                                          scratch.NullModelGlobals, scratch.ControlModelGlobals);
        scratch.ControlsDirty = false;

        if (!program.BackwardOps.empty()) {
            for (const auto& op : program.BackwardOps) {
                const uint16_t dst = op.DstReg;
                const bool validPrimary = (op.BoneIndex >= 0 && static_cast<size_t>(op.BoneIndex) < boneCount);
                switch (op.OpCode) {
                    case RigGraphOpCode::GetBoneLocal:
                        if (validPrimary) {
                            const BoneTransform& xf = inPose.Transforms[static_cast<size_t>(op.BoneIndex)];
                            scratch.TransformRegs[dst] = xf;
                            scratch.VecRegs[dst] = xf.Translation;
                            scratch.QuatRegs[dst] = xf.Rotation;
                            scratch.ScalarRegs[dst] = xf.Scale.x;
                        }
                        break;
                    case RigGraphOpCode::GetBoneModel:
                        if (validPrimary) {
                            const BoneTransform xf = BoneTransform::FromMatrix(scratch.ModelGlobals[static_cast<size_t>(op.BoneIndex)]);
                            scratch.TransformRegs[dst] = xf;
                            scratch.VecRegs[dst] = xf.Translation;
                            scratch.QuatRegs[dst] = xf.Rotation;
                            scratch.ScalarRegs[dst] = xf.Scale.x;
                        }
                        break;
                    case RigGraphOpCode::SetControl: {
                        if (op.ControlIndex < 0 || static_cast<size_t>(op.ControlIndex) >= program.Controls.size()) {
                            break;
                        }
                        const size_t cIdx = static_cast<size_t>(op.ControlIndex);
                        const auto& cc = program.Controls[cIdx];
                        BoneTransform targetModel;
                        if (op.SrcRegA != 0xFFFFu && op.SrcRegA < scratch.TransformRegs.size()) {
                            targetModel = scratch.TransformRegs[op.SrcRegA];
                        } else if (validPrimary) {
                            targetModel = BoneTransform::FromMatrix(scratch.ModelGlobals[static_cast<size_t>(op.BoneIndex)]);
                        } else {
                            targetModel.Translation = op.VecA;
                            targetModel.Rotation = RigGraphDetail::SafeNormalizeQuat(op.QuatA);
                        }
                        if (!RigGraphDetail::IsFiniteTransform(targetModel)) break;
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
                        if (RigGraphDetail::IsFiniteTransform(clamped)) {
                            outControls.Values[cIdx].Transform = clamped;
                            outControls.Values[cIdx].HasOverride = true;
                            RigGraphDetail::ComputeNullAndControlModelGlobals(
                                program, scratch.ModelGlobals, &outControls, nullptr,
                                scratch.NullModelGlobals, scratch.ControlModelGlobals);
                        }
                        scratch.TransformRegs[dst] = targetModel;
                        break;
                    }
                    case RigGraphOpCode::TransformMul: {
                        BoneTransform a, b;
                        if (op.SrcRegA != 0xFFFFu) a = scratch.TransformRegs[op.SrcRegA];
                        if (op.SrcRegB != 0xFFFFu) b = scratch.TransformRegs[op.SrcRegB];
                        scratch.TransformRegs[dst] = BoneTransform::FromMatrix(a.ToMatrix() * b.ToMatrix());
                        break;
                    }
                    case RigGraphOpCode::TransformInverse: {
                        BoneTransform a;
                        if (op.SrcRegA != 0xFFFFu) a = scratch.TransformRegs[op.SrcRegA];
                        scratch.TransformRegs[dst] = BoneTransform::FromMatrix(glm::inverse(a.ToMatrix()));
                        break;
                    }
                    case RigGraphOpCode::MathScalar: {
                        const float a = (op.SrcRegA != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegA] : op.ScalarA;
                        const float b = (op.SrcRegB != 0xFFFFu) ? scratch.ScalarRegs[op.SrcRegB] : op.ScalarB;
                        scratch.ScalarRegs[dst] = (op.MathOp == RigMathSubOp::Mul) ? (a * b) : (a + b);
                        break;
                    }
                    case RigGraphOpCode::CurveEval: {
                        const int32_t cIdx = RigGraphDetail::FindCurveIndex(ctx, op.TargetName);
                        const float raw = (cIdx >= 0 && ctx.Curves && static_cast<size_t>(cIdx) < ctx.Curves->size())
                            ? (*ctx.Curves)[static_cast<size_t>(cIdx)] : 0.0f;
                        scratch.ScalarRegs[dst] = raw * op.Weight + op.ScalarA;
                        break;
                    }
                    default:
                        break;
                }
            }
            return true;
        }

        // Fallback when BackwardOps is empty: identity control values.
        for (size_t i = 0; i < program.Controls.size(); ++i) {
            outControls.Values[i].Transform = BoneTransform{};
            outControls.Values[i].HasOverride = true;
        }
        return true;
    }

    bool RigGraphVM::ComputeControlWorldTransforms(const RigGraphProgram& program,
                                                   const Skeleton& rig,
                                                   const AnimationPose& pose,
                                                   const RigControlStateBuffer* controls,
                                                   const glm::mat4& actorWorldMatrix,
                                                   std::vector<glm::mat4>& outControlWorlds) {
        outControlWorlds.clear();
        if (program.Controls.empty() || pose.Transforms.size() != rig.GetBoneCount()) {
            return true;
        }
        std::vector<glm::mat4> boneGlobals;
        if (!pose.ComputeGlobalMatrices(rig, boneGlobals)) {
            return false;
        }
        std::vector<glm::mat4> nullGlobals;
        std::vector<glm::mat4> ctrlModelGlobals;
        RigGraphDetail::ComputeNullAndControlModelGlobals(program, boneGlobals, nullptr, controls, nullGlobals, ctrlModelGlobals);
        outControlWorlds.resize(ctrlModelGlobals.size());
        for (size_t i = 0; i < ctrlModelGlobals.size(); ++i) {
            outControlWorlds[i] = actorWorldMatrix * ctrlModelGlobals[i];
        }
        return true;
    }

} // namespace Kite
