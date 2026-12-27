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

#include "VFXTranslucentPassInternal.hpp"

namespace Kite::Passes {
    using namespace Kite::RHI;
    using namespace Kite::Passes::Detail;

    nri::Pipeline* VFXTranslucentPass::GetOrCreatePipeline(VFXBlendMode blendMode,
                                                             nri::Format colorFormat,
                                                             nri::Format depthFormat,
                                                             uint8_t sampleCount,
                                                             bool reactivePass,
                                                             VFXGeometryMode geometryMode,
                                                             bool normalPass,
                                                             CullMode cull,
                                                             bool depthWrite,
                                                             bool reflectionTerms,
                                                             bool sssTerms,
                                                             bool reverseWinding,
                                                             bool receiverPrepPass,
                                                             bool depthEqual,
                                                             bool offscreenAccum) {
        const RHIShaderBytecode* vsBytecode = &m_VertexShader;
        if (geometryMode == VFXGeometryMode::Ribbon) {
            vsBytecode = &m_RibbonVertexShader;
        } else if (geometryMode == VFXGeometryMode::Mesh) {
            vsBytecode = &m_MeshVertexShader;
        }
        const RHIShaderBytecode& psBytecode = receiverPrepPass
            ? m_ReceiverPrepPixelShader
            : (normalPass
                ? m_NormalPixelShader
                : (reactivePass ? m_ReactivePixelShader : m_PixelShader));

        if (!m_PipelineLayout.IsValid() || !vsBytecode->IsValid() || !psBytecode.IsValid()) {
            return nullptr;
        }

        RHIGraphicsPipelineDesc gfxDesc;
        gfxDesc.Layout = &m_PipelineLayout;
        gfxDesc.Shaders = {*vsBytecode, psBytecode};

        gfxDesc.Rasterizer.FillMode = nri::FillMode::SOLID;
        if (geometryMode == VFXGeometryMode::Mesh) {
            if (cull == CullMode::Back) gfxDesc.Rasterizer.CullMode = nri::CullMode::BACK;
            else if (cull == CullMode::Front) gfxDesc.Rasterizer.CullMode = nri::CullMode::FRONT;
            else gfxDesc.Rasterizer.CullMode = nri::CullMode::NONE;
            gfxDesc.Rasterizer.FrontCounterClockwise = !reverseWinding;
        } else {
            gfxDesc.Rasterizer.CullMode = nri::CullMode::NONE;
            gfxDesc.Rasterizer.FrontCounterClockwise = false;
        }

        gfxDesc.DepthStencil.DepthTestEnable = true;
        if (receiverPrepPass) {
            gfxDesc.DepthStencil.DepthWriteEnable = true;
            gfxDesc.DepthStencil.DepthCompareOp = nri::CompareOp::GREATER;
        } else if (normalPass) {
            gfxDesc.DepthStencil.DepthWriteEnable = depthWrite;
            gfxDesc.DepthStencil.DepthCompareOp = depthWrite ? nri::CompareOp::GREATER : nri::CompareOp::GREATER_EQUAL;
        } else if (depthEqual && !reactivePass) {
            gfxDesc.DepthStencil.DepthWriteEnable = false;
            gfxDesc.DepthStencil.DepthCompareOp = nri::CompareOp::EQUAL;
        } else {
            const bool writeDepth = !reactivePass && (blendMode == VFXBlendMode::Cutout || depthWrite);
            gfxDesc.DepthStencil.DepthWriteEnable = writeDepth;
            gfxDesc.DepthStencil.DepthCompareOp = (geometryMode == VFXGeometryMode::Mesh && writeDepth)
                ? nri::CompareOp::GREATER
                : nri::CompareOp::GREATER_EQUAL;
        }
        gfxDesc.DepthStencil.DepthStencilFormat = depthFormat;

        if (receiverPrepPass) {
            gfxDesc.ColorAttachments = { RHIBlendAttachmentDesc::Opaque(), RHIBlendAttachmentDesc::Opaque() };
            gfxDesc.ColorAttachmentFormats = { nri::Format::RGBA16_SFLOAT, nri::Format::R32_UINT };
            gfxDesc.SampleCount = sampleCount;
            gfxDesc.VertexInput = (geometryMode == VFXGeometryMode::Mesh)
                ? VertexLayoutContract::GetCanonicalVertexInputDesc()
                : RHIVertexInputDesc{};
            return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
        }

        RHIBlendAttachmentDesc blendDesc;
        if (normalPass) {
            blendDesc = RHIBlendAttachmentDesc::Opaque();
        } else if (reactivePass) {
            blendDesc.BlendEnabled = true;
            blendDesc.SrcColor = nri::BlendFactor::ONE;
            blendDesc.DstColor = nri::BlendFactor::ONE;
            blendDesc.ColorOp = nri::BlendOp::MAX;
            blendDesc.SrcAlpha = nri::BlendFactor::ONE;
            blendDesc.DstAlpha = nri::BlendFactor::ONE;
            blendDesc.AlphaOp = nri::BlendOp::MAX;
        } else {
            switch (blendMode) {
                case VFXBlendMode::Additive:
                    if (offscreenAccum) {
                        blendDesc.BlendEnabled = true;
                        blendDesc.SrcColor = nri::BlendFactor::SRC_ALPHA;
                        blendDesc.DstColor = nri::BlendFactor::ONE;
                        blendDesc.ColorOp = nri::BlendOp::ADD;
                        blendDesc.SrcAlpha = nri::BlendFactor::ZERO;
                        blendDesc.DstAlpha = nri::BlendFactor::ONE;
                        blendDesc.AlphaOp = nri::BlendOp::ADD;
                    } else {
                        blendDesc = RHIBlendAttachmentDesc::Additive();
                    }
                    break;
                case VFXBlendMode::PremultipliedAlpha:
                    blendDesc = RHIBlendAttachmentDesc::PremultipliedAlpha();
                    if (offscreenAccum) {
                        blendDesc.SrcAlpha = nri::BlendFactor::ZERO;
                    }
                    break;
                case VFXBlendMode::Multiply:
                    blendDesc.BlendEnabled = true;
                    blendDesc.SrcColor = nri::BlendFactor::DST_COLOR;
                    blendDesc.DstColor = nri::BlendFactor::ZERO;
                    blendDesc.ColorOp = nri::BlendOp::ADD;
                    blendDesc.SrcAlpha = nri::BlendFactor::DST_ALPHA;
                    blendDesc.DstAlpha = nri::BlendFactor::ZERO;
                    blendDesc.AlphaOp = nri::BlendOp::ADD;
                    break;
                case VFXBlendMode::Cutout:
                    blendDesc = RHIBlendAttachmentDesc::Opaque();
                    break;
                case VFXBlendMode::AlphaBlend:
                default:
                    blendDesc = RHIBlendAttachmentDesc::AlphaBlend();
                    if (offscreenAccum) {
                        blendDesc.SrcAlpha = nri::BlendFactor::ZERO;
                    }
                    break;
            }
        }

        gfxDesc.ColorAttachments = {blendDesc};
        gfxDesc.ColorAttachmentFormats = {colorFormat};
        if (!normalPass && !reactivePass) {
            RHIBlendAttachmentDesc unusedMRT = RHIBlendAttachmentDesc::Opaque();
            unusedMRT.ColorWriteMask = nri::ColorWriteBits::NONE;
            if (reflectionTerms) {
                for (int i = 0; i < 2; ++i) {
                    gfxDesc.ColorAttachments.push_back(unusedMRT);
                    gfxDesc.ColorAttachmentFormats.push_back(nri::Format::RGBA16_SFLOAT);
                }
            }
            if (sssTerms) {
                for (int i = 0; i < 3; ++i) {
                    gfxDesc.ColorAttachments.push_back(unusedMRT);
                    gfxDesc.ColorAttachmentFormats.push_back(nri::Format::RGBA16_SFLOAT);
                }
            }
        }
        gfxDesc.SampleCount = sampleCount;
        // Billboard & Ribbon pull from space7 StructuredBuffers; Mesh uses canonical 64B RHIVertex3D
        gfxDesc.VertexInput = (geometryMode == VFXGeometryMode::Mesh)
            ? VertexLayoutContract::GetCanonicalVertexInputDesc()
            : RHIVertexInputDesc{};
        return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
    }

    nri::Pipeline* VFXTranslucentPass::GetOrCreateVelocityMeshPipeline(nri::Format depthFormat,
                                                                       CullMode cull,
                                                                       bool reverseWinding) {
        if (!m_VelocityParticlePipelineLayout.IsValid() ||
            !m_VelocityMeshVertexShader.IsValid() || !m_VelocityMeshPixelShader.IsValid()) {
            return nullptr;
        }
        RHIGraphicsPipelineDesc gfxDesc;
        gfxDesc.Layout = &m_VelocityParticlePipelineLayout;
        gfxDesc.Shaders = {m_VelocityMeshVertexShader, m_VelocityMeshPixelShader};
        gfxDesc.Rasterizer.FillMode = nri::FillMode::SOLID;
        if (cull == CullMode::Back) gfxDesc.Rasterizer.CullMode = nri::CullMode::BACK;
        else if (cull == CullMode::Front) gfxDesc.Rasterizer.CullMode = nri::CullMode::FRONT;
        else gfxDesc.Rasterizer.CullMode = nri::CullMode::NONE;
        gfxDesc.Rasterizer.FrontCounterClockwise = !reverseWinding;
        gfxDesc.DepthStencil.DepthTestEnable = true;
        gfxDesc.DepthStencil.DepthWriteEnable = false;
        gfxDesc.DepthStencil.DepthCompareOp = nri::CompareOp::GREATER_EQUAL;
        gfxDesc.DepthStencil.DepthStencilFormat = depthFormat;
        gfxDesc.ColorAttachments = {
            RHIBlendAttachmentDesc::Opaque(),
            RHIBlendAttachmentDesc::Opaque()
        };
        gfxDesc.ColorAttachmentFormats = {
            nri::Format::RG16_SFLOAT,
            nri::Format::R32_SFLOAT
        };
        gfxDesc.SampleCount = 1;
        gfxDesc.VertexInput = VertexLayoutContract::GetCanonicalVertexInputDesc();
        return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
    }

    bool VFXTranslucentPass::EnsureOffscreenTierTargets(VFXRenderResolution res, uint32_t fullW, uint32_t fullH) {
        if (res == VFXRenderResolution::Full || fullW == 0u || fullH == 0u) return false;
        const size_t tierIdx = (res == VFXRenderResolution::Quarter) ? 1u : 0u;
        const uint32_t div = (res == VFXRenderResolution::Quarter) ? 4u : 2u;
        const uint32_t offW = std::max(1u, fullW / div);
        const uint32_t offH = std::max(1u, fullH / div);
        auto& t = m_OffscreenTargets[tierIdx];
        if (t.ColorTex.IsValid() && t.LinearDepthTex.IsValid() && t.DepthTex.IsValid() &&
            t.Width == offW && t.Height == offH) {
            return true;
        }
        t.ColorTex.Shutdown();
        t.LinearDepthTex.Shutdown();
        t.DepthTex.Shutdown();

        auto colDesc = RHITextureDesc::RenderTarget2D(offW, offH, RHITextureFormat::RGBA16_FLOAT,
            tierIdx == 0u ? "VFX_HalfColor" : "VFX_QuarterColor");
        colDesc.Usage = colDesc.Usage | RHITextureUsage::ShaderResource;
        auto linDesc = RHITextureDesc::RenderTarget2D(offW, offH, RHITextureFormat::RGBA16_FLOAT,
            tierIdx == 0u ? "VFX_HalfLinearDepth" : "VFX_QuarterLinearDepth");
        linDesc.Usage = linDesc.Usage | RHITextureUsage::ShaderResource;
        auto depDesc = RHITextureDesc::DepthStencil2D(offW, offH, RHITextureFormat::D32_FLOAT,
            tierIdx == 0u ? "VFX_HalfDepth" : "VFX_QuarterDepth");
        if (!t.ColorTex.Init(colDesc) || !t.LinearDepthTex.Init(linDesc) || !t.DepthTex.Init(depDesc)) {
            t.ColorTex.Shutdown();
            t.LinearDepthTex.Shutdown();
            t.DepthTex.Shutdown();
            t.Width = 0u;
            t.Height = 0u;
            return false;
        }
        t.Width = offW;
        t.Height = offH;
        return true;
    }

    nri::Pipeline* VFXTranslucentPass::GetOrCreateOffscreenDepthDownsamplePipeline() {
        if (!m_OffscreenLayout.IsValid() ||
            !m_OffscreenFullscreenVS.IsValid() ||
            !m_OffscreenDepthDownsamplePS.IsValid()) {
            return nullptr;
        }
        RHIGraphicsPipelineDesc gfxDesc{};
        gfxDesc.Layout = &m_OffscreenLayout;
        gfxDesc.Shaders = { m_OffscreenFullscreenVS, m_OffscreenDepthDownsamplePS };
        gfxDesc.Rasterizer.FillMode = nri::FillMode::SOLID;
        gfxDesc.Rasterizer.CullMode = nri::CullMode::NONE;
        gfxDesc.DepthStencil.DepthTestEnable = true;
        gfxDesc.DepthStencil.DepthWriteEnable = true;
        gfxDesc.DepthStencil.DepthCompareOp = nri::CompareOp::ALWAYS;
        gfxDesc.DepthStencil.DepthStencilFormat = nri::Format::D32_SFLOAT;
        gfxDesc.ColorAttachments = { RHIBlendAttachmentDesc::Opaque() };
        gfxDesc.ColorAttachmentFormats = { nri::Format::RGBA16_SFLOAT };
        gfxDesc.SampleCount = 1u;
        return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
    }

    nri::Pipeline* VFXTranslucentPass::GetOrCreateOffscreenCompositePipeline(nri::Format colorFormat) {
        if (!m_OffscreenLayout.IsValid() ||
            !m_OffscreenFullscreenVS.IsValid() ||
            !m_OffscreenBilateralCompositePS.IsValid()) {
            return nullptr;
        }
        RHIGraphicsPipelineDesc gfxDesc{};
        gfxDesc.Layout = &m_OffscreenLayout;
        gfxDesc.Shaders = { m_OffscreenFullscreenVS, m_OffscreenBilateralCompositePS };
        gfxDesc.Rasterizer.FillMode = nri::FillMode::SOLID;
        gfxDesc.Rasterizer.CullMode = nri::CullMode::NONE;
        gfxDesc.DepthStencil.DepthTestEnable = false;
        gfxDesc.DepthStencil.DepthWriteEnable = false;
        gfxDesc.DepthStencil.DepthStencilFormat = nri::Format::UNKNOWN;
        RHIBlendAttachmentDesc blend = RHIBlendAttachmentDesc::PremultipliedAlpha();
        blend.SrcColor = nri::BlendFactor::ONE;
        blend.DstColor = nri::BlendFactor::SRC_ALPHA;
        blend.ColorOp = nri::BlendOp::ADD;
        blend.SrcAlpha = nri::BlendFactor::ZERO;
        blend.DstAlpha = nri::BlendFactor::ONE;
        blend.AlphaOp = nri::BlendOp::ADD;
        gfxDesc.ColorAttachments = { blend };
        gfxDesc.ColorAttachmentFormats = { colorFormat };
        gfxDesc.SampleCount = 1u;
        return RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(gfxDesc);
    }

} // namespace Kite::Passes
