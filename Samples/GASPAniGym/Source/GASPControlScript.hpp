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

#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptRegistry.hpp>
#include <Kite/ScriptField.hpp>

#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>

namespace Kite { class CompiledMontage; }

class GASPControlScript : public Kite::ScriptableEntity {
public:
    bool StrafeMode = false;
    float WalkSpeed = 2.0f;
    float RunSpeed = 4.6f;
    float SprintSpeed = 6.5f;
    float CrouchSpeed = 1.6f;
    float TurnSpeed = 7.5f;
    float MouseSensitivity = 0.18f;
    bool InvertMouseX = false;
    bool InvertMouseY = false;
    float MeshForwardYawOffsetDeg = 0.0f;
    bool EnableRootMotionSteering = false;
    float RootMotionMaxSteerDegPerSec = 210.0f;
    float RootMotionSteerWeight = 0.85f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;
    void OnLateUpdate(Kite::Timestep ts) override;

private:
    void ResolvePoseBonesIfNeeded();
    void UpdatePoseFeatureHistory(float dt);
    bool TryStartTraversal(const glm::vec3& curFaceDir, float horizSpeed);
    void UpdateActiveTraversal(float dt);
    void BuildAndSubmitMotionMatchQuery(const glm::vec3& curHorizVel,
                                        const glm::vec3& desiredHorizVel,
                                        const glm::vec3& curFaceDir,
                                        const glm::vec3& desiredFaceDir,
                                        float groundAccel,
                                        float groundDecel);

    bool m_IsCrouching = false;
    bool m_FootIKUserEnabled = true;
    bool m_MotionMatchConfigured = false;
    bool m_IsTraversing = false;
    uint64_t m_TraversalMontageHandle = 0u;
    float m_TraversalElapsed = 0.0f;
    float m_TraversalDuration = 0.0f;
    glm::vec3 m_TraversalStartPos{ 0.0f };
    glm::vec3 m_TraversalEndPos{ 0.0f };
    std::unordered_map<std::string, std::shared_ptr<const Kite::CompiledMontage>> m_TraversalMontageCache;
    glm::vec3 m_DesiredFaceDir{ 0.0f, 0.0f, -1.0f };

    // Cached bone indices for Motion Matching pose/velocity features
    bool m_PoseBonesResolved = false;
    int m_PelvisBoneIdx = -1;
    int m_LeftFootBoneIdx = -1;
    int m_RightFootBoneIdx = -1;

    bool m_HasPoseHistory = false;
    glm::vec3 m_LeftFootPos{ 0.0f };
    glm::vec3 m_RightFootPos{ 0.0f };
    glm::vec3 m_PelvisPos{ 0.0f };
    glm::vec3 m_LeftFootVel{ 0.0f };
    glm::vec3 m_RightFootVel{ 0.0f };
    glm::vec3 m_PelvisVel{ 0.0f };
    float m_TelemetryCooldown = 0.0f;
};
