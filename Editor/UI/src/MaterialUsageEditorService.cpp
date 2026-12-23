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
