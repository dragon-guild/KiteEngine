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
#include <Kite/ParticleEmitter.hpp>

#include <cstdint>

namespace Kite {

    class Scene;

    struct WeatherPrecipitationRuntimeOutput {
        float EffectiveRainRate = 0.0f;
        float EffectiveSnowRate = 0.0f;
        float ShelterFactor = 0.0f;
        bool Active = false;
    };

    class KITE_API SceneWeatherBridge {
    public:
        // Built-in camera-attached GPU precipitation emitter presets (M39 FollowSceneWind + Depth Collision).
        static ParticleEmitterConfig CreateBuiltinRainEmitterConfig();
        static ParticleEmitterConfig CreateBuiltinSnowEmitterConfig();

        // Advances lightning decay, fires delayed thunder cues via AudioEngine, applies Ambience/shelter
        // mixer modulation, and computes effective precipitation emission scale.
        static WeatherPrecipitationRuntimeOutput OnUpdate(Scene& scene, float dt);
        static void OnRuntimeStop(Scene& scene);
    };

} // namespace Kite
