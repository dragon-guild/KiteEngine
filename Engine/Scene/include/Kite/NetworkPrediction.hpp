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
#include <Kite/DataComponents.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace Kite {

    struct NetworkInputCommand {
        uint64_t TickIndex = 0u;
        glm::vec2 MoveAxis{ 0.0f, 0.0f };
        float YawRad = 0.0f;
        float PitchRad = 0.0f;
        uint32_t Buttons = 0u;
        float Dt = 1.0f / 60.0f;
    };

    struct PredictedCharacterState {
        uint64_t TickIndex = 0u;
        glm::dvec3 Position{ 0.0 };
        glm::vec3 Velocity{ 0.0f };
        float YawRad = 0.0f;
    };

    // Deterministic pure-math step shared by server and predicting client.
    KITE_API PredictedCharacterState StepCharacterKinematics(const PredictedCharacterState& state,
                                                             const NetworkInputCommand& input,
                                                             float moveSpeed = 6.0f,
                                                             float accel = 40.0f) noexcept;

    class KITE_API ClientInputBuffer {
    public:
        static constexpr size_t kCapacity = 128u;

        void Push(const NetworkInputCommand& cmd) noexcept;
        void DiscardUpTo(uint64_t ackedTick) noexcept;
        void GetUnacknowledgedAfter(uint64_t ackedTick, std::vector<NetworkInputCommand>& outCmds) const;
        size_t Size() const noexcept { return m_Count; }
        void Clear() noexcept { m_Head = 0u; m_Count = 0u; }

    private:
        std::array<NetworkInputCommand, kCapacity> m_Entries{};
        size_t m_Head = 0u;
        size_t m_Count = 0u;
    };

    class KITE_API ClientPredictionController {
    public:
        void Reset(const PredictedCharacterState& initial);

        // Predicts one fixed tick locally and records the input for reconciliation.
        PredictedCharacterState PredictTick(const NetworkInputCommand& cmd, float moveSpeed = 6.0f);

        // Reconciles against an authoritative server snapshot. Returns true if a rewind/replay correction occurred.
        bool ReconcileFromServer(const PredictedCharacterState& authState,
                                 float reconcileEpsilonMeters = 0.05f,
                                 float moveSpeed = 6.0f);

        // Smoothly decays the visual error offset used to hide reconciliation snaps.
        void UpdateVisualSmoothing(float dtSeconds, float dampingHz = 12.0f) noexcept;

        const PredictedCharacterState& GetState() const noexcept { return m_Current; }
        const glm::vec3& GetVisualErrorOffset() const noexcept { return m_VisualErrorOffset; }
        glm::dvec3 GetSmoothedVisualPosition() const noexcept { return m_Current.Position + glm::dvec3(m_VisualErrorOffset); }
        uint32_t GetCorrectionCount() const noexcept { return m_CorrectionCount; }
        const ClientInputBuffer& GetInputBuffer() const noexcept { return m_InputBuffer; }

    private:
        PredictedCharacterState m_Current{};
        ClientInputBuffer m_InputBuffer;
        glm::vec3 m_VisualErrorOffset{ 0.0f };
        uint32_t m_CorrectionCount = 0u;
    };

    // Interpolates (or boundedly extrapolates) remote proxy pose from snapshot ring buffer.
    KITE_API bool SampleInterpolatedTransform(const NetworkTransformComponent& netTransform,
                                              double renderTimeSec,
                                              glm::dvec3& outPos,
                                              glm::quat& outRot) noexcept;

} // namespace Kite
