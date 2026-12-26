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

#include <Kite/OffsetRootBone.hpp>
#include "AnimationIKInternal.hpp"

#include <algorithm>
#include <cmath>

namespace Kite {

    using namespace AnimationIKDetail;

    namespace {

        constexpr float kPi = 3.14159265358979323846f;

        inline float WrapAnglePi(float a) noexcept {
            if (!std::isfinite(a)) return 0.0f;
            while (a > kPi) a -= 2.0f * kPi;
            while (a < -kPi) a += 2.0f * kPi;
            return a;
        }

        inline float ExtractActorYaw(const glm::quat& q) noexcept {
            const glm::vec3 fwd = q * glm::vec3(0.0f, 0.0f, 1.0f);
            if (std::abs(fwd.x) + std::abs(fwd.z) < 1e-5f) {
                return 0.0f;
            }
            return std::atan2(fwd.x, fwd.z);
        }

        int ResolveRootBoneIndex(const Skeleton& skeleton, const std::string& preferredName) {
            if (!preferredName.empty()) {
                const int idx = skeleton.FindBoneIndex(preferredName);
                if (idx >= 0) return idx;
            }
            const auto& bones = skeleton.GetBones();
            for (size_t i = 0; i < bones.size(); ++i) {
                if (bones[i].ParentID < 0) return static_cast<int>(i);
            }
            return bones.empty() ? -1 : 0;
        }

    } // namespace

    bool OffsetRootBoneSolver::Solve(AnimationPose& ioPose,
                                     const Skeleton& skeleton,
                                     const std::vector<size_t>& evalOrder,
                                     const OffsetRootBoneConfig& config,
                                     const OffsetRootBoneInput& input,
                                     float fixedDt,
                                     OffsetRootBoneRuntimeState& ioState,
                                     std::string* outDiagnostic) {
        if (outDiagnostic) outDiagnostic->clear();

        const size_t boneCount = skeleton.GetBoneCount();
        if (boneCount == 0 || ioPose.Transforms.size() != boneCount || evalOrder.size() != boneCount) {
            return false;
        }
        if (!config.Enabled) {
            return true;
        }

        const int rootIdx = ResolveRootBoneIndex(skeleton, config.RootBoneName);
        if (rootIdx < 0 || static_cast<size_t>(rootIdx) >= boneCount) {
            if (outDiagnostic) *outDiagnostic = "OffsetRootBone could not resolve root bone.";
            return false;
        }

        const glm::quat actorRot = ExtractMatrixRotationOrFallback(
            input.ActorWorldMatrix, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        const float curActorYaw = ExtractActorYaw(actorRot);

        bool teleported = !ioState.Initialized;
        if (ioState.Initialized && config.TeleportResetDistance > 0.0f) {
            const glm::dvec3 moveD = input.ActorWorldPosD - ioState.PrevActorWorldPosD;
            const double resetDist = static_cast<double>(config.TeleportResetDistance);
            if (!std::isfinite(glm::dot(moveD, moveD)) || glm::dot(moveD, moveD) > resetDist * resetDist) {
                teleported = true;
            }
        }

        if (teleported) {
            ioState.OffsetWorldXZ = glm::vec3(0.0f);
            ioState.OffsetYawRadians = 0.0f;
            ioState.PrevActorWorldPosD = input.ActorWorldPosD;
            ioState.PrevActorWorldYaw = curActorYaw;
            ioState.Initialized = true;
            return true;
        }

        if (fixedDt > 1e-6f) {
            const glm::dvec3 actualMoveD = input.ActorWorldPosD - ioState.PrevActorWorldPosD;
            glm::vec3 actualDispXZ(static_cast<float>(actualMoveD.x), 0.0f, static_cast<float>(actualMoveD.z));
            if (!IsFiniteVec3(actualDispXZ)) actualDispXZ = glm::vec3(0.0f);

            glm::vec3 expectedDispXZ = IsFiniteVec3(input.RootMotionLocalTranslation)
                ? (actorRot * input.RootMotionLocalTranslation)
                : glm::vec3(0.0f);
            expectedDispXZ.y = 0.0f;
            if (!IsFiniteVec3(expectedDispXZ)) expectedDispXZ = glm::vec3(0.0f);

            ioState.OffsetWorldXZ += (expectedDispXZ - actualDispXZ);
            ioState.OffsetWorldXZ.y = 0.0f;

            const float actualYawDelta = WrapAnglePi(curActorYaw - ioState.PrevActorWorldYaw);
            const float expectedYawDelta = std::isfinite(input.RootMotionYawRadians) ? input.RootMotionYawRadians : 0.0f;
            ioState.OffsetYawRadians = WrapAnglePi(ioState.OffsetYawRadians + (expectedYawDelta - actualYawDelta));

            // Exponential speed-proportional release toward zero (supports independent split modes & HalfLife).
            const float horizSpeed = IsFiniteVec3(input.GroundVelocityWorld)
                ? std::sqrt(input.GroundVelocityWorld.x * input.GroundVelocityWorld.x +
                            input.GroundVelocityWorld.z * input.GroundVelocityWorld.z)
                : 0.0f;
            const OffsetRootBoneMode transMode = config.UseSplitModes ? config.TranslationMode : config.Mode;
            const OffsetRootBoneMode rotMode = config.UseSplitModes ? config.RotationMode : config.Mode;
            if (transMode == OffsetRootBoneMode::Release || rotMode == OffsetRootBoneMode::Release) {
                constexpr float kLn2 = 0.69314718f;
                const float airBoost = input.IsGrounded ? 1.0f : 2.0f;
                if (transMode == OffsetRootBoneMode::Release) {
                    const float baseTRate = (config.TranslationHalfLife > 1e-4f)
                        ? (kLn2 / config.TranslationHalfLife)
                        : config.TranslationReleaseRate;
                    const float tRate = std::max(0.0f, baseTRate + config.SpeedReleaseScale * horizSpeed) * airBoost;
                    ioState.OffsetWorldXZ *= std::exp(-tRate * fixedDt);
                }
                if (rotMode == OffsetRootBoneMode::Release) {
                    const float baseYRate = (config.RotationHalfLife > 1e-4f)
                        ? (kLn2 / config.RotationHalfLife)
                        : config.YawReleaseRate;
                    const float yRate = std::max(0.0f, baseYRate + config.SpeedReleaseScale * horizSpeed) * airBoost;
                    ioState.OffsetYawRadians *= std::exp(-yRate * fixedDt);
                }
            }

            // Clamp horizontal translation (supports UE5.4 velocity-ratio cap; <0 = unlimited).
            float maxTrans = config.MaxTranslationOffset;
            if (config.ClampToTranslationVelocity && horizSpeed > 0.1f) {
                const float velCap = std::max(0.05f, horizSpeed * std::max(0.0f, config.TranslationSpeedRatio));
                maxTrans = (maxTrans > 0.0f) ? std::min(maxTrans, velCap) : velCap;
            }
            const float offLenSq = glm::dot(ioState.OffsetWorldXZ, ioState.OffsetWorldXZ);
            if (!std::isfinite(offLenSq)) {
                ioState.OffsetWorldXZ = glm::vec3(0.0f);
            } else if (maxTrans >= 0.0f) {
                if (maxTrans <= 1e-6f) {
                    ioState.OffsetWorldXZ = glm::vec3(0.0f);
                } else if (offLenSq > maxTrans * maxTrans) {
                    ioState.OffsetWorldXZ *= (maxTrans / std::sqrt(offLenSq));
                }
            }

            // Clamp yaw only when MaxYawOffsetRadians >= 0 (<0 = unlimited, UE5.4 pattern).
            if (config.MaxYawOffsetRadians >= 0.0f) {
                const float maxYaw = config.MaxYawOffsetRadians;
                ioState.OffsetYawRadians = std::clamp(ioState.OffsetYawRadians, -maxYaw, maxYaw);
            }
        }

        ioState.PrevActorWorldPosD = input.ActorWorldPosD;
        ioState.PrevActorWorldYaw = curActorYaw;

        const bool hasTrans = glm::dot(ioState.OffsetWorldXZ, ioState.OffsetWorldXZ) > 1e-10f;
        const bool hasYaw = std::abs(ioState.OffsetYawRadians) > 1e-6f;
        if (!hasTrans && !hasYaw) {
            return true;
        }

        glm::mat4 parentGlobal(1.0f);
        const int parentIdx = skeleton.GetBones()[static_cast<size_t>(rootIdx)].ParentID;
        if (parentIdx >= 0 && static_cast<size_t>(parentIdx) < boneCount) {
            if (!ioPose.ComputeGlobalMatricesWithOrder(skeleton, evalOrder, ioState.ScratchGlobals)) {
                if (outDiagnostic) *outDiagnostic = "OffsetRootBone failed computing parent global matrices.";
                return false;
            }
            parentGlobal = ioState.ScratchGlobals[static_cast<size_t>(parentIdx)];
        }

        auto& rootXf = ioPose.Transforms[static_cast<size_t>(rootIdx)];
        if (hasTrans) {
            const glm::vec3 offsetActorLocal = glm::inverse(actorRot) * ioState.OffsetWorldXZ;
            const glm::mat3 parentLin(parentGlobal);
            const float det = glm::determinant(parentLin);
            if (std::isfinite(det) && std::abs(det) > 1e-12f) {
                const glm::vec3 localDelta = glm::inverse(parentLin) * offsetActorLocal;
                if (IsFiniteVec3(localDelta)) {
                    rootXf.Translation += localDelta;
                }
            } else {
                rootXf.Translation += offsetActorLocal;
            }
        }
        if (hasYaw) {
            const glm::quat qActorYaw = glm::angleAxis(ioState.OffsetYawRadians, glm::vec3(0.0f, 1.0f, 0.0f));
            const glm::quat parentRot = ExtractMatrixRotationOrFallback(parentGlobal, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
            const glm::quat qLocalYaw = SafeNormalizeQuat(glm::inverse(parentRot) * qActorYaw * parentRot);
            rootXf.Rotation = SafeNormalizeQuat(qLocalYaw * SafeNormalizeQuat(rootXf.Rotation));
        }

        return true;
    }

} // namespace Kite
