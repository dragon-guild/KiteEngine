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

#include <Kite/VolumeMaterialCompiler.hpp>
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/MaterialSurfaceShader.hpp>
#include <Kite/MaterialVolumeDomain.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHISlangCompiler.hpp>

#include <algorithm>
#include <tuple>

namespace Kite::MaterialGraphProgramVolume {
namespace {

    RHI::RHIShaderCompileDesc MakeVolumeDesc(const CompiledMaterialGraphProgram& candidate) {
        RHI::RHIShaderCompileDesc desc;
        desc.Source = candidate.HLSL;
        desc.SourcePath = "mg_generated_volume_" + candidate.VisMaterialEvalLayoutHashHex + ".hlsl";
        desc.IncludeDirs = RHI::RHIShaderLibrary::Get().GetIncludeDirectories();
        desc.Format = candidate.VolumeCompute.Format;
        desc.Stage = RHI::RHIShaderStage::Compute;
        desc.EntryPoint = "CSMain";
        desc.ShaderModel = "6_0";
        desc.HLSLVersion = "2021";
        desc.Macros = { { "KITE_BINDLESS_CUBE_CAPACITY", "64" } };
        return desc;
    }

    void SortReflection(RHI::RHIShaderReflection& refl) {
        std::sort(refl.Resources.begin(), refl.Resources.end(), [](const auto& a, const auto& b) {
            return std::tie(a.Space, a.Type, a.BindPoint, a.Name) < std::tie(b.Space, b.Type, b.BindPoint, b.Name);
        });
        std::sort(refl.ConstantBuffers.begin(), refl.ConstantBuffers.end(), [](const auto& a, const auto& b) {
            return std::tie(a.Space, a.BindPoint, a.Name) < std::tie(b.Space, b.BindPoint, b.Name);
        });
    }

} // namespace

    bool Prepare(const MaterialGraphDocument& document,
                 RHI::RHIShaderFormat format,
                 CompiledMaterialGraphProgram& candidate,
                 MaterialGraphDiagnostic* error,
                 const MaterialNodeRegistry& definitions,
                 const MaterialHLSLRegistry& lowerings,
                 MaterialGraphCompilerBackend compiler,
                 RHI::RHIType backend) {
        (void)backend;
        MaterialGraphDiagnostic volDiag{};
        if (!ValidateVolumeMaterialGraph(document, &volDiag, definitions)) {
            if (error) *error = volDiag;
            return false;
        }
        candidate.Domain = "Volume";
        MaterialGraphBindlessEligibility elig{};
        if (!MaterialGraphHLSL::EvaluateBindlessComputeEligibility(document, elig, &volDiag, definitions, lowerings) ||
            !MaterialGraphHLSL::LowerBindlessCompute(document, candidate.Graph, &elig, &volDiag, definitions, lowerings)) {
            if (error) {
                *error = {
                    volDiag.Code.empty() ? "MG_VOLUME_LOWER" : volDiag.Code,
                    volDiag.Message.empty() ? elig.Reason : volDiag.Message,
                    document.Source, 0, {}, "Lowering"
                };
            }
            return false;
        }

        candidate.VolumeUsesTime = candidate.Graph.UsesTime;
        candidate.VisMaterialEvalEligibility = elig;
        candidate.VisMaterialEvalGraph = candidate.Graph;
        candidate.HLSL = AssembleMaterialVolumeShader(candidate.Graph.Declarations, candidate.Graph.VolumeFunction);
        candidate.VisMaterialEvalHLSL = candidate.HLSL;
        candidate.VisMaterialEvalLayoutHash = candidate.Graph.ComputeLayoutHash;
        candidate.VisMaterialEvalLayoutHashHex = candidate.Graph.ComputeLayoutHashHex;
        const uint32_t folded = static_cast<uint32_t>(
            (candidate.VisMaterialEvalLayoutHash & 0xFFFFFFFFull) ^
            (candidate.VisMaterialEvalLayoutHash >> 32u));
        candidate.VisMaterialEvalLayoutHash32 = (folded == 0u) ? 1u : folded;
        candidate.ParameterSchema = document.Parameters;
        candidate.SurfaceType = !candidate.Graph.SurfaceType.empty() ? candidate.Graph.SurfaceType : document.SurfaceType;
        candidate.BlendMode = candidate.Graph.BlendMode;
        candidate.VisMaterialEvalCS.Format = format;
        candidate.VolumeCompute.Format = format;
        candidate.Compiler = compiler;

        std::string compilerIdentity = "DXC:graph-contract-1";
        if (compiler == MaterialGraphCompilerBackend::Slang) {
            std::string unavailable;
            if (!RHI::RHISlangCompiler::Get().IsAvailable(&unavailable)) {
                if (error) *error = { "MG_COMPILER_UNAVAILABLE", unavailable, {}, 0, {}, "Compile" };
                return false;
            }
            compilerIdentity = RHI::RHISlangCompiler::Get().Identity();
        }
        candidate.ShaderKey = "MaterialVolumeShader:1:" + std::to_string(compilerIdentity.size()) + ":" + compilerIdentity +
                              ":" + std::to_string(static_cast<unsigned>(format)) + ":" +
                              candidate.VisMaterialEvalLayoutHashHex + ":" +
                              std::to_string(candidate.Graph.CompilerKey.size()) + ":" + candidate.Graph.CompilerKey + ":" +
                              candidate.HLSL;
        return true;
    }

    void AppendCompileDescs(const CompiledMaterialGraphProgram& candidate,
                            std::vector<RHI::RHIShaderCompileDesc>& outDescs) {
        outDescs.push_back(MakeVolumeDesc(candidate));
    }

    bool CompilePrepared(const MaterialGraphDocument& document,
                         CompiledMaterialGraphProgram& candidate,
                         MaterialGraphDiagnostic* error) {
        auto& compiler = RHI::RHIShaderCompiler::Get();
        const bool slang = (candidate.Compiler == MaterialGraphCompilerBackend::Slang);
        const auto desc = MakeVolumeDesc(candidate);
        auto cs = slang ? RHI::RHISlangCompiler::Get().Compile(desc) : compiler.Compile(desc);
        if (!cs.Success || !cs.Bytecode.IsValid()) {
            if (error) {
                *error = {
                    slang ? "MG_SLANG_COMPUTE" : "MG_DXC_COMPUTE",
                    "Volume compute compilation failed for '" + document.Name + "': " + cs.ErrorMessage,
                    document.Source, 0, {}, "ShaderCompile:Compute"
                };
            }
            return false;
        }
        candidate.VolumeCompute = std::move(cs.Bytecode);
        candidate.VisMaterialEvalCS = candidate.VolumeCompute;
        candidate.Reflection = std::move(cs.Reflection);
        candidate.VisMaterialEvalReflection = candidate.Reflection;
        return true;
    }

    bool ValidateReflections(const MaterialGraphDocument& document,
                             CompiledMaterialGraphProgram& candidate,
                             const std::vector<RHI::RHIShaderReflection>& stageReflections,
                             MaterialGraphDiagnostic* error) {
        if (stageReflections.size() != 1u) {
            if (error) {
                *error = {
                    "MG_REFL_COUNT",
                    "Expected 1 Volume MaterialGraph stage reflection for validation (got " +
                    std::to_string(stageReflections.size()) + ")",
                    document.Source, 0, {}, "Validate"
                };
            }
            return false;
        }
        candidate.Reflection = stageReflections[0];
        candidate.VisMaterialEvalReflection = stageReflections[0];
        return Finalize(candidate, error);
    }

    bool Finalize(CompiledMaterialGraphProgram& candidate,
                  MaterialGraphDiagnostic* error) {
        SortReflection(candidate.Reflection);
        SortReflection(candidate.VisMaterialEvalReflection);
        std::string collision;
        if (CustomShaderInterface::HasVulkanBindingCollision(candidate.Reflection, collision)) {
            if (error) *error = { "MG_LAYOUT", std::move(collision), {}, 0, {}, "Layout" };
            return false;
        }
        const auto autoLayout = candidate.Reflection.BuildPipelineLayoutDesc(9u);
        const uint32_t rootDwords = ComputeAutoPipelineLayoutRootDwords(autoLayout);
        if (rootDwords > 64u) {
            if (error) *error = { "MG_LAYOUT", "Volume MaterialGraph root signature exceeds 64 DWORD limit", {}, 0, {}, "Layout" };
            return false;
        }
        candidate.LayoutKey = "MaterialVolumeLayout:1:" + candidate.VisMaterialEvalLayoutHashHex;
        candidate.VisMaterialEvalLayoutKey = candidate.LayoutKey;
        return true;
    }

} // namespace Kite::MaterialGraphProgramVolume
