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

#include <Kite/CookGraph.hpp>
#include <Kite/Project.hpp>
#include <Kite/Types.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite {

    enum class LintExitCode : int {
        Pass = 0,
        LintFailed = 1,
        CliOrProjectError = 2,
        InternalIOError = 3
    };

    struct AssetLintOptions {
        std::string ProfileName;
        bool WarningsAsErrors = false;
        bool ValidateTextures = true;
        bool ValidateNaniteGeometry = true;
        bool ValidateLightingAndColorAssets = true;
        bool ValidateM37ShaderPrewarm = true;
        std::filesystem::path ShaderDirectory;
        uint32_t NaniteStreamingWarningTriangleThreshold = 50000u;
        uint64_t TextureStreamingPoolBudgetBytes = 256ull * 1024ull * 1024ull;
        uint64_t DDGICascadeAtlasBudgetBytes = 64ull * 1024ull * 1024ull;
        size_t MaxMaterialPermutationsPerMaterial = 64u;
        size_t MaxProjectMaterialPermutations = 841u;
        std::unordered_set<std::string> PrewarmedShaderVirtualPaths;
        CookGraphBuildOptions GraphOptions;
    };

    struct AssetLintReport {
        int SchemaVersion = 1;
        std::string ProjectPath;
        std::string ProfileName;
        bool WarningsAsErrors = false;
        size_t ErrorCount = 0;
        size_t WarningCount = 0;
        size_t ReachableAssetCount = 0;
        size_t ExcludedEditorOnlyAssetCount = 0;
        size_t PrunedEditorOnlyEntityCount = 0;
        std::vector<CookGraphDiagnostic> Diagnostics;
        LintExitCode ExitCode = LintExitCode::Pass;

        bool Passed() const { return ExitCode == LintExitCode::Pass; }
        std::string FormatText() const;
        std::string FormatJsonV1() const;
    };

    struct WorldBuild;
    class AssetLinter {
    public:
        static void ValidateWorldBuild(const WorldBuild& build, std::vector<CookGraphDiagnostic>& diagnostics,
                                       bool requireProxies);
        static void ValidateReflectedPodSchemas(std::vector<CookGraphDiagnostic>& diagnostics);
        static bool ResolveProfile(const ProjectConfig& config,
                                   std::string_view requestedName,
                                   ProjectCookProfileConfig& outProfile,
                                   std::string& outResolvedName);

        static AssetLintReport LintSnapshot(const CookSnapshot& snapshot,
                                            const CookGraph& graph,
                                            const AssetLintOptions& options = {});

        static AssetLintReport LintProject(const std::filesystem::path& projectPath,
                                           const AssetLintOptions& options = {},
                                           CookSnapshot* outSnapshot = nullptr,
                                           CookGraph* outGraph = nullptr);

        static bool RunExportPreflight(const std::filesystem::path& projectPath,
                                       const AssetLintOptions& options,
                                       std::string& outError,
                                       AssetLintReport* outReport = nullptr);
    };

    namespace Detail {
        std::unordered_map<std::string, uint32_t> InferMaterialUsageMasksFromCookGraph(
            const CookSnapshot& snapshot,
            const CookGraph& graph);
    }

} // namespace Kite
