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

#include <Kite/ParticleEffectDefinition.hpp>
#include <Kite/ParticleEffectSerializer.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/RHISceneRenderer.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/VFXAssetCodec.hpp>
#include <Kite/VFXMaterialBinding.hpp>
#include <Kite/VFXRenderPlanner.hpp>
#include <Kite/VFXRenderTypes.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIMesh.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <Kite/RHI/RHIViewTargets.hpp>
#include "Test_MinimalRenderSettings.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

    bool Check(bool cond, const std::string& msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
        }
        return cond;
    }

    double ComputePSNR_RGBA8(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
        if (a.size() != b.size() || a.empty()) return 0.0;
        double mseSum = 0.0;
        for (size_t i = 0u; i < a.size(); ++i) {
            for (int c = 0; c < 3; ++c) {
                const double va = static_cast<double>((a[i] >> (c * 8)) & 0xFFu);
                const double vb = static_cast<double>((b[i] >> (c * 8)) & 0xFFu);
                const double d = va - vb;
                mseSum += d * d;
            }
        }
        const double mse = mseSum / (static_cast<double>(a.size()) * 3.0);
        if (mse <= 1e-9) return 99.0;
        return 10.0 * std::log10((255.0 * 255.0) / mse);
    }

    double MeanLuma(const std::vector<uint32_t>& px) {
        if (px.empty()) return 0.0;
        double sum = 0.0;
        for (uint32_t p : px) {
            const double r = static_cast<double>(p & 0xFFu);
            const double g = static_cast<double>((p >> 8) & 0xFFu);
            const double b = static_cast<double>((p >> 16) & 0xFFu);
            sum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
        }
        return sum / static_cast<double>(px.size());
    }

    bool ReadbackRGBA8(Kite::RHI::RHIDevice& device,
                       Kite::RHI::RHITexture& tex,
                       Kite::RHI::RHIResourceLayout curLayout,
                       uint32_t w,
                       uint32_t h,
                       std::vector<uint32_t>& outPixels) {
        using namespace Kite::RHI;
        const uint64_t rowPitch = (static_cast<uint64_t>(w) * 4ull + 255ull) & ~255ull;
        const uint64_t totalBytes = rowPitch * static_cast<uint64_t>(h);
        RHIBuffer rb;
        RHIBufferDesc rbDesc{};
        rbDesc.Size = totalBytes;
        rbDesc.Usage = RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "M69A1_Readback";
        if (!rb.Init(rbDesc)) return false;

        RHICommandBuffer cmd;
        if (!cmd.Init() || !cmd.Begin()) return false;
        if (curLayout != RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), curLayout, RHIResourceLayout::CopySource);
        }
        nri::TextureDataLayoutDesc dl{};
        dl.rowPitch = static_cast<uint32_t>(rowPitch);
        dl.slicePitch = static_cast<uint32_t>(totalBytes);
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(w);
        region.height = static_cast<nri::Dim_t>(h);
        region.depth = 1u;
        cmd.ReadbackTextureToBuffer(*rb.GetNative(), dl, *tex.GetNative(), region);
        if (curLayout != RHIResourceLayout::CopySource) {
            cmd.TransitionTexture(tex.GetNative(), RHIResourceLayout::CopySource, curLayout);
        }
        if (!cmd.End() || !cmd.Submit() || !device.WaitIdle()) return false;

        const auto* mapped = static_cast<const uint8_t*>(rb.Map());
        if (!mapped) return false;
        outPixels.resize(static_cast<size_t>(w) * h);
        for (uint32_t y = 0u; y < h; ++y) {
            std::memcpy(&outPixels[static_cast<size_t>(y) * w],
                        mapped + static_cast<size_t>(y) * rowPitch,
                        static_cast<size_t>(w) * 4u);
        }
        rb.Unmap();
        return true;
    }

    bool RunCpuTests() {
        using namespace Kite;
        std::cout << "[Suite] Running M69 Wave 1 CPU Tests...\n";
        bool ok = true;

        ok &= Check(sizeof(VFXDrawConstants) == 256u, "VFXDrawConstants must be 256 bytes");
        ok &= Check(static_cast<uint8_t>(ParticleShadingModel::SixPointLightmap) == 3u,
                    "ParticleShadingModel::SixPointLightmap must equal 3");
        ok &= Check(static_cast<uint8_t>(VFXShadingModel::SixPointLightmap) == 3u,
                    "VFXShadingModel::SixPointLightmap must equal 3");

        // Serialization round-trip for M69 Wave 1 fields
        ParticleEffectDefinition src = CreateDefaultParticleEffect("M69Wave1RoundTrip");
        auto& em = src.Emitters[0];
        em.Config.ShadingModel = ParticleShadingModel::SixPointLightmap;
        em.Config.LightingEnabled = true;
        em.Config.ReceiveShadows = false;
        em.Config.ShadowStrength = 0.42f;
        em.Config.VolumetricSoftness = 1.75f;
        em.Config.HeatDistortionEnabled = true;
        em.Config.DistortionStrength = 0.08f;
        em.Resources.SixPointPosMapPath = "VFX/Smoke_SixPt_Pos.png";
        em.Resources.SixPointNegMapPath = "VFX/Smoke_SixPt_Neg.png";
        em.Resources.UseSixPointLightmap = true;

        const std::string text = VFXAssetCodec::Serialize(src);
        ParticleEffectDefinition dst{};
        std::vector<VFXDiagnostic> diags;
        ok &= Check(VFXAssetCodec::Deserialize(text, dst, &diags), "VFXAssetCodec round-trip deserialize failed");
        if (!dst.Emitters.empty()) {
            const auto& d = dst.Emitters[0];
            ok &= Check(d.Config.ShadingModel == ParticleShadingModel::SixPointLightmap, "SixPointLightmap round-trip");
            ok &= Check(!d.Config.ReceiveShadows, "ReceiveShadows round-trip");
            ok &= Check(std::abs(d.Config.ShadowStrength - 0.42f) < 1e-3f, "ShadowStrength round-trip");
            ok &= Check(std::abs(d.Config.VolumetricSoftness - 1.75f) < 1e-3f, "VolumetricSoftness round-trip");
            ok &= Check(d.Config.HeatDistortionEnabled, "HeatDistortionEnabled round-trip");
            ok &= Check(std::abs(d.Config.DistortionStrength - 0.08f) < 1e-3f, "DistortionStrength round-trip");
            ok &= Check(d.Resources.UseSixPointLightmap &&
                        d.Resources.SixPointPosMapPath == "VFX/Smoke_SixPt_Pos.png" &&
                        d.Resources.SixPointNegMapPath == "VFX/Smoke_SixPt_Neg.png",
                        "SixPoint map refs round-trip");
        }

        // AnyHeatDistortion gating check
        RenderVFXSnapshot vfxWorld{};
        ok &= Check(!vfxWorld.AnyHeatDistortion(), "Empty RenderVFXSnapshot must report AnyHeatDistortion()==false");
        RenderVFXEmitterBatch b{};
        b.ParticleCount = 1u;
        b.HeatDistortionEnabled = false;
        b.DistortionStrength = 0.05f;
        vfxWorld.Batches.push_back(b);
        ok &= Check(!vfxWorld.AnyHeatDistortion(), "Disabled heat distortion must return false");
        vfxWorld.Batches[0].HeatDistortionEnabled = true;
        ok &= Check(vfxWorld.AnyHeatDistortion(), "Enabled heat distortion with >0 strength must return true");

        return ok;
    }

    struct BackendCaptures {
        bool Ok = false;
        std::vector<uint32_t> ShadowedPixels;
        std::vector<uint32_t> UnshadowedPixels;
        std::vector<uint32_t> SixPtPosSunPixels;
        std::vector<uint32_t> SixPtNegSunPixels;
        std::vector<uint32_t> UndistortedPixels;
        std::vector<uint32_t> DistortedPixels;
    };

    std::shared_ptr<Kite::RHI::RHIMesh> CreateQuadMesh(float halfSize) {
        using namespace Kite::RHI;
        std::vector<RHIVertex3D> verts(4);
        verts[0].Position = {-halfSize, -halfSize, 0.0f}; verts[0].Normal = {0, 0, 1}; verts[0].TexCoord = {0, 1};
        verts[1].Position = { halfSize, -halfSize, 0.0f}; verts[1].Normal = {0, 0, 1}; verts[1].TexCoord = {1, 1};
        verts[2].Position = { halfSize,  halfSize, 0.0f}; verts[2].Normal = {0, 0, 1}; verts[2].TexCoord = {1, 0};
        verts[3].Position = {-halfSize,  halfSize, 0.0f}; verts[3].Normal = {0, 0, 1}; verts[3].TexCoord = {0, 0};
        for (auto& v : verts) {
            v.Tangent = {1, 0, 0, 1};
            v.Color = {1, 1, 1, 1};
        }
        std::vector<uint32_t> indices = {0, 1, 2, 2, 3, 0};
        auto mesh = std::make_shared<RHIMesh>();
        if (!mesh->Init(verts, indices, "M69TestQuad")) return nullptr;
        return mesh;
    }

    BackendCaptures RunBackend(Kite::RHI::RHIType backend) {
        using namespace Kite;
        using namespace Kite::RHI;
        BackendCaptures cap{};
        const char* tag = (backend == RHIType::Vulkan) ? "Vulkan" : "D3D12";
        std::cout << "[Suite] Running M69 Wave 1 GPU Tests (" << tag << ")...\n";

        auto& device = RHIDevice::Get();
        RHIDeviceDesc devDesc{};
        devDesc.PreferredBackend = backend;
        devDesc.AllowFallback = false;
        devDesc.Headless = true;
        devDesc.EnableValidation = true;
        if (!device.Init(devDesc)) {
            cap.Ok = Check(false, std::string(tag) + ": RHIDevice::Init failed");
            return cap;
        }
        struct DeviceGuard {
            ~DeviceGuard() {
                RHIBindlessRegistry::Get().Shutdown();
                RHIPipelineCache::Get().Clear();
                RHIDevice::Get().Shutdown();
                if (RHIShaderCompiler::Get().IsInitialized()) {
                    RHIShaderCompiler::Get().Shutdown();
                }
            }
        } dGuard;

        const uint32_t kW = 128u, kH = 128u;
        bool ok = true;
        {
            RHISceneRenderer renderer;
            if (!renderer.Init(device, false)) {
                cap.Ok = Check(false, std::string(tag) + ": RHISceneRenderer::Init failed");
                return cap;
            }
            struct RendererGuard {
                RHIDevice* Dev;
                RHISceneRenderer* R;
                ~RendererGuard() {
                    if (Dev) Dev->WaitIdle();
                    if (R) R->Shutdown();
                }
            } rGuard{ &device, &renderer };

            uint32_t rootConsts = 99, rootDescs = 0, descSets = 0, totalDwords = 999;
            ok &= Check(renderer.GetVFXRootSignatureAuditForTest(rootConsts, rootDescs, descSets, totalDwords),
                        std::string(tag) + ": VFX root signature audit invalid");
            ok &= Check(rootConsts == 0u && rootDescs == 8u && totalDwords == 21u && totalDwords <= 64u,
                        std::string(tag) + ": unexpected VFX root signature layout dwords=" + std::to_string(totalDwords));
            std::cout << "[Metric] " << tag << " VFX RootSig = " << totalDwords << "/64 DWORDs\n";

            RHITexture col;
            RHITexture dep;
            auto colDesc = RHITextureDesc::RenderTarget2D(kW, kH, RHITextureFormat::RGBA8_UNORM, "M69A1_Color");
            colDesc.Usage = colDesc.Usage | RHITextureUsage::CopySource | RHITextureUsage::ShaderResource;
            auto depDesc = RHITextureDesc::DepthStencil2D(kW, kH, RHITextureFormat::D32_FLOAT, "M69A1_Depth");
            ok &= Check(col.Init(colDesc) && dep.Init(depDesc), std::string(tag) + ": target init failed");

            auto vt = std::make_shared<RHIViewTargets>();
            RHIViewTargetDesc vtDesc{};
            vtDesc.Width = kW;
            vtDesc.Height = kH;
            vtDesc.ColorFormat = RHITextureFormat::RGBA8_UNORM;
            vtDesc.DepthFormat = RHITextureFormat::D32_FLOAT;
            vtDesc.Samples = 1u;
            vtDesc.HistoryCount = 2u;
            vtDesc.OwnPrimary = false;
            vtDesc.EnableNormal = true;
            vtDesc.EnableVelocity = true;
            ok &= Check(vt->Configure(vtDesc, &col, &dep), std::string(tag) + ": RHIViewTargets::Configure failed");

            SceneRenderSettings settings = Kite::TestSupport::MakeMinimalRenderSettings();
            settings.GeometryRouteMode = GeometryVisibilityMode::CPUForward;
            settings.EnableParticles = true;
            settings.EnableClusteredLighting = true;
            settings.EnableShadows = true;
            settings.EnableSkybox = false;

            PerspectiveCamera cam;
            cam.SetPerspective(55.0f, 1.0f, 0.1f, 100.0f);
            cam.SetPosition({0.0f, 0.0f, 4.0f});

            auto addSmokeParticle = [](RenderWorld& world, bool receiveShadows, VFXShadingModel model) {
                VFXRenderParticle p{};
                p.Position = {0.0f, 0.0f, 0.0f};
                p.ScaleX = 2.0f;
                p.ScaleY = 2.0f;
                p.ScaleZ = 2.0f;
                p.ColorRG_Half = VFXPackHalf2(0.95f, 0.95f);
                p.ColorBA_Half = VFXPackHalf2(0.95f, 0.95f);
                VFXEmitterHeader hdr{};
                hdr.AtlasAndSoftParams = {1.0f, 1.0f, 0.0f, 0.5f};
                hdr.LightingAndStretch = {0.4f, 0.25f, 1.0f, 0.0f};
                hdr.ModeFlags = {0u, 0u, static_cast<uint32_t>(VFXBlendMode::AlphaBlend), static_cast<uint32_t>(model)};

                world.VFX.Particles.push_back(p);
                world.VFX.EmitterHeaders.push_back(hdr);

                RenderVFXEmitterBatch b{};
                b.ParticleOffset = 0u;
                b.ParticleCount = 1u;
                b.HeaderIndex = 0u;
                b.GeometryMode = VFXGeometryMode::Billboard;
                b.BlendMode = VFXBlendMode::AlphaBlend;
                b.ShadingModel = model;
                b.LightingEnabled = true;
                b.ReceiveShadows = receiveShadows;
                b.ShadowStrength = 1.0f;
                b.VolumetricSoftness = 0.1f;
                b.SoftnessDistance = 0.0f;
                b.NearFadeEnabled = false;
                b.Material.BlendMode = VFXBlendMode::AlphaBlend;
                b.Material.ShadingModel = model;
                b.Material.LightingEnabled = true;
                b.Material.ReceiveShadows = receiveShadows;
                b.Material.ShadowStrength = 1.0f;
                b.Material.VolumetricSoftness = 0.1f;
                b.Material.BaseColor = glm::vec4(1.0f);
                b.MaterialResolved = true;
                world.VFX.Batches.push_back(b);
            };

            auto bgQuad = CreateQuadMesh(2.5f);
            auto occluderQuad = CreateQuadMesh(3.0f);
            ok &= Check(bgQuad != nullptr && occluderQuad != nullptr, std::string(tag) + ": quad mesh init failed");

            auto addMesh = [](RenderWorld& w,
                              const std::shared_ptr<RHIMesh>& mesh,
                              const glm::mat4& xform,
                              const glm::vec4& color,
                              float emission,
                              bool castShadows) {
                RenderMeshInstance inst{};
                inst.WorldTransform = xform;
                inst.PrevWorldTransform = xform;
                inst.CastsShadows = castShadows;
                RenderMeshRecord mrec{};
                mrec.NativeMesh = mesh;
                mrec.NativeView = mesh->CaptureView();
                RenderMaterialRecord matrec{};
                matrec.AlbedoColor = color;
                matrec.SecondaryColor = color;
                matrec.Emission = emission;
                w.EmplaceMeshInstance(inst, std::move(mrec), std::move(matrec));
            };

            // 1. Shadowed vs unshadowed smoke behind opaque directional occluder
            auto renderShadowTest = [&](bool receiveShadows, std::vector<uint32_t>& outPx) {
                RenderWorld w{};
                w.Skybox.Enabled = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 1.0f, 0.25f));
                sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
                sun.Intensity = 2.0f;
                sun.AmbientIntensity = 0.05f;
                sun.CastsShadows = true;
                w.DirectionalLight = sun;

                if (occluderQuad) {
                    const glm::mat4 xform = glm::translate(glm::mat4(1.0f), {0.0f, 2.0f, 0.5f}) *
                                            glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), {1.0f, 0.0f, 0.0f});
                    addMesh(w, occluderQuad, xform, {0.2f, 0.2f, 0.2f, 1.0f}, 0.0f, true);
                }
                addSmokeParticle(w, receiveShadows, VFXShadingModel::VolumetricWrap);
                renderer.RenderWorldView(w, cam, &col, &dep, settings, nullptr, vt, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                            std::string(tag) + ": shadow render failed");
                ok &= Check(ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, outPx),
                            std::string(tag) + ": shadow readback failed");
            };
            renderShadowTest(true, cap.ShadowedPixels);
            renderShadowTest(false, cap.UnshadowedPixels);

            // 2. SixPointLightmap under opposing sun directions
            auto renderSixPtTest = [&](const glm::vec3& sunDir, std::vector<uint32_t>& outPx) {
                RenderWorld w{};
                w.Skybox.Enabled = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(sunDir);
                sun.Color = glm::vec3(1.0f, 1.0f, 1.0f);
                sun.Intensity = 0.25f;
                sun.AmbientIntensity = 0.02f;
                sun.CastsShadows = false;
                w.DirectionalLight = sun;
                addSmokeParticle(w, false, VFXShadingModel::SixPointLightmap);
                renderer.RenderWorldView(w, cam, &col, &dep, settings, nullptr, vt, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                            std::string(tag) + ": SixPoint render failed");
                ok &= Check(ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, outPx),
                            std::string(tag) + ": SixPoint readback failed");
            };
            renderSixPtTest({0.0f, 0.0f, 1.0f}, cap.SixPtPosSunPixels);
            renderSixPtTest({0.0f, 0.0f, -1.0f}, cap.SixPtNegSunPixels);

            // 3. HeatDistortion against colored background split
            auto renderDistortionTest = [&](bool enableDist, std::vector<uint32_t>& outPx) {
                RenderWorld w{};
                w.Skybox.Enabled = false;
                RenderDirectionalLight sun{};
                sun.Direction = glm::normalize(glm::vec3(0.0f, 0.5f, 1.0f));
                sun.Color = glm::vec3(1.0f);
                sun.Intensity = 1.5f;
                sun.CastsShadows = false;
                w.DirectionalLight = sun;

                if (bgQuad) {
                    addMesh(w, bgQuad,
                            glm::translate(glm::mat4(1.0f), {-1.25f, 0.0f, -1.0f}) *
                                glm::scale(glm::mat4(1.0f), {0.5f, 1.0f, 1.0f}),
                            {1.0f, 0.1f, 0.1f, 1.0f}, 1.0f, false);
                    addMesh(w, bgQuad,
                            glm::translate(glm::mat4(1.0f), {1.25f, 0.0f, -1.0f}) *
                                glm::scale(glm::mat4(1.0f), {0.5f, 1.0f, 1.0f}),
                            {0.1f, 0.2f, 1.0f, 1.0f}, 1.0f, false);
                }

                if (enableDist) {
                    VFXRenderParticle p{};
                    p.Position = {0.0f, 0.0f, 0.2f};
                    p.ScaleX = 3.5f;
                    p.ScaleY = 3.5f;
                    p.ScaleZ = 3.5f;
                    p.ColorRG_Half = VFXPackHalf2(1.0f, 1.0f);
                    p.ColorBA_Half = VFXPackHalf2(1.0f, 1.0f);
                    VFXEmitterHeader hdr{};
                    hdr.AtlasAndSoftParams = {1.0f, 1.0f, 0.0f, 0.5f};
                    hdr.ModeFlags = {0u, 0u, static_cast<uint32_t>(VFXBlendMode::AlphaBlend), 0u};
                    w.VFX.Particles.push_back(p);
                    w.VFX.EmitterHeaders.push_back(hdr);

                    RenderVFXEmitterBatch b{};
                    b.ParticleCount = 1u;
                    b.HeaderIndex = 0u;
                    b.GeometryMode = VFXGeometryMode::Billboard;
                    b.BlendMode = VFXBlendMode::AlphaBlend;
                    b.ShadingModel = VFXShadingModel::Unlit;
                    b.SoftnessDistance = 0.0f;
                    b.NearFadeEnabled = false;
                    b.HeatDistortionEnabled = true;
                    b.DistortionStrength = 0.25f;
                    b.Material.BlendMode = VFXBlendMode::AlphaBlend;
                    b.Material.HeatDistortionEnabled = true;
                    b.Material.DistortionStrength = 0.25f;
                    b.Material.BaseColor = glm::vec4(1.0f);
                    b.MaterialResolved = true;
                    w.VFX.Batches.push_back(b);
                }
                renderer.RenderWorldView(w, cam, &col, &dep, settings, nullptr, vt, true);
                ok &= Check(device.WaitIdle() && renderer.WasLastRenderSuccessful(),
                            std::string(tag) + ": distortion render failed");
                ok &= Check(ReadbackRGBA8(device, col, RHIResourceLayout::ShaderResource, kW, kH, outPx),
                            std::string(tag) + ": distortion readback failed");
            };
            renderDistortionTest(false, cap.UndistortedPixels);
            renderDistortionTest(true, cap.DistortedPixels);

            const double shadowLuma = MeanLuma(cap.ShadowedPixels);
            const double unshadowLuma = MeanLuma(cap.UnshadowedPixels);
            const double sixPosLuma = MeanLuma(cap.SixPtPosSunPixels);
            const double sixNegLuma = MeanLuma(cap.SixPtNegSunPixels);
            const double distPsnr = ComputePSNR_RGBA8(cap.UndistortedPixels, cap.DistortedPixels);

            std::cout << "[Metric] " << tag << " ShadowLuma=" << shadowLuma
                      << " UnshadowLuma=" << unshadowLuma
                      << " SixPtPos=" << sixPosLuma
                      << " SixPtNeg=" << sixNegLuma
                      << " DistortVsBasePSNR=" << distPsnr << " dB\n";

            ok &= Check(shadowLuma < unshadowLuma,
                        std::string(tag) + ": expected shadowed smoke luma < unshadowed smoke luma");
            ok &= Check(sixPosLuma > sixNegLuma,
                        std::string(tag) + ": expected SixPoint +Z sun luma > -Z sun luma");
            ok &= Check(distPsnr < 45.0,
                        std::string(tag) + ": expected HeatDistortion to visibly shift backdrop pixels");
        }
        cap.Ok = ok;
        return cap;
    }

} // namespace

int main(int argc, char** argv) {
    bool runCpu = true;
    bool runGpu = true;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--cpu-only") { runCpu = true; runGpu = false; }
        else if (arg == "--gpu-only") { runCpu = false; runGpu = true; }
    }

    bool ok = true;
    if (runCpu) ok &= RunCpuTests();
    if (runGpu) {
        const auto dx = RunBackend(Kite::RHI::RHIType::Direct3D12);
        const auto vk = RunBackend(Kite::RHI::RHIType::Vulkan);
        ok &= dx.Ok && vk.Ok;
        if (dx.Ok && vk.Ok) {
            const double psnrShadow = ComputePSNR_RGBA8(dx.ShadowedPixels, vk.ShadowedPixels);
            const double psnrSixPt = ComputePSNR_RGBA8(dx.SixPtPosSunPixels, vk.SixPtPosSunPixels);
            const double psnrDist = ComputePSNR_RGBA8(dx.DistortedPixels, vk.DistortedPixels);
            std::cout << "[Metric] D3D12-vs-Vulkan PSNR: Shadowed=" << psnrShadow
                      << " dB, SixPoint=" << psnrSixPt
                      << " dB, HeatDistortion=" << psnrDist << " dB\n";
            ok &= Check(psnrShadow >= 40.0, "Shadowed smoke D3D12/Vulkan PSNR < 40 dB");
            ok &= Check(psnrSixPt >= 40.0, "SixPointLightmap D3D12/Vulkan PSNR < 40 dB");
            ok &= Check(psnrDist >= 40.0, "HeatDistortion D3D12/Vulkan PSNR < 40 dB");
        }
    }
    return ok ? 0 : 1;
}
