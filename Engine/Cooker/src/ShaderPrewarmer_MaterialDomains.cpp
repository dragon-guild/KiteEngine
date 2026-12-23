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

#include <Kite/ShaderPrewarmer.hpp>
#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/Path.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>

#include <array>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace Kite {
namespace {

struct DomainAuditStage {
    const char* EntryPoint = nullptr;
    RHI::RHIShaderStage Stage = RHI::RHIShaderStage::Compute;
    const char* ShaderModel = "6_0";
    std::vector<RHI::RHIShaderMacro> Macros{};
};

struct DomainAuditGroup {
    const char* Filename = nullptr;
    std::vector<DomainAuditStage> Stages{};
};

struct ScopedMaterialDomainAuditCompiler {
    bool DidInit = false;
    std::filesystem::path PreviousRoot;
    std::string PreviousPrewarmDir;
    bool PreviousAllowDXC = true;
    bool PreviousWritePrewarm = false;

    explicit ScopedMaterialDomainAuditCompiler(const std::filesystem::path& shaderDir) {
        auto& library = RHI::RHIShaderLibrary::Get();
        PreviousRoot = library.GetShaderRootDirectory();
        library.SetShaderRootDirectory(shaderDir);

        auto& compiler = RHI::RHIShaderCompiler::Get();
        PreviousAllowDXC = compiler.IsDXCFallbackAllowed();
        PreviousWritePrewarm = compiler.IsWritePrewarmOnCompile();
        PreviousPrewarmDir = compiler.GetPrewarmDirectory();

        compiler.SetAllowDXCFallback(true);
        compiler.SetWritePrewarmOnCompile(false);
        compiler.SetPrewarmDirectory("");
        if (!compiler.IsInitialized()) {
            DidInit = compiler.Init();
        }
    }

    ~ScopedMaterialDomainAuditCompiler() {
        auto& compiler = RHI::RHIShaderCompiler::Get();
        compiler.SetAllowDXCFallback(PreviousAllowDXC);
        compiler.SetWritePrewarmOnCompile(PreviousWritePrewarm);
        compiler.SetPrewarmDirectory(PreviousPrewarmDir);
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(PreviousRoot);
        if (DidInit && compiler.IsInitialized()) {
            compiler.Shutdown();
        }
    }
};

} // namespace

bool ShaderPrewarmer::AuditM53MaterialShaders(const std::filesystem::path& shaderDirectory,
                                              std::vector<M37ShaderAuditIssue>& outIssues,
                                              const std::unordered_set<std::string>* prewarmedVirtualPaths) {
    outIssues.clear();
    if (shaderDirectory.empty() || !std::filesystem::is_directory(shaderDirectory)) {
        outIssues.push_back(M37ShaderAuditIssue{
            "Engine/Resources/Shaders",
            "",
            "missing_shader",
            "Shader directory for M53 material domain audit is missing: " + PathToUtf8(shaderDirectory),
            0u
        });
        return false;
    }

    static std::mutex s_AuditMutex;
    std::lock_guard<std::mutex> lock(s_AuditMutex);
    ScopedMaterialDomainAuditCompiler scope(shaderDirectory);

    auto& compiler = RHI::RHIShaderCompiler::Get();
    if (!compiler.IsInitialized()) {
        outIssues.push_back(M37ShaderAuditIssue{
            "RHIShaderCompiler",
            "",
            "prewarm_compile_failed",
            "Failed to initialize DXC RHIShaderCompiler for M53 material domain audit",
            0u
        });
        return false;
    }

    auto& library = RHI::RHIShaderLibrary::Get();
    constexpr std::array<RHI::RHIShaderFormat, 2> kFormats = {
        RHI::RHIShaderFormat::DXIL,
        RHI::RHIShaderFormat::SPIRV
    };

    const std::vector<DomainAuditGroup> groups = {
        { "CustomDepthPass.hlsl", {
            { "VSMain", RHI::RHIShaderStage::Vertex, "6_0", {} },
            { "VSMainSkinned", RHI::RHIShaderStage::Vertex, "6_0", {} },
            { "PSMain", RHI::RHIShaderStage::Fragment, "6_0", {} }
        }},
        { "ForwardMaterialDebug.hlsl", {
            { "VSMain", RHI::RHIShaderStage::Vertex, "6_0", {} },
            { "PSMain", RHI::RHIShaderStage::Fragment, "6_0", {} },
            { "PSQuadOverdrawMain", RHI::RHIShaderStage::Fragment, "6_0", {} }
        }},
        { "MaterialDebugView.hlsl", {
            { "CSMain", RHI::RHIShaderStage::Compute, "6_0", {} },
            { "CSClearQuadOverdraw", RHI::RHIShaderStage::Compute, "6_0", { { "KITE_MAT_DEBUG_CLEAR_QUAD", "1" } } }
        }},
        { "DecalEmissiveComposite.hlsl", {
            { "VSMain", RHI::RHIShaderStage::Vertex, "6_0", {} },
            { "PSMain", RHI::RHIShaderStage::Fragment, "6_0", {} }
        }},
        { "SeparateTranslucencyComposite.hlsl", {
            { "VSMain", RHI::RHIShaderStage::Vertex, "6_0", {} },
            { "PSMain", RHI::RHIShaderStage::Fragment, "6_0", {} }
        }},
        { "LocalFogClearCounters.hlsl", {
            { "CSClear", RHI::RHIShaderStage::Compute, "6_0", {} }
        }}
    };

    for (const auto& group : groups) {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!library.LoadShader(group.Filename, loaded, &loadErr)) {
            outIssues.push_back(M37ShaderAuditIssue{
                group.Filename,
                "",
                "missing_shader",
                std::string("Missing M53 domain/debug shader '") + group.Filename + "'" +
                    (loadErr.empty() ? std::string{} : (": " + loadErr)),
                0u
            });
            continue;
        }
        for (const auto& stage : group.Stages) {
            for (const auto fmt : kFormats) {
                RHI::RHIShaderCompileDesc desc{};
                desc.Source = loaded.Source;
                desc.SourcePath = group.Filename;
                desc.EntryPoint = stage.EntryPoint;
                desc.Stage = stage.Stage;
                desc.Format = fmt;
                desc.ShaderModel = stage.ShaderModel;
                desc.HLSLVersion = "2021";
                desc.Optimization = true;
                desc.EnableVulkanDXLayout = true;
                desc.Macros = stage.Macros;
                desc.IncludeDirs = loaded.IncludeDirs;

                const auto res = compiler.Compile(desc);
                if (!res.Success || !res.Bytecode.IsValid()) {
                    const char* tag = (fmt == RHI::RHIShaderFormat::SPIRV) ? "SPIR-V" : "DXIL";
                    outIssues.push_back(M37ShaderAuditIssue{
                        group.Filename,
                        stage.EntryPoint,
                        "prewarm_compile_failed",
                        std::string("M53 shader ") + group.Filename + ":" + stage.EntryPoint +
                            " failed " + tag + " compile: " + res.ErrorMessage,
                        0u
                    });
                    continue;
                }
                if (fmt == RHI::RHIShaderFormat::DXIL) {
                    const uint32_t dwords = EstimateD3D12RootSignatureDwords(res.Reflection);
                    if (dwords > 64u) {
                        outIssues.push_back(M37ShaderAuditIssue{
                            group.Filename,
                            stage.EntryPoint,
                            "root_signature_overflow",
                            std::string("M53 shader ") + group.Filename + ":" + stage.EntryPoint +
                                " exceeds 64-DWORD D3D12 root signature ceiling (" +
                                std::to_string(dwords) + " DWORDs)",
                            dwords
                        });
                    }
                }
                if (prewarmedVirtualPaths != nullptr) {
                    const SHA256Digest contentKey = compiler.ComputeContentKey(desc);
                    const std::string virtPath = "shaders/compiled/" + contentKey.ToHex() + ".kiteshader";
                    if (prewarmedVirtualPaths->find(virtPath) == prewarmedVirtualPaths->end()) {
                        outIssues.push_back(M37ShaderAuditIssue{
                            group.Filename,
                            stage.EntryPoint,
                            "prewarm_artifact_missing",
                            std::string("M53 shader ") + group.Filename + ":" + stage.EntryPoint +
                                " missing prewarm artifact '" + virtPath + "'",
                            0u
                        });
                    }
                }
            }
        }
    }

    // Verify graph-template domain shaders exist on disk.
    constexpr std::array<const char*, 4> kDomainTemplates = {
        "MaterialPostProcess.hlsl",
        "MaterialDeferredDecal.hlsl",
        "MaterialLightFunction.hlsl",
        "MaterialUI.hlsl"
    };
    for (const char* tmpl : kDomainTemplates) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(shaderDirectory / tmpl, ec)) {
            outIssues.push_back(M37ShaderAuditIssue{
                tmpl,
                "",
                "missing_shader",
                std::string("Missing M53 material domain shader template '") + tmpl + "'",
                0u
            });
        }
    }

    // Verify all 5 new M53 builtin masters + M_TerrainSplat enumerate cleanly for DXIL & SPIR-V.
    const std::array<const char*, 6> kMasters = {
        BuiltinMasterMaterials::kSkin,
        BuiltinMasterMaterials::kEye,
        BuiltinMasterMaterials::kHair,
        BuiltinMasterMaterials::kSingleLayerWater,
        BuiltinMasterMaterials::kThinGlass,
        BuiltinMasterMaterials::kTerrainSplat
    };
    for (const char* path : kMasters) {
        const auto* doc = BuiltinMasterMaterials::FindBuiltin(path);
        if (!doc) {
            outIssues.push_back(M37ShaderAuditIssue{
                path, "", "missing_shader",
                std::string("Missing builtin master material '") + path + "'", 0u
            });
            continue;
        }
        std::vector<RHI::RHIShaderCompileDesc> dxil, spirv;
        MaterialGraphDiagnostic diag{};
        if (!MaterialGraphProgram::EnumerateCompileDescs(*doc, RHI::RHIShaderFormat::DXIL, dxil, &diag) ||
            dxil.empty() ||
            !MaterialGraphProgram::EnumerateCompileDescs(*doc, RHI::RHIShaderFormat::SPIRV, spirv, &diag) ||
            spirv.empty()) {
            outIssues.push_back(M37ShaderAuditIssue{
                path, "", "prewarm_compile_failed",
                std::string("EnumerateCompileDescs failed for builtin master '") + path + "': " + diag.Message, 0u
            });
        }
    }

    return outIssues.empty();
}

} // namespace Kite
