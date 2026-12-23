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

#include <Kite/MaterialGraphProgram.hpp>

#include <vector>

namespace Kite::MaterialGraphProgramVolume {

    KITE_API bool Prepare(const MaterialGraphDocument& document,
                          RHI::RHIShaderFormat format,
                          CompiledMaterialGraphProgram& candidate,
                          MaterialGraphDiagnostic* error,
                          const MaterialNodeRegistry& definitions,
                          const MaterialHLSLRegistry& lowerings,
                          MaterialGraphCompilerBackend compiler,
                          RHI::RHIType backend);

    KITE_API void AppendCompileDescs(const CompiledMaterialGraphProgram& candidate,
                                     std::vector<RHI::RHIShaderCompileDesc>& outDescs);

    KITE_API bool CompilePrepared(const MaterialGraphDocument& document,
                                  CompiledMaterialGraphProgram& candidate,
                                  MaterialGraphDiagnostic* error);

    KITE_API bool ValidateReflections(const MaterialGraphDocument& document,
                                      CompiledMaterialGraphProgram& candidate,
                                      const std::vector<RHI::RHIShaderReflection>& stageReflections,
                                      MaterialGraphDiagnostic* error);

    KITE_API bool Finalize(CompiledMaterialGraphProgram& candidate,
                           MaterialGraphDiagnostic* error);

} // namespace Kite::MaterialGraphProgramVolume
