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

#include <Kite/VolumeImporter.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/FileSystem.hpp>
#include <sstream>

namespace Kite {

VolumeImportResult VolumeImporter::Import(const VolumeImportRequest& request) {
    VolumeImportResult result{};
    if (request.Name.empty()) {
        result.ErrorMessage = "Volume import requires a non-empty --name";
        return result;
    }

    std::filesystem::path outVol = request.OutputPath;
    if (outVol.empty()) {
        if (request.ProjectPath.empty()) {
            result.ErrorMessage = "Volume import requires --output or --project";
            return result;
        }
        outVol = request.ProjectPath.parent_path() / "Content" / "vfx" / (request.Name + ".kitevol");
    }
    if (outVol.extension() != ".kitevol") {
        outVol.replace_extension(".kitevol");
    }

    if (!request.ProceduralFireSmoke) {
        result.ErrorMessage = "Only --procedural-fire-smoke volume generation is supported headlessly";
        return result;
    }

    const VFXVolumeSequence seq = VFXVolumeSequence::GenerateProceduralFireSmoke(
        request.GridDim, request.Frames, request.FPS, request.Format);

    std::string err;
    if (!seq.SaveToFile(outVol, &err)) {
        result.ErrorMessage = err;
        return result;
    }

    std::filesystem::path outAsset = outVol;
    outAsset.replace_extension(".kiteasset");

    const std::string fmtStr = (request.Format == VFXVolumeFormat::FP16) ? "FP16" : "R8";
    const auto st = FileSystem::StatFile(outVol);
    result.Stats = seq.ComputeStats(st.Exists ? st.Size : 0ull);

    std::ostringstream dsl;
    dsl << "VolumeSequence {\n"
        << "    schemaVersion: 1;\n"
        << "    name: " << AssetDSL::QuoteString(request.Name) << ";\n"
        << "    volumeFile: " << AssetDSL::QuoteString(outVol.filename().generic_string()) << ";\n"
        << "    format: " << AssetDSL::QuoteString(fmtStr) << ";\n"
        << "    gridDim: [" << seq.GridDimX << ", " << seq.GridDimY << ", " << seq.GridDimZ << "];\n"
        << "    brickDim: " << kVFXVolumeBrickDim << ";\n"
        << "    frameCount: " << seq.Frames.size() << ";\n"
        << "    activeBricksTotal: " << result.Stats.TotalActiveBricks << ";\n"
        << "    fps: " << seq.FPS << ";\n"
        << "    boundsMin: [" << seq.BoundsMin.x << ", " << seq.BoundsMin.y << ", " << seq.BoundsMin.z << "];\n"
        << "    boundsMax: [" << seq.BoundsMax.x << ", " << seq.BoundsMax.y << ", " << seq.BoundsMax.z << "];\n"
        << "}\n";

    if (!FileSystem::WriteTextFile(outAsset, dsl.str())) {
        result.ErrorMessage = "Failed to write sibling VolumeSequence .kiteasset: " + outAsset.string();
        return result;
    }

    result.Success = true;
    result.VolumeFilePath = outVol;
    result.AssetFilePath = outAsset;
    return result;
}

} // namespace Kite
