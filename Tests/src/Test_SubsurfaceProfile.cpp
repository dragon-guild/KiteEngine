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

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include "Test_MinimalRenderSettings.hpp"

#include <Kite/AssetDSL.hpp>
#include <Kite/AssetLinter.hpp>
#include <Kite/BuiltinMasterMaterials.hpp>
#include <Kite/Components.hpp>
#include <Kite/CookGraph.hpp>
#include <Kite/EngineSubsystem.hpp>
#include <Kite/EngineSubsystems.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialComponentCodec.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialInstance.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/SubsurfaceProfile.hpp>
#include <Kite/SubsurfaceProfileAtlas.hpp>
#include <Kite/Types.hpp>
#include <Kite/VisibilityBufferData.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace Kite;

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    struct ScopedAssetDir {
        std::filesystem::path Prev;
        explicit ScopedAssetDir(const std::filesystem::path& next) : Prev(FileSystem::GetAssetDirectory()) {
            FileSystem::SetAssetDirectory(next);
        }
        ~ScopedAssetDir() {
            FileSystem::SetAssetDirectory(Prev);
        }
    };

    bool WriteTextFile(const std::filesystem::path& path, const std::string& content) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        if (!f.is_open()) return false;
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return f.good();
    }

    RHI::RHIResourceLayout FromNRILayout(nri::Layout l) {
        switch (l) {
            case nri::Layout::COLOR_ATTACHMENT:        return RHI::RHIResourceLayout::ColorAttachment;
            case nri::Layout::SHADER_RESOURCE:         return RHI::RHIResourceLayout::ShaderResource;
            case nri::Layout::SHADER_RESOURCE_STORAGE: return RHI::RHIResourceLayout::ShaderResourceStorage;
            case nri::Layout::COPY_SOURCE:             return RHI::RHIResourceLayout::CopySource;
            case nri::Layout::COPY_DESTINATION:        return RHI::RHIResourceLayout::CopyDest;
            case nri::Layout::PRESENT:                 return RHI::RHIResourceLayout::Present;
            case nri::Layout::UNDEFINED:
            default:                                   return RHI::RHIResourceLayout::Undefined;
        }
    }

    bool ReadbackRGBA8Image(RHI::RHIDevice& device, RHI::RHITexture& tex, std::vector<uint8_t>& outRGBA) {
        if (!tex.IsValid()) return false;
        const uint32_t w = tex.GetWidth();
        const uint32_t h = tex.GetHeight();
        const uint32_t rowAlign = (std::max)(1u, device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment.uploadBufferTextureRow);
        const uint32_t rowPitch = ((w * 4u) + rowAlign - 1u) & ~(rowAlign - 1u);
        const uint64_t bufSize = static_cast<uint64_t>(rowPitch) * h;

        RHI::RHIBuffer rb;
        RHI::RHIBufferDesc rbDesc{};
        rbDesc.Size = bufSize;
        rbDesc.MemoryLocation = RHI::RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "S12ReadbackRGBA8";
        if (!rb.Init(rbDesc)) return false;

        const auto lease = device.GetResources().AcquireNative(tex.GetNative());
        const auto state = lease
            ? device.GetResources().GetTextureState(lease.GetHandle(), 0, 0, nri::PlaneBits::COLOR)
            : std::nullopt;
        const auto curLayout = state.has_value() ? FromNRILayout(state->layout) : RHI::RHIResourceLayout::ShaderResource;

        RHI::RHICommandBuffer cmd;
        if (!cmd.Init(device.GetGraphicsQueue()) || !cmd.Begin()) return false;
        cmd.KeepAlive(tex.AcquireLease());
        cmd.KeepAlive(rb.AcquireLease());
        cmd.TransitionTexture(tex.GetNative(), curLayout, RHI::RHIResourceLayout::CopySource);
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(w);
        region.height = static_cast<nri::Dim_t>(h);
        region.depth = 1u;
        nri::TextureDataLayoutDesc dstLayout{};
        dstLayout.rowPitch = rowPitch;
        dstLayout.slicePitch = bufSize;
        cmd.ReadbackTextureToBuffer(*rb.GetNative(), dstLayout, *tex.GetNative(), region);
        cmd.TransitionTexture(tex.GetNative(), RHI::RHIResourceLayout::CopySource, RHI::RHIResourceLayout::ShaderResource);
        if (!cmd.End()) return false;
        RHI::RHICompletionToken tok{};
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 4000u)) return false;

        const void* mapped = rb.Map();
        if (!mapped) return false;
        const auto* src = static_cast<const uint8_t*>(mapped);
        outRGBA.resize(static_cast<size_t>(w) * h * 4u);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(outRGBA.data() + static_cast<size_t>(y) * w * 4u, src + static_cast<size_t>(y) * rowPitch, w * 4u);
        }
        rb.Unmap();
        return true;
    }

    std::array<float, 3> SampleRGB01(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t x, uint32_t y) {
        x = std::min(x, w - 1u);
        y = std::min(y, h - 1u);
        const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
        return {
            static_cast<float>(rgba[idx + 0u]) / 255.0f,
            static_cast<float>(rgba[idx + 1u]) / 255.0f,
            static_cast<float>(rgba[idx + 2u]) / 255.0f
        };
    }

    float Luminance(const std::array<float, 3>& rgb) {
        return 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    }

    std::shared_ptr<RHI::RHIMesh> CreateFrontQuadMesh(float halfW, float halfH) {
        std::vector<RHI::RHIVertex3D> verts(4u);
        const glm::vec3 n(0.0f, 0.0f, 1.0f);
        const glm::vec4 t(1.0f, 0.0f, 0.0f, 1.0f);
        const glm::vec4 c(1.0f, 1.0f, 1.0f, 1.0f);
        verts[0] = { {-halfW, -halfH, 0.0f}, n, t, {0.0f, 1.0f}, c };
        verts[1] = { { halfW, -halfH, 0.0f}, n, t, {1.0f, 1.0f}, c };
        verts[2] = { { halfW,  halfH, 0.0f}, n, t, {1.0f, 0.0f}, c };
        verts[3] = { {-halfW,  halfH, 0.0f}, n, t, {0.0f, 0.0f}, c };
        // Two-sided winding front (+Z CCW)
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S12FrontQuad")) return nullptr;
        return mesh;
    }

    bool TestCpuSubsurfaceProfile() {
        bool ok = true;

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / "kite_s12_subsurface_cpu";
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        // 1. SubsurfaceProfileCodec create/validate/serialize/parse/save/load + atlas packing
        {
            ok &= Check(AssetDSL::StringToAssetKind("SubsurfaceProfile") == AssetKind::SubsurfaceProfile,
                        "AssetKind SubsurfaceProfile string mapping failed");
            ok &= Check(std::string(AssetDSL::AssetKindToString(AssetKind::SubsurfaceProfile)) == "SubsurfaceProfile",
                        "AssetKindToString(SubsurfaceProfile) failed");
            ok &= Check(StringToMaterialShadingModel("SubsurfaceProfile") == MaterialShadingModel::SubsurfaceProfile,
                        "MaterialShadingModel SubsurfaceProfile string mapping failed");

            SubsurfaceProfileDocument doc = SubsurfaceProfileCodec::Create("CharacterSkin");
            doc.Identity = 9901122ull;
            doc.MeanFreePathColor = { 1.0f, 0.34f, 0.21f };
            doc.MeanFreePathDistance = 0.025f;
            doc.DualSpecRoughness0 = 0.28f;
            doc.DualSpecRoughness1 = 0.78f;
            doc.DualSpecLobeMix = 0.22f;
            doc.TransmissionTintColor = { 0.95f, 0.22f, 0.12f };

            SubsurfaceProfileDiagnostic diag{};
            ok &= Check(SubsurfaceProfileCodec::Validate(doc, &diag),
                        "Valid SubsurfaceProfile failed validation: " + diag.Message);

            const std::string yaml = SubsurfaceProfileCodec::Serialize(doc);
            SubsurfaceProfileDocument parsed{};
            ok &= Check(SubsurfaceProfileCodec::Parse(yaml, parsed, &diag),
                        "SubsurfaceProfileCodec::Parse failed: " + diag.Message);
            ok &= Check(parsed == doc, "SubsurfaceProfile roundtrip equality mismatch");

            const std::filesystem::path profDisk = tempRoot / "Subsurface" / "CharacterSkin.kiteasset";
            std::string saveErr;
            ok &= Check(SubsurfaceProfileCodec::Save(profDisk, doc, &saveErr),
                        "SubsurfaceProfileCodec::Save failed: " + saveErr);
            SubsurfaceProfileDocument loaded{};
            ok &= Check(SubsurfaceProfileCodec::Load(profDisk, loaded, &diag) && loaded == doc,
                        "SubsurfaceProfileCodec::Load mismatch: " + diag.Message);

            SubsurfaceProfileDocument bad = doc;
            bad.MeanFreePathDistance = -0.5f;
            ok &= Check(!SubsurfaceProfileCodec::Validate(bad, &diag) && diag.Code == "SSP_RANGE",
                        "Negative MeanFreePathDistance must fail validation with SSP_RANGE");

            glm::vec4 rows[4]{};
            PackSubsurfaceProfileAtlasRows(doc, rows);
            ok &= Check(std::abs(rows[0].w - 0.025f) < 1e-5f &&
                        std::abs(rows[1].w - 0.22f) < 1e-5f &&
                        std::abs(rows[3].x - 0.28f) < 1e-5f &&
                        std::abs(rows[3].y - 0.78f) < 1e-5f,
                        "PackSubsurfaceProfileAtlasRows channel layout mismatch");
        }

        // 2. MaterialGraph Schema v2 subsurfaceProfile + v1 unchanged + SemanticKey invariant + HLSL
        {
            MaterialGraphDocument v1Doc = MaterialGraph::Create("PlainV1");
            v1Doc.SchemaVersion = 1u;
            std::string v1Text;
            MaterialGraphDiagnostic gDiag{};
            ok &= Check(MaterialGraph::Serialize(v1Doc, v1Text, &gDiag), "Serialize v1Doc failed");
            ok &= Check(v1Text.find("subsurfaceProfile") == std::string::npos,
                        "v1 MaterialGraph must remain free of subsurfaceProfile key");

            MaterialGraphDocument skinDoc = MaterialGraph::Create("SkinV2");
            skinDoc.Identity = 531201ull;
            skinDoc.SchemaVersion = 2u;
            skinDoc.ShadingModel = "SubsurfaceProfile";
            skinDoc.SubsurfaceProfilePath = "Subsurface/CharacterSkin.kiteasset";
            std::string skinText;
            ok &= Check(MaterialGraph::Serialize(skinDoc, skinText, &gDiag), "Serialize SkinV2 failed: " + gDiag.Message);
            ok &= Check(skinText.find("subsurfaceProfile:") != std::string::npos,
                        "Serialized SkinV2 missing subsurfaceProfile line");

            MaterialGraphDocument parsedSkin{};
            ok &= Check(MaterialGraph::Parse(skinText, parsedSkin, &gDiag), "Parse SkinV2 failed: " + gDiag.Message);
            ok &= Check(parsedSkin.ShadingModel == "SubsurfaceProfile" &&
                        parsedSkin.SubsurfaceProfilePath == skinDoc.SubsurfaceProfilePath,
                        "Parsed SkinV2 ShadingModel / SubsurfaceProfilePath mismatch");

            MaterialGraphDocument skinAlt = parsedSkin;
            skinAlt.SubsurfaceProfilePath = BuiltinSubsurfaceProfiles::kWax;
            MaterialHLSLSource hlslSrc{};
            MaterialHLSLSource hlslAlt{};
            MaterialGraphBindlessEligibility visElig{};
            ok &= Check(MaterialGraphHLSL::Lower(parsedSkin, hlslSrc, &gDiag) &&
                        MaterialGraphHLSL::Lower(skinAlt, hlslAlt, &gDiag) &&
                        MaterialGraphHLSL::EvaluateBindlessComputeEligibility(skinDoc, visElig, &gDiag),
                        "MaterialGraphHLSL::Lower failed for SubsurfaceProfile: " + gDiag.Message);
            ok &= Check(!hlslSrc.SemanticKey.empty() &&
                        hlslSrc.SemanticKey == hlslAlt.SemanticKey,
                        "SubsurfaceProfilePath must not alter MaterialGraph SemanticKey");
            ok &= Check(hlslSrc.UsesSubsurface &&
                        visElig.Eligible &&
                        hlslSrc.SurfaceFunction.find("ShadingModelID = 6u") != std::string::npos,
                        "Compiled SubsurfaceProfile HLSL must enable UsesSubsurface, VisEligibility, and ShadingModelID = 6u");
        }

        // 3. MaterialInstance SubsurfaceProfileOverride inheritance + Cooker CookGraph + M017 Lint
        {
            const std::filesystem::path masterPath = tempRoot / "Materials" / "SkinMaster.kiteasset";
            MaterialGraphDocument masterDoc = MaterialGraph::Create("SkinMaster");
            masterDoc.Identity = 531202ull;
            masterDoc.SchemaVersion = 2u;
            masterDoc.ShadingModel = "SubsurfaceProfile";
            masterDoc.SubsurfaceProfilePath = BuiltinSubsurfaceProfiles::kDefaultSkin;
            std::string masterYaml;
            MaterialGraphDiagnostic gDiag{};
            ok &= Check(MaterialGraph::Serialize(masterDoc, masterYaml, &gDiag) && WriteTextFile(masterPath, masterYaml),
                        "Write SkinMaster failed");

            MaterialInstanceDocument parentInst = MaterialInstanceCodec::Create("ParentSkinInst", "Materials/SkinMaster.kiteasset");
            parentInst.SubsurfaceProfileOverride = "Subsurface/CharacterSkin.kiteasset";
            const std::filesystem::path parentInstPath = tempRoot / "Materials" / "MI_ParentSkin.kiteasset";
            ok &= Check(MaterialInstanceCodec::Save(parentInstPath, parentInst), "Save MI_ParentSkin failed");

            MaterialInstanceDocument childInst = MaterialInstanceCodec::Create("ChildSkinInst", "Materials/MI_ParentSkin.kiteasset");
            const std::filesystem::path childInstPath = tempRoot / "Materials" / "MI_ChildSkin.kiteasset";
            ok &= Check(MaterialInstanceCodec::Save(childInstPath, childInst), "Save MI_ChildSkin failed");

            ResolvedMaterialInstance resolved{};
            MaterialGraphDiagnostic iDiag{};
            ok &= Check(MaterialInstanceResolver::ResolveFromPath("Materials/MI_ChildSkin.kiteasset", resolved, &iDiag),
                        "MaterialInstanceResolver failed: " + iDiag.Message);
            ok &= Check(resolved.EffectiveSubsurfaceProfilePath == "Subsurface/CharacterSkin.kiteasset",
                        "Child MaterialInstance failed to inherit SubsurfaceProfileOverride from parent");
            const bool depHasProfile = std::find(resolved.DependencyPaths.begin(), resolved.DependencyPaths.end(),
                                                 "Subsurface/CharacterSkin.kiteasset") != resolved.DependencyPaths.end();
            ok &= Check(depHasProfile, "Resolved MaterialInstance DependencyPaths missing SubsurfaceProfilePath");

            MaterialGraphDocument missingProfGraph = masterDoc;
            missingProfGraph.SubsurfaceProfilePath = "Subsurface/DoesNotExist.kiteasset";
            const std::filesystem::path badGraphPath = tempRoot / "Materials" / "MissingProfSkin.kiteasset";
            std::string badYaml;
            ok &= Check(MaterialGraph::Serialize(missingProfGraph, badYaml, &gDiag) && WriteTextFile(badGraphPath, badYaml),
                        "Write MissingProfSkin failed");

            const std::string sceneText =
                "Scene: S12LintScene\n"
                "Entities:\n"
                "  - Entity: 531290\n"
                "    TagComponent:\n"
                "      Tag: \"ChildSkin\"\n"
                "    TransformComponent:\n"
                "      Translation: [0.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"Materials/MI_ChildSkin.kiteasset\"\n"
                "  - Entity: 531291\n"
                "    TagComponent:\n"
                "      Tag: \"MissingProf\"\n"
                "    TransformComponent:\n"
                "      Translation: [2.0, 0.0, 0.0]\n"
                "      Rotation: [1.0, 0.0, 0.0, 0.0]\n"
                "      Scale: [1.0, 1.0, 1.0]\n"
                "    MeshInstance3D:\n"
                "      AssetPath: \"builtin://cube\"\n"
                "    MaterialComponent:\n"
                "      AssetPath: \"Materials/MissingProfSkin.kiteasset\"\n";
            ok &= Check(WriteTextFile(tempRoot / "Start.kitescene", sceneText), "Write Start.kitescene failed");

            auto proj = std::make_shared<Project>();
            auto& cfg = proj->GetConfig();
            cfg.SchemaVersion = ProjectConfig::CurrentSchemaVersion;
            cfg.Name = "M53SubsurfaceProfileLint";
            cfg.AssetDirectory = ".";
            cfg.StartScene = "Start.kitescene";
            cfg.DefaultCookProfile = "Shipping";
            cfg.CookProfiles = ProjectConfig::MakeDefaultCookProfiles();
            const std::filesystem::path projPath = tempRoot / "M53SubsurfaceProfileLint.kiteproj";
            ProjectSerializer ser(proj);
            ok &= Check(ser.Serialize(projPath), "Serialize S12 lint project failed");

            CookSnapshot snap{};
            CookGraph cg{};
            AssetLintOptions opts{};
            opts.ValidateM37ShaderPrewarm = false;
            opts.ValidateTextures = false;
            opts.ValidateNaniteGeometry = false;
            opts.ValidateLightingAndColorAssets = false;
            const AssetLintReport report = AssetLinter::LintProject(projPath, opts, &snap, &cg);

            bool foundProfileEdge = false;
            bool foundReachableProfile = false;
            for (const auto& edge : cg.Edges) {
                if (edge.TargetKind == CookTargetKind::SubsurfaceProfile &&
                    edge.TargetPath.find("CharacterSkin.kiteasset") != std::string::npos) {
                    foundProfileEdge = true;
                }
            }
            for (const auto& reachable : cg.ReachableRuntimeAssets) {
                if (reachable.find("CharacterSkin.kiteasset") != std::string::npos) {
                    foundReachableProfile = true;
                }
            }
            ok &= Check(foundProfileEdge && foundReachableProfile,
                        "CookGraph missing SubsurfaceProfile edge or reachable profile asset");

            bool sawM017OnGood = false;
            bool sawM017OnBad = false;
            for (const auto& d : report.Diagnostics) {
                if (d.Code == "M017") {
                    if (d.SourcePath.find("CharacterSkin.kiteasset") != std::string::npos ||
                        d.SourcePath.find("MI_ChildSkin") != std::string::npos) {
                        sawM017OnGood = true;
                    }
                    if (d.SourcePath.find("MissingProfSkin") != std::string::npos) {
                        sawM017OnBad = true;
                    }
                }
            }
            ok &= Check(!sawM017OnGood && sawM017OnBad,
                        "AssetLinter M017 must pass valid SubsurfaceProfile and flag MissingProfSkin");
        }

        // 4. BuiltinMasterMaterials::kSkin & BuiltinSubsurfaceProfiles
        {
            const auto coreList = BuiltinMasterMaterials::ListBuiltinPaths();
            const auto allList = BuiltinMasterMaterials::ListAllBuiltinPaths();
            ok &= Check(coreList.size() == 6u && allList.size() >= 7u,
                        "BuiltinMasterMaterials ListBuiltinPaths must stay at 6 while ListAllBuiltinPaths includes kSkin");
            const auto* skinBuiltin = BuiltinMasterMaterials::FindBuiltin(BuiltinMasterMaterials::kSkin);
            ok &= Check(skinBuiltin != nullptr &&
                        skinBuiltin->ShadingModel == "SubsurfaceProfile" &&
                        skinBuiltin->SubsurfaceProfilePath == BuiltinSubsurfaceProfiles::kDefaultSkin,
                        "BuiltinMasterMaterials::kSkin missing or invalid");
            MaterialHLSLSource skinSrc{};
            MaterialGraphDiagnostic skinDiag{};
            ok &= Check(skinBuiltin && MaterialGraphHLSL::Lower(*skinBuiltin, skinSrc, &skinDiag),
                        "M_Skin failed HLSL lowering: " + skinDiag.Message);

            const auto* defSkin = BuiltinSubsurfaceProfiles::FindBuiltin(BuiltinSubsurfaceProfiles::kDefaultSkin);
            const auto* wax = BuiltinSubsurfaceProfiles::FindBuiltin(BuiltinSubsurfaceProfiles::kWax);
            ok &= Check(defSkin != nullptr && wax != nullptr &&
                        defSkin->MeanFreePathDistance < wax->MeanFreePathDistance,
                        "BuiltinSubsurfaceProfiles kDefaultSkin / kWax invalid");
        }

        // 5. MaterialComponentCodec YAML roundtrip
        {
            MaterialComponent mat;
            mat.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
            mat.SubsurfaceProfilePath = "Subsurface/CharacterSkin.kiteasset";
            mat.SubsurfaceOpacity = 0.72f;
            mat.SubsurfaceThickness = 0.14f;
            std::ostringstream ss;
            WriteMaterialComponent(ss, mat);
            const std::string yaml = ss.str();
            MaterialComponent decoded{};
            size_t pos = 0u;
            while (pos < yaml.size()) {
                const size_t next = yaml.find('\n', pos);
                std::string line = (next == std::string::npos) ? yaml.substr(pos) : yaml.substr(pos, next - pos);
                pos = (next == std::string::npos) ? yaml.size() : next + 1u;
                while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) line.erase(line.begin());
                while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) line.pop_back();
                if (line.empty()) continue;
                if (line.rfind("MaterialShadingModel:", 0) == 0 ||
                    line.rfind("SubsurfaceProfilePath:", 0) == 0 ||
                    line.rfind("SubsurfaceOpacity:", 0) == 0 ||
                    line.rfind("SubsurfaceThickness:", 0) == 0) {
                    ok &= Check(ReadMaterialComponentLine(decoded, line),
                                "ReadMaterialComponentLine failed for: " + line);
                }
            }
            ok &= Check(decoded.ShadingModelUE == MaterialShadingModel::SubsurfaceProfile &&
                        decoded.SubsurfaceProfilePath == mat.SubsurfaceProfilePath &&
                        std::abs(decoded.SubsurfaceOpacity - 0.72f) < 1e-4f &&
                        std::abs(decoded.SubsurfaceThickness - 0.14f) < 1e-4f,
                        "MaterialComponentCodec YAML roundtrip mismatch");
        }

        std::filesystem::remove_all(tempRoot, ec);
        std::cout << (ok ? "[PASS] TestCpuSubsurfaceProfile\n" : "[FAIL] TestCpuSubsurfaceProfile\n");
        return ok;
    }

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{ type, std::move(def) };
        }
        return p;
    }

    MaterialGraphDocument BuildStepLitSlabGraph(std::string name, std::string profilePath, uint64_t identity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = identity;
        doc.SchemaVersion = 2u;
        doc.ShadingModel = "SubsurfaceProfile";
        doc.SubsurfaceProfilePath = std::move(profilePath);
        doc.Nodes.clear();
        doc.Connections.clear();
        doc.Parameters.clear();

        MaterialGraphNode root{};
        root.ID = 1ull;
        root.Type = "PBRMasterOutput";
        root.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { 0.95f }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("AO", MaterialValueType::Float, { 1.0f })
        };

        MaterialGraphNode uv{};
        uv.ID = 2ull;
        uv.Type = "InputUV";
        uv.Outputs.push_back(MakePin("uv", MaterialValueType::Float2));

        MaterialGraphNode split{};
        split.ID = 3ull;
        split.Type = "Split";
        split.Inputs.push_back(MakePin("in", MaterialValueType::Float2, { 0.0f, 0.0f }));
        split.Outputs.push_back(MakePin("r", MaterialValueType::Float));
        split.Outputs.push_back(MakePin("g", MaterialValueType::Float));

        MaterialGraphNode whiteC{};
        whiteC.ID = 4ull;
        whiteC.Type = "Constant";
        whiteC.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 1.0f, 1.0f, 1.0f } } });
        whiteC.Outputs.push_back(MakePin("value", MaterialValueType::Float3));

        MaterialGraphNode blackC{};
        blackC.ID = 5ull;
        blackC.Type = "Constant";
        blackC.Properties.push_back({ "value", MaterialValue{ MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f } } });
        blackC.Outputs.push_back(MakePin("value", MaterialValueType::Float3));

        MaterialGraphNode branch{};
        branch.ID = 6ull;
        branch.Type = "Branch";
        branch.Inputs.push_back(MakePin("condition", MaterialValueType::Float, { 0.0f }));
        branch.Inputs.push_back(MakePin("true", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }));
        branch.Inputs.push_back(MakePin("false", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }));
        branch.Outputs.push_back(MakePin("result", MaterialValueType::Float3));

        doc.Nodes = { root, uv, split, whiteC, blackC, branch };
        doc.Connections.push_back({ { 2ull, "uv" }, { 3ull, "in" } });
        doc.Connections.push_back({ { 3ull, "r" }, { 6ull, "condition" } });
        doc.Connections.push_back({ { 4ull, "value" }, { 6ull, "true" } });
        doc.Connections.push_back({ { 5ull, "value" }, { 6ull, "false" } });
        doc.Connections.push_back({ { 6ull, "result" }, { 1ull, "BaseColor" } });
        return doc;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIBindlessRegistry::Get().Shutdown();
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuSubsurfaceProfile(RHI::RHIType backend, const char* tag, bool enableValidation, uint32_t perfFrames) {
        std::cout << "[SUBSURFACE_GPU] Starting " << tag << "\n";
        auto& device = RHI::RHIDevice::Get();
        RHI::RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = enableValidation;
        if (!device.Init(devDesc)) {
            std::cerr << "[WARN] Headless " << tag << " unavailable; skipping\n";
            return true;
        }
        JobSystem::Init();
        const std::filesystem::path shaderDir = std::filesystem::path(KITE_SOURCE_DIR) / "Engine" / "Resources" / "Shaders";
        RHI::RHIShaderLibrary::Get().SetShaderRootDirectory(shaderDir.string());
        if (!Check(RHI::RHIShaderCompiler::Get().Init(), std::string(tag) + ": RHIShaderCompiler::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }
        const uint64_t valBefore = RHI::GetRHIValidationErrorCount();

        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s12_sss_gpu_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        bool ok = true;
        constexpr uint32_t kW = 256u, kH = 128u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S12TestCol");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S12TestDep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadMesh = CreateFrontQuadMesh(2.0f, 1.0f);
        auto smallQuadMesh = CreateFrontQuadMesh(0.75f, 0.75f);
        auto sphereMesh = RHI::RHIMesh::CreateSphere(0.75f, 24u, 32u);
        ok &= Check(quadMesh && smallQuadMesh && sphereMesh, std::string(tag) + ": Mesh init failed");

        uint64_t frameNum = 10ull;

        auto makeSettings = [&](GeometryVisibilityMode route) {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableSkybox = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3; // Linear Bypass
            s.Gamma = 1.0f;
            s.UseExactSRGBOETF = false;
            s.Exposure = 1.0f;
            s.EnableSubsurfaceScattering = true;
            s.GeometryRouteMode = route;
            s.EnableBindlessMaterials = true;
            s.EnableDeferredLightingTileBinning = (route == GeometryVisibilityMode::VisibilityIndexed);
            return s;
        };

        auto renderView = [&](RenderWorld& w, const PerspectiveCamera& cam, RHI::RHITexture& cTex, RHI::RHITexture& dTex,
                              uint32_t vw, uint32_t vh, GeometryVisibilityMode route, uint64_t viewKey,
                              std::vector<uint8_t>* outPx, double* outSssMs = nullptr, uint32_t* outCharTiles = nullptr) -> bool {
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = vw;
            req.Height = vh;
            req.Camera = cam;
            req.Settings = makeSettings(route);
            req.ColorTarget = &cTex;
            req.DepthTarget = &dTex;
            req.ViewInstanceKey = viewKey;
            for (uint32_t wi = 0u; wi < 3u; ++wi) {
                req.CameraCut = (wi == 0u);
                req.ProfilerFrameIndex = frameNum++;
                if (!svc.RenderView(w, req).Success) return false;
            }
            req.CameraCut = false;
            req.ProfilerFrameIndex = frameNum++;
            if (!svc.RenderView(w, req).Success) return false;
            if (!device.WaitIdle()) return false;
            if (outSssMs && svc.GetSceneRendererForTest() && svc.GetSceneRendererForTest()->IsLastGPUTimestampValid()) {
                double sum = 0.0;
                for (const auto& p : svc.GetSceneRendererForTest()->GetLastGPUTimingFrame().Passes) {
                    if (p.Name == "SSSBlurH" || p.Name == "SSSBlurV") sum += p.Milliseconds;
                }
                *outSssMs = sum;
            }
            if (outCharTiles) {
                *outCharTiles = svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles;
            }
            return outPx ? ReadbackRGBA8Image(device, cTex, *outPx) : true;
        };

        // Write test profiles
        auto writeProf = [&](const std::string& rel, float mfpDist, glm::vec3 mfpCol, glm::vec3 sssCol,
                             glm::vec3 txCol, float r0, float r1, float mix) {
            SubsurfaceProfileDocument p = SubsurfaceProfileCodec::Create(rel);
            p.MeanFreePathDistance = mfpDist;
            p.MeanFreePathColor = mfpCol;
            p.SubsurfaceColor = sssCol;
            p.FalloffColor = mfpCol;
            p.TransmissionTintColor = txCol;
            p.DualSpecRoughness0 = r0;
            p.DualSpecRoughness1 = r1;
            p.DualSpecLobeMix = mix;
            p.ScatteringDistribution = 0.55f;
            return WriteTextFile(tempRoot / rel, SubsurfaceProfileCodec::Serialize(p));
        };

        const std::string profSmallRel = "Subsurface/SlabSmall.kiteasset";
        const std::string profLargeRel = "Subsurface/SlabLarge.kiteasset";
        const std::string profRedRel   = "Subsurface/SkinWarm.kiteasset";
        const std::string profBlueRel  = "Subsurface/WaxCool.kiteasset";
        ok &= Check(writeProf(profSmallRel, 0.03f, {1.0f, 0.8f, 0.7f}, {1.0f, 0.9f, 0.85f}, {1.0f, 0.2f, 0.1f}, 0.35f, 0.75f, 0.15f) &&
                    writeProf(profLargeRel, 0.09f, {1.0f, 0.8f, 0.7f}, {1.0f, 0.9f, 0.85f}, {1.0f, 0.2f, 0.1f}, 0.35f, 0.75f, 0.15f) &&
                    writeProf(profRedRel,   0.04f, {1.0f, 0.25f, 0.15f}, {0.96f, 0.55f, 0.42f}, {1.0f, 0.25f, 0.12f}, 0.32f, 0.78f, 0.20f) &&
                    writeProf(profBlueRel,  0.04f, {0.25f, 0.60f, 1.0f}, {0.45f, 0.72f, 0.96f}, {0.2f, 0.45f, 0.95f}, 0.40f, 0.82f, 0.10f),
                    std::string(tag) + ": Write temp profiles failed");

        const std::string matSmallRel = "Materials/SlabSmall.kiteasset";
        const std::string matLargeRel = "Materials/SlabLarge.kiteasset";
        {
            MaterialGraphDiagnostic gDiag{};
            std::string yA, yB;
            ok &= Check(MaterialGraph::Serialize(BuildStepLitSlabGraph("SlabSmall", profSmallRel, 531250ull), yA, &gDiag) &&
                        MaterialGraph::Serialize(BuildStepLitSlabGraph("SlabLarge", profLargeRel, 531251ull), yB, &gDiag) &&
                        WriteTextFile(tempRoot / matSmallRel, yA) &&
                        WriteTextFile(tempRoot / matLargeRel, yB),
                        std::string(tag) + ": Write step slab graphs failed");
        }

        // ---------------------------------------------------------------------
        // GPU Test 1: Step-lit calibration slab (Burley spread matches MeanFreePathDistance within 10%)
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(53.1301024f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 2.0f }); // Half-height at z=0 is 2.0*tan(26.565)=1.0 m -> exact 64 px/m (1/64 m per pixel!)

            auto measureHalfMaxBleedMeters = [&](const std::string& matPath, float& outBleedMeters) -> bool {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::vec3(0.0f, 0.0f, 1.0f);
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.70f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = quadMesh;
                mr.NativeView = quadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531201u;
                inst.StableUUID = 531201ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;
                RenderMaterialRecord matR{};
                matR.MaterialPath = matPath;
                matR.UseMaterialGraph = true;
                matR.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
                matR.ContentRevision = 1ull;
                w.EmplaceMeshInstance(inst, mr, matR);

                std::vector<uint8_t> px;
                if (!renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531201ull, &px)) {
                    return false;
                }
                const uint32_t row = kH / 2u;
                const uint32_t midX = kW / 2u;
                // Sample edge decay into the dark left half (x < midX), normalized by lit far-right plateau.
                const float litR = SampleRGB01(px, kW, kH, kW - 12u, row)[0];
                const float edgeR = SampleRGB01(px, kW, kH, midX - 1u, row)[0];
                if (litR < 0.05f || edgeR <= 1e-4f) return false;
                const float targetVal = 0.125f * litR;
                float crossX = 0.0f;
                for (uint32_t dx = 1u; dx < midX - 4u; ++dx) {
                    const float cur = SampleRGB01(px, kW, kH, midX - dx, row)[0];
                    if (cur <= targetVal) {
                        if (dx == 1u) {
                            crossX = 0.5f;
                        } else {
                            const float prev = SampleRGB01(px, kW, kH, midX - dx + 1u, row)[0];
                            const float t = (prev > cur) ? std::clamp((prev - targetVal) / (prev - cur), 0.0f, 1.0f) : 0.0f;
                            crossX = (static_cast<float>(dx) - 1.5f) + t;
                        }
                        break;
                    }
                }
                // 1 pixel = 1 / 64 m at z = 0
                outBleedMeters = crossX * (1.0f / 64.0f);
                return crossX > 0.5f;
            };

            float bleedSmall = 0.0f, bleedLarge = 0.0f;
            const bool slabOk = measureHalfMaxBleedMeters(matSmallRel, bleedSmall) &&
                                measureHalfMaxBleedMeters(matLargeRel, bleedLarge);
            const float ratio = (bleedSmall > 1e-5f) ? (bleedLarge / bleedSmall) : 0.0f;
            // Analytic 1D Burley CDF quarter-edge width ratio for 3x MFP is exact 3.0x (within 10%: [2.70, 3.30]),
            // and bleedSmall should be close to 0.06 m scale
            std::cout << "[STEP_SLAB] " << tag << " bleedSmall(0.03m)=" << std::fixed << std::setprecision(4)
                      << bleedSmall << "m bleedLarge(0.09m)=" << bleedLarge << "m ratio=" << ratio << "\n";
            ok &= Check(slabOk && ratio >= 2.70f && ratio <= 3.30f && bleedSmall > 0.01f,
                        std::string(tag) + ": Step-lit calibration slab spread ratio outside 10% tolerance of 3.0x");
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: Backlit ear / thin transmission vs thick geometry
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 3.5f });

            auto measureBacklit = [&](float thickness, std::array<float, 3>& outRGB) -> bool {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.0f, -1.0f)); // direction toward sun (behind +Z quad)
                sun.Color = { 1.0f, 0.98f, 0.95f };
                sun.Intensity = 4.0f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = smallQuadMesh;
                mr.NativeView = smallQuadMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531202u;
                inst.StableUUID = 531202ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;

                RHI::RHIMaterialDesc md{};
                md.Name = "EarTransTest";
                md.ShadingModel = RHI::RHIShadingModel::SolidColor;
                md.MaterialShadingModel = MaterialShadingModel::SubsurfaceProfile;
                md.SubsurfaceProfilePath = profRedRel;
                md.SubsurfaceOpacity = 1.0f;
                md.SubsurfaceThickness = thickness;
                md.BaseColor = { 0.85f, 0.72f, 0.64f, 1.0f };
                md.Roughness = 0.85f;
                md.Metallic = 0.0f;
                RenderMaterialRecord matR{};
                matR.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
                matR.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
                matR.SubsurfaceProfilePath = profRedRel;
                matR.SubsurfaceOpacity = 1.0f;
                matR.SubsurfaceThickness = thickness;
                matR.AlbedoColor = md.BaseColor;
                matR.Roughness = md.Roughness;
                w.EmplaceMeshInstance(inst, mr, matR);

                std::vector<uint8_t> px;
                if (!renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531201ull, &px)) {
                    return false;
                }
                outRGB = SampleRGB01(px, kW, kH, kW / 2u, kH / 2u);
                return true;
            };

            std::array<float, 3> thinRGB{}, thickRGB{};
            ok &= Check(measureBacklit(0.04f, thinRGB) && measureBacklit(0.90f, thickRGB),
                        std::string(tag) + ": Backlit ear render failed");
            std::cout << "[EAR_TRANSMISSION] " << tag << " thin=(" << thinRGB[0] << "," << thinRGB[1] << "," << thinRGB[2]
                      << ") thick=(" << thickRGB[0] << "," << thickRGB[1] << "," << thickRGB[2] << ")\n";
            ok &= Check(thinRGB[0] > thickRGB[0] + 0.05f && thinRGB[0] > thinRGB[2] * 2.0f,
                        std::string(tag) + ": Thin backlit transmission must be significantly stronger and reddish vs thick");
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: Dual-lobe skin specular response vs single-lobe baseline
        // ---------------------------------------------------------------------
        {
            const std::string profDualRel = "Subsurface/DualSpecTest.kiteasset";
            const std::string profSingleRel = "Subsurface/SingleSpecTest.kiteasset";
            ok &= Check(writeProf(profDualRel, 0.012f, {1.0f, 0.35f, 0.22f}, {0.9f, 0.75f, 0.68f}, {1.0f, 0.26f, 0.14f}, 0.20f, 0.90f, 0.45f) &&
                        writeProf(profSingleRel, 0.012f, {1.0f, 0.35f, 0.22f}, {0.9f, 0.75f, 0.68f}, {1.0f, 0.26f, 0.14f}, 0.20f, 0.20f, 0.00f),
                        std::string(tag) + ": Write dual-lobe profiles failed");

            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 2.2f });

            auto renderSpec = [&](const std::string& pPath, std::vector<uint8_t>& outPx) -> bool {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.35f, 0.35f, 0.86f));
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.45f;
                w.DirectionalLight = sun;

                RenderMeshRecord mr{};
                mr.NativeMesh = sphereMesh;
                mr.NativeView = sphereMesh->CaptureView();
                RenderMeshInstance inst{};
                inst.EntityID = 531203u;
                inst.StableUUID = 531203ull;
                inst.WorldTransform = glm::mat4(1.0f);
                inst.PrevWorldTransform = inst.WorldTransform;

                RHI::RHIMaterialDesc md{};
                md.Name = "SpecSphere";
                md.ShadingModel = RHI::RHIShadingModel::SolidColor;
                md.MaterialShadingModel = MaterialShadingModel::SubsurfaceProfile;
                md.SubsurfaceProfilePath = pPath;
                md.BaseColor = { 0.15f, 0.12f, 0.10f, 1.0f };
                md.Roughness = 0.50f;
                RenderMaterialRecord matR{};
                matR.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
                matR.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
                matR.SubsurfaceProfilePath = pPath;
                matR.AlbedoColor = md.BaseColor;
                matR.Roughness = md.Roughness;
                w.EmplaceMeshInstance(inst, mr, matR);
                return renderView(w, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531201ull, &outPx);
            };

            std::vector<uint8_t> dualPx, singlePx;
            const bool renderSpecOk = Check(renderSpec(profDualRel, dualPx) && renderSpec(profSingleRel, singlePx),
                                            std::string(tag) + ": Dual-lobe specular render failed");
            ok &= renderSpecOk;
            if (renderSpecOk && dualPx.size() == singlePx.size()) {
                double maxDiff = 0.0, meanDiff = 0.0;
                const size_t n = dualPx.size() / 4u;
                for (size_t i = 0u; i < n; ++i) {
                    const double d = std::abs(static_cast<double>(dualPx[i * 4u]) - static_cast<double>(singlePx[i * 4u])) / 255.0;
                    maxDiff = (std::max)(maxDiff, d);
                    meanDiff += d / static_cast<double>(n);
                }
                std::cout << "[DUAL_LOBE_SPEC] " << tag << " maxDiff=" << maxDiff << " meanDiff=" << meanDiff << "\n";
                ok &= Check(maxDiff > 0.02, std::string(tag) + ": Dual-lobe skin specular must measurably alter highlight vs single-lobe");
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 4: Profile isolation (SSP_DefaultSkin vs SSP_Wax on adjacent meshes)
        // ---------------------------------------------------------------------
        {
            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(kW) / static_cast<float>(kH), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 3.0f });

            auto buildAdjacentWorld = [&](const std::string& leftProf, const std::string& rightProf) {
                RenderWorld w;
                w.Skybox.Authored = true;
                w.Skybox.Enabled = false;
                w.Skybox.EnvironmentLighting = false;
                RenderDirectionalLight sun{};
                sun.Direction = { 0.0f, 0.0f, 1.0f };
                sun.Color = { 1.0f, 1.0f, 1.0f };
                sun.Intensity = 0.65f;
                w.DirectionalLight = sun;

                auto addMesh = [&](uint32_t eid, float tx, const std::string& pPath) {
                    RenderMeshRecord mr{};
                    mr.NativeMesh = smallQuadMesh;
                    mr.NativeView = smallQuadMesh->CaptureView();
                    RenderMeshInstance inst{};
                    inst.EntityID = eid;
                    inst.StableUUID = eid;
                    inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(tx, 0.0f, 0.0f));
                    inst.PrevWorldTransform = inst.WorldTransform;
                    RHI::RHIMaterialDesc md{};
                    md.Name = pPath;
                    md.ShadingModel = RHI::RHIShadingModel::SolidColor;
                    md.MaterialShadingModel = MaterialShadingModel::SubsurfaceProfile;
                    md.SubsurfaceProfilePath = pPath;
                    md.BaseColor = { 0.9f, 0.9f, 0.9f, 1.0f };
                    md.Roughness = 0.85f;
                    RenderMaterialRecord matR{};
                    matR.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(md);
                    matR.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
                    matR.SubsurfaceProfilePath = pPath;
                    matR.AlbedoColor = md.BaseColor;
                    matR.Roughness = md.Roughness;
                    w.EmplaceMeshInstance(inst, mr, matR);
                };
                addMesh(531210u, -0.76f, leftProf);
                addMesh(531211u,  0.76f, rightProf);
                return w;
            };

            RenderWorld wMixed = buildAdjacentWorld(profRedRel, profBlueRel);
            RenderWorld wBothBlue = buildAdjacentWorld(profBlueRel, profBlueRel);
            std::vector<uint8_t> mixedPx, bluePx;
            const bool isoOk = Check(renderView(wMixed, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531201ull, &mixedPx) &&
                                     renderView(wBothBlue, cam, colTex, depTex, kW, kH, GeometryVisibilityMode::VisibilityIndexed, 0x531201ull, &bluePx),
                                     std::string(tag) + ": Adjacent profile isolation render failed");
            ok &= isoOk;
            if (isoOk) {
                const auto leftMixed = SampleRGB01(mixedPx, kW, kH, kW / 4u, kH / 2u);
                const auto rightMixed = SampleRGB01(mixedPx, kW, kH, (3u * kW) / 4u, kH / 2u);
                const auto rightBothBlue = SampleRGB01(bluePx, kW, kH, (3u * kW) / 4u, kH / 2u);
                const float crossDelta = std::abs(rightMixed[0] - rightBothBlue[0]) +
                                         std::abs(rightMixed[1] - rightBothBlue[1]) +
                                         std::abs(rightMixed[2] - rightBothBlue[2]);
                std::cout << "[PROFILE_ISOLATION] " << tag
                          << " leftWarm=(" << leftMixed[0] << "," << leftMixed[2] << ")"
                          << " rightCool=(" << rightMixed[0] << "," << rightMixed[2] << ")"
                          << " crossDelta=" << crossDelta << "\n";
                ok &= Check(leftMixed[0] > leftMixed[2] + 0.05f && rightMixed[2] >= rightMixed[0] && crossDelta <= 0.02f,
                            std::string(tag) + ": Profile isolation failed across 64x4 atlas slots");
            }
        }

        // Release 256x128 view resources and idle device before allocating 1080p targets
        if (svc.GetSceneRendererForTest()) {
            svc.GetSceneRendererForTest()->RetireView(0x531201ull);
        }
        colTex.Shutdown();
        depTex.Shutdown();
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": WaitIdle before 1080p test failed");

        // ---------------------------------------------------------------------
        // GPU Test 5: 1080p 30%-coverage VisBuffer CharacterTiles + SSS GPU pass time
        // ---------------------------------------------------------------------
        {
            constexpr uint32_t k1080W = 1920u, k1080H = 1080u;
            RHI::RHITexture col1080, dep1080;
            auto cd1080 = RHI::RHITextureDesc::RenderTarget2D(k1080W, k1080H, RHI::RHITextureFormat::RGBA8_UNORM, "S12PerfCol1080");
            cd1080.Usage = cd1080.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
            ok &= Check(col1080.Init(cd1080) &&
                        dep1080.Init(RHI::RHITextureDesc::DepthStencil2D(k1080W, k1080H, RHI::RHITextureFormat::D32_FLOAT, "S12PerfDep1080")),
                        std::string(tag) + ": 1080p target init failed");

            PerspectiveCamera cam;
            cam.SetPerspective(45.0f, static_cast<float>(k1080W) / static_cast<float>(k1080H), 0.1f, 50.0f);
            cam.SetPosition({ 0.0f, 0.0f, 3.0f });

            RenderWorld perfWorld;
            perfWorld.Skybox.Authored = true;
            perfWorld.Skybox.Enabled = false;
            perfWorld.Skybox.EnvironmentLighting = false;
            RenderDirectionalLight sun{};
            sun.Direction = glm::normalize(glm::vec3(0.2f, 0.4f, 0.9f));
            sun.Color = { 1.0f, 0.96f, 0.92f };
            sun.Intensity = 2.5f;
            perfWorld.DirectionalLight = sun;

            auto perfQuad = CreateFrontQuadMesh(1.23f, 0.66f); // ~30% viewport coverage at z=3.0, fov=45deg
            ok &= Check(perfQuad != nullptr, std::string(tag) + ": perfQuad init failed");
            RenderMeshRecord mr{};
            mr.NativeMesh = perfQuad;
            mr.NativeView = perfQuad->CaptureView();
            RenderMeshInstance inst{};
            inst.EntityID = 531220u;
            inst.StableUUID = 531220ull;
            inst.WorldTransform = glm::mat4(1.0f);
            inst.PrevWorldTransform = inst.WorldTransform;
            RenderMaterialRecord matR{};
            matR.MaterialPath = BuiltinMasterMaterials::kSkin;
            matR.UseMaterialGraph = true;
            matR.ShadingModelUE = MaterialShadingModel::SubsurfaceProfile;
            matR.SubsurfaceProfilePath = BuiltinSubsurfaceProfiles::kDefaultSkin;
            matR.ContentRevision = 1ull;
            perfWorld.EmplaceMeshInstance(inst, mr, matR);

            double sssMs = 0.0;
            uint32_t charTiles = 0u;
            {
                ViewRequest perfReq{};
                perfReq.Kind = RenderViewKind::Main;
                perfReq.Width = k1080W;
                perfReq.Height = k1080H;
                perfReq.Camera = cam;
                perfReq.Settings = makeSettings(GeometryVisibilityMode::VisibilityIndexed);
                perfReq.ColorTarget = &col1080;
                perfReq.DepthTarget = &dep1080;
                perfReq.ViewInstanceKey = 0x531206ull;
                const uint32_t warmupFrames = enableValidation ? 2u : 6u;
                const uint32_t measureFrames = (perfFrames > 0u) ? perfFrames : (enableValidation ? 2u : 8u);
                std::vector<double> samples;
                samples.reserve(measureFrames);
                for (uint32_t fi = 0u; fi < warmupFrames + measureFrames; ++fi) {
                    perfReq.CameraCut = (fi == 0u);
                    perfReq.ProfilerFrameIndex = frameNum++;
                    ok &= Check(svc.RenderView(perfWorld, perfReq).Success,
                                std::string(tag) + ": 1080p M_Skin VisBuffer render failed");
                    if (fi >= warmupFrames && svc.GetSceneRendererForTest() &&
                        svc.GetSceneRendererForTest()->IsLastGPUTimestampValid()) {
                        double hMs = 0.0, vMs = 0.0;
                        for (const auto& p : svc.GetSceneRendererForTest()->GetLastGPUTimingFrame().Passes) {
                            if (p.Name == "SSSBlurH") hMs = p.Milliseconds;
                            else if (p.Name == "SSSBlurV") vMs = p.Milliseconds;
                        }
                        samples.push_back(hMs + vMs);
                    }
                    charTiles = (std::max)(charTiles, svc.GetLastFrameDiagnostics().DeferredTileBinningTelemetry.CharacterTiles);
                    if (enableValidation) {
                        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Per-frame WaitIdle during 1080p perf test failed");
                    }
                }
                ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": WaitIdle after 1080p perf frames failed");
                if (!samples.empty()) {
                    std::sort(samples.begin(), samples.end());
                    sssMs = samples[samples.size() / 2u];
                }
            }
            std::cout << "[SSS_PERF_1080P] " << tag
                      << " validation=" << (enableValidation ? 1 : 0)
                      << " CharacterTiles=" << charTiles
                      << " SSS_GPU_Ms=" << std::fixed << std::setprecision(3) << sssMs << " ms\n";
            ok &= Check(charTiles > 0u, std::string(tag) + ": M_Skin VisBuffer expected CharacterTiles > 0");
            ok &= Check(sssMs > 0.0, std::string(tag) + ": SSS GPU timestamp expected > 0.0 ms");
#if defined(NDEBUG)
            if (!enableValidation) {
                ok &= Check(sssMs <= 0.8, std::string(tag) + ": Release 1080p 30% SSS GPU pass exceeded 0.8 ms budget (" +
                            std::to_string(sssMs) + " ms)");
            }
#endif
            if (svc.GetSceneRendererForTest()) {
                svc.GetSceneRendererForTest()->RetireView(0x531206ull);
            }
            col1080.Shutdown();
            dep1080.Shutdown();
        }

        std::filesystem::remove_all(tempRoot, ec);
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuSubsurfaceProfile(" : "[FAIL] TestGpuSubsurfaceProfile(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    uint32_t perfFrames = 0u;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--frames" && (i + 1) < argc) {
            perfFrames = static_cast<uint32_t>(std::max(1, std::atoi(argv[++i])));
        } else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    RegisterCoreEngineSubsystems();
    auto& subsystems = EngineSubsystemRegistry::Get();
    std::string subErr;
    if (!Check(subsystems.InitAll(&subErr), "EngineSubsystemRegistry::InitAll failed: " + subErr)) {
        return 1;
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuSubsurfaceProfile(), "TestCpuSubsurfaceProfile");
    }
    if (runGpu) {
        if (runD3D12) {
            ok &= Check(TestGpuSubsurfaceProfile(RHI::RHIType::Direct3D12, "D3D12", enableValidation, perfFrames),
                        "TestGpuSubsurfaceProfile(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuSubsurfaceProfile(RHI::RHIType::Vulkan, "Vulkan", enableValidation, perfFrames),
                        "TestGpuSubsurfaceProfile(Vulkan)");
        }
    }
    subsystems.ShutdownAll();
    return ok ? 0 : 1;
}
