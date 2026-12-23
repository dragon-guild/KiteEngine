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

#include "TerrainRVTBakePass.hpp"

#include <Kite/Log.hpp>
#include <Kite/PerspectiveCamera.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RHI/RHIMaterial.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>

namespace Kite::Passes {
namespace {

using namespace RHI;

uint32_t CountBakeRootDwords(const nri::PipelineLayoutDesc& desc) noexcept {
    uint32_t dwords = desc.rootDescriptorNum * 2u;
    for (uint32_t i = 0u; i < desc.descriptorSetNum; ++i) {
        bool hasRes = false;
        bool hasSamp = false;
        for (uint32_t r = 0u; r < desc.descriptorSets[i].rangeNum; ++r) {
            if (desc.descriptorSets[i].ranges[r].descriptorType == nri::DescriptorType::SAMPLER) {
                hasSamp = true;
            } else {
                hasRes = true;
            }
        }
        if (hasRes) ++dwords;
        if (hasSamp) ++dwords;
    }
    return dwords;
}

uint64_t MixHash64(uint64_t h, uint64_t v) noexcept {
    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6u) + (h >> 2u);
    return h;
}

uint64_t HashFloatBits(uint64_t h, float v) noexcept {
    uint32_t u = 0u;
    std::memcpy(&u, &v, sizeof(u));
    return MixHash64(h, u);
}

struct TerrainSplatChunkInfo {
    uint64_t Key = 0ull;
    uint64_t Signature = 0ull;
    double WorldMinX = 0.0;
    double WorldMinZ = 0.0;
    double WorldMaxX = 0.0;
    double WorldMaxZ = 0.0;
    glm::vec2 RelMinXZ{ 0.0f };
    glm::vec2 RelSizeXZ{ 1.0f };
    float ChunkSliceIndex = 0.0f;
    float LayerCount = 1.0f;
    float TilingScale = 0.25f;
    float FarTilingScale = 0.05f;
    float HeightContrast = 0.25f;
    std::shared_ptr<const RHITexture> AlbedoArray;
    std::shared_ptr<const RHITexture> NormalArray;
    std::shared_ptr<const RHITexture> ORMArray;
    std::shared_ptr<const RHITexture> SplatWeight0;
    std::shared_ptr<const RHITexture> SplatWeight1;
};

bool ExtractTerrainChunkInfo(
    const RenderWorld& world,
    const RenderMeshInstance& inst,
    const RenderMaterialRecord& mat,
    TerrainSplatChunkInfo& out) {
    const RenderMeshRecord* meshRec = world.FindMeshRecord(inst);
    if (!meshRec || !meshRec->HasProceduralLocalBounds) {
        return false;
    }
    const std::string_view matPath(mat.MaterialPath);
    const bool isTerrainSplatMat = (matPath == "builtin://terrain/M_TerrainSplat" ||
                                    matPath.find("M_TerrainSplat") != std::string_view::npos);
    if (!isTerrainSplatMat) {
        return false;
    }

    auto findProcTex = [&](std::string_view slot, uint64_t& outRev) -> std::shared_ptr<const RHITexture> {
        for (const auto& ov : mat.ProceduralTextureOverrides) {
            if (ov.SlotName == slot && ov.Texture && ov.Texture->IsValid()) {
                outRev = ov.ContentRevision;
                return ov.Texture;
            }
        }
        outRev = 0ull;
        return nullptr;
    };

    uint64_t revAlb = 0ull, revNrm = 0ull, revOrm = 0ull, revSp0 = 0ull, revSp1 = 0ull;
    out.AlbedoArray = findProcTex("AlbedoArray", revAlb);
    out.NormalArray = findProcTex("NormalArray", revNrm);
    out.ORMArray = findProcTex("ORMArray", revOrm);
    out.SplatWeight0 = findProcTex("SplatWeightArray0", revSp0);
    out.SplatWeight1 = findProcTex("SplatWeightArray1", revSp1);
    if (!out.SplatWeight0 || !out.AlbedoArray) {
        return false;
    }

    for (const auto& ov : mat.GraphOverrides) {
        if (ov.Name == "ChunkSliceIndex") out.ChunkSliceIndex = ov.Value[0];
        else if (ov.Name == "LayerCount") out.LayerCount = ov.Value[0];
        else if (ov.Name == "TilingScale") out.TilingScale = ov.Value[0];
        else if (ov.Name == "FarTilingScale") out.FarTilingScale = ov.Value[0];
        else if (ov.Name == "HeightContrast") out.HeightContrast = ov.Value[0];
    }

    const glm::vec3 lMin = meshRec->ProceduralLocalBoundsMin;
    const glm::vec3 lMax = meshRec->ProceduralLocalBoundsMax;
    glm::vec3 wMin((std::numeric_limits<float>::max)());
    glm::vec3 wMax(std::numeric_limits<float>::lowest());
    for (int ci = 0; ci < 8; ++ci) {
        const glm::vec3 corner(
            (ci & 1) ? lMax.x : lMin.x,
            (ci & 2) ? lMax.y : lMin.y,
            (ci & 4) ? lMax.z : lMin.z);
        const glm::vec3 wc = glm::vec3(inst.WorldTransform * glm::vec4(corner, 1.0f));
        wMin = (glm::min)(wMin, wc);
        wMax = (glm::max)(wMax, wc);
    }

    const glm::dvec3 originD = world.HasViewOrigin ? world.ViewOriginD : glm::dvec3(0.0);
    out.RelMinXZ = glm::vec2(wMin.x, wMin.z);
    out.RelSizeXZ = glm::max(
        glm::vec2(1e-4f),
        glm::vec2(wMax.x - wMin.x, wMax.z - wMin.z));
    out.WorldMinX = static_cast<double>(wMin.x) + originD.x;
    out.WorldMinZ = static_cast<double>(wMin.z) + originD.z;
    out.WorldMaxX = static_cast<double>(wMax.x) + originD.x;
    out.WorldMaxZ = static_cast<double>(wMax.z) + originD.z;

    out.Key = inst.SubInstanceKey != 0ull
        ? inst.SubInstanceKey
        : MixHash64(static_cast<uint64_t>(inst.EntityID), static_cast<uint64_t>(inst.StableUUID));

    uint64_t sig = 14695981039346656037ull;
    sig = MixHash64(sig, revAlb);
    sig = MixHash64(sig, revNrm);
    sig = MixHash64(sig, revOrm);
    sig = MixHash64(sig, revSp0);
    sig = MixHash64(sig, revSp1);
    sig = MixHash64(sig, mat.ContentRevision);
    sig = HashFloatBits(sig, out.ChunkSliceIndex);
    sig = HashFloatBits(sig, out.LayerCount);
    sig = HashFloatBits(sig, out.TilingScale);
    sig = HashFloatBits(sig, out.FarTilingScale);
    sig = HashFloatBits(sig, out.HeightContrast);
    out.Signature = sig;
    return true;
}

} // namespace

bool TerrainRVTBakePass::Init(const RHIDevice& device) {
    Shutdown();
    if (!device.CanCreateResources()) {
        return false;
    }
    m_DeviceEpoch = device.GetEpoch();
    if (!m_LinearRepeatSampler.Init(RHISamplerDesc::Trilinear(RHIAddressMode::Repeat)) ||
        !m_LinearClampSampler.Init(RHISamplerDesc::Trilinear(RHIAddressMode::ClampToEdge))) {
        Shutdown();
        return false;
    }
    if (!CompileShaders(device) || !CreatePipelineAndRings()) {
        Shutdown();
        return false;
    }
    m_Initialized = true;
    return true;
}

void TerrainRVTBakePass::RevertPendingFrameIfUnrecorded() noexcept {
    if (m_Frame.has_value() && !m_DispatchesRecorded && !m_Frame->PlannedJobs.empty()) {
        TerrainRVTPagePool::Get().RevertPlannedBakes(m_Frame->PlannedJobs);
    }
}

void TerrainRVTBakePass::Shutdown() {
    RevertPendingFrameIfUnrecorded();
    m_Recorder.Reset();
    m_Frame.reset();
    m_PreparedCB = nullptr;
    m_PreparedIndirStaging = nullptr;
    m_PreparedIndirRowPitch = 0u;
    m_PreparedIndirSlicePitch = 0u;
    m_DispatchesRecorded = false;
    m_PlannedJobs.clear();
    m_ChunkRevisionCache.clear();
    m_IndirectionStagingRing.Shutdown();
    m_ConstantRing.Shutdown();
    m_DescRing.Shutdown();
    m_LinearClampSampler.Shutdown();
    m_LinearRepeatSampler.Shutdown();
    m_Pipeline = nullptr;
    m_Layout.Shutdown();
    m_BakeCS = {};
    m_RootDwords = 0u;
    m_DeviceEpoch = 0ull;
    m_Initialized = false;
}

bool TerrainRVTBakePass::ReloadShaders(const RHIDevice& device) {
    return Init(device);
}

bool TerrainRVTBakePass::CompileShaders(const RHIDevice& device) {
    std::filesystem::path path;
    std::string src;
    if (!LoadSceneShaderSource("TerrainRVTBake.hlsl", path, src, "TerrainRVTBakePass")) {
        return false;
    }
    return CompileSceneShaderEntry(device, src, path, "CSTerrainRVTBake", RHIShaderStage::Compute,
                                   m_BakeCS, "TerrainRVTBakePass CS");
}

bool TerrainRVTBakePass::CreatePipelineAndRings() {
    const nri::StageBits csStage = nri::StageBits::COMPUTE_SHADER;
    const nri::RootDescriptorDesc rootCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, csStage };
    std::array<nri::DescriptorRangeDesc, 3> s1Ranges{};
    s1Ranges[0] = { 0u, 5u, nri::DescriptorType::TEXTURE, csStage, nri::DescriptorRangeBits::NONE };
    s1Ranges[1] = { 5u, 2u, nri::DescriptorType::STORAGE_TEXTURE, csStage, nri::DescriptorRangeBits::NONE };
    s1Ranges[2] = { 0u, 2u, nri::DescriptorType::SAMPLER, csStage, nri::DescriptorRangeBits::NONE };

    const nri::DescriptorSetDesc s1Set{
        1u, s1Ranges.data(), static_cast<uint32_t>(s1Ranges.size()), nri::DescriptorSetBits::NONE
    };
    nri::PipelineLayoutDesc pl{};
    pl.rootRegisterSpace = 0u;
    pl.rootDescriptors = &rootCB;
    pl.rootDescriptorNum = 1u;
    pl.descriptorSets = &s1Set;
    pl.descriptorSetNum = 1u;
    pl.shaderStages = csStage;

    m_RootDwords = CountBakeRootDwords(pl);
    if (m_RootDwords > 64u || !m_Layout.Init(pl)) {
        KITE_CORE_ERROR("TerrainRVTBakePass: compute layout invalid (dwords={})", m_RootDwords);
        return false;
    }

    RHIComputePipelineDesc cpDesc{};
    cpDesc.Layout = &m_Layout;
    cpDesc.ComputeShader = m_BakeCS;
    m_Pipeline = RHIPipelineCache::Get().GetOrCreateComputePipeline(cpDesc);
    if (!m_Pipeline) {
        KITE_CORE_ERROR("TerrainRVTBakePass: failed creating compute pipeline");
        return false;
    }

    RHIDescriptorRingDesc descRing{};
    descRing.PoolDesc.MaxDescriptorSets = kMaxBakeDispatchesPerFrame;
    descRing.PoolDesc.MaxTextures = kMaxBakeDispatchesPerFrame * 5u;
    descRing.PoolDesc.MaxStorageTextures = kMaxBakeDispatchesPerFrame * 2u;
    descRing.PoolDesc.MaxSamplers = kMaxBakeDispatchesPerFrame * 2u;
    descRing.MinSlots = 3u;
    descRing.MaxSlots = 8u;
    descRing.DebugName = "TerrainRVTBakeDescRing";
    if (!m_DescRing.Init(descRing, [this](RHIDescriptorPool& pool, std::vector<nri::DescriptorSet*>& outSets) {
            const std::array<nri::Descriptor*, 2> samps{
                m_LinearRepeatSampler.GetNative(), m_LinearClampSampler.GetNative()
            };
            for (uint32_t i = 0u; i < kMaxBakeDispatchesPerFrame; ++i) {
                auto* s1 = pool.AllocateDescriptorSet(m_Layout, 0u);
                if (!s1 || !pool.UpdateSamplerRange(s1, 2u, 0u, samps)) {
                    return false;
                }
                outSets.push_back(s1);
            }
            return true;
        })) {
        return false;
    }

    RHIBufferRingDesc cbDesc{};
    cbDesc.BufferDesc = RHIBufferDesc::Constant(
        static_cast<uint64_t>(kMaxBakeDispatchesPerFrame) * sizeof(RHITerrainRVTBakeConstants),
        RHIMemoryLocation::HostUpload,
        "TerrainRVTBakeCBuf");
    cbDesc.BufferDesc.ConstantViewSize = sizeof(RHITerrainRVTBakeConstants);
    cbDesc.MinSlots = 3u;
    cbDesc.MaxSlots = 8u;
    if (!m_ConstantRing.Init(cbDesc)) {
        return false;
    }

    RHIBufferRingDesc stagingDesc{};
    stagingDesc.BufferDesc.Size = 16384u;
    stagingDesc.BufferDesc.Usage = RHIBufferUsage::None;
    stagingDesc.BufferDesc.MemoryLocation = RHIMemoryLocation::HostUpload;
    stagingDesc.BufferDesc.DebugName = "TerrainRVTIndirStaging";
    stagingDesc.MinSlots = 3u;
    stagingDesc.MaxSlots = 8u;
    if (!m_IndirectionStagingRing.Init(stagingDesc)) {
        return false;
    }
    return true;
}

TerrainRVTBakeBinding TerrainRVTBakePass::PrepareTerrainRVTFrame(
    const RenderWorld& world,
    const PerspectiveCamera& camera,
    const SceneRenderSettings& settings,
    RenderGraph* graph,
    TerrainRVTFrameInfo& outInfo,
    uint32_t* dispatchCount) {
    outInfo = {};
    TerrainRVTBakeBinding binding{};
    binding.DispatchCount = dispatchCount;

    if (!m_Initialized || !settings.EnableTerrainRVT) {
        return binding;
    }

    std::vector<TerrainSplatChunkInfo> chunks;
    chunks.reserve(32u);
    double terMinX = (std::numeric_limits<double>::max)();
    double terMinZ = (std::numeric_limits<double>::max)();
    double terMaxX = std::numeric_limits<double>::lowest();
    double terMaxZ = std::numeric_limits<double>::lowest();

    for (const auto& inst : world.Meshes) {
        const auto& mat = world.GetMaterialRecord(inst);
        TerrainSplatChunkInfo info{};
        if (!ExtractTerrainChunkInfo(world, inst, mat, info)) {
            continue;
        }
        terMinX = (std::min)(terMinX, info.WorldMinX);
        terMinZ = (std::min)(terMinZ, info.WorldMinZ);
        terMaxX = (std::max)(terMaxX, info.WorldMaxX);
        terMaxZ = (std::max)(terMaxZ, info.WorldMaxZ);
        chunks.push_back(std::move(info));
    }

    if (chunks.empty()) {
        return binding;
    }

    auto& pool = TerrainRVTPagePool::Get();
    const float desiredTileSize = std::clamp(settings.TerrainRVTTileWorldSizeMeters, 2.0f, 128.0f);
    if (std::abs(pool.GetWindowState().TileWorldSizeMeters - desiredTileSize) > 1e-3f ||
        pool.GetStats().PhysicalSlotCapacity == 0u) {
        TerrainRVTPagePoolDesc desc{};
        desc.TileWorldSizeMeters = desiredTileSize;
        desc.MaxBakesPerFrame = std::clamp(settings.TerrainRVTMaxBakesPerFrame, 1u, kMaxBakeDispatchesPerFrame);
        (void)pool.Init(desc);
        m_ChunkRevisionCache.clear();
    }

    ++m_FrameTick;
    for (const auto& rect : world.TerrainDirtyRects) {
        pool.InvalidateWorldRect(rect.x, rect.y, rect.z, rect.w);
    }

    for (const auto& ch : chunks) {
        auto it = m_ChunkRevisionCache.find(ch.Key);
        if (it == m_ChunkRevisionCache.end()) {
            m_ChunkRevisionCache.emplace(ch.Key, ch.Signature);
            pool.InvalidateWorldRect(ch.WorldMinX, ch.WorldMinZ, ch.WorldMaxX, ch.WorldMaxZ);
        } else if (it->second != ch.Signature) {
            it->second = ch.Signature;
            pool.InvalidateWorldRect(ch.WorldMinX, ch.WorldMinZ, ch.WorldMaxX, ch.WorldMaxZ);
        }
    }

    const glm::dvec3 originD = world.HasViewOrigin ? world.ViewOriginD : glm::dvec3(0.0);
    const glm::vec3 camRelPos = world.HasViewOrigin
        ? camera.MakeRelativeToOrigin(originD).GetPosition()
        : camera.GetPosition();
    pool.UpdateCameraWindow(originD, camRelPos, m_FrameTick);

    if (!pool.EnsureGPUResources(true, m_DeviceEpoch, false)) {
        return binding;
    }

    const auto albTex = pool.GetAlbedoRoughAtlasTexture();
    const auto nrmTex = pool.GetNormalORMAtlasTexture();
    const auto indTex = pool.GetIndirectionTexture();
    if (!albTex || !albTex->IsValid() || !nrmTex || !nrmTex->IsValid() || !indTex || !indTex->IsValid()) {
        return binding;
    }

    const uint32_t maxBakes = std::clamp(settings.TerrainRVTMaxBakesPerFrame, 1u, kMaxBakeDispatchesPerFrame);
    m_PlannedJobs.clear();
    pool.PlanFrameBakes(terMinX, terMinZ, terMaxX, terMaxZ, maxBakes, m_FrameTick, m_PlannedJobs);

    const auto win = pool.GetWindowState();
    binding.Enabled = true;
    binding.AlbedoRoughAtlas = albTex;
    binding.NormalORMAtlas = nrmTex;
    binding.IndirectionTex = indTex;
    binding.PlannedJobs = m_PlannedJobs;
    binding.UploadIndirection = pool.GetIndirectionUploadSnapshot(
        binding.IndirectionDim, binding.IndirectionRGBA, binding.IndirectionRevision);

    const double gutterWorld = static_cast<double>(win.BorderTexels) *
        (static_cast<double>(win.TileWorldSizeMeters) /
         static_cast<double>(std::max(1u, win.PageResolution - 2u * win.BorderTexels)));

    binding.Dispatches.reserve(m_PlannedJobs.size());
    for (const auto& job : m_PlannedJobs) {
        std::array<const TerrainSplatChunkInfo*, 4> overlapping{};
        uint32_t overlapCount = 0u;
        const double qMinX = job.WorldMinX - gutterWorld;
        const double qMinZ = job.WorldMinZ - gutterWorld;
        const double qMaxX = job.WorldMaxX + gutterWorld;
        const double qMaxZ = job.WorldMaxZ + gutterWorld;

        for (const auto& ch : chunks) {
            if (ch.WorldMaxX < qMinX || ch.WorldMinX > qMaxX ||
                ch.WorldMaxZ < qMinZ || ch.WorldMinZ > qMaxZ) {
                continue;
            }
            if (overlapCount < 4u) {
                overlapping[overlapCount++] = &ch;
            }
        }
        if (overlapCount == 0u) {
            overlapping[0] = &chunks.front();
            overlapCount = 1u;
        }

        const TerrainSplatChunkInfo* primary = overlapping[0];
        TerrainRVTBakeDispatch disp{};
        disp.Constants.TileInfo0 = glm::vec4(
            job.TileOriginRelXZ.x,
            job.TileOriginRelXZ.y,
            win.TileWorldSizeMeters,
            static_cast<float>(win.PageResolution));
        disp.Constants.TileInfo1 = glm::vec4(
            static_cast<float>(job.SlotX * win.PageResolution),
            static_cast<float>(job.SlotY * win.PageResolution),
            static_cast<float>(win.BorderTexels),
            primary->LayerCount);
        disp.Constants.MaterialInfo = glm::vec4(
            primary->TilingScale,
            primary->FarTilingScale,
            primary->HeightContrast,
            static_cast<float>(overlapCount));
        for (uint32_t ci = 0u; ci < overlapCount; ++ci) {
            const TerrainSplatChunkInfo* ch = overlapping[ci];
            disp.Constants.ChunkRect[ci] = glm::vec4(
                ch->RelMinXZ.x, ch->RelMinXZ.y, ch->RelSizeXZ.x, ch->RelSizeXZ.y);
            disp.Constants.ChunkSlices[static_cast<glm::length_t>(ci)] = ch->ChunkSliceIndex;
        }
        disp.AlbedoArray = primary->AlbedoArray;
        disp.NormalArray = primary->NormalArray;
        disp.ORMArray = primary->ORMArray;
        disp.SplatWeight0 = primary->SplatWeight0;
        disp.SplatWeight1 = primary->SplatWeight1;
        binding.Dispatches.push_back(std::move(disp));
        if (binding.Dispatches.size() >= kMaxBakeDispatchesPerFrame) {
            break;
        }
    }

    if (graph && !binding.Dispatches.empty()) {
        binding.AlbedoRoughRes = graph->Import("TerrainRVTAlbedoRoughAtlas", albTex->GetNative(), true);
        binding.NormalORMRes = graph->Import("TerrainRVTNormalORMAtlas", nrmTex->GetNative(), true);
    }
    if (graph && binding.UploadIndirection) {
        binding.IndirectionRes = graph->Import("TerrainRVTIndirection", indTex->GetNative(), true);
    }

    outInfo.Active = true;
    outInfo.RVTParams = glm::vec4(
        win.TileWorldSizeMeters,
        static_cast<float>(win.IndirectionDim),
        static_cast<float>(win.PhysicalSlotsPerAxis),
        1.0f);
    outInfo.RVTOriginAndBorder = glm::vec4(
        win.OriginRelXZ.x,
        win.OriginRelXZ.y,
        static_cast<float>(win.PageResolution),
        static_cast<float>(win.BorderTexels));
    outInfo.AlbedoRoughAtlas = albTex;
    outInfo.NormalORMAtlas = nrmTex;
    outInfo.IndirectionTex = indTex;
    outInfo.AlbedoRoughRes = binding.AlbedoRoughRes;
    outInfo.NormalORMRes = binding.NormalORMRes;
    outInfo.IndirectionRes = binding.IndirectionRes;
    outInfo.PlannedBakeCount = static_cast<uint32_t>(binding.Dispatches.size());
    outInfo.NeedsPass = (!binding.Dispatches.empty() || binding.UploadIndirection);
    return binding;
}

void TerrainRVTBakePass::SetFrameInputs(TerrainRVTBakeBinding binding) {
    RevertPendingFrameIfUnrecorded();
    m_Frame = std::move(binding);
    m_PreparedCB = nullptr;
    m_PreparedIndirStaging = nullptr;
    m_PreparedIndirRowPitch = 0u;
    m_PreparedIndirSlicePitch = 0u;
    m_DispatchesRecorded = false;
}

void TerrainRVTBakePass::ClearFrameInputs() noexcept {
    RevertPendingFrameIfUnrecorded();
    m_Frame.reset();
    m_PreparedCB = nullptr;
    m_PreparedIndirStaging = nullptr;
    m_PreparedIndirRowPitch = 0u;
    m_PreparedIndirSlicePitch = 0u;
    m_DispatchesRecorded = false;
}

void TerrainRVTBakePass::StampCompletion(RHICompletionToken completion) {
    if (!completion) return;
    m_DescRing.StampActiveCompletion(completion);
    m_ConstantRing.StampActive(completion);
    m_IndirectionStagingRing.StampActive(completion);
}

RenderPassResult TerrainRVTBakePass::Configure(const RenderPassContext&) {
    if (!m_Frame.has_value() || !m_Frame->Enabled ||
        (m_Frame->Dispatches.empty() && !m_Frame->UploadIndirection)) {
        return { RenderPassStatus::Disabled, "TerrainRVTBake: disabled" };
    }
    return {};
}

void TerrainRVTBakePass::Declare(RenderGraph& graph) {
    if (!m_Frame.has_value() || !m_Frame->Enabled ||
        (m_Frame->Dispatches.empty() && !m_Frame->UploadIndirection)) {
        return;
    }
    std::vector<RenderGraph::Use> uses;
    uses.reserve(3u);
    if (m_Frame->AlbedoRoughRes != UINT32_MAX) {
        uses.push_back({
            m_Frame->AlbedoRoughRes, RHIResourceLayout::ShaderResourceStorage,
            RenderGraph::Access::ReadWrite
        });
    }
    if (m_Frame->NormalORMRes != UINT32_MAX) {
        uses.push_back({
            m_Frame->NormalORMRes, RHIResourceLayout::ShaderResourceStorage,
            RenderGraph::Access::ReadWrite
        });
    }
    if (m_Frame->IndirectionRes != UINT32_MAX) {
        uses.push_back({
            m_Frame->IndirectionRes, RHIResourceLayout::CopyDest,
            RenderGraph::Access::Write
        });
    }
    graph.AddPass(GetName(), std::move(uses));
}

RenderPassResult TerrainRVTBakePass::Prepare(const RenderPassContext& context) {
    if (!m_Frame.has_value() || !m_Frame->Enabled ||
        (m_Frame->Dispatches.empty() && !m_Frame->UploadIndirection)) {
        return {};
    }
    if (m_Frame->UploadIndirection) {
        const uint32_t dim = m_Frame->IndirectionDim;
        const size_t srcRowBytes = static_cast<size_t>(dim) * 4u;
        if (dim == 0u || m_Frame->IndirectionRGBA.size() < srcRowBytes * dim || !context.Graph) {
            return RenderPassResult::Failed("TerrainRVTBakePass: invalid indirection upload snapshot");
        }
        auto& device = RHIDevice::Get();
        const auto& alignDesc = device.GetNRICore().GetDeviceDesc(*device.GetNRIDevice()).memoryAlignment;
        const uint32_t rowAlign = (std::max)(1u, static_cast<uint32_t>(alignDesc.uploadBufferTextureRow));
        const uint32_t sliceAlign = (std::max)(1u, static_cast<uint32_t>(alignDesc.uploadBufferTextureSlice));
        const uint32_t alignedRowPitch = ((static_cast<uint32_t>(srcRowBytes) + rowAlign - 1u) / rowAlign) * rowAlign;
        const uint32_t rawSliceBytes = alignedRowPitch * dim;
        const uint32_t totalBytes = ((rawSliceBytes + sliceAlign - 1u) / sliceAlign) * sliceAlign;
        m_PreparedIndirStaging = m_IndirectionStagingRing.AcquireIdle(totalBytes);
        if (!m_PreparedIndirStaging || !m_PreparedIndirStaging->IsValid()) {
            return RenderPassResult::Failed("TerrainRVTBakePass: indirection staging ring exhausted");
        }
        std::vector<uint8_t> staged(totalBytes, 0u);
        for (uint32_t y = 0u; y < dim; ++y) {
            std::memcpy(
                staged.data() + static_cast<size_t>(y) * alignedRowPitch,
                m_Frame->IndirectionRGBA.data() + static_cast<size_t>(y) * srcRowBytes,
                srcRowBytes);
        }
        if (!m_PreparedIndirStaging->UpdateData(staged.data(), totalBytes, 0u) ||
            !context.Graph->DeclareBuffer(GetName(), m_PreparedIndirStaging->AcquireLease(), RHIAccess::CopySource)) {
            return RenderPassResult::Failed("TerrainRVTBakePass: indirection staging upload/declare failed");
        }
        m_PreparedIndirRowPitch = alignedRowPitch;
        m_PreparedIndirSlicePitch = totalBytes;
    }

    const auto& dispatches = m_Frame->Dispatches;
    if (dispatches.empty()) {
        return {};
    }
    const size_t uploadBytes = dispatches.size() * sizeof(RHITerrainRVTBakeConstants);
    m_PreparedCB = m_ConstantRing.AcquireIdle(static_cast<uint32_t>(uploadBytes));
    if (!m_PreparedCB || !m_PreparedCB->IsValid()) {
        return RenderPassResult::Failed("TerrainRVTBakePass: constant buffer ring exhausted");
    }

    std::vector<RHITerrainRVTBakeConstants> staging;
    staging.reserve(dispatches.size());
    for (const auto& d : dispatches) {
        staging.push_back(d.Constants);
    }
    if (!m_PreparedCB->UpdateData(staging.data(), uploadBytes, 0u) ||
        !context.Graph || !context.Graph->DeclareRead(GetName(), m_PreparedCB->GetCBV())) {
        return RenderPassResult::Failed("TerrainRVTBakePass: CB upload/declare failed");
    }

    auto defWhite = RHIMaterial::GetDefaultWhiteTexture2DArray();
    auto defFlat = RHIMaterial::GetDefaultFlatNormalTexture2DArray();
    auto declSrv = [&](const std::shared_ptr<const RHITexture>& tex,
                       const std::shared_ptr<const RHITexture>& fb) {
        nri::Descriptor* d = (tex && tex->GetSRV()) ? tex->GetSRV() : (fb ? fb->GetSRV() : nullptr);
        return !d || context.Graph->DeclareRead(GetName(), d);
    };
    for (const auto& d : dispatches) {
        if (!declSrv(d.AlbedoArray, defWhite) ||
            !declSrv(d.NormalArray, defFlat) ||
            !declSrv(d.ORMArray, defWhite) ||
            !declSrv(d.SplatWeight0, defWhite) ||
            !declSrv(d.SplatWeight1, defWhite)) {
            return RenderPassResult::Failed("TerrainRVTBakePass: SRV declare failed");
        }
    }
    return {};
}

RenderPassResult TerrainRVTBakePass::Record(const RenderPassContext& context) {
    if (!m_Frame.has_value() || !m_Frame->Enabled ||
        (m_Frame->Dispatches.empty() && !m_Frame->UploadIndirection)) {
        return {};
    }
    m_Recorder.SetContext(&context);
    if (!m_Recorder.BeginPass(GetName())) {
        return RenderPassResult::Failed("TerrainRVTBakePass: BeginPass failed");
    }

    const auto& f = *m_Frame;
    auto& cmd = m_Recorder.Commands();
    if (f.UploadIndirection && m_PreparedIndirStaging && f.IndirectionTex && f.IndirectionTex->GetNative()) {
        cmd.KeepAlive(m_PreparedIndirStaging->AcquireLease());
        cmd.KeepAlive(f.IndirectionTex->AcquireLease());
        nri::TextureRegionDesc region{};
        region.width = static_cast<nri::Dim_t>(f.IndirectionDim);
        region.height = static_cast<nri::Dim_t>(f.IndirectionDim);
        region.depth = 1u;
        region.planes = nri::PlaneBits::ALL;
        nri::TextureDataLayoutDesc layout{};
        layout.offset = 0u;
        layout.rowPitch = m_PreparedIndirRowPitch;
        layout.slicePitch = m_PreparedIndirSlicePitch;
        cmd.UploadBufferToTexture(*f.IndirectionTex->GetNative(), region, *m_PreparedIndirStaging->GetNative(), layout);
        TerrainRVTPagePool::Get().MarkIndirectionUploaded(f.IndirectionRevision);
    }

    if (!f.Dispatches.empty() && m_Pipeline && m_PreparedCB && f.AlbedoRoughAtlas && f.NormalORMAtlas) {
        if (!m_DescRing.EnsureIdleSlot(false)) {
            return RenderPassResult::Failed("TerrainRVTBakePass: descriptor ring busy");
        }
        auto* pool = m_DescRing.GetActivePool();
        nri::Descriptor* albUav = f.AlbedoRoughAtlas->GetUAV();
        nri::Descriptor* nrmUav = f.NormalORMAtlas->GetUAV();
        auto defWhite = RHIMaterial::GetDefaultWhiteTexture2DArray();
        auto defFlat = RHIMaterial::GetDefaultFlatNormalTexture2DArray();

        if (!pool || !albUav || !nrmUav || !defWhite || !defFlat) {
            return RenderPassResult::Failed("TerrainRVTBakePass: missing UAV/fallback descriptors");
        }

        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_Layout);
        cmd.SetPipeline(m_Pipeline);
        cmd.KeepAlive(m_PreparedCB->AcquireLease());
        cmd.KeepAlive(pool->AcquireLease());
        pool->Bind(cmd.GetNative());

        for (size_t di = 0u; di < f.Dispatches.size() && di < kMaxBakeDispatchesPerFrame; ++di) {
            const auto& d = f.Dispatches[di];
            auto* s1Set = m_DescRing.GetActiveSet(di);
            if (!s1Set) {
                return RenderPassResult::Failed("TerrainRVTBakePass: missing descriptor set slot");
            }
            const std::array<nri::Descriptor*, 5> srvs{
                (d.AlbedoArray && d.AlbedoArray->GetSRV()) ? d.AlbedoArray->GetSRV() : defWhite->GetSRV(),
                (d.NormalArray && d.NormalArray->GetSRV()) ? d.NormalArray->GetSRV() : defFlat->GetSRV(),
                (d.ORMArray && d.ORMArray->GetSRV()) ? d.ORMArray->GetSRV() : defWhite->GetSRV(),
                (d.SplatWeight0 && d.SplatWeight0->GetSRV()) ? d.SplatWeight0->GetSRV() : defWhite->GetSRV(),
                (d.SplatWeight1 && d.SplatWeight1->GetSRV()) ? d.SplatWeight1->GetSRV() : defWhite->GetSRV()
            };
            if (!pool->UpdateTextureRange(s1Set, 0u, 0u, srvs) ||
                !pool->UpdateStorageTexture(s1Set, 1u, 0u, albUav) ||
                !pool->UpdateStorageTexture(s1Set, 1u, 1u, nrmUav)) {
                return RenderPassResult::Failed("TerrainRVTBakePass: descriptor set update failed");
            }
            cmd.SetRootDescriptor(
                0u, m_PreparedCB->GetCBV(),
                static_cast<uint32_t>(di * sizeof(RHITerrainRVTBakeConstants)),
                nri::BindPoint::COMPUTE);
            if (!m_Recorder.BindDescriptor(0u, s1Set, nri::BindPoint::COMPUTE)) {
                return RenderPassResult::Failed("TerrainRVTBakePass: descriptor bind failed");
            }
            const uint32_t pageRes = static_cast<uint32_t>((std::max)(4.0f, d.Constants.TileInfo0.w));
            const uint32_t groups = (pageRes + 7u) / 8u;
            cmd.Dispatch(groups, groups, 1u);
            if (f.DispatchCount) {
                ++(*f.DispatchCount);
            }
        }
    }

    m_DispatchesRecorded = true;
    m_Recorder.Reset();
    m_PreparedCB = nullptr;
    m_PreparedIndirStaging = nullptr;
    m_Frame.reset();
    return {};
}

void TerrainRVTBakePass::Finalize(const RenderPassContext&, const RenderPassResult&) {
    RevertPendingFrameIfUnrecorded();
    m_Recorder.Reset();
    m_PreparedCB = nullptr;
    m_PreparedIndirStaging = nullptr;
    m_PreparedIndirRowPitch = 0u;
    m_PreparedIndirSlicePitch = 0u;
    m_DispatchesRecorded = false;
    m_Frame.reset();
}

} // namespace Kite::Passes
