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
