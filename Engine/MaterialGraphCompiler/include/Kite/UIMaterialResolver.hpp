#pragma once

#include <Kite/CanvasMaterial.hpp>
#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>

#include <string>
#include <string_view>

namespace Kite {

    /// Internal helpers implemented in MaterialGraphProgram_UI.cpp for Domain="UI".
    namespace MaterialGraphProgramUI {
        bool Prepare(const MaterialGraphDocument& document,
                     RHI::RHIShaderFormat format,
                     CompiledMaterialGraphProgram& candidate,
                     MaterialGraphDiagnostic* error,
                     const MaterialNodeRegistry& definitions,
                     const MaterialHLSLRegistry& lowerings,
                     MaterialGraphCompilerBackend compiler,
                     RHI::RHIType backend);

        void AppendCompileDescs(const CompiledMaterialGraphProgram& candidate,
                                std::vector<RHI::RHIShaderCompileDesc>& outDescs);

        bool CompilePrepared(const MaterialGraphDocument& document,
                             CompiledMaterialGraphProgram& candidate,
                             MaterialGraphDiagnostic* error);

        bool Finalize(CompiledMaterialGraphProgram& candidate,
                      MaterialGraphDiagnostic* error);
    } // namespace MaterialGraphProgramUI

    /// Bridges Domain="UI" MaterialGraphs and MaterialInstances into CanvasMaterialResolver.
    class UIMaterialResolver {
    public:
        KITE_API static void RegisterDefaultResolver();
        KITE_API static void SetPublishedMaterialGraph(std::string_view materialPath,
                                                       MaterialGraphDocument document);
        KITE_API static void ClearPublishedMaterialGraph(std::string_view materialPath);
        KITE_API static void ClearAllCaches();
    };

} // namespace Kite
