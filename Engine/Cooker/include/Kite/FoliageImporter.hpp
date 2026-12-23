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

#include <Kite/AssetImportCommon.hpp>
#include <Kite/FoliageSpeciesAsset.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Kite {

    struct FoliageImportRequest {
        std::filesystem::path ProjectPath;         // Required path to .kiteproj
        std::string Name = "Island_Foliage";       // Base name for .kitefoliagecells container
        std::filesystem::path OutputRelativePath;  // Optional relative path (default: foliage/<Name>.kitefoliagecells)
        std::filesystem::path ScenePath;           // Optional target .kitescene
        bool CreateSceneIfMissing = false;
        bool ReplaceExistingEntity = false;
        std::string EntityTag = "Foliage Volume";
        bool AddWind = false;
        bool EnableStreaming = false;
        float CellSizeMeters = 64.0f;
        std::vector<FoliageSpeciesAsset> Species;

        bool RunLint = true;
        bool DryRun = false;
        std::filesystem::path EnginePluginRoot;
    };

    struct FoliageImportResult {
        bool Success = false;
        bool DryRun = false;
        std::string ErrorMessage;

        std::filesystem::path ProjectPath;
        std::filesystem::path AssetDirectory;
        std::string ResolvedName;

        std::filesystem::path DestinationPath;
        std::string DestinationVfs;
        std::filesystem::path ScenePath;
        std::vector<std::string> SpeciesVfsPaths;

        uint32_t SpeciesCount = 0;
        uint64_t SpawnedEntityUUID = 0;
        std::string SpawnedEntityTag;

        bool LintExecuted = false;
        bool LintPassed = true;
        size_t LintErrorCount = 0;
        size_t LintWarningCount = 0;
        AssetLintReport LintReport;

        std::string FormatText() const;
        std::string FormatJsonV1() const;
    };

    class FoliageImporter {
    public:
        static FoliageImportResult Import(const FoliageImportRequest& request);
    };

} // namespace Kite
