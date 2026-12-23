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
#include <Kite/MaterialGraphHLSL.hpp>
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

struct M49AuditStage {
    const char* EntryPoint = nullptr;
    RHI::RHIShaderStage Stage = RHI::RHIShaderStage::Compute;
    const char* ShaderModel = "6_0";
    std::vector<RHI::RHIShaderMacro> Macros{};
};

struct M49AuditGroup {
    const char* Filename = nullptr;
    std::vector<M49AuditStage> Stages{};
};

struct ScopedTerrainAuditCompiler {
    bool DidInit = false;
    std::filesystem::path PreviousRoot;
    std::string PreviousPrewarmDir;
    bool PreviousAllowDXC = true;
    bool PreviousWritePrewarm = false;

    explicit ScopedTerrainAuditCompiler(const std::filesystem::path& shaderDir) {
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

    ~ScopedTerrainAuditCompiler() {
        auto& compiler = RHI::RHIShaderCompiler::Get();
        compiler.SetAllowDXCFallback(PreviousAllowDXC);
        compiler.SetWritePrewarmOnCompile(PreviousWritePrewarm);
        compiler.SetPrewarmDirectory(PreviousPrewarmDir);
        if (DidInit && compiler.IsInitialized()) {
            compiler.Shutdown();
        }
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(PreviousRoot);
    }
};

} // namespace

bool ShaderPrewarmer::AuditM49TerrainShaders(const std::filesystem::path& shaderDirectory,
                                             std::vector<M37ShaderAuditIssue>& outIssues,
                                             const std::unordered_set<std::string>* prewarmedVirtualPaths) {
    outIssues.clear();
    if (shaderDirectory.empty() || !std::filesystem::is_directory(shaderDirectory)) {
        outIssues.push_back(M37ShaderAuditIssue{
            "Engine/Resources/Shaders",
            "",
            "missing_shader",
            "Shader directory for M49 GPU Terrain prewarm audit is missing: " + PathToUtf8(shaderDirectory),
            0u
        });
        return false;
    }

    const std::vector<M49AuditGroup> auditGroups = {
        {
            "TerrainHeightfieldVis.hlsl",
            {
                { "VSMain", RHI::RHIShaderStage::Vertex, "6_0", {} },
                { "PSMainVis", RHI::RHIShaderStage::Fragment, "6_0", {} },
                { "PSMainForward", RHI::RHIShaderStage::Fragment, "6_0", {} },
                { "CSTerrainMaterialEval", RHI::RHIShaderStage::Compute, "6_0", {} }
            }
        },
        {
            "TerrainShadowDepth.hlsl",
            {
                { "CSRenderTerrainVSMShadows", RHI::RHIShaderStage::Compute, "6_0", {} },
                { "CSBuildTerrainRTProxy", RHI::RHIShaderStage::Compute, "6_0", {} }
            }
        },
        {
            "TerrainDeformCS.hlsl",
            {
                { "CSDeformTerrainGrid", RHI::RHIShaderStage::Compute, "6_0", {} }
            }
        }
    };

    static std::mutex s_TerrainAuditMutex;
    std::lock_guard<std::mutex> lock(s_TerrainAuditMutex);
    ScopedTerrainAuditCompiler scope(shaderDirectory);

    auto& compiler = RHI::RHIShaderCompiler::Get();
    if (!compiler.IsInitialized()) {
        outIssues.push_back(M37ShaderAuditIssue{
            "RHIShaderCompiler",
            "",
            "prewarm_compile_failed",
            "Failed to initialize DXC RHIShaderCompiler for M49 GPU Terrain audit",
            0u
        });
        return false;
    }

    auto& library = RHI::RHIShaderLibrary::Get();
    constexpr std::array<RHI::RHIShaderFormat, 2> kFormats = {
        RHI::RHIShaderFormat::DXIL,
        RHI::RHIShaderFormat::SPIRV
    };

    for (const auto& group : auditGroups) {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!library.LoadShader(group.Filename, loaded, &loadErr)) {
            outIssues.push_back(M37ShaderAuditIssue{
                group.Filename,
                "",
                "missing_shader",
                "Missing M49 GPU Terrain shader '" + std::string(group.Filename) + "'" +
                    (loadErr.empty() ? std::string{} : (": " + loadErr)),
                0u
            });
            continue;
        }

        for (const auto& stage : group.Stages) {
            for (const RHI::RHIShaderFormat fmt : kFormats) {
                RHI::RHIShaderCompileDesc desc;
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

                const char* backendTag = (fmt == RHI::RHIShaderFormat::SPIRV) ? "vulkan" : "dx12";
                const RHI::RHIShaderCompileResult compRes = compiler.Compile(desc);
                if (!compRes.Success || !compRes.Bytecode.IsValid()) {
                    outIssues.push_back(M37ShaderAuditIssue{
                        group.Filename,
                        stage.EntryPoint,
                        "prewarm_compile_failed",
                        "Failed to compile M49 GPU Terrain shader " + std::string(group.Filename) + ":" +
                            stage.EntryPoint + " (" + backendTag + " SM " + stage.ShaderModel + "): " +
                            compRes.ErrorMessage,
                        0u
                    });
                    continue;
                }

                if (fmt == RHI::RHIShaderFormat::DXIL) {
                    const uint32_t dwords = EstimateD3D12RootSignatureDwords(compRes.Reflection);
                    if (dwords > 64u) {
                        outIssues.push_back(M37ShaderAuditIssue{
                            group.Filename,
                            stage.EntryPoint,
                            "root_signature_overflow",
                            "M49 GPU Terrain shader " + std::string(group.Filename) + ":" + stage.EntryPoint +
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
                            "M49 GPU Terrain shader " + std::string(group.Filename) + ":" + stage.EntryPoint +
                                " (" + backendTag + ") missing prewarm artifact '" + virtPath + "'",
                            0u
                        });
                    }
                }
            }
        }
    }

    return outIssues.empty();
}

bool ShaderPrewarmer::AuditM54HardeningShaders(const std::filesystem::path& shaderDirectory,
                                               std::vector<M37ShaderAuditIssue>& outIssues,
                                               const std::unordered_set<std::string>* prewarmedVirtualPaths) {
    outIssues.clear();
    if (shaderDirectory.empty() || !std::filesystem::is_directory(shaderDirectory)) {
        outIssues.push_back(M37ShaderAuditIssue{
            "Engine/Resources/Shaders",
            "",
            "missing_shader",
            "Shader directory for M54 hardening audit is missing: " + PathToUtf8(shaderDirectory),
            0u
        });
        return false;
    }

    static std::mutex s_M54AuditMutex;
    std::lock_guard<std::mutex> lock(s_M54AuditMutex);
    ScopedTerrainAuditCompiler scope(shaderDirectory);

    auto& compiler = RHI::RHIShaderCompiler::Get();
    if (!compiler.IsInitialized()) {
        outIssues.push_back(M37ShaderAuditIssue{
            "RHIShaderCompiler",
            "",
            "prewarm_compile_failed",
            "Failed to initialize DXC RHIShaderCompiler for M54 hardening shader audit",
            0u
        });
        return false;
    }

    auto& library = RHI::RHIShaderLibrary::Get();
    constexpr std::array<RHI::RHIShaderFormat, 2> kFormats = {
        RHI::RHIShaderFormat::DXIL,
        RHI::RHIShaderFormat::SPIRV
    };

    auto checkPrewarmAndRootSig = [&](const std::string& label,
                                      const std::string& entryPoint,
                                      RHI::RHIShaderFormat fmt,
                                      const RHI::RHIShaderCompileDesc& desc,
                                      const RHI::RHIShaderCompileResult& compRes) {
        const char* backendTag = (fmt == RHI::RHIShaderFormat::SPIRV) ? "vulkan" : "dx12";
        if (fmt == RHI::RHIShaderFormat::DXIL) {
            const uint32_t dwords = EstimateD3D12RootSignatureDwords(compRes.Reflection);
            if (dwords > 64u) {
                outIssues.push_back(M37ShaderAuditIssue{
                    label,
                    entryPoint,
                    "root_signature_overflow",
                    "M54 shader " + label + ":" + entryPoint +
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
                    label,
                    entryPoint,
                    "prewarm_artifact_missing",
                    "M54 shader " + label + ":" + entryPoint +
                        " (" + backendTag + ") missing prewarm artifact '" + virtPath + "'",
                    0u
                });
            }
        }
    };

    // 1. Audit TerrainRVTBake.hlsl compute shader across DXIL and SPIR-V.
    {
        RHI::LoadedShaderSource loaded;
        std::string loadErr;
        if (!library.LoadShader("TerrainRVTBake.hlsl", loaded, &loadErr)) {
            outIssues.push_back(M37ShaderAuditIssue{
                "TerrainRVTBake.hlsl",
                "CSTerrainRVTBake",
                "missing_shader",
                "Missing M54 Terrain RVT bake shader 'TerrainRVTBake.hlsl'" +
                    (loadErr.empty() ? std::string{} : (": " + loadErr)),
                0u
            });
        } else {
            for (const RHI::RHIShaderFormat fmt : kFormats) {
                RHI::RHIShaderCompileDesc desc;
                desc.Source = loaded.Source;
                desc.SourcePath = "TerrainRVTBake.hlsl";
                desc.EntryPoint = "CSTerrainRVTBake";
                desc.Stage = RHI::RHIShaderStage::Compute;
                desc.Format = fmt;
                desc.ShaderModel = "6_0";
                desc.HLSLVersion = "2021";
                desc.Optimization = true;
                desc.EnableVulkanDXLayout = true;
                desc.IncludeDirs = loaded.IncludeDirs;

                const char* backendTag = (fmt == RHI::RHIShaderFormat::SPIRV) ? "vulkan" : "dx12";
                const RHI::RHIShaderCompileResult compRes = compiler.Compile(desc);
                if (!compRes.Success || !compRes.Bytecode.IsValid()) {
                    outIssues.push_back(M37ShaderAuditIssue{
                        "TerrainRVTBake.hlsl",
                        "CSTerrainRVTBake",
                        "prewarm_compile_failed",
                        "Failed to compile M54 TerrainRVTBake.hlsl:CSTerrainRVTBake (" +
                            std::string(backendTag) + "): " + compRes.ErrorMessage,
                        0u
                    });
                    continue;
                }
                checkPrewarmAndRootSig("TerrainRVTBake.hlsl", "CSTerrainRVTBake", fmt, desc, compRes);
            }
        }
    }

    // 2. Audit builtin M_TerrainSplat graph (space9 Texture2DArray bindless + instanced + RVT fast path).
    if (const MaterialGraphDocument* terrainDoc = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kTerrainSplat)) {
        for (const RHI::RHIShaderFormat fmt : kFormats) {
            const RHI::RHIType backendType = (fmt == RHI::RHIShaderFormat::SPIRV)
                ? RHI::RHIType::Vulkan : RHI::RHIType::Direct3D12;
            const char* backendTag = (fmt == RHI::RHIShaderFormat::SPIRV) ? "vulkan" : "dx12";
            MaterialGraphDiagnostic diag;
            std::vector<RHI::RHIShaderCompileDesc> descs;
            if (!MaterialGraphProgram::EnumerateCompileDescs(
                    *terrainDoc, fmt, descs, &diag,
                    MaterialNodeRegistry::Builtins(), MaterialHLSLRegistry::Builtins(), backendType) ||
                descs.empty()) {
                outIssues.push_back(M37ShaderAuditIssue{
                    BuiltinMasterMaterials::kTerrainSplat,
                    "",
                    "prewarm_compile_failed",
                    "Failed enumerating M54 M_TerrainSplat stages (" + std::string(backendTag) + "): " +
                        diag.Code + ": " + diag.Message,
                    0u
                });
                continue;
            }
            for (const RHI::RHIShaderCompileDesc& desc : descs) {
                const RHI::RHIShaderCompileResult compRes = compiler.Compile(desc);
                if (!compRes.Success || !compRes.Bytecode.IsValid()) {
                    outIssues.push_back(M37ShaderAuditIssue{
                        BuiltinMasterMaterials::kTerrainSplat,
                        desc.EntryPoint,
                        "prewarm_compile_failed",
                        "Failed compiling M54 M_TerrainSplat:" + desc.EntryPoint +
                            " (" + backendTag + "): " + compRes.ErrorMessage,
                        0u
                    });
                    continue;
                }
                checkPrewarmAndRootSig(BuiltinMasterMaterials::kTerrainSplat, desc.EntryPoint, fmt, desc, compRes);
            }
        }
    } else {
        outIssues.push_back(M37ShaderAuditIssue{
            BuiltinMasterMaterials::kTerrainSplat,
            "",
            "missing_shader",
            "Missing built-in M_TerrainSplat graph for M54 hardening audit",
            0u
        });
    }

    return outIssues.empty();
}

} // namespace Kite
