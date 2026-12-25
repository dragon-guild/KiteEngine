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

#include <Kite/MirrorDataTable.hpp>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Kite {
namespace {

    glm::vec3 MirrorVec3(const glm::vec3& v, MirrorAxis axis) noexcept {
        switch (axis) {
            case MirrorAxis::Y: return glm::vec3(v.x, -v.y, v.z);
            case MirrorAxis::Z: return glm::vec3(v.x, v.y, -v.z);
            case MirrorAxis::X:
            default:            return glm::vec3(-v.x, v.y, v.z);
        }
    }

    // Reflect a pure rotation quaternion across the plane perpendicular to mirror axis.
    // For R_delta = M * R * M where M flips one axis: axis components perpendicular to M flip sign,
    // equivalently for unit quat (w, x, y, z): flip the two imaginary components OTHER than mirror axis.
    glm::quat MirrorQuatDelta(const glm::quat& q, MirrorAxis axis) noexcept {
        const glm::quat qn = glm::normalize(q);
        switch (axis) {
            case MirrorAxis::Y: return glm::normalize(glm::quat(qn.w, -qn.x, qn.y, -qn.z));
            case MirrorAxis::Z: return glm::normalize(glm::quat(qn.w, -qn.x, -qn.y, qn.z));
            case MirrorAxis::X:
            default:            return glm::normalize(glm::quat(qn.w, qn.x, -qn.y, -qn.z));
        }
    }

    bool TryDeriveRightBoneName(const std::string& leftName, std::string& outRightName) {
        if (leftName.size() >= 3 && leftName.compare(leftName.size() - 2, 2, "_l") == 0) {
            outRightName = leftName.substr(0, leftName.size() - 2) + "_r";
            return true;
        }
        if (leftName.size() >= 3 && leftName.compare(leftName.size() - 2, 2, "_L") == 0) {
            outRightName = leftName.substr(0, leftName.size() - 2) + "_R";
            return true;
        }
        if (leftName.size() >= 3 && leftName.compare(0, 2, "L_") == 0) {
            outRightName = "R_" + leftName.substr(2);
            return true;
        }
        if (leftName.size() >= 3 && leftName.compare(0, 2, "l_") == 0) {
            outRightName = "r_" + leftName.substr(2);
            return true;
        }
        if (leftName.size() >= 5 && leftName.compare(0, 4, "Left") == 0) {
            outRightName = "Right" + leftName.substr(4);
            return true;
        }
        if (leftName.size() >= 5 && leftName.compare(0, 4, "left") == 0) {
            outRightName = "right" + leftName.substr(4);
            return true;
        }
        return false;
    }

    glm::quat OrthonormalQuatFromMat4(const glm::mat4& m) noexcept {
        glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
        const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
        c0 = (l0 > 1e-6f) ? (c0 / l0) : glm::vec3(1.0f, 0.0f, 0.0f);
        c1 = (l1 > 1e-6f) ? (c1 / l1) : glm::vec3(0.0f, 1.0f, 0.0f);
        c2 = (l2 > 1e-6f) ? (c2 / l2) : glm::vec3(0.0f, 0.0f, 1.0f);
        return glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2)));
    }

} // namespace

    bool MirrorDataTableDefinition::Validate(std::vector<std::string>* outErrors) const {
        bool valid = true;
        auto err = [&](const std::string& msg) {
            valid = false;
            if (outErrors) outErrors->push_back("MirrorDataTable '" + Name + "': " + msg);
        };
        if (SchemaVersion != 1u) err("Unsupported SchemaVersion");
        if (Id.empty()) err("Id cannot be empty");
        if (Name.empty()) err("Name cannot be empty");
        std::unordered_set<std::string> seen;
        for (size_t i = 0; i < BonePairs.size(); ++i) {
            const auto& p = BonePairs[i];
            if (p.LeftBone.empty() || p.RightBone.empty()) {
                err("BonePairs[" + std::to_string(i) + "] has empty bone name");
            } else if (!seen.insert(p.LeftBone).second || (p.LeftBone != p.RightBone && !seen.insert(p.RightBone).second)) {
                err("Duplicate bone mapping in BonePairs[" + std::to_string(i) + "]");
            }
        }
        return valid;
    }

    MirrorDataTableDefinition MirrorDataTable::AutoGeneratePairs(const Skeleton& rig,
                                                                   MirrorAxis axis,
                                                                   const std::string& name) {
        MirrorDataTableDefinition def;
        def.SchemaVersion = 1u;
        def.Id = GenerateAnimationId();
        def.Name = name;
        def.Axis = axis;
        def.CompatibilitySignature = SkeletonDefinition::ComputeSignature(rig.GetBones());

        std::unordered_set<std::string> used;
        const auto& bones = rig.GetBones();
        for (const auto& bone : bones) {
            if (used.contains(bone.Name)) continue;
            std::string rightName;
            if (TryDeriveRightBoneName(bone.Name, rightName) && rightName != bone.Name) {
                const int rightIdx = rig.FindBoneIndex(rightName);
                if (rightIdx >= 0 && !used.contains(rightName)) {
                    def.BonePairs.push_back({ bone.Name, rightName });
                    used.insert(bone.Name);
                    used.insert(rightName);
                }
            }
        }
        return def;
    }

    std::shared_ptr<MirrorDataTable> MirrorDataTable::Compile(const MirrorDataTableDefinition& def,
                                                              const Skeleton& rig,
                                                              std::string* outError) {
        if (outError) outError->clear();
        auto fail = [&](const std::string& msg) {
            if (outError) *outError = msg;
            return nullptr;
        };

        std::vector<std::string> errs;
        if (!def.Validate(&errs)) {
            return fail(errs.empty() ? "Invalid MirrorDataTableDefinition" : errs.front());
        }
        if (!rig.IsValid() || rig.GetBoneCount() == 0u) {
            return fail("MirrorDataTable requires a valid non-empty skeleton");
        }
        const std::string rigSig = SkeletonDefinition::ComputeSignature(rig.GetBones());
        if (!def.CompatibilitySignature.empty() && def.CompatibilitySignature != rigSig) {
            return fail("MirrorDataTable rig CompatibilitySignature mismatch");
        }

        auto table = std::make_shared<MirrorDataTable>();
        table->m_Name = def.Name;
        table->m_CompatibilitySignature = rigSig;
        table->m_Axis = def.Axis;

        const size_t n = rig.GetBoneCount();
        if (!rig.BuildEvaluationOrder(table->m_EvalOrder)) {
            return fail("Failed building evaluation order for MirrorDataTable");
        }

        table->m_MirrorIndex.resize(n);
        table->m_ParentIds.resize(n);
        for (size_t i = 0; i < n; ++i) {
            table->m_MirrorIndex[i] = static_cast<int32_t>(i);
            table->m_ParentIds[i] = rig.GetBones()[i].ParentID;
        }

        table->m_PairedCount = 0u;
        for (const auto& pair : def.BonePairs) {
            const int lIdx = rig.FindBoneIndex(pair.LeftBone);
            const int rIdx = rig.FindBoneIndex(pair.RightBone);
            if (lIdx < 0 || rIdx < 0) continue;
            table->m_MirrorIndex[static_cast<size_t>(lIdx)] = static_cast<int32_t>(rIdx);
            table->m_MirrorIndex[static_cast<size_t>(rIdx)] = static_cast<int32_t>(lIdx);
            if (lIdx != rIdx) ++table->m_PairedCount;
        }

        table->m_BindPose.resize(n);
        for (size_t i = 0; i < n; ++i) {
            if (!rig.GetBones()[i].GetBindTransform(table->m_BindPose[i])) {
                table->m_BindPose[i] = BoneTransform::FromMatrix(rig.GetBones()[i].LocalTransform);
            }
        }

        AnimationPose bindObj(n);
        bindObj.Transforms = table->m_BindPose;
        std::vector<glm::mat4> bindGlobals(n, glm::mat4(1.0f));
        bindObj.ComputeGlobalMatricesWithOrder(rig, table->m_EvalOrder, bindGlobals);

        table->m_BindGlobalRot.resize(n);
        table->m_BindParentGlobalRotInv.resize(n);
        for (size_t i = 0; i < n; ++i) {
            table->m_BindGlobalRot[i] = OrthonormalQuatFromMat4(bindGlobals[i]);
            const int p = rig.GetBones()[i].ParentID;
            if (p >= 0 && static_cast<size_t>(p) < n) {
                table->m_BindParentGlobalRotInv[i] = glm::conjugate(OrthonormalQuatFromMat4(bindGlobals[static_cast<size_t>(p)]));
            } else {
                table->m_BindParentGlobalRotInv[i] = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            }
        }

        table->m_ScratchSrcGlobals.resize(n, glm::mat4(1.0f));
        table->m_ScratchMirroredGlobalRot.resize(n, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        table->m_ScratchMirroredGlobalPos.resize(n, glm::vec3(0.0f));
        table->m_ScratchMirroredGlobalScale.resize(n, glm::vec3(1.0f));
        return table;
    }

    void MirrorDataTable::MirrorPose(const AnimationPose& srcPose,
                                     AnimationPose& outMirroredPose) const noexcept {
        const size_t n = m_MirrorIndex.size();
        if (n == 0u || srcPose.Transforms.size() != n || outMirroredPose.Transforms.size() != n) {
            return;
        }

        // Compute global transforms of source pose using pre-allocated scratch buffers (zero heap allocs).
        for (size_t i : m_EvalOrder) {
            const glm::mat4 localM = srcPose.Transforms[i].ToMatrix();
            const int32_t p = m_ParentIds[i];
            m_ScratchSrcGlobals[i] = (p >= 0 && static_cast<size_t>(p) < n)
                ? (m_ScratchSrcGlobals[static_cast<size_t>(p)] * localM)
                : localM;
        }

        for (size_t i : m_EvalOrder) {
            const size_t srcIdx = static_cast<size_t>(m_MirrorIndex[i]);

            // Mirror global rotation delta relative to bind orientation, ensuring exact involution M(M(p)) == p.
            const glm::quat srcGlobRot = OrthonormalQuatFromMat4(m_ScratchSrcGlobals[srcIdx]);
            const glm::quat srcDeltaRot = srcGlobRot * glm::conjugate(m_BindGlobalRot[srcIdx]);
            const glm::quat mirDeltaRot = MirrorQuatDelta(srcDeltaRot, m_Axis);
            const glm::quat mirGlobRot = glm::normalize(mirDeltaRot * m_BindGlobalRot[i]);
            m_ScratchMirroredGlobalRot[i] = mirGlobRot;

            const glm::vec3 srcGlobPos = glm::vec3(m_ScratchSrcGlobals[srcIdx][3]);
            const glm::vec3 mirGlobPos = MirrorVec3(srcGlobPos, m_Axis);
            m_ScratchMirroredGlobalPos[i] = mirGlobPos;

            // Convert mirrored global transform back into bone i's local TRS relative to mirrored parent
            // using cumulative parent global scale so scaled root nodes (e.g. FBX cm->m 0.01) stay exact.
            const glm::vec3 localScale = srcPose.Transforms[srcIdx].Scale;
            const int32_t p = m_ParentIds[i];
            if (p >= 0 && static_cast<size_t>(p) < n) {
                const glm::quat pRotInv = glm::conjugate(m_ScratchMirroredGlobalRot[static_cast<size_t>(p)]);
                const glm::vec3 pPos = m_ScratchMirroredGlobalPos[static_cast<size_t>(p)];
                const glm::vec3 parentGlobScale = m_ScratchMirroredGlobalScale[static_cast<size_t>(p)];
                const glm::vec3 safeScale(
                    std::abs(parentGlobScale.x) > 1e-5f ? parentGlobScale.x : 1.0f,
                    std::abs(parentGlobScale.y) > 1e-5f ? parentGlobScale.y : 1.0f,
                    std::abs(parentGlobScale.z) > 1e-5f ? parentGlobScale.z : 1.0f);
                outMirroredPose.Transforms[i].Translation = (pRotInv * (mirGlobPos - pPos)) / safeScale;
                outMirroredPose.Transforms[i].Rotation = glm::normalize(pRotInv * mirGlobRot);
                m_ScratchMirroredGlobalScale[i] = parentGlobScale * localScale;
            } else {
                outMirroredPose.Transforms[i].Translation = mirGlobPos;
                outMirroredPose.Transforms[i].Rotation = mirGlobRot;
                m_ScratchMirroredGlobalScale[i] = localScale;
            }
            outMirroredPose.Transforms[i].Scale = localScale;
        }
        if (const Skeleton* rig = srcPose.GetSkeletonBinding()) {
            outMirroredPose.BindSkeleton(*rig);
        }
    }

    const char* MirrorAxisToString(MirrorAxis axis) noexcept {
        switch (axis) {
            case MirrorAxis::Y: return "Y";
            case MirrorAxis::Z: return "Z";
            case MirrorAxis::X:
            default:            return "X";
        }
    }

    MirrorAxis MirrorAxisFromString(std::string_view s) noexcept {
        if (s == "Y" || s == "y") return MirrorAxis::Y;
        if (s == "Z" || s == "z") return MirrorAxis::Z;
        return MirrorAxis::X;
    }

} // namespace Kite
