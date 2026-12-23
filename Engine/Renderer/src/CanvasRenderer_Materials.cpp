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

#include "CanvasRenderer_Internal.hpp"
#include <Kite/ImageTextureCache.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>
#include <Kite/RHI/RHIMaterial.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace Kite {
using namespace RHI;
namespace {

    std::string ToLowerAsciiUI(std::string_view s) {
        std::string out(s);
        for (char& c : out) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    }

    RHIBlendAttachmentDesc BlendDescForUI(CanvasMaterialBlendMode mode) {
        switch (mode) {
            case CanvasMaterialBlendMode::Opaque:
                return RHIBlendAttachmentDesc::Opaque();
            case CanvasMaterialBlendMode::Additive: {
                RHIBlendAttachmentDesc desc = RHIBlendAttachmentDesc::PremultipliedAlpha();
                desc.SrcColor = nri::BlendFactor::ONE;
                desc.DstColor = nri::BlendFactor::ONE;
                desc.SrcAlpha = nri::BlendFactor::ONE;
                desc.DstAlpha = nri::BlendFactor::ONE;
                return desc;
            }
            case CanvasMaterialBlendMode::PremultipliedAlpha:
            default:
                return RHIBlendAttachmentDesc::PremultipliedAlpha();
        }
    }

    std::vector<RHIVertexLayoutAttribute> CanvasVertexAttributes() {
        return {
            { "POSITION", 0, 0, 0, nri::Format::RG32_SFLOAT, 0 },
            { "TEXCOORD", 0, 1, 8, nri::Format::RG32_SFLOAT, 0 },
            { "COLOR", 0, 2, 16, nri::Format::RGBA32_SFLOAT, 0 },
            { "COLOR", 1, 3, 32, nri::Format::RGBA32_SFLOAT, 0 },
            { "TEXCOORD", 1, 4, 48, nri::Format::RG32_SFLOAT, 0 },
            { "RADIUS", 0, 5, 56, nri::Format::R32_SFLOAT, 0 },
            { "BORDER", 0, 6, 60, nri::Format::R32_SFLOAT, 0 },
            { "ANGLERANGE", 0, 7, 64, nri::Format::RG32_SFLOAT, 0 },
            { "TEXINDEX", 0, 8, 72, nri::Format::R32_UINT, 0 },
            { "PRIMTYPE", 0, 9, 76, nri::Format::R32_UINT, 0 }
        };
    }

    std::string MakePipelineKey(const CanvasMaterialProgram& program, nri::Format targetFormat) {
        return program.ShaderKey + "|fmt=" + std::to_string(static_cast<uint32_t>(targetFormat)) +
               "|blend=" + std::to_string(static_cast<uint32_t>(program.BlendMode));
    }

    void PackParamBuffer(const CanvasMaterialProgram& program,
                         const CanvasMaterialInstanceSpec& spec,
                         std::vector<uint8_t>& outBytes) {
        const size_t size = std::max<size_t>(256u, program.MaterialParametersBytes);
        outBytes.assign(size, 0u);
        if (!program.DefaultParamBuffer.empty()) {
            const size_t copyLen = std::min(program.DefaultParamBuffer.size(), outBytes.size());
            std::memcpy(outBytes.data(), program.DefaultParamBuffer.data(), copyLen);
        }
        for (const auto& [name, val] : spec.Params) {
            for (const auto& field : program.ParamFields) {
                if (field.Name != name) continue;
                const uint32_t copyBytes = std::min<uint32_t>(field.ByteSize, field.ComponentCount * 4u);
                if (field.ByteOffset + copyBytes <= outBytes.size()) {
                    const float components[4] = { val.x, val.y, val.z, val.w };
                    std::memcpy(outBytes.data() + field.ByteOffset, components, copyBytes);
                }
                break;
            }
        }
    }

} // namespace

    bool CanvasRenderer::Storage::InitMaterialSamplers() {
        return SamplerLinearRepeat.Init(RHISamplerDesc::Bilinear(RHIAddressMode::Repeat)) &&
               SamplerLinearClamp.Init(RHISamplerDesc::Bilinear(RHIAddressMode::ClampToEdge)) &&
               SamplerPointRepeat.Init(RHISamplerDesc::Point(RHIAddressMode::Repeat)) &&
               SamplerPointClamp.Init(RHISamplerDesc::Point(RHIAddressMode::ClampToEdge));
    }

    CanvasRenderer::Storage::MaterialPipelineEntry* CanvasRenderer::Storage::GetOrCreateMaterialPipeline(
        const CanvasMaterialProgram& program,
        nri::Format targetFormat,
        std::string& outError) {
        outError.clear();
        const std::string key = MakePipelineKey(program, targetFormat);
        if (const auto it = MaterialPipelines.find(key); it != MaterialPipelines.end()) {
            if (it->second.Valid && it->second.Pipeline && it->second.Revision == program.Revision) {
                return &it->second;
            }
            if (!it->second.Valid && it->second.Revision == program.Revision) {
                return nullptr;
            }
        }

        MaterialPipelineEntry entry{};
        entry.Revision = program.Revision;
        const auto reflectedLayout = program.Reflection.BuildPipelineLayoutDesc(0u);
        entry.AutoLayout = {};
        entry.AutoLayout.RootRegisterSpace = 0u;
        entry.AutoLayout.ShaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;

        nri::RootDescriptorDesc frameCB{};
        frameCB.registerIndex = 0u;
        frameCB.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
        frameCB.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
        entry.AutoLayout.RootDescriptors.push_back(frameCB);
        entry.FrameCBRootSlot = 0;

        bool hasParamCB = program.UsesMaterialParametersCB;
        if (!hasParamCB) {
            for (const auto& res : program.Reflection.Resources) {
                if (res.Type == RHIResourceType::ConstantBuffer && res.Space == 0u && res.BindPoint == 2u) {
                    hasParamCB = true;
                    break;
                }
            }
        }
        if (hasParamCB) {
            nri::RootDescriptorDesc paramCB{};
            paramCB.registerIndex = 2u;
            paramCB.descriptorType = nri::DescriptorType::CONSTANT_BUFFER;
            paramCB.shaderStages = nri::StageBits::VERTEX_SHADER | nri::StageBits::FRAGMENT_SHADER;
            entry.AutoLayout.RootDescriptors.push_back(paramCB);
            entry.ParamCBRootSlot = 1;
        }

        for (const auto& ds : reflectedLayout.DescriptorSets) {
            if (ds.RegisterSpace == 1u) {
                entry.AutoLayout.DescriptorSets.push_back(ds);
                entry.Space1SetIndex = 0;
                break;
            }
        }

        if (!entry.Layout.Init(entry.AutoLayout.GetDesc())) {
            outError = "Failed to initialize UI material pipeline layout for '" + program.ShaderKey + "'";
            entry.Valid = false;
            MaterialPipelines[key] = std::move(entry);
            return nullptr;
        }

        RHIGraphicsPipelineDesc pdesc{};
        pdesc.Layout = &entry.Layout;
        pdesc.Shaders = { program.Vertex, program.Fragment };
        pdesc.Rasterizer.CullMode = nri::CullMode::NONE;
        pdesc.DepthStencil.DepthTestEnable = false;
        pdesc.DepthStencil.DepthWriteEnable = false;
        pdesc.DepthStencil.DepthStencilFormat = nri::Format::UNKNOWN;
        pdesc.ColorAttachmentFormats = { targetFormat };
        pdesc.ColorAttachments = { BlendDescForUI(program.BlendMode) };
        pdesc.VertexInput.Streams = { { 0, sizeof(CanvasVertex), nri::VertexStreamStepRate::PER_VERTEX } };
        pdesc.VertexInput.Attributes = CanvasVertexAttributes();

        entry.Pipeline = RHIPipelineCache::Get().GetOrCreateGraphicsPipeline(pdesc);
        if (!entry.Pipeline) {
            outError = "Failed to create UI material graphics pipeline";
            entry.Valid = false;
            MaterialPipelines[key] = std::move(entry);
            return nullptr;
        }

        entry.Valid = true;
        auto [insertedIt, ok] = MaterialPipelines.insert_or_assign(key, std::move(entry));
        (void)ok;
        return &insertedIt->second;
    }

    void CanvasRenderer::Storage::ResolveFrameMaterials(
        std::span<const CanvasMaterialInstanceSpec> materials,
        RHIShaderFormat shaderFormat,
        nri::Format targetFormat,
        BufferSlot& bufSlot,
        std::vector<CanvasMaterialProgram>& outPrograms,
        std::vector<MaterialPipelineEntry*>& outPipelines,
        std::vector<bool>& outValid,
        uint32_t& outFallbackCount,
        uint32_t& outRequiredSets,
        uint32_t& outRequiredTextures,
        uint32_t& outRequiredSamplers) {
        const size_t count = materials.size();
        outPrograms.assign(count, {});
        outPipelines.assign(count, nullptr);
        outValid.assign(count, false);
        outFallbackCount = 0u;
        outRequiredSets = 0u;
        outRequiredTextures = 0u;
        outRequiredSamplers = 0u;
        if (count == 0u) return;

        if (bufSlot.MaterialParamCBs.size() < count) {
            bufSlot.MaterialParamCBs.resize(count);
        }

        for (size_t i = 0; i < count; ++i) {
            const auto& spec = materials[i];
            std::string err;
            if (!CanvasMaterialResolver::Resolve(spec.MaterialPath, shaderFormat, outPrograms[i], err)) {
                ++outFallbackCount;
                if (LoggedMissingMaterials.insert(spec.MaterialPath).second) {
                    KITE_CORE_WARN("CanvasRenderer: falling back to default UI shader for '{}': {}", spec.MaterialPath, err);
                }
                continue;
            }
            auto* entry = GetOrCreateMaterialPipeline(outPrograms[i], targetFormat, err);
            if (!entry) {
                ++outFallbackCount;
                if (LoggedMissingMaterials.insert(spec.MaterialPath).second) {
                    KITE_CORE_WARN("CanvasRenderer: pipeline creation failed for UI material '{}': {}", spec.MaterialPath, err);
                }
                continue;
            }
            outPipelines[i] = entry;
            outValid[i] = true;

            if (entry->Space1SetIndex >= 0) {
                ++outRequiredSets;
                const auto& setStorage = entry->AutoLayout.DescriptorSets[static_cast<size_t>(entry->Space1SetIndex)];
                for (const auto& range : setStorage.Ranges) {
                    if (range.descriptorType == nri::DescriptorType::TEXTURE) {
                        outRequiredTextures += range.descriptorNum;
                    } else if (range.descriptorType == nri::DescriptorType::SAMPLER) {
                        outRequiredSamplers += range.descriptorNum;
                    }
                }
            }
        }
    }

    bool CanvasRenderer::Storage::PopulateFrameMaterialDescriptors(
        std::span<const CanvasMaterialInstanceSpec> materials,
        const std::vector<CanvasMaterialProgram>& programs,
        const std::vector<MaterialPipelineEntry*>& pipelines,
        const std::vector<bool>& validFlags,
        BufferSlot& bufSlot,
        RHIDescriptorPool& pool,
        std::vector<ResolvedBatchMaterial>& outResolved) {
        const size_t count = materials.size();
        outResolved.assign(count, {});
        if (count == 0u) return true;

        std::vector<uint8_t> packedBytes;
        for (size_t i = 0; i < count; ++i) {
            if (!validFlags[i] || !pipelines[i]) continue;
            auto& entry = *pipelines[i];
            const auto& prog = programs[i];
            const auto& spec = materials[i];

            ResolvedBatchMaterial resolved{};
            resolved.Valid = true;
            resolved.PipelineEntry = &entry;

            if (entry.ParamCBRootSlot >= 0) {
                auto& cb = bufSlot.MaterialParamCBs[i];
                const uint64_t cbSize = std::max<uint64_t>(256ull, (prog.MaterialParametersBytes + 255ull) & ~255ull);
                if (!cb.IsValid() || cb.GetSize() < cbSize) {
                    if (!cb.Init(RHIBufferDesc::Constant(cbSize, RHIMemoryLocation::HostUpload, "CanvasUIParamCB"), nullptr)) {
                        return false;
                    }
                }
                PackParamBuffer(prog, spec, packedBytes);
                if (!cb.UpdateData(packedBytes.data(), std::min<uint64_t>(packedBytes.size(), cb.GetSize()), 0)) {
                    return false;
                }
                resolved.ParamCB = &cb;
            }

            if (entry.Space1SetIndex >= 0) {
                auto* set = pool.AllocateDescriptorSet(entry.Layout, static_cast<uint32_t>(entry.Space1SetIndex));
                if (!set) return false;
                const auto& setStorage = entry.AutoLayout.DescriptorSets[static_cast<size_t>(entry.Space1SetIndex)];
                for (uint32_t r = 0; r < static_cast<uint32_t>(setStorage.Ranges.size()); ++r) {
                    const auto& range = setStorage.Ranges[r];
                    if (range.descriptorType == nri::DescriptorType::TEXTURE) {
                        std::vector<nri::Descriptor*> srvs(range.descriptorNum, RHIMaterial::GetDefaultWhiteTexture()->GetSRV());
                        for (uint32_t slotOffset = 0; slotOffset < range.descriptorNum; ++slotOffset) {
                            const uint32_t reg = range.baseRegisterIndex + slotOffset;
                            for (const auto& texSpec : prog.Textures) {
                                if (texSpec.Binding != reg || texSpec.Path.empty()) continue;
                                ImageDecodeOptions opts{};
                                opts.SRGB = texSpec.IsSRGB;
                                const ImageSourceData src = ImageTextureCache::Resolve(PathFromUtf8(texSpec.Path), opts);
                                if (src.Image) {
                                    if (auto gpuTex = ImageTextureCache::GetNative(src); gpuTex && gpuTex->IsValid() && gpuTex->GetSRV()) {
                                        srvs[slotOffset] = gpuTex->GetSRV();
                                        Images.push_back(std::move(gpuTex));
                                    }
                                }
                                break;
                            }
                        }
                        if (!pool.UpdateTextureRange(set, r, 0u, srvs)) return false;
                    } else if (range.descriptorType == nri::DescriptorType::SAMPLER) {
                        std::vector<nri::Descriptor*> samplers(range.descriptorNum, SamplerLinearRepeat.GetNative());
                        for (uint32_t slotOffset = 0; slotOffset < range.descriptorNum; ++slotOffset) {
                            const uint32_t reg = range.baseRegisterIndex + slotOffset;
                            for (const auto& texSpec : prog.Textures) {
                                if (texSpec.Binding != reg) continue;
                                const std::string pol = ToLowerAsciiUI(texSpec.SamplerPolicy);
                                if (pol == "linearclamp" || pol == "linear_clamp") {
                                    samplers[slotOffset] = SamplerLinearClamp.GetNative();
                                } else if (pol == "pointrepeat" || pol == "point_repeat" || pol == "pointwrap" || pol == "point_wrap") {
                                    samplers[slotOffset] = SamplerPointRepeat.GetNative();
                                } else if (pol == "pointclamp" || pol == "point_clamp") {
                                    samplers[slotOffset] = SamplerPointClamp.GetNative();
                                } else {
                                    samplers[slotOffset] = SamplerLinearRepeat.GetNative();
                                }
                                break;
                            }
                        }
                        if (!pool.UpdateSamplerRange(set, r, 0u, samplers)) return false;
                    }
                }
                resolved.Space1Set = set;
            }
            outResolved[i] = resolved;
        }
        return true;
    }

} // namespace Kite
