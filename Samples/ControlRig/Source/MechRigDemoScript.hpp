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

class MechRigDemoScript : public Kite::ScriptableEntity {
public:
    bool AutoDemo = true;
    bool TrackTargetMarker = true;
    float BodySwayAmplitude = 0.40f;
    float StepHeight = 0.65f;
    float RecoilKickCm = 35.0f;

    static void RegisterFields(Kite::ScriptFieldRegistry& reg);

    void OnCreate() override;
    void OnFixedUpdate(Kite::Timestep ts) override;

private:
    Kite::Entity FindEntityByTag(const char* tag) const;
    void TriggerRecoil();

    float m_Time = 0.0f;
    float m_RecoilOffsetCm = 0.0f;
    float m_RecoilTimer = 0.0f;
    bool m_PrevAutoDemo = true;
    bool m_PrevP = false;
    bool m_PrevR = false;
    bool m_PrevSpace = false;
};
