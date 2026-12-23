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

#include <Kite/FileSystem.hpp>
#include <Kite/JobSystem.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RenderService.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/ResolvedSurface.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/Types.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHIShaderLibrary.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
    using namespace Kite;

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    bool ApproxVec3(const std::array<float, 3>& actual, const std::array<float, 3>& expected, float tol) {
        return std::abs(actual[0] - expected[0]) <= tol &&
               std::abs(actual[1] - expected[1]) <= tol &&
               std::abs(actual[2] - expected[2]) <= tol;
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

    MaterialGraphPin MakePin(std::string name, MaterialValueType type, std::vector<float> def = {}) {
        MaterialGraphPin p;
        p.Name = std::move(name);
        p.Type = type;
        if (!def.empty()) {
            p.Default = MaterialValue{ type, std::move(def) };
        }
        return p;
    }

    MaterialGraphDocument MakeEmissiveSurfaceDoc(
        uint64_t id,
        std::string name,
        std::string blendMode,
        std::string cullMode,
        bool depthWrite,
        int32_t sortPriority,
        std::array<float, 3> baseColor,
        std::array<float, 3> emission,
        float opacity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Domain = "Surface";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = DeriveSurfaceTypeFromBlendMode(blendMode);
        doc.BlendMode = std::move(blendMode);
        doc.CullMode = std::move(cullMode);
        doc.DepthWrite = depthWrite;
        doc.SortPriority = sortPriority;

        MaterialGraphNode outNode;
        outNode.ID = 1u;
        outNode.Type = "PBRMasterOutput";
        outNode.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { baseColor[0], baseColor[1], baseColor[2] }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { 0.5f }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { emission[0], emission[1], emission[2] }),
            MakePin("AO", MaterialValueType::Float, { 1.0f }),
            MakePin("Opacity", MaterialValueType::Float, { opacity })
        };
        doc.Nodes = { std::move(outNode) };
        return doc;
    }

    MaterialGraphDocument MakeTwoSidedSignDoc(
        uint64_t id,
        std::string name,
        std::array<float, 3> frontEmission,
        std::array<float, 3> backEmission,
        float opacity) {
        MaterialGraphDocument doc = MaterialGraph::Create(std::move(name));
        doc.Identity = id;
        doc.SchemaVersion = 2u;
        doc.Domain = "Surface";
        doc.ShadingModel = "DefaultLit";
        doc.SurfaceType = "Transparent";
        doc.BlendMode = "Translucent";
        doc.CullMode = "None";
        doc.DepthWrite = false;
        doc.SortPriority = 0;

        MaterialGraphNode frontFace;
        frontFace.ID = 10u;
        frontFace.Type = "IsFrontFace";
        frontFace.Outputs = { MakePin("isFrontFace", MaterialValueType::Float) };

        MaterialGraphNode lerpNode;
        lerpNode.ID = 11u;
        lerpNode.Type = "Lerp";
        lerpNode.Inputs = {
            MakePin("a", MaterialValueType::Float3, { backEmission[0], backEmission[1], backEmission[2] }),
            MakePin("b", MaterialValueType::Float3, { frontEmission[0], frontEmission[1], frontEmission[2] }),
            MakePin("alpha", MaterialValueType::Float, { 0.5f })
        };
        lerpNode.Outputs = { MakePin("result", MaterialValueType::Float3) };

        MaterialGraphNode outNode;
        outNode.ID = 1u;
        outNode.Type = "PBRMasterOutput";
        outNode.Inputs = {
            MakePin("BaseColor", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("Metallic", MaterialValueType::Float, { 0.0f }),
            MakePin("Roughness", MaterialValueType::Float, { 0.5f }),
            MakePin("Normal", MaterialValueType::Float3, { 0.0f, 0.0f, 1.0f }),
            MakePin("Emission", MaterialValueType::Float3, { 0.0f, 0.0f, 0.0f }),
            MakePin("AO", MaterialValueType::Float, { 1.0f }),
            MakePin("Opacity", MaterialValueType::Float, { opacity })
        };

        doc.Nodes = { std::move(frontFace), std::move(lerpNode), std::move(outNode) };
        doc.Connections = {
            MaterialGraphConnection{ { 10u, "isFrontFace" }, { 11u, "alpha" } },
            MaterialGraphConnection{ { 11u, "result" }, { 1u, "Emission" } }
        };
        return doc;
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
        rbDesc.DebugName = "S16ReadbackRGBA8";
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
        if (!cmd.SubmitAsync(tok, device.GetGraphicsQueue()) || !device.WaitForCompletion(tok, 8000u)) return false;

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

    double ComputePSNR(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
        if (a.size() != b.size() || a.empty()) return 0.0;
        const size_t n = a.size() / 4u;
        double mse = 0.0;
        for (size_t i = 0u; i < n; ++i) {
            for (size_t c = 0u; c < 3u; ++c) {
                const double diff = static_cast<double>(a[i * 4u + c]) - static_cast<double>(b[i * 4u + c]);
                mse += diff * diff;
            }
        }
        mse /= static_cast<double>(n * 3u);
        if (mse <= 1e-12) return 120.0;
        return 10.0 * std::log10((255.0 * 255.0) / mse);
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
        std::vector<uint32_t> indices = { 0u, 1u, 2u, 0u, 2u, 3u };
        auto mesh = std::make_shared<RHI::RHIMesh>();
        if (!mesh->Init(verts, indices, "S16FrontQuad")) return nullptr;
        return mesh;
    }

    bool TestCpuTranslucencyBlendAndSort() {
        bool ok = true;

        // 1. SurfaceType enum, string roundtrip, and IsTranslucentSurfaceType
        {
            const std::array<std::pair<SurfaceType, const char*>, 7> kCases = {{
                { SurfaceType::Opaque, "Opaque" },
                { SurfaceType::Cutout, "Cutout" },
                { SurfaceType::Transparent, "Transparent" },
                { SurfaceType::Additive, "Additive" },
                { SurfaceType::Modulate, "Modulate" },
                { SurfaceType::AlphaComposite, "AlphaComposite" },
                { SurfaceType::AlphaHoldout, "AlphaHoldout" }
            }};
            for (const auto& [st, name] : kCases) {
                ok &= Check(std::string(SurfaceTypeToString(st)) == name,
                            std::string("SurfaceTypeToString mismatch for ") + name);
                ok &= Check(StringToSurfaceType(name) == st,
                            std::string("StringToSurfaceType mismatch for ") + name);
                const bool expectTranslucent = (static_cast<uint32_t>(st) >= static_cast<uint32_t>(SurfaceType::Transparent));
                ok &= Check(IsTranslucentSurfaceType(st) == expectTranslucent,
                            std::string("IsTranslucentSurfaceType mismatch for ") + name);
            }
            ok &= Check(StringToSurfaceType("Translucent") == SurfaceType::Transparent,
                        "StringToSurfaceType('Translucent') alias mismatch");
            ok &= Check(StringToSurfaceType("Masked") == SurfaceType::Cutout,
                        "StringToSurfaceType('Masked') alias mismatch");
        }

        // 2. RHI hardware blend attachment descriptors
        {
            const auto mod = RHI::RHIBlendAttachmentDesc::ForSurfaceType(SurfaceType::Modulate);
            ok &= Check(mod.BlendEnabled &&
                        mod.SrcColor == nri::BlendFactor::DST_COLOR &&
                        mod.DstColor == nri::BlendFactor::ZERO &&
                        mod.SrcAlpha == nri::BlendFactor::ZERO &&
                        mod.DstAlpha == nri::BlendFactor::ONE,
                        "Modulate hardware blend factors mismatch");

            const auto comp = RHI::RHIBlendAttachmentDesc::ForSurfaceType(SurfaceType::AlphaComposite);
            ok &= Check(comp.BlendEnabled &&
                        comp.SrcColor == nri::BlendFactor::ONE &&
                        comp.DstColor == nri::BlendFactor::ONE_MINUS_SRC_ALPHA &&
                        comp.SrcAlpha == nri::BlendFactor::ONE &&
                        comp.DstAlpha == nri::BlendFactor::ONE_MINUS_SRC_ALPHA,
                        "AlphaComposite hardware blend factors mismatch");

            const auto hold = RHI::RHIBlendAttachmentDesc::ForSurfaceType(SurfaceType::AlphaHoldout);
            ok &= Check(hold.BlendEnabled &&
                        hold.SrcColor == nri::BlendFactor::ZERO &&
                        hold.DstColor == nri::BlendFactor::ONE_MINUS_SRC_ALPHA &&
                        hold.SrcAlpha == nri::BlendFactor::ZERO &&
                        hold.DstAlpha == nri::BlendFactor::ONE_MINUS_SRC_ALPHA,
                        "AlphaHoldout hardware blend factors mismatch");
        }

        // 3. Schema v2 roundtrip, SemanticKey sensitivity, HLSL lowering, bindless/VisBuffer opt-out, SortPriority propagation
        {
            const std::array<std::pair<const char*, uint32_t>, 3> kExtended = {{
                { "Modulate", 4u },
                { "AlphaComposite", 5u },
                { "AlphaHoldout", 6u }
            }};
            for (const auto& [blendName, surfaceId] : kExtended) {
                MaterialGraphDocument doc = MakeEmissiveSurfaceDoc(
                    531600ull + surfaceId, std::string("M_") + blendName,
                    blendName, "Back", false, 7,
                    { 0.5f, 0.4f, 0.3f }, { 0.1f, 0.2f, 0.3f }, 0.6f);

                std::string yaml;
                MaterialGraphDiagnostic diag{};
                ok &= Check(MaterialGraph::Serialize(doc, yaml, &diag),
                            std::string("Serialize failed for ") + blendName + ": " + diag.Message);
                MaterialGraphDocument parsed{};
                ok &= Check(MaterialGraph::Parse(yaml, parsed, &diag),
                            std::string("Parse failed for ") + blendName + ": " + diag.Message);
                ok &= Check(parsed.SchemaVersion == 2u && parsed.BlendMode == blendName && parsed.SortPriority == 7 && !parsed.DepthWrite,
                            std::string("Schema v2 roundtrip mismatch for ") + blendName);

                MaterialGraphIR irA{}, irB{};
                ok &= Check(MaterialGraph::Validate(parsed, irA, &diag),
                            std::string("Validate failed for ") + blendName + ": " + diag.Message);
                parsed.SortPriority = -3;
                ok &= Check(MaterialGraph::Validate(parsed, irB, &diag),
                            std::string("Validate (sort=-3) failed for ") + blendName + ": " + diag.Message);
                ok &= Check(irA.SortPriority == 7 && irB.SortPriority == -3 && irA.SemanticKey != irB.SemanticKey,
                            std::string("SortPriority SemanticKey sensitivity failed for ") + blendName);

                MaterialHLSLSource hlsl{};
                ok &= Check(MaterialGraphHLSL::Lower(parsed, hlsl, &diag),
                            std::string("Lower failed for ") + blendName + ": " + diag.Message);
                const std::string expectedToken = "surface.SurfaceType = " + std::to_string(surfaceId) + "u;";
                ok &= Check(hlsl.SurfaceFunction.find(expectedToken) != std::string::npos,
                            std::string("HLSL missing '") + expectedToken + "' for " + blendName);

                MaterialGraphBindlessEligibility bindlessElig{};
                const bool bindlessOk = MaterialGraphHLSL::EvaluateBindlessEligibility(parsed, bindlessElig, &diag);
                ok &= Check(!bindlessOk && !bindlessElig.Eligible,
                            std::string("Extended blend mode must opt out of bindless: ") + blendName);
                MaterialGraphBindlessEligibility visElig{};
                const bool visOk = MaterialGraphHLSL::EvaluateBindlessComputeEligibility(parsed, visElig, &diag);
                ok &= Check(!visOk && !visElig.Eligible,
                            std::string("Extended blend mode must opt out of VisBuffer: ") + blendName);

                RHI::RHIMaterialDesc desc{};
                desc.SurfaceType = StringToSurfaceType(blendName);
                desc.DepthWrite = false;
                desc.SortPriority = 12;
                const auto resolved = MaterialResolver::Resolve(RHI::RHIMaterial(desc));
                ok &= Check(resolved.Valid && resolved.Surface == StringToSurfaceType(blendName) && resolved.SortPriority == 12,
                            std::string("MaterialResolver failed to preserve SurfaceType/SortPriority for ") + blendName);
            }
        }

        std::cout << (ok ? "[PASS] TestCpuTranslucencyBlendAndSort\n" : "[FAIL] TestCpuTranslucencyBlendAndSort\n");
        return ok;
    }

    void CleanupGpuSubsystems() {
        RHI::RHIPipelineCache::Get().Clear();
        if (RHI::RHIDevice::Get().IsInitialized()) RHI::RHIDevice::Get().Shutdown();
        if (RHI::RHIShaderCompiler::Get().IsInitialized()) RHI::RHIShaderCompiler::Get().Shutdown();
        if (JobSystem::IsInitialized() && JobSystem::IsMainThread()) JobSystem::Shutdown();
    }

    bool TestGpuTranslucencyBlendAndSort(RHI::RHIType backend,
                                         const char* tag,
                                         bool enableValidation,
                                         std::vector<uint8_t>* outHeroRGBA) {
        std::cout << "[S16_GPU] Starting " << tag << "\n";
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
        bool ok = true;

        auto& svc = RenderService::Get();
        if (!Check(svc.Init(), std::string(tag) + ": RenderService::Init failed")) {
            CleanupGpuSubsystems();
            return false;
        }

        const std::filesystem::path tempRoot =
            std::filesystem::temp_directory_path() / (std::string("kite_s16_blend_sort_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
        ScopedAssetDir scopedDir(tempRoot);

        auto saveDoc = [&](const char* fileName, const MaterialGraphDocument& doc) -> bool {
            MaterialGraphDiagnostic diag{};
            if (!MaterialGraph::Save(tempRoot / fileName, doc, &diag)) {
                std::cerr << "[FAIL] Save " << fileName << ": " << diag.Message << "\n";
                return false;
            }
            return true;
        };

        ok &= saveDoc("M_Backdrop864.kiteasset", MakeEmissiveSurfaceDoc(
            531610ull, "M_Backdrop864", "Opaque", "Back", true, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.8f, 0.6f, 0.4f }, 1.0f));
        ok &= saveDoc("M_Backdrop222.kiteasset", MakeEmissiveSurfaceDoc(
            531611ull, "M_Backdrop222", "Opaque", "Back", true, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.2f, 0.2f, 0.2f }, 1.0f));
        ok &= saveDoc("M_Modulate.kiteasset", MakeEmissiveSurfaceDoc(
            531612ull, "M_Modulate", "Modulate", "Back", false, 0,
            { 0.5f, 0.25f, 1.0f }, { 0.0f, 0.0f, 0.0f }, 1.0f));
        ok &= saveDoc("M_AlphaComposite.kiteasset", MakeEmissiveSurfaceDoc(
            531613ull, "M_AlphaComposite", "AlphaComposite", "Back", false, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.2f, 0.4f, 0.6f }, 0.5f));
        ok &= saveDoc("M_AlphaHoldout.kiteasset", MakeEmissiveSurfaceDoc(
            531614ull, "M_AlphaHoldout", "AlphaHoldout", "Back", false, 0,
            { 0.9f, 0.2f, 0.1f }, { 0.5f, 0.5f, 0.5f }, 0.75f));
        ok &= saveDoc("M_LegacyTransparent.kiteasset", MakeEmissiveSurfaceDoc(
            531615ull, "M_LegacyTransparent", "Translucent", "Back", false, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.2f, 0.8f, 0.1f }, 0.5f));
        ok &= saveDoc("M_LegacyAdditive.kiteasset", MakeEmissiveSurfaceDoc(
            531616ull, "M_LegacyAdditive", "Additive", "Back", false, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.1f, 0.2f, 0.3f }, 1.0f));
        ok &= saveDoc("M_SortRedP0.kiteasset", MakeEmissiveSurfaceDoc(
            531617ull, "M_SortRedP0", "Translucent", "Back", false, 0,
            { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 0.5f));
        ok &= saveDoc("M_SortBlueP0.kiteasset", MakeEmissiveSurfaceDoc(
            531618ull, "M_SortBlueP0", "Translucent", "Back", false, 0,
            { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0.5f));
        ok &= saveDoc("M_SortRedP10.kiteasset", MakeEmissiveSurfaceDoc(
            531619ull, "M_SortRedP10", "Translucent", "Back", false, 10,
            { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 0.5f));
        ok &= saveDoc("M_TwoSidedCube.kiteasset", MakeTwoSidedSignDoc(
            531620ull, "M_TwoSidedCube",
            { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0.5f));
        if (!ok) {
            std::filesystem::remove_all(tempRoot, ec);
            svc.Shutdown();
            CleanupGpuSubsystems();
            return false;
        }

        constexpr uint32_t kW = 128u, kH = 128u;
        RHI::RHITexture colTex, depTex;
        auto colDesc = RHI::RHITextureDesc::RenderTarget2D(kW, kH, RHI::RHITextureFormat::RGBA8_UNORM, "S16Col");
        colDesc.Usage = colDesc.Usage | RHI::RHITextureUsage::ShaderResource | RHI::RHITextureUsage::CopySource;
        ok &= Check(colTex.Init(colDesc) &&
                    depTex.Init(RHI::RHITextureDesc::DepthStencil2D(kW, kH, RHI::RHITextureFormat::D32_FLOAT, "S16Dep")),
                    std::string(tag) + ": RenderTarget init failed");

        auto quadBackdrop = CreateFrontQuadMesh(8.0f, 8.0f);
        auto quadOverlay = CreateFrontQuadMesh(4.0f, 4.0f);
        auto cubeTwoSided = RHI::RHIMesh::CreateCube(2.0f);
        ok &= Check(quadBackdrop && quadOverlay && cubeTwoSided, std::string(tag) + ": Mesh init failed");

        PerspectiveCamera cam;
        cam.SetPerspective(45.0f, 1.0f, 0.1f, 50.0f);
        cam.SetPosition({ 0.0f, 0.0f, 4.0f });

        uint64_t frameNum = 10ull;
        auto makeSettings = [&]() {
            SceneRenderSettings s = TestSupport::MakeMinimalRenderSettings();
            s.EnableShadows = false;
            s.EnableVirtualShadowMaps = false;
            s.EnableTAA = false;
            s.EnableSkybox = false;
            s.EnableVolumetricFog = false;
            s.EnableToneMapping = true;
            s.ToneMappingMode = 3; // Linear bypass
            s.Gamma = 1.0f;
            s.UseExactSRGBOETF = false;
            s.Exposure = 1.0f;
            s.GeometryRouteMode = GeometryVisibilityMode::VisibilityIndexed;
            s.EnableBindlessMaterials = true;
            return s;
        };

        auto renderCenter = [&](RenderWorld& w, uint64_t viewKey, std::array<float, 3>& outCenter, std::vector<uint8_t>* outRGBA = nullptr) -> bool {
            ViewRequest req{};
            req.Kind = RenderViewKind::Main;
            req.Width = kW;
            req.Height = kH;
            req.Camera = cam;
            req.Settings = makeSettings();
            req.ColorTarget = &colTex;
            req.DepthTarget = &depTex;
            req.ViewInstanceKey = viewKey;
            for (uint32_t i = 0u; i < 2u; ++i) {
                req.CameraCut = (i == 0u);
                req.ProfilerFrameIndex = frameNum++;
                if (!svc.RenderView(w, req).Success) return false;
                if (!device.WaitIdle(15000u)) return false;
            }
            std::vector<uint8_t> rgba;
            if (!ReadbackRGBA8Image(device, colTex, rgba)) return false;
            outCenter = SampleRGB01(rgba, kW, kH, kW / 2u, kH / 2u);
            if (outRGBA) *outRGBA = std::move(rgba);
            return true;
        };

        auto configureWorldLight = [](RenderWorld& w, bool sunOn) {
            w.Skybox.Authored = true;
            w.Skybox.Enabled = false;
            w.Skybox.EnvironmentLighting = false;
            if (sunOn) {
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.2f, 1.0f));
                sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
                sun.Intensity = 0.5f;
                w.DirectionalLight = sun;
            } else {
                w.DirectionalLight.reset();
            }
        };

        auto addGraphMesh = [&](RenderWorld& w, uint32_t id, const std::shared_ptr<RHI::RHIMesh>& mesh, float zPos, const char* matPath) {
            RenderMeshRecord mr{};
            mr.NativeMesh = mesh;
            mr.NativeView = mesh->CaptureView();
            RenderMeshInstance inst{};
            inst.EntityID = id;
            inst.StableUUID = static_cast<Kite::UUID>(id);
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, zPos));
            inst.PrevWorldTransform = inst.WorldTransform;
            RenderMaterialRecord mat{};
            mat.MaterialPath = matPath;
            mat.UseMaterialGraph = true;
            mat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(inst, mr, mat);
        };

        auto addBuiltinMesh = [&](RenderWorld& w, uint32_t id, const std::shared_ptr<RHI::RHIMesh>& mesh, float zPos, const RHI::RHIMaterialDesc& desc) {
            RenderMeshRecord mr{};
            mr.NativeMesh = mesh;
            mr.NativeView = mesh->CaptureView();
            RenderMeshInstance inst{};
            inst.EntityID = id;
            inst.StableUUID = static_cast<Kite::UUID>(id);
            inst.WorldTransform = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, zPos));
            inst.PrevWorldTransform = inst.WorldTransform;
            RenderMaterialRecord mat{};
            mat.RHIMaterialAsset = std::make_shared<RHI::RHIMaterial>(desc);
            mat.SortPriority = desc.SortPriority;
            mat.ContentRevision = 1ull;
            w.EmplaceMeshInstance(inst, mr, mat);
        };

        constexpr float kTol = 0.02f;

        // ---------------------------------------------------------------------
        // GPU Test 1: [BLEND_ANALYTIC_GRAPH] All 5 blend modes via MaterialGraph
        // ---------------------------------------------------------------------
        {
            struct Case {
                const char* Name;
                const char* MatPath;
                bool SunOn;
                std::array<float, 3> Expected;
                uint64_t ViewKey;
            };
            const std::array<Case, 6> cases = {{
                { "Modulate_SunOff",    "M_Modulate.kiteasset",          false, { 0.40f, 0.15f, 0.40f }, 0x531601ull },
                { "Modulate_Sun50k",    "M_Modulate.kiteasset",          true,  { 0.40f, 0.15f, 0.40f }, 0x531602ull },
                { "AlphaComposite",     "M_AlphaComposite.kiteasset",    false, { 0.60f, 0.70f, 0.80f }, 0x531603ull },
                { "AlphaHoldout_Sun50k","M_AlphaHoldout.kiteasset",      true,  { 0.20f, 0.15f, 0.10f }, 0x531604ull },
                { "LegacyTransparent",  "M_LegacyTransparent.kiteasset", false, { 0.50f, 0.70f, 0.25f }, 0x531605ull },
                { "LegacyAdditive",     "M_LegacyAdditive.kiteasset",    false, { 0.90f, 0.80f, 0.70f }, 0x531606ull }
            }};
            for (const auto& c : cases) {
                RenderWorld w;
                configureWorldLight(w, c.SunOn);
                addBuiltinMesh(w, 100u, quadBackdrop, -5.0f, [&]() {
                    RHI::RHIMaterialDesc bg{};
                    bg.Name = "UnlitBackdrop864";
                    bg.SurfaceType = SurfaceType::Opaque;
                    bg.ShadingModel = RHI::RHIShadingModel::SolidColor;
                    bg.MaterialShadingModel = MaterialShadingModel::Unlit;
                    bg.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
                    bg.EmissiveColor = glm::vec3(0.8f, 0.6f, 0.4f);
                    bg.EmissiveIntensity = 1.0f;
                    bg.Specular = 0.0f;
                    bg.Roughness = 1.0f;
                    bg.EnableSpecularHighlights = false;
                    bg.EnableEnvironmentReflections = false;
                    return bg;
                }());
                addGraphMesh(w, 101u, quadOverlay, -2.0f, c.MatPath);
                std::array<float, 3> actual{};
                const bool rendered = renderCenter(w, c.ViewKey, actual);
                svc.GetSceneRendererForTest()->RetireView(c.ViewKey);
                std::cout << "[BLEND_ANALYTIC_GRAPH] " << tag << " " << c.Name
                          << " actual=(" << std::fixed << std::setprecision(3) << actual[0] << "," << actual[1] << "," << actual[2]
                          << ") expected=(" << c.Expected[0] << "," << c.Expected[1] << "," << c.Expected[2] << ")" << std::endl;
                ok &= Check(rendered && ApproxVec3(actual, c.Expected, kTol),
                            std::string(tag) + ": MaterialGraph " + c.Name + " blend mismatch");
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 2: [BLEND_ANALYTIC_BUILTIN] Extended blend modes via RHIMaterial
        // ---------------------------------------------------------------------
        {
            RHI::RHIMaterialDesc bgDesc{};
            bgDesc.Name = "BuiltinBackdrop";
            bgDesc.SurfaceType = SurfaceType::Opaque;
            bgDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
            bgDesc.MaterialShadingModel = MaterialShadingModel::Unlit;
            bgDesc.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            bgDesc.EmissiveColor = glm::vec3(0.8f, 0.6f, 0.4f);
            bgDesc.EmissiveIntensity = 1.0f;
            bgDesc.Specular = 0.0f;
            bgDesc.Roughness = 1.0f;
            bgDesc.EnableSpecularHighlights = false;
            bgDesc.EnableEnvironmentReflections = false;

            auto makeBuiltinCase = [](const char* n, SurfaceType st, glm::vec4 bc, glm::vec3 em) {
                RHI::RHIMaterialDesc d{};
                d.Name = n;
                d.SurfaceType = st;
                d.DepthWrite = false;
                d.ShadingModel = RHI::RHIShadingModel::SolidColor;
                d.BaseColor = bc;
                d.EmissiveColor = em;
                d.EmissiveIntensity = (glm::max(em.x, std::max(em.y, em.z)) > 0.0f) ? 1.0f : 0.0f;
                return d;
            };

            struct BuiltinCase {
                const char* Name;
                RHI::RHIMaterialDesc Desc;
                bool SunOn;
                std::array<float, 3> Expected;
                uint64_t ViewKey;
            };
            const std::array<BuiltinCase, 3> cases = {{
                { "BuiltinModulate", makeBuiltinCase("BMod", SurfaceType::Modulate, { 0.5f, 0.25f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f }),
                  true, { 0.40f, 0.15f, 0.40f }, 0x531611ull },
                { "BuiltinAlphaComposite", makeBuiltinCase("BComp", SurfaceType::AlphaComposite, { 0.0f, 0.0f, 0.0f, 0.5f }, { 0.2f, 0.4f, 0.6f }),
                  false, { 0.60f, 0.70f, 0.80f }, 0x531612ull },
                { "BuiltinAlphaHoldout", makeBuiltinCase("BHold", SurfaceType::AlphaHoldout, { 0.9f, 0.2f, 0.1f, 0.75f }, { 0.5f, 0.5f, 0.5f }),
                  true, { 0.20f, 0.15f, 0.10f }, 0x531613ull }
            }};
            for (const auto& c : cases) {
                RenderWorld w;
                configureWorldLight(w, c.SunOn);
                addBuiltinMesh(w, 200u, quadBackdrop, -5.0f, bgDesc);
                addBuiltinMesh(w, 201u, quadOverlay, -2.0f, c.Desc);
                std::array<float, 3> actual{};
                const bool rendered = renderCenter(w, c.ViewKey, actual);
                svc.GetSceneRendererForTest()->RetireView(c.ViewKey);
                std::cout << "[BLEND_ANALYTIC_BUILTIN] " << tag << " " << c.Name
                          << " actual=(" << std::fixed << std::setprecision(3) << actual[0] << "," << actual[1] << "," << actual[2]
                          << ") expected=(" << c.Expected[0] << "," << c.Expected[1] << "," << c.Expected[2] << ")" << std::endl;
                ok &= Check(rendered && ApproxVec3(actual, c.Expected, kTol),
                            std::string(tag) + ": Builtin " + c.Name + " blend mismatch");
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 3: [SORT_PRIORITY_OVERRIDE] SortPriority overrides back-to-front distance
        // ---------------------------------------------------------------------
        {
            // Far Red at z=-4, Near Blue at z=-2, Backdrop (0.2, 0.2, 0.2) at z=-6.
            // Equal SortPriority=0 -> Blue on top: 0.5*(0,0,1) + 0.5*(0.5*(1,0,0) + 0.5*(0.2,0.2,0.2)) = (0.30, 0.05, 0.55)
            // Red SortPriority=+10, Blue SortPriority=0 -> Red on top: (0.55, 0.05, 0.30)
            {
                RenderWorld w;
                configureWorldLight(w, false);
                addGraphMesh(w, 300u, quadBackdrop, -6.0f, "M_Backdrop222.kiteasset");
                addGraphMesh(w, 301u, quadOverlay, -4.0f, "M_SortRedP0.kiteasset");
                addGraphMesh(w, 302u, quadOverlay, -2.0f, "M_SortBlueP0.kiteasset");
                std::array<float, 3> actual{};
                const bool rendered = renderCenter(w, 0x531621ull, actual);
                svc.GetSceneRendererForTest()->RetireView(0x531621ull);
                std::cout << "[SORT_PRIORITY_OVERRIDE] " << tag << " EqualPrio0 actual=("
                          << actual[0] << "," << actual[1] << "," << actual[2] << ") expect=(0.300,0.050,0.550)" << std::endl;
                ok &= Check(rendered && ApproxVec3(actual, { 0.30f, 0.05f, 0.55f }, kTol) && actual[2] > actual[0],
                            std::string(tag) + ": Baseline distance-sort failed");
            }
            {
                RenderWorld w;
                configureWorldLight(w, false);
                addGraphMesh(w, 310u, quadBackdrop, -6.0f, "M_Backdrop222.kiteasset");
                addGraphMesh(w, 311u, quadOverlay, -4.0f, "M_SortRedP10.kiteasset");
                addGraphMesh(w, 312u, quadOverlay, -2.0f, "M_SortBlueP0.kiteasset");
                std::array<float, 3> actual{};
                const bool rendered = renderCenter(w, 0x531622ull, actual);
                svc.GetSceneRendererForTest()->RetireView(0x531622ull);
                std::cout << "[SORT_PRIORITY_OVERRIDE] " << tag << " RedPrio10 actual=("
                          << actual[0] << "," << actual[1] << "," << actual[2] << ") expect=(0.550,0.050,0.300)" << std::endl;
                ok &= Check(rendered && ApproxVec3(actual, { 0.55f, 0.05f, 0.30f }, kTol) && actual[0] > actual[2],
                            std::string(tag) + ": MaterialGraph SortPriority override failed");
            }
            // Also verify Builtin RHIMaterial SortPriority
            {
                RHI::RHIMaterialDesc bgDesc{};
                bgDesc.SurfaceType = SurfaceType::Opaque;
                bgDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
                bgDesc.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
                bgDesc.EmissiveColor = glm::vec3(0.2f, 0.2f, 0.2f);
                bgDesc.EmissiveIntensity = 1.0f;

                RHI::RHIMaterialDesc redDesc{};
                redDesc.SurfaceType = SurfaceType::Transparent;
                redDesc.DepthWrite = false;
                redDesc.SortPriority = 10;
                redDesc.ShadingModel = RHI::RHIShadingModel::SolidColor;
                redDesc.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 0.5f);
                redDesc.EmissiveColor = glm::vec3(1.0f, 0.0f, 0.0f);
                redDesc.EmissiveIntensity = 1.0f;

                RHI::RHIMaterialDesc blueDesc = redDesc;
                blueDesc.SortPriority = 0;
                blueDesc.EmissiveColor = glm::vec3(0.0f, 0.0f, 1.0f);

                RenderWorld w;
                configureWorldLight(w, false);
                addBuiltinMesh(w, 320u, quadBackdrop, -6.0f, bgDesc);
                addBuiltinMesh(w, 321u, quadOverlay, -4.0f, redDesc);
                addBuiltinMesh(w, 322u, quadOverlay, -2.0f, blueDesc);
                std::array<float, 3> actual{};
                const bool rendered = renderCenter(w, 0x531623ull, actual);
                svc.GetSceneRendererForTest()->RetireView(0x531623ull);
                std::cout << "[SORT_PRIORITY_OVERRIDE] " << tag << " BuiltinRedPrio10 actual=("
                          << actual[0] << "," << actual[1] << "," << actual[2] << ") expect=(0.550,0.050,0.300)" << std::endl;
                ok &= Check(rendered && ApproxVec3(actual, { 0.55f, 0.05f, 0.30f }, kTol) && actual[0] > actual[2],
                            std::string(tag) + ": Builtin SortPriority override failed");
            }
        }

        // ---------------------------------------------------------------------
        // GPU Test 4: [TWO_SIDED_TRANSLUCENCY] Single closed cube renders back faces first
        // ---------------------------------------------------------------------
        {
            RenderWorld w;
            configureWorldLight(w, false);
            addGraphMesh(w, 400u, quadBackdrop, -8.0f, "M_Backdrop222.kiteasset");
            addGraphMesh(w, 401u, cubeTwoSided, -4.0f, "M_TwoSidedCube.kiteasset");
            std::array<float, 3> actual{};
            const bool rendered = renderCenter(w, 0x531630ull, actual, outHeroRGBA);
            svc.GetSceneRendererForTest()->RetireView(0x531630ull);
            std::cout << "[TWO_SIDED_TRANSLUCENCY] " << tag << " actual=("
                      << actual[0] << "," << actual[1] << "," << actual[2] << ") expect=(0.550,0.050,0.300)" << std::endl;
            ok &= Check(rendered && ApproxVec3(actual, { 0.55f, 0.05f, 0.30f }, kTol) && actual[0] > actual[2],
                        std::string(tag) + ": Two-sided translucency did not draw back faces first");
        }

        colTex.Shutdown();
        depTex.Shutdown();
        std::filesystem::remove_all(tempRoot, ec);
        ok &= Check(device.WaitIdle(15000u), std::string(tag) + ": Final WaitIdle failed");
        ok &= Check(RHI::GetRHIValidationErrorCount() == valBefore,
                    std::string(tag) + ": NRI validation errors detected");
        svc.Shutdown();
        CleanupGpuSubsystems();
        std::cout << (ok ? "[PASS] TestGpuTranslucencyBlendAndSort(" : "[FAIL] TestGpuTranslucencyBlendAndSort(") << tag << ")\n";
        return ok;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    bool enableValidation = true;
    bool runD3D12 = true;
    bool runVulkan = true;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--cpu-only") runGpu = false;
        else if (arg == "--gpu") runCpu = false;
        else if (arg == "--no-validation") enableValidation = false;
        else if (arg == "--backend" && (i + 1) < argc) {
            const std::string_view be(argv[++i]);
            runD3D12 = (be == "d3d12");
            runVulkan = (be == "vulkan");
        }
    }

    bool ok = true;
    if (runCpu) {
        ok &= Check(TestCpuTranslucencyBlendAndSort(), "TestCpuTranslucencyBlendAndSort");
    }
    if (runGpu) {
        std::vector<uint8_t> d3dHero, vkHero;
        if (runD3D12) {
            ok &= Check(TestGpuTranslucencyBlendAndSort(RHI::RHIType::Direct3D12, "D3D12", enableValidation, &d3dHero),
                        "TestGpuTranslucencyBlendAndSort(D3D12)");
        }
        if (runVulkan) {
            ok &= Check(TestGpuTranslucencyBlendAndSort(RHI::RHIType::Vulkan, "Vulkan", enableValidation, &vkHero),
                        "TestGpuTranslucencyBlendAndSort(Vulkan)");
        }
        if (runD3D12 && runVulkan && !d3dHero.empty() && !vkHero.empty()) {
            const double crossPsnr = ComputePSNR(d3dHero, vkHero);
            std::cout << "[S16_CROSS_BACKEND] PSNR=" << std::fixed << std::setprecision(2) << crossPsnr << " dB\n";
            ok &= Check(crossPsnr >= 45.0, "D3D12 vs Vulkan two-sided translucency PSNR below 45 dB");
        }
    }
    return ok ? 0 : 1;
}
