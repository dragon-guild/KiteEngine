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
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>

#include <cstdint>

namespace Kite {

    inline constexpr uint32_t kMaxUIMaterialTextures = 16u;
    inline constexpr uint32_t kMaxUIMaterialParamBytes = 256u;

    /// Returns true if a UI MaterialGraph uses Time, non-zero Panner/Rotator,
    /// or CustomHLSL referencing g_KiteGraphTime / KITE_TIME.
    KITE_API bool IsUIMaterialTimeVarying(const MaterialGraphDocument& document);
    KITE_API bool IsUIMaterialTimeVaryingFromIR(const MaterialGraphIR& ir);

    /// Validates that `document` is a valid Domain="UI" MaterialGraph.
    KITE_API bool ValidateUIMaterialGraph(const MaterialGraphDocument& document,
                                          MaterialGraphDiagnostic* outError = nullptr,
                                          const MaterialNodeRegistry& definitions = MaterialNodeRegistry::Builtins());

} // namespace Kite
