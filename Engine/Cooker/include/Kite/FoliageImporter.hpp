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
