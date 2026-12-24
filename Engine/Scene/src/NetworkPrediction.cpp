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

#include <Kite/NetworkPrediction.hpp>

#include <algorithm>
#include <cmath>

namespace Kite {

    PredictedCharacterState StepCharacterKinematics(const PredictedCharacterState& state,
                                                    const NetworkInputCommand& input,
                                                    float moveSpeed,
                                                    float accel) noexcept {
        PredictedCharacterState next = state;
        next.TickIndex = input.TickIndex;
        next.YawRad = input.YawRad;

        glm::vec2 move = input.MoveAxis;
        const float len = glm::length(move);
        if (len > 1.0f) move /= len;

        const float sinY = std::sin(input.YawRad);
        const float cosY = std::cos(input.YawRad);
        const glm::vec3 wishDir(
            move.x * cosY + move.y * sinY,
            0.0f,
            -move.x * sinY + move.y * cosY
        );
        const glm::vec3 targetVel = wishDir * moveSpeed;
        const glm::vec3 diff = targetVel - next.Velocity;
        const float maxStep = accel * std::max(0.0f, input.Dt);
        const float diffLen = glm::length(diff);
        if (diffLen <= maxStep || diffLen < 1e-6f) {
            next.Velocity = targetVel;
        } else {
            next.Velocity += (diff / diffLen) * maxStep;
        }
        next.Position += glm::dvec3(next.Velocity) * static_cast<double>(std::max(0.0f, input.Dt));
        return next;
    }

    void ClientInputBuffer::Push(const NetworkInputCommand& cmd) noexcept {
        if (m_Count < kCapacity) {
            const size_t idx = (m_Head + m_Count) % kCapacity;
            m_Entries[idx] = cmd;
            ++m_Count;
        } else {
            m_Entries[m_Head] = cmd;
            m_Head = (m_Head + 1u) % kCapacity;
        }
    }

    void ClientInputBuffer::DiscardUpTo(uint64_t ackedTick) noexcept {
        while (m_Count > 0u && m_Entries[m_Head].TickIndex <= ackedTick) {
            m_Head = (m_Head + 1u) % kCapacity;
            --m_Count;
        }
    }

    void ClientInputBuffer::GetUnacknowledgedAfter(uint64_t ackedTick,
                                                   std::vector<NetworkInputCommand>& outCmds) const {
        outCmds.clear();
        outCmds.reserve(m_Count);
        for (size_t i = 0u; i < m_Count; ++i) {
            const auto& entry = m_Entries[(m_Head + i) % kCapacity];
            if (entry.TickIndex > ackedTick) {
                outCmds.push_back(entry);
            }
        }
    }

    void ClientPredictionController::Reset(const PredictedCharacterState& initial) {
        m_Current = initial;
        m_InputBuffer.Clear();
        m_VisualErrorOffset = glm::vec3(0.0f);
        m_CorrectionCount = 0u;
    }

    PredictedCharacterState ClientPredictionController::PredictTick(const NetworkInputCommand& cmd, float moveSpeed) {
        m_InputBuffer.Push(cmd);
        m_Current = StepCharacterKinematics(m_Current, cmd, moveSpeed);
        return m_Current;
    }

    bool ClientPredictionController::ReconcileFromServer(const PredictedCharacterState& authState,
                                                         float reconcileEpsilonMeters,
                                                         float moveSpeed) {
        std::vector<NetworkInputCommand> replay;
        m_InputBuffer.GetUnacknowledgedAfter(authState.TickIndex, replay);
        m_InputBuffer.DiscardUpTo(authState.TickIndex);

        PredictedCharacterState rewound = authState;
        for (const auto& cmd : replay) {
            rewound = StepCharacterKinematics(rewound, cmd, moveSpeed);
        }

        const double errDist = glm::length(rewound.Position - m_Current.Position);
        if (errDist > static_cast<double>(std::max(0.0f, reconcileEpsilonMeters))) {
            m_VisualErrorOffset += glm::vec3(m_Current.Position - rewound.Position);
            m_Current = rewound;
            ++m_CorrectionCount;
            return true;
        }
        return false;
    }

    void ClientPredictionController::UpdateVisualSmoothing(float dtSeconds, float dampingHz) noexcept {
        if (dtSeconds <= 0.0f) return;
        const float factor = std::exp(-std::max(0.0f, dampingHz) * dtSeconds);
        m_VisualErrorOffset *= factor;
        if (glm::length(m_VisualErrorOffset) < 1e-4f) {
            m_VisualErrorOffset = glm::vec3(0.0f);
        }
    }

    bool SampleInterpolatedTransform(const NetworkTransformComponent& nt,
                                     double renderTimeSec,
                                     glm::dvec3& outPos,
                                     glm::quat& outRot) noexcept {
        const auto& buf = nt.SnapshotBuffer;
        if (buf.empty()) return false;
        const double targetTime = renderTimeSec - static_cast<double>(std::max(0.0f, nt.InterpDelayMs)) * 0.001;

        if (buf.size() == 1u || targetTime <= buf.front().TimestampSec) {
            outPos = buf.front().Position;
            outRot = buf.front().Rotation;
            return true;
        }

        if (targetTime >= buf.back().TimestampSec) {
            const double maxExtrap = static_cast<double>(std::max(0.0f, nt.MaxExtrapolationMs)) * 0.001;
            const double dt = std::clamp(targetTime - buf.back().TimestampSec, 0.0, maxExtrap);
            outPos = buf.back().Position + glm::dvec3(buf.back().LinearVelocity) * dt;
            outRot = buf.back().Rotation;
            return true;
        }

        for (size_t i = 0u; i + 1u < buf.size(); ++i) {
            const auto& a = buf[i];
            const auto& b = buf[i + 1u];
            if (targetTime >= a.TimestampSec && targetTime <= b.TimestampSec) {
                const double span = std::max(1e-6, b.TimestampSec - a.TimestampSec);
                const double alpha = std::clamp((targetTime - a.TimestampSec) / span, 0.0, 1.0);
                outPos = a.Position + (b.Position - a.Position) * alpha;
                outRot = glm::slerp(a.Rotation, b.Rotation, static_cast<float>(alpha));
                return true;
            }
        }

        outPos = buf.back().Position;
        outRot = buf.back().Rotation;
        return true;
    }

} // namespace Kite
