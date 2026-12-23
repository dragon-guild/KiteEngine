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

#include <Kite/UIMaterialResolver.hpp>
#include <Kite/CustomShaderInterface.hpp>
#include <Kite/MaterialSurfaceShader.hpp>
#include <Kite/MaterialUIDomain.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHISlangCompiler.hpp>

#include <algorithm>
#include <tuple>

namespace Kite::MaterialGraphProgramUI {
namespace {

    RHI::RHIShaderCompileDesc MakeUIDesc(const CompiledMaterialGraphProgram& candidate,
                                         const char* entry,
                                         RHI::RHIShaderStage stage) {
        RHI::RHIShaderCompileDesc desc;
        desc.Source = candidate.HLSL;
        desc.SourcePath = "mg_generated_ui.hlsl";
        desc.IncludeDirs = RHI::RHIShaderLibrary::Get().GetIncludeDirectories();
        desc.Format = candidate.Vertex.Format;
        desc.Stage = stage;
        desc.EntryPoint = entry;
        desc.ShaderModel = "6_0";
        desc.HLSLVersion = "2021";
        return desc;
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
        MaterialGraphDiagnostic uiDiag{};
        if (!ValidateUIMaterialGraph(document, &uiDiag, definitions)) {
            if (error) *error = uiDiag;
            return false;
        }
        if (!MaterialGraphHLSL::Lower(document, candidate.Graph, error, definitions, lowerings)) {
            return false;
        }

        candidate.Domain = "UI";
        candidate.HLSL = AssembleMaterialUIShader(candidate.Graph.Declarations, candidate.Graph.UIFunction);
        candidate.ParameterSchema = document.Parameters;
        candidate.SurfaceType = !candidate.Graph.SurfaceType.empty() ? candidate.Graph.SurfaceType : document.SurfaceType;
        candidate.BlendMode = candidate.Graph.BlendMode;
        candidate.Vertex.Format = candidate.Fragment.Format = format;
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
        candidate.ShaderKey = "MaterialUIShader:1:" + std::to_string(compilerIdentity.size()) + ":" + compilerIdentity +
                              ":" + std::to_string(static_cast<unsigned>(format)) + ":" +
                              candidate.BlendMode + ":" +
                              std::to_string(candidate.Graph.CompilerKey.size()) + ":" + candidate.Graph.CompilerKey + ":" +
                              candidate.HLSL;
        return true;
    }

    void AppendCompileDescs(const CompiledMaterialGraphProgram& candidate,
                            std::vector<RHI::RHIShaderCompileDesc>& outDescs) {
        outDescs.reserve(outDescs.size() + 2u);
        outDescs.push_back(MakeUIDesc(candidate, "VSMain", RHI::RHIShaderStage::Vertex));
        outDescs.push_back(MakeUIDesc(candidate, "PSMain", RHI::RHIShaderStage::Fragment));
    }

    bool CompilePrepared(const MaterialGraphDocument& document,
                         CompiledMaterialGraphProgram& candidate,
                         MaterialGraphDiagnostic* error) {
        auto& compiler = RHI::RHIShaderCompiler::Get();
        const bool slang = (candidate.Compiler == MaterialGraphCompilerBackend::Slang);
        auto compile = [&](const RHI::RHIShaderCompileDesc& desc) {
            return slang ? RHI::RHISlangCompiler::Get().Compile(desc) : compiler.Compile(desc);
        };
        const auto vsRes = compile(MakeUIDesc(candidate, "VSMain", RHI::RHIShaderStage::Vertex));
        if (!vsRes.Success || !vsRes.Bytecode.IsValid()) {
            if (error) {
                *error = { slang ? "MG_SLANG_VERTEX" : "MG_SHADER",
                           "UI VSMain compile failed for '" + document.Name + "': " + vsRes.ErrorMessage,
                           {}, 0, {}, "ShaderCompile:Vertex" };
            }
            return false;
        }
        const auto psRes = compile(MakeUIDesc(candidate, "PSMain", RHI::RHIShaderStage::Fragment));
        if (!psRes.Success || !psRes.Bytecode.IsValid()) {
            if (error) {
                *error = { slang ? "MG_SLANG_FRAGMENT" : "MG_SHADER",
                           "UI PSMain compile failed for '" + document.Name + "': " + psRes.ErrorMessage,
                           {}, 0, {}, "ShaderCompile:Fragment" };
            }
            return false;
        }
        candidate.Vertex = vsRes.Bytecode;
        candidate.Fragment = psRes.Bytecode;
        candidate.Reflection = RHI::RHIShaderReflection::Merge({ vsRes.Reflection, psRes.Reflection });
        return true;
    }

    bool Finalize(CompiledMaterialGraphProgram& candidate,
                  MaterialGraphDiagnostic* error) {
        auto sortReflection = [](RHI::RHIShaderReflection& refl) {
            std::sort(refl.Resources.begin(), refl.Resources.end(), [](const auto& a, const auto& b) {
                return std::tie(a.Space, a.Type, a.BindPoint, a.Name) < std::tie(b.Space, b.Type, b.BindPoint, b.Name);
            });
            std::sort(refl.ConstantBuffers.begin(), refl.ConstantBuffers.end(), [](const auto& a, const auto& b) {
                return std::tie(a.Space, a.BindPoint, a.Name) < std::tie(b.Space, b.BindPoint, b.Name);
            });
        };
        sortReflection(candidate.Reflection);

        std::string collision;
        if (CustomShaderInterface::HasVulkanBindingCollision(candidate.Reflection, collision)) {
            if (error) *error = { "MG_LAYOUT", std::move(collision), {}, 0, {}, "Layout" };
            return false;
        }

        const auto autoLayout = candidate.Reflection.BuildPipelineLayoutDesc(0u);
        const uint32_t rootDwords = ComputeAutoPipelineLayoutRootDwords(autoLayout);
        if (rootDwords > 64u) {
            if (error) {
                *error = { "MG_LAYOUT", "UI MaterialGraph root signature exceeds 64 DWORD limit (" +
                    std::to_string(rootDwords) + ")", {}, 0, {}, "Layout" };
            }
            return false;
        }

        std::string key = "MaterialUILayout:1:" + candidate.BlendMode + ":";
        for (const auto& r : candidate.Reflection.Resources) {
            key += r.Name + "@" + std::to_string(r.Space) + ":" + std::to_string(r.BindPoint) + ";";
        }
        candidate.LayoutKey = std::move(key);
        candidate.DefaultProperties.clear();
        for (const auto& param : candidate.Graph.Parameters) {
            ShaderPropertyInstance prop{};
            prop.Desc.Name = param.Name;
            prop.Desc.Offset = 0u;
            prop.Desc.Size = static_cast<uint32_t>(param.Default.Components.size() * sizeof(float));
            if (!param.Default.Components.empty()) {
                prop.FloatVal = param.Default.Components[0];
                prop.Vec4Val.x = param.Default.Components[0];
            }
            if (param.Default.Components.size() > 1u) prop.Vec4Val.y = param.Default.Components[1];
            if (param.Default.Components.size() > 2u) prop.Vec4Val.z = param.Default.Components[2];
            if (param.Default.Components.size() > 3u) prop.Vec4Val.w = param.Default.Components[3];
            candidate.DefaultProperties.push_back(std::move(prop));
        }
        return true;
    }

} // namespace Kite::MaterialGraphProgramUI
