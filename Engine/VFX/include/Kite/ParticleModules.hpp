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

namespace Kite {
    enum class ParticleModule { Main, Emission, Shape, Size, Speed, Color, Alpha, Rotation,
                                Forces, Noise, Collision, SubEmitters, TextureSheet, Renderer };
    KITE_API const char* GetParticleModuleName(ParticleModule module);
    // Null for always-present Main and Renderer. Disabled modules retain their authored values.
    KITE_API bool* GetParticleModuleToggle(ParticleEmitterConfig& config, ParticleModule module);
    KITE_API void CopyParticleModule(ParticleEmitterConfig& target, const ParticleEmitterConfig& source,
                            ParticleModule module);
    KITE_API void ResetParticleModule(ParticleEmitterConfig& target, ParticleModule module);
}
