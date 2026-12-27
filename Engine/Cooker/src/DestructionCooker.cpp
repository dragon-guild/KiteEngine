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

#include <Kite/DestructionCooker.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/Path.hpp>

namespace Kite {

SHA256Digest DestructionCooker::ComputeDestructibleProductKey(std::string_view dslText,
                                                              const std::vector<uint8_t>& fracBinBytes,
                                                              const SHA256Digest& profileHash) {
    SHA256Hasher h;
    h.Update("KITE_DESTRUCTION_COOKER_V1");
    h.Update(dslText.data(), dslText.size());
    if (!fracBinBytes.empty()) {
        h.Update(fracBinBytes.data(), fracBinBytes.size());
    }
    h.Update(profileHash.Bytes.data(), profileHash.Bytes.size());
    return h.Finalize();
}

std::vector<std::string> DestructionCooker::CollectReferencedAssetPaths(const DestructibleMeshData& data) {
    // Sibling .fracbin sidecar is validated & packaged directly alongside the descriptor (like .meshbin/.animbin).
    std::vector<std::string> refs;
    if (!data.ExteriorMaterialPath.empty()) refs.push_back(data.ExteriorMaterialPath);
    if (!data.InteriorMaterialPath.empty()) refs.push_back(data.InteriorMaterialPath);
    if (!data.SourceMeshPath.empty()) refs.push_back(data.SourceMeshPath);
    return refs;
}

bool DestructionCooker::ValidateAndCookDestructible(const std::filesystem::path& assetPath,
                                                     std::string_view dslText,
                                                     std::vector<uint8_t>& outFracBinBytes,
                                                     std::string& outFracBinRelPath,
                                                     std::string& outError) {
    outFracBinBytes.clear();
    outFracBinRelPath.clear();

    DestructibleMeshData data{};
    if (!data.DeserializeAssetDSL(std::string(dslText), &outError)) {
        if (outError.empty()) outError = "Failed parsing DestructibleMesh DSL";
        return false;
    }
    if (data.FracBinPath.empty()) {
        outError = "DestructibleMesh missing FracBinPath";
        return false;
    }

    const std::filesystem::path fracPath = assetPath.parent_path() / PathFromUtf8(data.FracBinPath);
    outFracBinBytes = FileSystem::ReadBinaryFile(fracPath);
    if (outFracBinBytes.empty()) {
        outError = "Missing or unreadable .fracbin sidecar: " + PathToUtf8(fracPath);
        return false;
    }

    DestructibleMeshData loaded{};
    if (!loaded.DeserializeFracBinFromBytes(outFracBinBytes.data(), outFracBinBytes.size(), &outError)) {
        if (outError.empty()) outError = "Invalid .fracbin sidecar payload";
        return false;
    }
    if (!loaded.IsValid(&outError)) {
        return false;
    }
    for (const auto& c : loaded.Chunks) {
        if (c.HullVertexCount > kDestructibleMaxHullVertices) {
            outError = "Chunk convex hull exceeds max 24 vertices";
            return false;
        }
    }

    outFracBinRelPath = data.FracBinPath;
    return true;
}

} // namespace Kite
