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

#include "SceneAnimationInternal.hpp"

#include <Kite/AnimationComponents.hpp>
#include <Kite/Components.hpp>
#include <Kite/PropertyReflection.hpp>
#include <Kite/ReflectedComponentCodec.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Kite {
namespace {

    glm::vec2 NormalizeXZSafe(const glm::vec2& v, const glm::vec2& fallback = glm::vec2(0.0f, 1.0f)) noexcept {
        const float lenSq = glm::dot(v, v);
        if (lenSq < 1e-8f || !std::isfinite(lenSq)) {
            return fallback;
        }
        return v / std::sqrt(lenSq);
    }

    // Matches RotateXZIntoFrame in PoseSearchDatabase.cpp:
    // frameFwd maps to +Z (0, 1) and right = (frameFwd.y, -frameFwd.x).
    glm::vec2 RotateXZIntoCharFrame(const glm::vec2& worldVecXZ, const glm::vec2& frameFwdXZ) noexcept {
        const glm::vec2 right(frameFwdXZ.y, -frameFwdXZ.x);
        return glm::vec2(glm::dot(worldVecXZ, right), glm::dot(worldVecXZ, frameFwdXZ));
    }

    glm::vec2 RotateDirXZTowards(const glm::vec2& cur,
                                 const glm::vec2& target,
                                 float maxAngleRad,
                                 float tieBreakSign) noexcept {
        const glm::vec2 a = NormalizeXZSafe(cur, glm::vec2(0.0f, 1.0f));
        const glm::vec2 b = NormalizeXZSafe(target, a);
        const float d = std::clamp(glm::dot(a, b), -1.0f, 1.0f);
        const float angle = std::acos(d);
        if (angle < 1e-4f) {
            return b;
        }
        const float crossY = a.y * b.x - a.x * b.y;
        const float sign = (std::abs(crossY) > 1e-3f)
            ? ((crossY > 0.0f) ? 1.0f : -1.0f)
            : ((tieBreakSign >= 0.0f) ? 1.0f : -1.0f);
        const float stepAng = sign * std::min(angle, std::max(0.0f, maxAngleRad));
        const float c = std::cos(stepAng);
        const float s = std::sin(stepAng);
        return NormalizeXZSafe(glm::vec2(a.x * c + a.y * s, -a.x * s + a.y * c), b);
    }

    void PushHistorySample(MotionTrajectoryComponent& traj,
                           const glm::vec3& worldPos,
                           const glm::vec2& worldFwdXZ) noexcept {
        MotionTrajectorySample& slot = traj.History[traj.HistoryWriteIdx];
        slot.WorldPos = worldPos;
        slot.WorldFacingXZ = worldFwdXZ;
        slot.ElapsedTime = traj.ClockSec;
        traj.HistoryWriteIdx = (traj.HistoryWriteIdx + 1u) % MotionTrajectoryComponent::kHistoryCapacity;
        if (traj.HistoryCount < MotionTrajectoryComponent::kHistoryCapacity) {
            ++traj.HistoryCount;
        }
    }

    bool SampleHistoryAtOffset(const MotionTrajectoryComponent& traj,
                               float negativeOffsetSec,
                               glm::vec3& outWorldPos,
                               glm::vec2& outWorldFwdXZ) noexcept {
        if (traj.HistoryCount == 0u) return false;
        const float targetT = traj.ClockSec + negativeOffsetSec;
        const uint32_t cap = MotionTrajectoryComponent::kHistoryCapacity;
        const uint32_t count = traj.HistoryCount;
        const uint32_t newestIdx = (traj.HistoryWriteIdx + cap - 1u) % cap;
        const uint32_t oldestIdx = (traj.HistoryWriteIdx + cap - count) % cap;

        const auto& newest = traj.History[newestIdx];
        if (count == 1u || targetT >= newest.ElapsedTime) {
            outWorldPos = newest.WorldPos;
            outWorldFwdXZ = newest.WorldFacingXZ;
            return true;
        }
        const auto& oldest = traj.History[oldestIdx];
        if (targetT <= oldest.ElapsedTime) {
            outWorldPos = oldest.WorldPos;
            outWorldFwdXZ = oldest.WorldFacingXZ;
            return true;
        }

        for (uint32_t i = 0u; i + 1u < count; ++i) {
            const auto& a = traj.History[(oldestIdx + i) % cap];
            const auto& b = traj.History[(oldestIdx + i + 1u) % cap];
            if (targetT >= a.ElapsedTime && targetT <= b.ElapsedTime) {
                const float span = b.ElapsedTime - a.ElapsedTime;
                const float u = (span > 1e-6f) ? std::clamp((targetT - a.ElapsedTime) / span, 0.0f, 1.0f) : 0.0f;
                outWorldPos = glm::mix(a.WorldPos, b.WorldPos, u);
                outWorldFwdXZ = NormalizeXZSafe(glm::mix(a.WorldFacingXZ, b.WorldFacingXZ, u), b.WorldFacingXZ);
                return true;
            }
        }
        outWorldPos = oldest.WorldPos;
        outWorldFwdXZ = oldest.WorldFacingXZ;
        return true;
    }

} // namespace

    void EvaluateMotionTrajectoryStep(MotionTrajectoryComponent& traj,
                                      const glm::vec3& worldPos,
                                      const glm::vec2& worldFwdXZ,
                                      const glm::vec3& curHorizVel,
                                      const glm::vec3& desiredHorizVel,
                                      const glm::vec3& desiredFaceDir,
                                      float dt) noexcept {
        const glm::vec2 baseFwdXZ = NormalizeXZSafe(worldFwdXZ, glm::vec2(0.0f, 1.0f));
        const glm::vec2 desiredFwdXZ = NormalizeXZSafe(glm::vec2(desiredFaceDir.x, desiredFaceDir.z), baseFwdXZ);

        const float clampedDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
        traj.ClockSec += clampedDt;
        traj.SampleAccumSec += clampedDt;
        const float sampleInterval = std::max(0.01f, traj.SampleIntervalSec);
        if (traj.HistoryCount == 0u || traj.SampleAccumSec >= sampleInterval) {
            traj.SampleAccumSec = 0.0f;
            PushHistorySample(traj, worldPos, baseFwdXZ);
        }

        // Compute past trajectory samples in current character-local XZ frame.
        const std::array<float, 3> pastHorizons = { traj.PastHorizon0, traj.PastHorizon1, traj.PastHorizon2 };
        for (size_t i = 0; i < 3u; ++i) {
            glm::vec3 histPos = worldPos;
            glm::vec2 histFwd = baseFwdXZ;
            if (SampleHistoryAtOffset(traj, pastHorizons[i], histPos, histFwd)) {
                const glm::vec2 deltaWorldXZ(histPos.x - worldPos.x, histPos.z - worldPos.z);
                traj.PastPosXZ[i] = RotateXZIntoCharFrame(deltaWorldXZ, baseFwdXZ);
                traj.PastFacingXZ[i] = NormalizeXZSafe(RotateXZIntoCharFrame(histFwd, baseFwdXZ), glm::vec2(0.0f, 1.0f));
                glm::vec3 pPrev = histPos, pNext = histPos;
                glm::vec2 fTmp = histFwd;
                const bool ok0 = SampleHistoryAtOffset(traj, pastHorizons[i] - 0.05f, pPrev, fTmp);
                const bool ok1 = SampleHistoryAtOffset(traj, pastHorizons[i] + 0.05f, pNext, fTmp);
                if (ok0 && ok1) {
                    const glm::vec2 velWorldXZ((pNext.x - pPrev.x) / 0.10f, (pNext.z - pPrev.z) / 0.10f);
                    traj.PastVelXZ[i] = RotateXZIntoCharFrame(velWorldXZ, baseFwdXZ);
                } else {
                    traj.PastVelXZ[i] = glm::vec2(0.0f);
                }
            } else {
                traj.PastPosXZ[i] = glm::vec2(0.0f);
                traj.PastFacingXZ[i] = glm::vec2(0.0f, 1.0f);
                traj.PastVelXZ[i] = glm::vec2(0.0f);
            }
        }

        // Simulate future trajectory in world XZ and rotate into character-local XZ frame.
        const std::array<float, 3> futureHorizons = {
            std::max(0.0f, traj.FutureHorizon0),
            std::max(0.0f, traj.FutureHorizon1),
            std::max(0.0f, traj.FutureHorizon2)
        };
        constexpr float kSubDt = 0.05f;
        const glm::vec2 targetVelXZ(desiredHorizVel.x, desiredHorizVel.z);
        const bool accelerating = glm::length(targetVelXZ) > 0.1f;
        const float accelRate = std::max(0.5f, traj.GroundAccel);
        const float decelRate = std::max(0.5f, traj.GroundDecel);
        const float friction = std::max(0.0f, traj.GroundFriction);
        const float baseTurnRadPerSec = glm::radians(std::max(10.0f, traj.MaxTurnRateDegPerSec));
        const float pivotTurnRadPerSec = glm::radians(std::max(10.0f, traj.PivotTurnRateDegPerSec));

        glm::vec2 simPosXZ(0.0f);
        glm::vec2 simVelXZ(curHorizVel.x, curHorizVel.z);
        glm::vec2 simFwdXZ = baseFwdXZ;
        float simT = 0.0f;

        const auto moveTowardsXZ = [](const glm::vec2& cur, const glm::vec2& target, float maxDelta) noexcept -> glm::vec2 {
            const glm::vec2 diff = target - cur;
            const float diffLen = glm::length(diff);
            if (diffLen <= maxDelta || diffLen < 1e-5f) {
                return target;
            }
            return cur + (diff / diffLen) * maxDelta;
        };

        for (size_t h = 0; h < 3u; ++h) {
            const float targetT = futureHorizons[h];
            while (simT + 1e-4f < targetT) {
                const float step = std::min(kSubDt, targetT - simT);
                const bool hasSimInput = glm::dot(targetVelXZ, targetVelXZ) > 1e-6f;
                if ((friction > 0.0f || traj.UseSeparateBrakingFriction) && step > 0.0f) {
                    if (!hasSimInput) {
                        const float stopFric = traj.UseSeparateBrakingFriction
                            ? std::max(0.0f, traj.BrakingFriction)
                            : friction;
                        if (stopFric > 0.0f) {
                            simVelXZ *= std::exp(-stopFric * step);
                        }
                        simVelXZ = moveTowardsXZ(simVelXZ, glm::vec2(0.0f), decelRate * step);
                    } else {
                        const float curSpd = glm::length(simVelXZ);
                        const bool simReversing = (curSpd > 0.25f) && (glm::dot(simVelXZ, targetVelXZ) < 0.0f);
                        if (simReversing) {
                            if (friction > 0.0f) {
                                simVelXZ *= std::exp(-0.5f * friction * step);
                            }
                            simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, std::max(accelRate, decelRate) * step);
                        } else {
                            const float targetSpdSq = glm::dot(targetVelXZ, targetVelXZ);
                            if (friction > 0.0f && curSpd > 0.05f && targetSpdSq > 0.0025f) {
                                const glm::vec2 wishDir = targetVelXZ / std::sqrt(targetSpdSq);
                                simVelXZ = simVelXZ - (simVelXZ - wishDir * curSpd) * std::min(1.0f, friction * step);
                            }
                            simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, accelRate * step);
                        }
                    }
                } else {
                    const bool simReversing = accelerating && (glm::dot(simVelXZ, targetVelXZ) < 0.0f);
                    const float maxDelta = ((!accelerating || simReversing) ? std::max(accelRate, decelRate) : accelRate) * step;
                    simVelXZ = moveTowardsXZ(simVelXZ, targetVelXZ, maxDelta);
                }

                const float simSpeed = glm::length(simVelXZ);
                const float targetSpeedLen = glm::length(targetVelXZ);
                glm::vec2 stepTargetFwd = desiredFwdXZ;
                float stepTurnRadPerSec = baseTurnRadPerSec;
                if (!traj.StrafeMode && targetSpeedLen > 0.1f) {
                    const glm::vec2 targetDirXZ = targetVelXZ / targetSpeedLen;
                    const float simDot = (simSpeed > 0.25f) ? glm::dot(simVelXZ / simSpeed, targetDirXZ) : 1.0f;
                    if (simDot < -0.35f && simSpeed > 1.80f) {
                        stepTargetFwd = simVelXZ / simSpeed; // Hold facing while braking.
                    } else {
                        stepTargetFwd = targetDirXZ;
                        if (traj.IsPivoting) {
                            stepTurnRadPerSec = pivotTurnRadPerSec;
                        }
                    }
                }
                simPosXZ += simVelXZ * step;
                simFwdXZ = RotateDirXZTowards(simFwdXZ, stepTargetFwd, stepTurnRadPerSec * step, traj.TurnTieBreakSign);
                simT += step;
            }
            traj.FuturePosXZ[h] = RotateXZIntoCharFrame(simPosXZ, baseFwdXZ);
            traj.FutureFacingXZ[h] = NormalizeXZSafe(RotateXZIntoCharFrame(simFwdXZ, baseFwdXZ), glm::vec2(0.0f, 1.0f));
            traj.FutureVelXZ[h] = RotateXZIntoCharFrame(simVelXZ, baseFwdXZ);
        }

        traj.CurrentHorizontalVelocity = glm::vec3(curHorizVel.x, 0.0f, curHorizVel.z);
        traj.CurrentGroundSpeed = glm::length(glm::vec2(curHorizVel.x, curHorizVel.z));
        traj.LastWorldPos = worldPos;
        traj.HasLastWorldPos = true;
        traj.TrajectoryValid = true;
    }

} // namespace Kite

namespace Kite::SceneAnimationDetail {

    void RegisterMotionTrajectoryCodec(ComponentCodecRegistry& codecs) {
        TypeDescriptor desc;
        desc.TypeName = "MotionTrajectoryComponent";
        desc.DisplayName = "Motion Trajectory";
        desc.Category = "Animation";
        desc.Tier = ReflectionTier::HookedReflected;
        desc.Properties = {
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::Enabled>("Enabled", PropertyType::Bool),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::AutoSubmitToAnimator>("AutoSubmitToAnimator", PropertyType::Bool),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::StrafeMode>("StrafeMode", PropertyType::Bool),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::UseRootMotionPrediction>("UseRootMotionPrediction", PropertyType::Bool),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::SampleIntervalSec>("SampleIntervalSec", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::GroundAccel>("GroundAccel", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::GroundDecel>("GroundDecel", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::GroundFriction>("GroundFriction", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::UseSeparateBrakingFriction>("UseSeparateBrakingFriction", PropertyType::Bool),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::BrakingFriction>("BrakingFriction", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::MaxTurnRateDegPerSec>("MaxTurnRateDegPerSec", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::PivotTurnRateDegPerSec>("PivotTurnRateDegPerSec", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::PastHorizon0>("PastHorizon0", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::PastHorizon1>("PastHorizon1", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::PastHorizon2>("PastHorizon2", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::FutureHorizon0>("FutureHorizon0", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::FutureHorizon1>("FutureHorizon1", PropertyType::Float),
            MakeProperty<MotionTrajectoryComponent, &MotionTrajectoryComponent::FutureHorizon2>("FutureHorizon2", PropertyType::Float),
        };
        desc.PostCopyFn = [](const ComponentCopyContext&, void* dstComponent) {
            static_cast<MotionTrajectoryComponent*>(dstComponent)->Reset();
        };
        RegisterReflectedCodec<MotionTrajectoryComponent>(codecs, std::move(desc));
    }

    void ResetMotionTrajectory(SceneData& scene, entt::entity entity) {
        auto& registry = scene.GetRegistry();
        if (registry.valid(entity)) {
            if (auto* traj = registry.try_get<MotionTrajectoryComponent>(entity)) {
                traj->Reset();
            }
        }
    }

    void UpdateMotionTrajectories(SceneData& scene, float dt) {
        auto& registry = scene.GetRegistry();
        const bool isRuntime = scene.IsRuntimeSimulationActive();
        auto view = registry.view<MotionTrajectoryComponent, TransformComponent>();

        for (auto entityID : view) {
            auto& traj = view.get<MotionTrajectoryComponent>(entityID);
            if (!traj.Enabled || !IsEntityActive(registry, entityID, isRuntime)) {
                continue;
            }
            const auto& tc = view.get<TransformComponent>(entityID);
            const glm::vec3 fwd3 = tc.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);
            const glm::vec2 fwdXZ = NormalizeXZSafe(glm::vec2(fwd3.x, fwd3.z), glm::vec2(0.0f, 1.0f));

            glm::vec3 curHorizVel(0.0f);
            glm::vec3 desiredHorizVel(0.0f);
            glm::vec3 desiredFaceDir(fwdXZ.x, 0.0f, fwdXZ.y);

            if (const auto* ccc = registry.try_get<CharacterControllerComponent>(entityID)) {
                const glm::vec3 moveDir(ccc->MoveDirection.x, 0.0f, ccc->MoveDirection.z);
                const float moveLen = glm::length(moveDir);
                const glm::vec3 moveDirNorm = (moveLen > 1e-4f) ? (moveDir / moveLen) : glm::vec3(0.0f);
                const float targetSpeed = (ccc->DesiredSpeedOverride >= 0.0f)
                    ? ccc->DesiredSpeedOverride
                    : (ccc->IsRunning ? ccc->RunSpeed : ccc->WalkSpeed);
                desiredHorizVel = moveDirNorm * (std::min(1.0f, moveLen) * std::max(0.0f, targetSpeed));
                if (ccc->RuntimeController) {
                    const glm::vec3 rv = ccc->RuntimeController->GetLinearVelocity();
                    curHorizVel = glm::vec3(rv.x, 0.0f, rv.z);
                } else if (moveLen > 1e-4f) {
                    curHorizVel = moveDirNorm * ccc->CurrentSpeed;
                }
            } else if (traj.HasLastWorldPos && dt > 1e-5f) {
                curHorizVel = glm::vec3(
                    (tc.Translation.x - traj.LastWorldPos.x) / dt,
                    0.0f,
                    (tc.Translation.z - traj.LastWorldPos.z) / dt);
            }

            if (traj.HasExternalIntent) {
                desiredHorizVel = glm::vec3(traj.DesiredVelocity.x, 0.0f, traj.DesiredVelocity.z);
                desiredFaceDir = traj.DesiredFacing;
            } else if (glm::length(desiredHorizVel) > 0.1f && !traj.StrafeMode) {
                desiredFaceDir = desiredHorizVel;
            }

            EvaluateMotionTrajectoryStep(traj, tc.Translation, fwdXZ, curHorizVel, desiredHorizVel, desiredFaceDir, dt);

            if (auto* ac = registry.try_get<AnimatorComponent>(entityID);
                ac && ac->AnimatorInstance && ac->AnimatorInstance->GetStateMachine()) {
                auto& inst = ac->AnimatorInstance->GetStateMachine()->GetMutableInstanceState();
                inst.SetMotionMatchGroundSpeed(traj.CurrentGroundSpeed);
                if (traj.AutoSubmitToAnimator) {
                    PoseSearchQuery q{};
                    if (const auto& activeDb = inst.GetActivePoseSearchDatabase()) {
                        inst.BuildMotionMatchQueryFromHistory(activeDb->GetSchema(), q);
                    }
                    traj.PopulateQuery(q);
                    inst.SetMotionMatchQuery(q);
                }
            }
        }
    }

} // namespace Kite::SceneAnimationDetail
