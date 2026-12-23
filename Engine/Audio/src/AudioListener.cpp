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

#include <Kite/AudioListener.hpp>
#include <Kite/AudioEngine.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <miniaudio.h>

namespace Kite {

    glm::vec3 AudioListener::s_Position = glm::vec3(0.0f);
    glm::vec3 AudioListener::s_Forward  = glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec3 AudioListener::s_Up       = glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 AudioListener::s_Velocity = glm::vec3(0.0f);

    void AudioListener::SetPosition(const glm::vec3& position) {
        s_Position = position;
        ma_engine* engine = AudioEngine::GetNativeEngine();
        if (engine && !AudioEngine::IsHeadless()) {
            ma_engine_listener_set_position(engine, 0, position.x, position.y, position.z);
        }
    }

    glm::vec3 AudioListener::GetPosition() {
        return s_Position;
    }

    void AudioListener::SetOrientation(const glm::vec3& forward, const glm::vec3& up) {
        s_Forward = forward;
        s_Up = up;
        ma_engine* engine = AudioEngine::GetNativeEngine();
        if (engine && !AudioEngine::IsHeadless()) {
            ma_engine_listener_set_direction(engine, 0, forward.x, forward.y, forward.z);
            ma_engine_listener_set_world_up(engine, 0, up.x, up.y, up.z);
        }
    }

    glm::vec3 AudioListener::GetForward() {
        return s_Forward;
    }

    glm::vec3 AudioListener::GetUp() {
        return s_Up;
    }

    void AudioListener::SetVelocity(const glm::vec3& velocity) {
        s_Velocity = velocity;
        ma_engine* engine = AudioEngine::GetNativeEngine();
        if (engine && !AudioEngine::IsHeadless()) {
            ma_engine_listener_set_velocity(engine, 0, velocity.x, velocity.y, velocity.z);
        }
    }

    glm::vec3 AudioListener::GetVelocity() {
        return s_Velocity;
    }

    void AudioListener::SetMasterVolume(f32 volume) {
        AudioEngine::SetMasterVolume(volume);
    }

    f32 AudioListener::GetMasterVolume() {
        return AudioEngine::GetMasterVolume();
    }

}
