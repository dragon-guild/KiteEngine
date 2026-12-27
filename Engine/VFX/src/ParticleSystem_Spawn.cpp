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

#include <Kite/ParticleSystem.hpp>
#include <Kite/ParticleMeshSampler.hpp>
#include <Kite/VFXHashPRNG.hpp>
#include <algorithm>
#include <cmath>

namespace Kite {

    void ParticleSystem::SpawnInherited(const glm::vec3& worldPos, const glm::vec3& inheritedVel, const glm::vec4& inheritedColor, bool inheritColor, bool inheritVel, uint32_t count, float velocityInheritScale) {
        const uint32_t MAX_SPAWNS_PER_BATCH = 200;
        count = std::min(count, MAX_SPAWNS_PER_BATCH);

        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t uid = m_NextSpawnUID++;
            glm::vec3 offset(0.0f);
            glm::vec3 dir(0.0f, 1.0f, 0.0f);
            if (m_Config.Modules.Shape) m_Config.Shape.SampleDeterministic(offset, dir, m_InstanceSeed, m_EmitterSalt, uid);

            ParticleSpawnData data;
            data.ParticleUID = uid;
            data.RandomFractions = glm::vec4(
                VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::SizeCurveFraction),
                VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::SpeedCurveFraction),
                VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::AlphaCurveFraction),
                VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::ColorFraction)
            );
            const bool local = m_Config.SimulationSpace == ParticleSimulationSpace::Local;
            glm::vec3 safeScale = m_WorldScale;
            for (int axis=0; axis<3; ++axis) if (std::abs(safeScale[axis]) < 0.0001f) safeScale[axis]=0.0001f;
            data.Position = local ? glm::inverse(m_WorldRotation) * (worldPos - m_WorldPosition) / safeScale + offset
                                  : worldPos + m_WorldRotation * (offset * m_WorldScale);
            float speed = VFXHashPRNG::Range(m_Config.InitialSpeed.Min, m_Config.InitialSpeed.Max,
                                             m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::InitialSpeed);
            data.Velocity = (local ? glm::normalize(dir) : m_WorldRotation * glm::normalize(dir)) * speed;
            if (inheritVel) {
                const glm::vec3 scaledVel = inheritedVel * velocityInheritScale;
                data.Velocity += local ? glm::inverse(m_WorldRotation) * scaledVel / safeScale : scaledVel;
            }
            data.Acceleration = m_Config.ConstantAcceleration;

            data.StartSize = VFXHashPRNG::Range(m_Config.StartSize.Min, m_Config.StartSize.Max,
                                                m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::StartSize);
            data.EndSize = VFXHashPRNG::Range(m_Config.EndSize.Min, m_Config.EndSize.Max,
                                              m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::EndSize);
            if (!local) {
                const float scale =
                    std::max({std::abs(m_WorldScale.x), std::abs(m_WorldScale.y), std::abs(m_WorldScale.z)});
                data.StartSize *= scale;
                data.EndSize *= scale;
            }

            glm::vec4 authoredStartCol = m_Config.StartColor * (m_Config.Modules.Color ? m_Config.ColorOverLifetime.Evaluate(0.0f) : glm::vec4(1));
            glm::vec4 authoredEndCol = m_Config.StartColor * (m_Config.Modules.Color ? m_Config.ColorOverLifetime.Evaluate(1.0f) : glm::vec4(1));
            if (inheritColor) {
                data.StartColor = authoredStartCol * inheritedColor;
                data.EndColor = authoredEndCol * inheritedColor;
            } else {
                data.StartColor = authoredStartCol;
                data.EndColor = authoredEndCol;
            }

            data.ColorMultiplier = inheritColor ? inheritedColor : glm::vec4(1);
            data.Lifetime = std::max(0.01f, VFXHashPRNG::Range(m_Config.Lifetime.Min, m_Config.Lifetime.Max,
                                                               m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::Lifetime));
            data.StartRotation = VFXHashPRNG::Range(m_Config.StartRotation.Min, m_Config.StartRotation.Max,
                                                    m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::StartRotation);
            data.AngularVelocity = VFXHashPRNG::Range(m_Config.AngularVelocity.Min, m_Config.AngularVelocity.Max,
                                                      m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::AngularVelocity);

            data.UVOffsetScale = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
            data.UVSubFrame = glm::vec4(0.0f);

            if (m_SceneSpawnBudgetRemaining != nullptr) {
                if (*m_SceneSpawnBudgetRemaining == 0u) {
                    const uint32_t dropped = count - i;
                    m_DroppedSpawns += dropped;
                    if (m_SceneDroppedSpawns) {
                        *m_SceneDroppedSpawns += dropped;
                    }
                    break;
                }
                --(*m_SceneSpawnBudgetRemaining);
            }
            uint32_t spawnedIdx = m_Pool.Spawn(data);
            if (spawnedIdx == ParticlePool::INVALID_INDEX) {
                const uint32_t dropped = count - i;
                m_DroppedSpawns += dropped;
                if (m_SceneDroppedSpawns) {
                    *m_SceneDroppedSpawns += dropped;
                }
                if (m_SceneSpawnBudgetRemaining != nullptr) {
                    ++(*m_SceneSpawnBudgetRemaining);
                }
                break;
            }
            ++m_SpawnedThisTick;
            DispatchSubEmitters(SubEmitterTrigger::Birth, data.Position, data.Velocity, data.StartColor,
                                glm::vec3(0.0f, 1.0f, 0.0f), uid);
        }
    }

    void ParticleSystem::SpawnParticle(const glm::vec3& emitterWorldPos, const glm::quat& emitterWorldRot) {
        SpawnParticleAt(emitterWorldPos, emitterWorldRot, m_WorldScale);
    }

    void ParticleSystem::SpawnParticleAt(const glm::vec3& emitterWorldPos,
                                         const glm::quat& emitterWorldRot,
                                         const glm::vec3& emitterWorldScale) {
        const uint32_t uid = m_NextSpawnUID++;
        glm::vec3 offset(0.0f);
        glm::vec3 dir(0.0f, 1.0f, 0.0f);
        if (m_Config.Modules.Shape) m_Config.Shape.SampleDeterministic(offset, dir, m_InstanceSeed, m_EmitterSalt, uid);

        ParticleSpawnData data;
        data.ParticleUID = uid;
        data.RandomFractions = glm::vec4(
            VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::SizeCurveFraction),
            VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::SpeedCurveFraction),
            VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::AlphaCurveFraction),
            VFXHashPRNG::Float01(m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::ColorFraction)
        );
        const float initialSpeed = VFXHashPRNG::Range(m_Config.InitialSpeed.Min, m_Config.InitialSpeed.Max,
                                                      m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::InitialSpeed);
        if (m_Config.SimulationSpace == ParticleSimulationSpace::World) {
            data.Position = emitterWorldPos + (emitterWorldRot * (offset * emitterWorldScale));
            data.Velocity = glm::normalize(emitterWorldRot * dir) * initialSpeed;
            if (m_Config.EmitterVelocityInheritance != 0.0f) {
                data.Velocity += m_EmitterWorldVelocity * m_Config.EmitterVelocityInheritance;
            }
        } else {
            data.Position = offset;
            data.Velocity = glm::normalize(dir) * initialSpeed;
            if (m_Config.EmitterVelocityInheritance != 0.0f) {
                glm::vec3 safeScale = emitterWorldScale;
                for (int axis = 0; axis < 3; ++axis) {
                    if (std::abs(safeScale[axis]) < 0.0001f) safeScale[axis] = 0.0001f;
                }
                data.Velocity += glm::inverse(emitterWorldRot) * (m_EmitterWorldVelocity * m_Config.EmitterVelocityInheritance) / safeScale;
            }
        }

        data.Acceleration = m_Config.ConstantAcceleration;
        data.StartSize = VFXHashPRNG::Range(m_Config.StartSize.Min, m_Config.StartSize.Max,
                                            m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::StartSize);
        data.EndSize = VFXHashPRNG::Range(m_Config.EndSize.Min, m_Config.EndSize.Max,
                                          m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::EndSize);
        if (m_Config.SimulationSpace == ParticleSimulationSpace::World) {
            const float scale =
                std::max({std::abs(emitterWorldScale.x), std::abs(emitterWorldScale.y), std::abs(emitterWorldScale.z)});
            data.StartSize *= scale;
            data.EndSize *= scale;
        }
        const glm::vec4 gradStart = m_Config.UseLinearColorGradient
            ? m_Config.LinearColorGradient.EvaluateLinear(0.0f)
            : m_Config.ColorOverLifetime.Evaluate(0.0f);
        const glm::vec4 gradEnd = m_Config.UseLinearColorGradient
            ? m_Config.LinearColorGradient.EvaluateLinear(1.0f)
            : m_Config.ColorOverLifetime.Evaluate(1.0f);
        data.StartColor = m_Config.StartColor * (m_Config.Modules.Color ? gradStart : glm::vec4(1));
        data.EndColor = m_Config.StartColor * (m_Config.Modules.Color ? gradEnd : glm::vec4(1));
        data.StartRotation = VFXHashPRNG::Range(m_Config.StartRotation.Min, m_Config.StartRotation.Max,
                                                m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::StartRotation);
        data.AngularVelocity = VFXHashPRNG::Range(m_Config.AngularVelocity.Min, m_Config.AngularVelocity.Max,
                                                  m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::AngularVelocity);
        data.Lifetime = VFXHashPRNG::Range(m_Config.Lifetime.Min, m_Config.Lifetime.Max,
                                           m_InstanceSeed, m_EmitterSalt, uid, VFXParamSalt::Lifetime);

        float lightingFlag = m_Config.LightingEnabled ? 1.0f : 0.0f;
        if (m_Config.Modules.TextureSheet && m_Config.TotalFrames > 1 && m_Config.TextureCols > 0 && m_Config.TextureRows > 0) {
            float scaleU = 1.0f / static_cast<float>(m_Config.TextureCols);
            float scaleV = 1.0f / static_cast<float>(m_Config.TextureRows);
            data.UVOffsetScale = glm::vec4(0.0f, 0.0f, scaleU, scaleV);
            uint32_t frameB = m_Config.SubFrameBlending ? std::min<uint32_t>(1u, m_Config.TotalFrames - 1u) : 0u;
            data.UVSubFrame = glm::vec4((frameB % m_Config.TextureCols) * scaleU,
                                        (frameB / m_Config.TextureCols) * scaleV,
                                        0.0f, lightingFlag);
        } else {
            data.UVOffsetScale = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
            data.UVSubFrame = glm::vec4(0.0f, 0.0f, 0.0f, lightingFlag);
        }

        if (m_Config.Enable3DOrientation ||
            m_Config.StartScale3D != glm::vec3(1.0f) ||
            m_Config.AngularVelocity3D != glm::vec3(0.0f) ||
            m_Config.StartRotation3DEuler != glm::vec3(0.0f)) {
            data.Has3DTransform = true;
            data.Scale3D = m_Config.StartScale3D;
            const glm::quat localQ = glm::quat(m_Config.StartRotation3DEuler);
            data.Orientation3D = (m_Config.SimulationSpace == ParticleSimulationSpace::World)
                ? glm::normalize(emitterWorldRot * localQ)
                : glm::normalize(localQ);
            data.AngularVelocity3D = m_Config.AngularVelocity3D;
        }

        if (m_SceneSpawnBudgetRemaining != nullptr) {
            if (*m_SceneSpawnBudgetRemaining == 0u) {
                ++m_DroppedSpawns;
                if (m_SceneDroppedSpawns) {
                    ++(*m_SceneDroppedSpawns);
                }
                return;
            }
            --(*m_SceneSpawnBudgetRemaining);
        }
        if (m_Pool.Spawn(data) == ParticlePool::INVALID_INDEX) {
            ++m_DroppedSpawns;
            if (m_SceneDroppedSpawns) {
                ++(*m_SceneDroppedSpawns);
            }
            if (m_SceneSpawnBudgetRemaining != nullptr) {
                ++(*m_SceneSpawnBudgetRemaining);
            }
            return;
        }
        ++m_SpawnedThisTick;

        // Only successful births generate events.
        DispatchSubEmitters(SubEmitterTrigger::Birth, data.Position, data.Velocity, data.StartColor,
                            glm::vec3(0.0f, 1.0f, 0.0f), uid);
    }


} // namespace Kite
