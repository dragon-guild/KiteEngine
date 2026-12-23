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

class LookAtOrbitScript : public Kite::ScriptableEntity {
public:
    glm::vec3 Center{ 0.0f, 1.65f, -4.5f };
    float Radius = 2.6f;
    float AngularSpeed = 0.85f;
    float BobAmplitude = 0.35f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;

private:
    float m_Angle = 0.0f;
};
