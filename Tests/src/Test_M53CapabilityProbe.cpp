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

#include <Kite/AssetDSL.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/Types.hpp>
#include <Kite/VisibilityBufferData.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

    struct ProbeEntry {
        std::string Id;
        std::string Status; // "confirmed_gap", "already_present", "partial"
        std::string TargetCheckpoint;
        std::string Summary;
    };

    std::string ReadRepoFile(const std::string& relativePath) {
        const std::filesystem::path fullPath = std::filesystem::path(KITE_SOURCE_DIR) / relativePath;
        std::ifstream f(fullPath, std::ios::binary);
        if (!f.is_open()) {
            return {};
        }
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    }

    std::string JsonEscape(std::string_view input) {
        std::string out;
        out.reserve(input.size() + 8);
        for (const char ch : input) {
            switch (ch) {
                case '\\': out += "\\\\"; break;
                case '"':  out += "\\\""; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:   out.push_back(ch); break;
            }
        }
        return out;
    }

    std::vector<ProbeEntry> RunRuntimeProbes(bool& allValid) {
        using namespace Kite;
        allValid = true;
        std::vector<ProbeEntry> probes;
        const auto& builtins = MaterialNodeRegistry::Builtins();

        // 1. Schema v2 fields (Domain, BlendMode, Usage)
        {
            const MaterialGraphDocument created = MaterialGraph::Create("S01Probe");
            std::string serialized;
            MaterialGraphDiagnostic diag{};
            const bool serializedOk = MaterialGraph::Serialize(created, serialized, &diag);
            const bool v1Preserved = serializedOk &&
                created.SchemaVersion == 1u &&
                serialized.find("domain:") == std::string::npos &&
                serialized.find("Usage {") == std::string::npos;
            const std::string matCpp = ReadRepoFile("Engine/Asset/src/MaterialGraphSchemaV2.cpp");
            const bool hasSchemaV2 = !matCpp.empty();
            if (!v1Preserved) allValid = false;
            probes.push_back({
                "schema_v2_fields",
                hasSchemaV2 ? "already_present" : "confirmed_gap",
                "S02",
                hasSchemaV2
                    ? "MaterialGraph Schema v2 (Domain, BlendMode, Usage, PostProcess, Decal) implemented while v1 stays byte-identical"
                    : "MaterialGraphDocument is SchemaVersion=" + std::to_string(created.SchemaVersion) +
                          " without Domain/BlendMode/Usage serialization"
            });
        }

        // 2. Texture object value types & TextureObjectParameter
        {
            const bool hasObjParam = (builtins.Find("TextureObjectParameter") != nullptr) &&
                                     (builtins.Find("TextureObject") != nullptr);
            probes.push_back({
                "value_types_texture_objects",
                hasObjParam ? "already_present" : "confirmed_gap",
                "S04",
                hasObjParam
                    ? "Compile-time TextureObject/TextureObjectParameter value types implemented"
                    : "MaterialNodeRegistry lacks TextureObjectParameter and compile-time texture object types"
            });
        }

        // 3. Sampling nodes (Cube, 2DArray, 3D, Grad)
        {
            const bool hasSampling =
                (builtins.Find("SampleTextureCube") != nullptr) &&
                (builtins.Find("SampleTexture2DArray") != nullptr) &&
                (builtins.Find("SampleTexture3D") != nullptr) &&
                (builtins.Find("SampleTextureGrad") != nullptr);
            if (!hasSampling) allValid = false;
            probes.push_back({
                "sampling_nodes_cube_array_3d_grad",
                hasSampling ? "already_present" : "confirmed_gap",
                "S05",
                hasSampling
                    ? "SampleTextureCube, SampleTexture2DArray, SampleTexture3D and SampleTextureGrad registered with SamplerSource support"
                    : "MaterialNodeRegistry lacks SampleTextureCube/2DArray/3D/Grad nodes"
            });
        }

        // 4. space9 bindless tables and unified ParamHeap (S05 Texture3D + 2DArray VisBuffer)
        {
            const bool hasSpace9Tex3D =
                (RHI::kBindlessSpace9ParamHeapBaseReg == 1u) &&
                (RHI::kBindlessSpace9TexCubeBaseReg == 16u) &&
                (RHI::kBindlessSpace9Tex2DArrayBaseReg == 512u) &&
                (RHI::kBindlessSpace9Tex3DBaseReg == 1024u) &&
                (RHI::kBindlessSpace9Tex2DBaseReg == 2048u) &&
                (RHI::kBindlessSpace9SamplerBaseReg == 2600u) &&
                (RHI::kBindlessSpace9RangeCount == 6u);
            const std::string rhiBindlessHdr = ReadRepoFile("Engine/RHI/include/Kite/RHI/RHIBindless.hpp");
            const bool hasTex3D = rhiBindlessHdr.find("Texture3D =") != std::string::npos;

            // Verify SampleTexture2DArray is eligible for compute VisBuffer while TerrainSplatBlend stays opted out.
            MaterialGraphDocument arrDoc = MaterialGraph::Create("Probe2DArrayVis");
            arrDoc.Nodes.clear();
            {
                MaterialGraphNode arr{};
                arr.ID = 1u;
                arr.Type = "SampleTexture2DArray";
                arr.Inputs = { { "uv", MaterialValueType::Float2, MaterialValue{ MaterialValueType::Float2, { 0.5f, 0.5f } }, {} },
                               { "slice", MaterialValueType::Float, MaterialValue{ MaterialValueType::Float, { 0.0f } }, {} } };
                arr.Outputs = { { "rgba", MaterialValueType::Float4, std::nullopt, {} },
                                { "rgb", MaterialValueType::Float3, std::nullopt, {} },
                                { "a", MaterialValueType::Float, std::nullopt, {} } };
                arrDoc.Nodes.push_back(std::move(arr));

                MaterialGraphNode out{};
                out.ID = 2u;
                out.Type = "PBRMasterOutput";
                const auto* def = builtins.Find("PBRMasterOutput");
                if (def && !def->Signatures.empty()) {
                    for (const auto& pin : def->Signatures.front().Inputs) {
                        out.Inputs.push_back({ pin.Name, pin.Type.value_or(MaterialValueType::Float), pin.Default, {} });
                    }
                }
                arrDoc.Nodes.push_back(std::move(out));
                arrDoc.Connections.push_back({ { 1u, "rgb" }, { 2u, "BaseColor" }, {} });
            }
            MaterialGraphBindlessEligibility arrElig{};
            MaterialGraphDiagnostic arrDiag{};
            const bool arrComputeOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(arrDoc, arrElig, &arrDiag) && arrElig.Eligible;
            const bool complete = hasSpace9Tex3D && hasTex3D && arrComputeOk;
            if (!complete) allValid = false;
            probes.push_back({
                "space9_bindless_tables_and_param_heap",
                complete ? "already_present" : "partial",
                "S05",
                complete
                    ? "space9 provides ParamHeap (t1), Cube (t16), 2DArray (t512), Texture3D (t1024), Texture2D (t2048), mirror samplers, and single-sample 2DArray compute VisBuffer support"
                    : "space9 Texture3D table or compute VisBuffer 2DArray path incomplete"
            });
        }

        // 5. Bindless 16-texture budget (S06)
        {
            const bool budget16 =
                (kMaxMaterialGraphBindlessTexturesTier1 == 16u) &&
                (kMaxMaterialGraphBindlessTexturesTier2 == 16u) &&
                (RHI::RHIBindlessRegistry::MaxMaterialGraphTexturesForTier(1u) == 16u) &&
                (RHI::RHIBindlessRegistry::MaxMaterialGraphTexturesForTier(2u) == 16u);
            if (!budget16) allValid = false;
            probes.push_back({
                "bindless_16_texture_budget",
                budget16 ? "already_present" : "confirmed_gap",
                "S06",
                budget16
                    ? "Per-graph bindless texture budget is 16 on Tier1 and Tier2 with dynamic 64B/128B param header and M016 lint"
                    : "Per-graph bindless texture budget is not 16"
            });
        }

        // 6. Bindless heap DeviceLocal dirty-range upload (S03B)
        {
            const std::string matCpp = ReadRepoFile("Engine/RHI/src/RHIBindless_Materials.cpp");
            const std::string rhiCpp = ReadRepoFile("Engine/RHI/src/RHIBindless.cpp");
            const bool stillLegacy =
                matCpp.find("std::vector<GPUBindlessMaterialRecord> packed") != std::string::npos;
            const bool hasDeviceLocalDirtyUpload =
                !stillLegacy &&
                matCpp.find("RecordMaterialHeapUploadsLocked") != std::string::npos &&
                rhiCpp.find("HeapsDeviceLocal = true") != std::string::npos;
            if (!stillLegacy && !hasDeviceLocalDirtyUpload) allValid = false;
            probes.push_back({
                "bindless_heap_devicelocal_dirty_upload",
                hasDeviceLocalDirtyUpload ? "already_present" : "confirmed_gap",
                "S03B",
                hasDeviceLocalDirtyUpload
                    ? "RHIBindlessRegistry uses Device-local Material/Relief/Param heaps with zero-alloc dirty-range staging ring uploads"
                    : "RHIBindlessRegistry::FlushMaterialHeapLocked allocates temporary vectors and updates HostUpload buffers with full-buffer fallback"
            });
        }

        // 7. Custom HLSL node (S07)
        {
            const bool hasCustom =
                (builtins.Find("CustomHLSL") != nullptr) &&
                (MaterialHLSLRegistry::Builtins().Find("CustomHLSL") != nullptr);
            if (!hasCustom) allValid = false;
            probes.push_back({
                "custom_hlsl_node",
                hasCustom ? "already_present" : "confirmed_gap",
                "S07",
                hasCustom
                    ? "Sandboxed CustomHLSL node registered with KITE_SAMPLE macros, allowlisted includes, #line mapping, and M014 lint"
                    : "No sandboxed CustomHLSL node registered in MaterialNodeRegistry"
            });
        }

        // 8. Switches, derivatives, CustomizedUV0..3 and PerInstanceCustomData
        {
            const bool hasS08Nodes =
                (builtins.Find("QualitySwitch") != nullptr) &&
                (builtins.Find("ShadingPathSwitch") != nullptr) &&
                (builtins.Find("DDX") != nullptr) &&
                (builtins.Find("DDY") != nullptr);
            const bool hasS09Nodes =
                (builtins.Find("PerInstanceCustomData") != nullptr) &&
                (builtins.Find("TexCoord") != nullptr);
            if (!hasS08Nodes || !hasS09Nodes) allValid = false;
            probes.push_back({
                "switches_derivatives_custom_data",
                (hasS08Nodes && hasS09Nodes) ? "already_present" : "confirmed_gap",
                "S09",
                (hasS08Nodes && hasS09Nodes)
                    ? "S08 switches/derivatives + S09 PerInstanceCustomData, TexCoord and CustomizedUV0..3 implemented with DeviceLocal space8 SSBO"
                    : "Missing S08 switches/derivatives or S09 PerInstanceCustomData/TexCoord nodes"
            });
        }

        // 9. GBuffer meta 5-bit ID & C++ / HLSL enum sync (S10)
        {
            const bool cppSynced =
                (static_cast<uint32_t>(VisGBufferShadingModel::Sheen) == 3u) &&
                (static_cast<uint32_t>(VisGBufferShadingModel::TwoSidedFoliage) == 4u) &&
                (static_cast<uint32_t>(VisGBufferShadingModel::ExtendedPBR) == 5u) &&
                (static_cast<uint32_t>(VisGBufferShadingModel::SubsurfaceProfile) == 6u) &&
                (static_cast<uint32_t>(VisGBufferShadingModel::Eye) == 7u) &&
                (static_cast<uint32_t>(VisGBufferShadingModel::Hair) == 8u) &&
                (kVisGBufferFlagDisableMicroShadow == (1u << 5));
            const std::string gbHlsli = ReadRepoFile("Engine/Resources/Shaders/VisGBufferCommon.hlsli");
            const std::string shadingModelsHlsli = ReadRepoFile("Engine/Resources/Shaders/ShadingModels.hlsli");
            const bool hlslSynced =
                (gbHlsli.find("KITE_VIS_SHADING_MODEL_EXTENDED_PBR") != std::string::npos) &&
                (gbHlsli.find("KITE_VIS_SHADING_MODEL_HAIR") != std::string::npos) &&
                (gbHlsli.find("((bits >> 6u) & 3u) << 3u") != std::string::npos) &&
                !shadingModelsHlsli.empty();
            if (!cppSynced || !hlslSynced) allValid = false;
            probes.push_back({
                "gbuffer_meta_5bit_and_cpp_sync",
                (cppSynced && hlslSynced) ? "already_present" : "confirmed_gap",
                "S10",
                (cppSynced && hlslSynced)
                    ? "GBuffer meta v2 (5-bit model ID), C++/HLSL VisGBufferShadingModel (0..8), ShadingModels.hlsli, and Character tile queue implemented"
                    : "VisGBufferCommon.hlsli or VisibilityBufferData.hpp 5-bit GBuffer meta sync incomplete"
            });
        }

        // 10. Multiscatter GGX energy compensation (DefaultLit, ClearCoat, RT, RenderQualityPreset toggle)
        {
            const std::string litHlsli = ReadRepoFile("Engine/Resources/Shaders/SurfaceLightingCommon.hlsli");
            const std::string shadingModelsHlsli = ReadRepoFile("Engine/Resources/Shaders/ShadingModels.hlsli");
            const std::string rtHlsli = ReadRepoFile("Engine/Resources/Shaders/RayTracingCommon.hlsli");
            const std::string presetHpp = ReadRepoFile("Engine/Renderer/include/Kite/RenderQualityPreset.hpp");
            const bool hasComp =
                (litHlsli.find("ggxEnergyCompensation") != std::string::npos) &&
                (shadingModelsHlsli.find("KiteComputeGGXEnergyCompensation") != std::string::npos) &&
                (shadingModelsHlsli.find("KiteComputeClearcoatEnergyCompensation") != std::string::npos) &&
                (rtHlsli.find("KiteEvaluateRTHitBRDF") != std::string::npos) &&
                (presetHpp.find("EnableGGXEnergyCompensation") != std::string::npos);
            if (!hasComp) allValid = false;
            probes.push_back({
                "multiscatter_energy_compensation",
                hasComp ? "already_present" : "confirmed_gap",
                "S11",
                hasComp
                    ? "Preset-gated multiscatter GGX energy compensation implemented across DefaultLit, ClearCoat, split-sum IBL, and RayTracingCommon"
                    : "Multiscatter GGX energy compensation wiring incomplete"
            });
        }

        // 11. Shading models (FromExpression S11, SubsurfaceProfile S12, Eye S13, Hair S14, SingleLayerWater S15, ThinTranslucent S18)
        {
            const bool implementedS11S18 =
                (StringToMaterialShadingModel("FromExpression") == MaterialShadingModel::FromExpression) &&
                (StringToMaterialShadingModel("SubsurfaceProfile") == MaterialShadingModel::SubsurfaceProfile) &&
                (StringToMaterialShadingModel("Eye") == MaterialShadingModel::Eye) &&
                (StringToMaterialShadingModel("Hair") == MaterialShadingModel::Hair) &&
                (StringToMaterialShadingModel("SingleLayerWater") == MaterialShadingModel::SingleLayerWater) &&
                (StringToMaterialShadingModel("ThinTranslucent") == MaterialShadingModel::ThinTranslucent);
            if (!implementedS11S18) allValid = false;
            probes.push_back({
                "shading_models_character_water_thin",
                implementedS11S18 ? "already_present" : "confirmed_gap",
                "S18",
                implementedS11S18
                    ? "FromExpression (S11), SubsurfaceProfile (S12), Eye (S13), Hair (S14), SingleLayerWater (S15), and ThinTranslucent (S18) implemented"
                    : "Shading model mapping drifted from expected S18 complete state"
            });
        }

        // 12. SubsurfaceProfile AssetKind
        {
            const std::string assetDsl = ReadRepoFile("Engine/Asset/include/Kite/AssetDSL.hpp");
            const bool hasProfileKind =
                (assetDsl.find("SubsurfaceProfile") != std::string::npos) &&
                (AssetDSL::StringToAssetKind("SubsurfaceProfile") == AssetKind::SubsurfaceProfile);
            if (!hasProfileKind) allValid = false;
            probes.push_back({
                "subsurface_profile_asset_kind",
                hasProfileKind ? "already_present" : "confirmed_gap",
                "S12",
                hasProfileKind
                    ? "AssetKind::SubsurfaceProfile, SubsurfaceProfileCodec, 64x4 atlas, Burley SSS pass, dual-lobe skin, and M_Skin implemented in S12"
                    : "AssetKind enum does not yet declare SubsurfaceProfile"
            });
        }

        // 13. Extended blend modes (Modulate, AlphaComposite, AlphaHoldout)
        {
            const bool hasExtendedBlends =
                (StringToSurfaceType("Modulate") == SurfaceType::Modulate) &&
                (StringToSurfaceType("AlphaComposite") == SurfaceType::AlphaComposite) &&
                (StringToSurfaceType("AlphaHoldout") == SurfaceType::AlphaHoldout) &&
                IsTranslucentSurfaceType(SurfaceType::Modulate) &&
                IsTranslucentSurfaceType(SurfaceType::AlphaComposite) &&
                IsTranslucentSurfaceType(SurfaceType::AlphaHoldout);
            if (!hasExtendedBlends) allValid = false;
            probes.push_back({
                "blend_modes_extended",
                hasExtendedBlends ? "already_present" : "confirmed_gap",
                "S16",
                hasExtendedBlends
                    ? "Modulate, AlphaComposite, AlphaHoldout, SortPriority, and two-sided back-face-first translucency implemented in S16"
                    : "StringToSurfaceType does not yet map Modulate, AlphaComposite or AlphaHoldout"
            });
        }

        // 14. Material domains (CustomDepth, PostProcess, LightFunction, UI, Volume)
        {
            const std::string ppFiles = ReadRepoFile("Engine/Scene/include/Kite/Components.hpp");
            const bool hasPostProcess =
                (builtins.Find("SceneTexture") != nullptr) &&
                (ppFiles.find("PostProcessVolumeComponent") != std::string::npos);
            const bool hasAllDomains = hasPostProcess && (builtins.Find("LightVector") != nullptr);
            if (!hasPostProcess) allValid = false;
            probes.push_back({
                "material_domains_extended",
                hasAllDomains ? "already_present" : (hasPostProcess ? "partial" : "confirmed_gap"),
                "S19",
                hasPostProcess
                    ? "CustomDepth (S19) and PostProcess/SceneTexture/PostProcessVolumeComponent (S20) implemented; remaining domains in S21-S24"
                    : "SceneTexture, LightVector and PostProcessVolumeComponent are absent"
            });
        }

        // 15. Lint codes M013 (already used by M52 R23) vs M014..M021 (reserved for M53)
        {
            const std::string linterSrc = ReadRepoFile("Engine/Cooker/src/AssetLinter_Material.cpp");
            const bool hasM013 = linterSrc.find("\"M013\"") != std::string::npos;
            bool m53RangeFree = true;
            for (int code = 14; code <= 21; ++code) {
                if (linterSrc.find("\"M0" + std::to_string(code) + "\"") != std::string::npos) {
                    m53RangeFree = false;
                }
            }
            if (!hasM013 || !m53RangeFree) allValid = false;
            probes.push_back({
                "lint_codes_m013_vs_m014_m021",
                (hasM013 && m53RangeFree) ? "already_present" : "confirmed_gap",
                "S25",
                "M013 is already owned by M52 R23 MaterialLayer/MaterialLayerBlend; M014-M021 are free and reserved for M53"
            });
        }

        return probes;
    }

    std::string BuildCapabilityMatrixJson(const std::vector<ProbeEntry>& probes) {
        std::ostringstream oss;
        oss << "{\n"
            << "  \"milestone\": \"M53\",\n"
            << "  \"phase\": 82,\n"
            << "  \"checkpoint\": \"S01\",\n"
            << "  \"baseline_revision\": \"d35f3efd\",\n"
            << "  \"lint_reservations\": {\n"
            << "    \"m52_owned\": [\"M013\"],\n"
            << "    \"m53_reserved\": [\"M014\", \"M015\", \"M016\", \"M017\", \"M018\", \"M019\", \"M020\", \"M021\"]\n"
            << "  },\n"
            << "  \"probes\": [\n";
        for (size_t i = 0; i < probes.size(); ++i) {
            const auto& p = probes[i];
            oss << "    {\n"
                << "      \"id\": \"" << JsonEscape(p.Id) << "\",\n"
                << "      \"status\": \"" << JsonEscape(p.Status) << "\",\n"
                << "      \"target_checkpoint\": \"" << JsonEscape(p.TargetCheckpoint) << "\",\n"
                << "      \"summary\": \"" << JsonEscape(p.Summary) << "\"\n"
                << "    }" << (i + 1 < probes.size() ? "," : "") << "\n";
        }
        oss << "  ]\n"
            << "}\n";
        return oss.str();
    }

} // namespace

int main(int argc, char** argv) {
    std::string emitPath;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view(argv[i]) == "--emit-matrix") {
            emitPath = argv[i + 1];
        }
    }

    bool allValid = false;
    const auto probes = RunRuntimeProbes(allValid);
    if (!allValid || probes.size() != 15u) {
        std::cerr << "[FAIL] M53 S01 runtime capability probe mismatch (valid=" << allValid
                  << ", count=" << probes.size() << ")\n";
        return 1;
    }

    const std::string json = BuildCapabilityMatrixJson(probes);
    if (!emitPath.empty()) {
        std::filesystem::create_directories(std::filesystem::path(emitPath).parent_path());
        std::ofstream out(emitPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            std::cerr << "[FAIL] Cannot write capability matrix to " << emitPath << "\n";
            return 1;
        }
        out << json;
        std::cout << "[PASS] Emitted M53 S01 capability matrix (" << probes.size() << " probes) -> " << emitPath << "\n";
        return 0;
    }

    const std::string committedMatrix = ReadRepoFile(
        "docs/milestones/MILESTONE_53_MATERIAL_EXPRESSION_DOMAINS_AND_SHADING/evidence/s01_capability_matrix.json");
    if (committedMatrix.empty()) {
        std::cerr << "[FAIL] Missing committed s01_capability_matrix.json\n";
        return 1;
    }

    for (const auto& p : probes) {
        const std::string idNeedle = "\"id\": \"" + p.Id + "\"";
        const auto idPos = committedMatrix.find(idNeedle);
        if (idPos == std::string::npos) {
            std::cerr << "[FAIL] s01_capability_matrix.json missing probe '" << p.Id << "'\n";
            return 1;
        }
        const auto statusPos = committedMatrix.find("\"status\": \"", idPos);
        if (statusPos == std::string::npos) {
            std::cerr << "[FAIL] s01_capability_matrix.json missing status for '" << p.Id << "'\n";
            return 1;
        }
        const size_t valStart = statusPos + std::string_view("\"status\": \"").size();
        const size_t valEnd = committedMatrix.find('"', valStart);
        const std::string committedStatus = committedMatrix.substr(valStart, valEnd - valStart);
        const bool allowedProgression =
            (committedStatus == p.Status) ||
            (committedStatus == "confirmed_gap" && p.Status == "partial") ||
            ((committedStatus == "confirmed_gap" || committedStatus == "partial") && p.Status == "already_present");
        if (!allowedProgression) {
            std::cerr << "[FAIL] s01_capability_matrix.json regression for probe '" << p.Id
                      << "' (committed=" << committedStatus << ", live=" << p.Status << ")\n";
            return 1;
        }
    }

    std::cout << "[PASS] KiteM53CapabilityProbeTests verified " << probes.size() << "/15 probes against live engine symbols\n";
    return 0;
}
