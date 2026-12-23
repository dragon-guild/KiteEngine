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
