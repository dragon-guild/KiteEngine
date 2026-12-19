#include <Kite/MaterialUsageEditorService.hpp>
#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphSession.hpp>
#include <Kite/MaterialInstance.hpp>

namespace Kite {

    bool MaterialUsageEditorService::EnsureUsageOnDocument(MaterialGraphDocument& doc,
                                                           MaterialUsageFlag requiredFlag,
                                                           bool* outDirtied,
                                                           std::string* outError) {
        if (outDirtied) *outDirtied = false;
        if (outError) outError->clear();
        if (doc.Domain != "Surface") {
            return true;
        }
        bool modified = false;
        if (!EnsureMaterialUsageFlag(doc, requiredFlag, &modified)) {
            if (outError) *outError = "Unsupported MaterialUsageFlag";
            return false;
        }
        if (outDirtied) *outDirtied = modified;
        return true;
    }

    bool MaterialUsageEditorService::EnsureUsageOnAssign(const std::filesystem::path& materialAssetPath,
                                                         MaterialUsageFlag requiredFlag,
                                                         bool* outAssetDirtied,
                                                         bool persistToDisk,
                                                         std::string* outError) {
        if (outAssetDirtied) *outAssetDirtied = false;
        if (outError) outError->clear();
        if (materialAssetPath.empty()) return false;

        std::filesystem::path targetPath = FileSystem::ResolveAssetPath(materialAssetPath);
        const MaterialAssetFormat fmt = MaterialGraphSession::InspectMaterialAssetFile(targetPath);
        if (fmt == MaterialAssetFormat::Instance) {
            ResolvedMaterialInstance resolvedInst{};
            MaterialGraphDiagnostic diag{};
            if (!MaterialInstanceResolver::ResolveFromPath(targetPath, resolvedInst, &diag)) {
                if (outError) *outError = diag.Code + ": " + diag.Message;
                return false;
            }
            if (resolvedInst.RootMasterPath.empty() || BuiltinMasterMaterials::IsBuiltinPath(resolvedInst.RootMasterPath)) {
                return true;
            }
            targetPath = FileSystem::ResolveAssetPath(resolvedInst.RootMasterPath);
            if (MaterialGraphSession::InspectMaterialAssetFile(targetPath) != MaterialAssetFormat::Graph) {
                return true;
            }
        } else if (fmt != MaterialAssetFormat::Graph) {
            return true;
        }

        MaterialGraphDocument doc{};
        MaterialGraphDiagnostic diag{};
        if (!MaterialGraph::Load(targetPath, doc, &diag)) {
            if (outError) *outError = diag.Code + ": " + diag.Message;
            return false;
        }
        // Only auto-flag explicit-usage materials or newly flagged assignments when modified.
        bool modified = false;
        if (!EnsureUsageOnDocument(doc, requiredFlag, &modified, outError)) {
            return false;
        }
        if (modified && persistToDisk) {
            if (!MaterialGraph::Save(targetPath, doc, &diag)) {
                if (outError) *outError = diag.Code + ": " + diag.Message;
                return false;
            }
        }
        if (outAssetDirtied) *outAssetDirtied = modified;
        return true;
    }

} // namespace Kite
