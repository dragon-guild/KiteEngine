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
#include <Kite/Types.hpp>
#include <glm/glm.hpp>

namespace Kite {

    class AudioListener {
    public:
        static void SetPosition(const glm::vec3& position);
        static glm::vec3 GetPosition();

        static void SetOrientation(const glm::vec3& forward, const glm::vec3& up);
        static glm::vec3 GetForward();
        static glm::vec3 GetUp();

        static void SetVelocity(const glm::vec3& velocity);
        static glm::vec3 GetVelocity();

        static void SetMasterVolume(f32 volume);
        static f32 GetMasterVolume();

    private:
        static glm::vec3 s_Position;
        static glm::vec3 s_Forward;
        static glm::vec3 s_Up;
        static glm::vec3 s_Velocity;
    };

}
