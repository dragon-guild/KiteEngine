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

#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ParticleEffectSerializer.hpp>
#include <Kite/VFXSchemaTypes.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Kite {

    struct VFXResolvedParameter {
        std::string ParamId;
        VFXValueType Type = VFXValueType::Float;
        VFXTypedValue Value;
        bool IsOverridden = false;

        bool operator==(const VFXResolvedParameter&) const = default;
    };

    struct VFXResolvedBlackboard {
        std::vector<VFXResolvedParameter> Entries;

        const VFXResolvedParameter* Find(std::string_view paramId) const;
        bool GetValue(std::string_view paramId, VFXTypedValue& outValue) const;
        bool operator==(const VFXResolvedBlackboard&) const = default;
    };

    class VFXBlackboard {
    public:
        static VFXValueType ExpectedValueType(VFXBindableTarget target);

        static void Resolve(const ParticleEffectDefinition& authoredDef,
                            const VFXParameterOverrides& overrides,
                            VFXResolvedBlackboard& outResolved,
                            std::vector<VFXDiagnostic>* outDiagnostics = nullptr);

        static void ApplyToDefinition(const ParticleEffectDefinition& authoredDef,
                                      const VFXResolvedBlackboard& resolved,
                                      ParticleEffectDefinition& outEffectiveDef);
    };

} // namespace Kite
