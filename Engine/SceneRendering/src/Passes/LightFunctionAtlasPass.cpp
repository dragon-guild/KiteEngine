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

#include "LightFunctionAtlasPass.hpp"

#include <Kite/Log.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIPipeline.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace Kite::Passes {
namespace {

    glm::vec3 SafeNormLF(const glm::vec3& v, const glm::vec3& fallback) {
        const float lenSq = glm::dot(v, v);
        if (!std::isfinite(lenSq) || lenSq <= 1e-12f) return fallback;
        return v * (1.0f / std::sqrt(lenSq));
    }

    // Matches KiteBuildLightBasis in SurfaceLightingCommon.hlsli
    void BuildLightBasisLF(const glm::vec3& forwardDir, glm::vec3& outRight, glm::vec3& outUp) {
        const glm::vec3 f = SafeNormLF(forwardDir, { 0.0f, 0.0f, -1.0f });
        const glm::vec3 upRef = (std::abs(f.y) < 0.99f)
            ? glm::vec3(0.0f, 1.0f, 0.0f)
            : glm::vec3(0.0f, 0.0f, -1.0f);
        outRight = SafeNormLF(glm::cross(f, upRef), { 1.0f, 0.0f, 0.0f });
        outUp = SafeNormLF(glm::cross(outRight, f), upRef);
    }

    uint64_t MixHash(uint64_t h, uint64_t v) noexcept {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    uint64_t MixVec4Hash(uint64_t h, const glm::vec4& v) noexcept {
        h = MixHash(h, std::bit_cast<uint32_t>(v.x));
        h = MixHash(h, std::bit_cast<uint32_t>(v.y));
        h = MixHash(h, std::bit_cast<uint32_t>(v.z));
        h = MixHash(h, std::bit_cast<uint32_t>(v.w));
        return h;
    }

} // namespace

    LightFunctionAtlasPass::~LightFunctionAtlasPass() {
        Shutdown();
    }

    bool LightFunctionAtlasPass::Init(RHI::RHIDevice& device) {
        Shutdown();
        m_Device = &device;
        m_Space9Budget = RHI::RHIBindlessRegistry::EvaluateTierBudget(device.GetCapabilities());
        m_CachedDeviceEpoch = device.GetEpoch();

        const nri::StageBits cs = nri::StageBits::COMPUTE_SHADER;
        nri::RootConstantDesc rootConst{ 9u, 16u, cs };
        nri::RootDescriptorDesc rootCB{ 0u, nri::DescriptorType::CONSTANT_BUFFER, cs };

        nri::DescriptorRangeDesc s2Range{
            0u, 1u, nri::DescriptorType::STORAGE_TEXTURE, cs, nri::DescriptorRangeBits::ALLOW_UPDATE_AFTER_SET
        };
        std::array<nri::DescriptorRangeDesc, RHI::kBindlessSpace9RangeCount> s9Ranges{};
        RHI::RHIBindlessRegistry::FillSpace9DescriptorRanges(m_Space9Budget, s9Ranges, cs);

        nri::DescriptorSetDesc sets[2]{};
        sets[0] = { 2u, &s2Range, 1u, nri::DescriptorSetBits::ALLOW_UPDATE_AFTER_SET };
        sets[1] = { 9u, s9Ranges.data(), static_cast<uint32_t>(s9Ranges.size()) };

        nri::PipelineLayoutDesc pl{};
        pl.rootRegisterSpace = 0u;
        pl.rootConstants = &rootConst;
        pl.rootConstantNum = 1u;
        pl.rootDescriptors = &rootCB;
        pl.rootDescriptorNum = 1u;
        pl.descriptorSets = sets;
        pl.descriptorSetNum = 2u;
        pl.shaderStages = cs;

        if (!m_EvalLayout.Init(pl)) {
            KITE_CORE_ERROR("LightFunctionAtlasPass: failed initializing compute pipeline layout");
            Shutdown();
            return false;
        }

        if (!EnsureDescPoolInitialized()) {
            KITE_CORE_ERROR("LightFunctionAtlasPass: failed initializing descriptor pool");
            Shutdown();
            return false;
        }

        m_Initialized = true;
        return true;
    }

    void LightFunctionAtlasPass::Shutdown() {
        RetireAllResources({});
        m_RetiredLeases.clear();
        m_ResolvedFrameCookies.clear();
        m_PendingDispatches.clear();
        m_PendingSlotResources.clear();
        m_ReportedDiagnostics.clear();
        for (auto& vec : m_FrameEvalCBs) {
            for (auto& b : vec) b.Shutdown();
            vec.clear();
        }
        m_Pool.Shutdown();
        m_EvalLayout.Shutdown();
        m_FrameSpace9Sets.fill(nullptr);
        m_FrameSlotTokens.fill({});
        m_Slots = {};
        m_Device = nullptr;
        m_Initialized = false;
        m_LatestTelemetry = {};
    }

    bool LightFunctionAtlasPass::EnsureDescPoolInitialized() {
        if (m_Pool.IsValid()) return true;
        const uint32_t maxSets = kMaxLightFunctionAtlasSlots + kFrameSlotCount + 8u;
        RHI::RHIDescriptorPoolDesc poolDesc = RHI::RHIDescriptorPoolDesc::Tier2Bindless(
            RHI::ComputeSpace9TextureDescriptorCount(m_Space9Budget) * kFrameSlotCount + 64u,
            maxSets);
        poolDesc.MaxStorageTextures = kMaxLightFunctionAtlasSlots + 8u;
        poolDesc.MaxStructuredBuffers = 16u * kFrameSlotCount;
        poolDesc.MaxSamplers = std::max(64u, (m_Space9Budget.MaxSamplers + 16u) * kFrameSlotCount);
        poolDesc.Flags = nri::DescriptorPoolBits::ALLOW_UPDATE_AFTER_SET;
        poolDesc.DebugName = "LightFunctionAtlasDescPool";
        if (!m_Pool.Init(poolDesc)) {
            return false;
        }
        for (uint32_t i = 0u; i < kFrameSlotCount; ++i) {
            m_FrameSpace9Sets[i] = m_Pool.AllocateDescriptorSet(m_EvalLayout, 1u);
            if (!m_FrameSpace9Sets[i]) {
                return false;
            }
        }
        return true;
    }

    bool LightFunctionAtlasPass::EnsureAtlasSlotReady(uint32_t slotIdx) {
        if (slotIdx >= kMaxLightFunctionAtlasSlots) return false;
        auto& slot = m_Slots[slotIdx];
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized()) return false;

        bool texNewlyCreated = false;
        if (!slot.Texture || !slot.Texture->IsValid()) {
            auto texDesc = RHI::RHITextureDesc::StorageTexture2D(
                kLightFunctionSlotResolution, kLightFunctionSlotResolution,
                RHI::RHITextureFormat::RGBA16_FLOAT,
                "LightFunctionAtlasSlot_" + std::to_string(slotIdx));
            texDesc.Usage = RHI::RHITextureUsage::Storage | RHI::RHITextureUsage::ShaderResource;
            slot.Texture = std::make_shared<RHI::RHITexture>();
            if (!slot.Texture->Init(texDesc)) {
                slot.Texture.reset();
                return false;
            }
            texNewlyCreated = true;
        }

        if (!slot.Space2Set) {
            slot.Space2Set = m_Pool.AllocateDescriptorSet(m_EvalLayout, 0u);
            if (!slot.Space2Set) return false;
            texNewlyCreated = true;
        }
        if (texNewlyCreated && !m_Pool.UpdateTexture(slot.Space2Set, 0u, 0u, slot.Texture->GetUAV())) {
            return false;
        }

        if (!slot.BindlessHandle.IsValid() || slot.BindlessIndex == 0u) {
            slot.BindlessHandle = bindless.RegisterTextureHandle(*slot.Texture);
            if (!slot.BindlessHandle.IsValid()) {
                return false;
            }
            slot.BindlessIndex = bindless.ResolveTextureDomainIndex(slot.BindlessHandle);
        }
        return slot.BindlessIndex != 0u;
    }

    uint32_t LightFunctionAtlasPass::AllocateOrFindAtlasSlot(uint32_t lightKind, uint64_t stableKey) {
        for (uint32_t i = 0u; i < kMaxLightFunctionAtlasSlots; ++i) {
            const auto& s = m_Slots[i];
            if (s.InUse && s.LightKind == lightKind && s.StableKey == stableKey) {
                return i;
            }
        }
        for (uint32_t i = 0u; i < kMaxLightFunctionAtlasSlots; ++i) {
            if (!m_Slots[i].InUse) {
                auto& s = m_Slots[i];
                s.InUse = true;
                s.LightKind = lightKind;
                s.StableKey = stableKey;
                s.HasRenderedOnce = false;
                s.LastStaticHash = 0ull;
                return i;
            }
        }
        uint32_t lruIdx = kMaxLightFunctionAtlasSlots;
        uint64_t oldestFrame = UINT64_MAX;
        for (uint32_t i = 0u; i < kMaxLightFunctionAtlasSlots; ++i) {
            if (m_Slots[i].LastUsedFrame != m_FrameCounter && m_Slots[i].LastUsedFrame < oldestFrame) {
                oldestFrame = m_Slots[i].LastUsedFrame;
                lruIdx = i;
            }
        }
        if (lruIdx < kMaxLightFunctionAtlasSlots) {
            auto& s = m_Slots[lruIdx];
            s.InUse = true;
            s.LightKind = lightKind;
            s.StableKey = stableKey;
            s.HasRenderedOnce = false;
            s.LastStaticHash = 0ull;
        }
        return lruIdx;
    }

    void LightFunctionAtlasPass::PreResolveFrameLightFunctions(const RenderWorld& world,
                                                               MaterialTextureCache* materialTextures,
                                                               const CustomProgramCache* programCache,
                                                               float timeSeconds,
                                                               RenderDiagnostics* diagnostics) {
        m_ResolvedFrameCookies.clear();
        m_PendingDispatches.clear();
        m_PendingSlotResources.clear();
        m_LatestTelemetry = {};

        if (!m_Initialized || !m_Device) return;
        PollRetiredLeases();

        auto& bindless = RHI::RHIBindlessRegistry::Get();
        const uint64_t devEpoch = m_Device->GetEpoch();
        const uint64_t bGen = bindless.IsInitialized() ? bindless.GetInitGeneration() : 0ull;
        if (devEpoch != m_CachedDeviceEpoch || bGen != m_CachedBindlessGen) {
            RetireAllResources(m_LastSubmittedToken);
            m_ReportedDiagnostics.clear();
            m_CachedDeviceEpoch = devEpoch;
            m_CachedBindlessGen = bGen;
        }
        if (!bindless.IsInitialized()) return;

        ++m_FrameCounter;

        struct CandidateRequest {
            uint32_t LightKind = 0u;
            uint64_t StableKey = 0ull;
            const std::string* MaterialPath = nullptr;
            LightFunctionEvalCB Constants{};
        };

        std::vector<CandidateRequest> requests;
        auto addDirRequest = [&](uint32_t listIdx, const RenderDirectionalLight& d) {
            if (d.LightFunctionMaterialPath.empty()) return;
            const glm::vec3 dirToLight = SafeNormLF(d.Direction, { 0.45f, 1.0f, 0.65f });
            glm::vec3 right{}, up{};
            BuildLightBasisLF(-dirToLight, right, up);
            CandidateRequest req{};
            req.LightKind = static_cast<uint32_t>(LightFunctionLightKind::Directional);
            req.StableKey = MakeLightFunctionStableKey(1u, 0u, listIdx);
            req.MaterialPath = &d.LightFunctionMaterialPath;
            req.Constants.LightPosAndScale = glm::vec4(0.0f, 0.0f, 0.0f, std::max(0.05f, d.CookieScale));
            req.Constants.LightDirAndCosOuter = glm::vec4(-dirToLight, 1.0f);
            req.Constants.LightRightAndTime = glm::vec4(right, timeSeconds);
            req.Constants.LightUpAndTanOuter = glm::vec4(up, 1.0f);
            requests.push_back(std::move(req));
        };

        if (world.DirectionalLight) {
            addDirRequest(0u, *world.DirectionalLight);
        }
        for (size_t i = 0u; i < world.AdditionalDirectionalLights.size(); ++i) {
            addDirRequest(1u + static_cast<uint32_t>(i), world.AdditionalDirectionalLights[i]);
        }
        for (size_t i = 0u; i < world.PointLights.size(); ++i) {
            const auto& p = world.PointLights[i];
            if (p.LightFunctionMaterialPath.empty()) continue;
            CandidateRequest req{};
            req.LightKind = static_cast<uint32_t>(LightFunctionLightKind::Point);
            req.StableKey = MakeLightFunctionStableKey(2u, p.EntityID, static_cast<uint32_t>(i));
            req.MaterialPath = &p.LightFunctionMaterialPath;
            req.Constants.LightPosAndScale = glm::vec4(p.Position, std::max(0.1f, p.Radius));
            req.Constants.LightDirAndCosOuter = glm::vec4(0.0f, -1.0f, 0.0f, -1.0f);
            req.Constants.LightRightAndTime = glm::vec4(1.0f, 0.0f, 0.0f, timeSeconds);
            req.Constants.LightUpAndTanOuter = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            requests.push_back(std::move(req));
        }
        for (size_t i = 0u; i < world.SpotLights.size(); ++i) {
            const auto& s = world.SpotLights[i];
            if (s.LightFunctionMaterialPath.empty()) continue;
            const glm::vec3 spotDir = SafeNormLF(s.Direction, { 0.0f, -1.0f, 0.0f });
            glm::vec3 right{}, up{};
            BuildLightBasisLF(spotDir, right, up);
            const float cosOuter = std::cos(glm::radians(std::clamp(s.OuterAngle, 0.5f, 89.5f)));
            const float tanOuter = std::sqrt(std::max(1.0f - cosOuter * cosOuter, 1e-4f)) / std::max(cosOuter, 1e-4f);
            CandidateRequest req{};
            req.LightKind = static_cast<uint32_t>(LightFunctionLightKind::Spot);
            req.StableKey = MakeLightFunctionStableKey(0u, s.EntityID, static_cast<uint32_t>(i));
            req.MaterialPath = &s.LightFunctionMaterialPath;
            req.Constants.LightPosAndScale = glm::vec4(s.Position, std::max(0.1f, s.Range));
            req.Constants.LightDirAndCosOuter = glm::vec4(spotDir, cosOuter);
            req.Constants.LightRightAndTime = glm::vec4(right, timeSeconds);
            req.Constants.LightUpAndTanOuter = glm::vec4(up, tanOuter);
            requests.push_back(std::move(req));
        }

        if (requests.empty()) return;

        struct ResolvedCandidate {
            uint32_t SlotIdx = 0u;
            uint32_t LightKind = 0u;
            uint64_t StableKey = 0ull;
            bool UsesTime = false;
            uint64_t StaticHash = 0ull;
            const CachedLightFunctionMaterial* Mat = nullptr;
            LightFunctionEvalCB Constants{};
        };

        std::vector<ResolvedCandidate> animatedCandidates;
        for (const auto& req : requests) {
            const CachedLightFunctionMaterial* matEntry = nullptr;
            std::string diag;
            if (!ResolveLightFunctionMaterial(*req.MaterialPath, materialTextures, programCache, matEntry, diag) || !matEntry) {
                ++m_LatestTelemetry.InvalidMaterialCount;
                if (!diag.empty() && m_ReportedDiagnostics.insert(diag).second) {
                    if (diagnostics) diagnostics->AddFallback(diag);
                }
                continue;
            }
            const uint32_t slotIdx = AllocateOrFindAtlasSlot(req.LightKind, req.StableKey);
            if (slotIdx >= kMaxLightFunctionAtlasSlots || !EnsureAtlasSlotReady(slotIdx)) {
                continue;
            }
            AtlasSlot& slot = m_Slots[slotIdx];
            slot.LastUsedFrame = m_FrameCounter;
            ++m_LatestTelemetry.ActiveSlots;

            uint64_t staticHash = matEntry->MaterialHash;
            staticHash = MixHash(staticHash, req.LightKind);
            staticHash = MixVec4Hash(staticHash, req.Constants.LightPosAndScale);
            staticHash = MixVec4Hash(staticHash, req.Constants.LightDirAndCosOuter);
            staticHash = MixVec4Hash(staticHash, glm::vec4(glm::vec3(req.Constants.LightRightAndTime), 0.0f));
            staticHash = MixVec4Hash(staticHash, req.Constants.LightUpAndTanOuter);

            if (!matEntry->UsesTime) {
                ++m_LatestTelemetry.StaticSlots;
                if (!slot.HasRenderedOnce || slot.LastStaticHash != staticHash) {
                    PendingDispatch pd{};
                    pd.SlotIdx = slotIdx;
                    pd.LightKind = req.LightKind;
                    pd.StableKey = req.StableKey;
                    pd.ParamByteOffset = matEntry->GraphParamByteOffset;
                    pd.UsesTime = false;
                    pd.StaticHash = staticHash;
                    pd.ComputePSO = matEntry->ComputePSO;
                    pd.Constants = req.Constants;
                    for (const auto& tex : matEntry->TextureLeases) {
                        if (tex && tex->IsValid()) pd.RequiredMaterialTextures.push_back(tex.get());
                    }
                    m_PendingDispatches.push_back(std::move(pd));
                    ++m_LatestTelemetry.RenderedThisFrame;
                } else {
                    ++m_LatestTelemetry.CacheHitSkippedCount;
                }
                m_ResolvedFrameCookies[{ req.LightKind, req.StableKey }] = slot.BindlessIndex;
            } else {
                ++m_LatestTelemetry.AnimatedSlots;
                animatedCandidates.push_back({
                    slotIdx, req.LightKind, req.StableKey, true, staticHash, matEntry, req.Constants
                });
            }
        }

        if (!animatedCandidates.empty()) {
            const size_t nAnim = animatedCandidates.size();
            const size_t cap = std::min<size_t>(nAnim, kMaxAnimatedLightFunctionsPerFrame);
            std::vector<uint8_t> selected(nAnim, 0u);
            size_t picked = 0u;

            // Prioritize uninitialized animated slots first so every active light gets an initial image.
            for (size_t i = 0u; i < nAnim && picked < cap; ++i) {
                if (!m_Slots[animatedCandidates[i].SlotIdx].HasRenderedOnce) {
                    selected[i] = 1u;
                    ++picked;
                }
            }
            const size_t start = static_cast<size_t>(m_RoundRobinCursor % nAnim);
            for (size_t step = 0u; step < nAnim && picked < cap; ++step) {
                const size_t idx = (start + step) % nAnim;
                if (!selected[idx]) {
                    selected[idx] = 1u;
                    ++picked;
                }
            }
            if (nAnim > kMaxAnimatedLightFunctionsPerFrame) {
                m_RoundRobinCursor = (start + cap) % nAnim;
                m_LatestTelemetry.DeferredRoundRobinCount = static_cast<uint32_t>(nAnim - picked);
            }

            for (size_t i = 0u; i < nAnim; ++i) {
                const auto& ac = animatedCandidates[i];
                const AtlasSlot& slot = m_Slots[ac.SlotIdx];
                if (selected[i]) {
                    PendingDispatch pd{};
                    pd.SlotIdx = ac.SlotIdx;
                    pd.LightKind = ac.LightKind;
                    pd.StableKey = ac.StableKey;
                    pd.ParamByteOffset = ac.Mat->GraphParamByteOffset;
                    pd.UsesTime = true;
                    pd.StaticHash = ac.StaticHash;
                    pd.ComputePSO = ac.Mat->ComputePSO;
                    pd.Constants = ac.Constants;
                    for (const auto& tex : ac.Mat->TextureLeases) {
                        if (tex && tex->IsValid()) pd.RequiredMaterialTextures.push_back(tex.get());
                    }
                    m_PendingDispatches.push_back(std::move(pd));
                    ++m_LatestTelemetry.RenderedThisFrame;
                    ++m_LatestTelemetry.AnimatedRenderedThisFrame;
                    m_ResolvedFrameCookies[{ ac.LightKind, ac.StableKey }] = slot.BindlessIndex;
                } else if (slot.HasRenderedOnce && slot.BindlessIndex != 0u) {
                    // Deferred animated lights continue sampling their last rendered slot cleanly.
                    m_ResolvedFrameCookies[{ ac.LightKind, ac.StableKey }] = slot.BindlessIndex;
                }
            }
        }

        if (bindless.HasPendingHeapUploads()) {
            (void)bindless.FlushMaterialHeap();
        }
    }

    uint32_t LightFunctionAtlasPass::ResolveFrameCookie(uint32_t lightKind, uint64_t stableKey) const {
        const auto it = m_ResolvedFrameCookies.find({ lightKind, stableKey });
        return (it != m_ResolvedFrameCookies.end()) ? it->second : 0u;
    }

    void LightFunctionAtlasPass::StampCompletion(RHI::RHICompletionToken token) {
        if (!token) return;
        m_LastSubmittedToken = token;
        if (m_HasPendingPoolWait && m_PreparedFrameSlotIdx < kFrameSlotCount) {
            m_FrameSlotTokens[m_PreparedFrameSlotIdx] = token;
            m_HasPendingPoolWait = false;
        }
    }

    RenderPassResult LightFunctionAtlasPass::Configure(const RenderPassContext& context) {
        if (!m_Initialized || !context.Graph || !context.Commands || !context.Commands->IsRecording()) {
            return { RenderPassStatus::Disabled, "LightFunctionAtlas: disabled or missing frame context" };
        }
        if (m_PendingDispatches.empty()) {
            return { RenderPassStatus::Disabled, "LightFunctionAtlas: no pending updates this frame" };
        }
        return {};
    }

    void LightFunctionAtlasPass::Declare(RenderGraph& graph) {
        m_PendingSlotResources.clear();
        if (m_PendingDispatches.empty()) return;

        m_PendingSlotResources.reserve(m_PendingDispatches.size());
        std::vector<RenderGraph::Use> writeUses;
        std::vector<RenderGraph::Use> readUses;
        writeUses.reserve(m_PendingDispatches.size());
        readUses.reserve(m_PendingDispatches.size());

        for (const auto& pd : m_PendingDispatches) {
            const auto& slot = m_Slots[pd.SlotIdx];
            const RenderGraph::Resource res = graph.Import(
                "LightFunctionSlot_" + std::to_string(pd.SlotIdx),
                slot.Texture->GetNative(),
                true);
            m_PendingSlotResources.push_back(res);
            writeUses.push_back({
                res, RHI::RHIResourceLayout::ShaderResourceStorage,
                RenderGraph::Access::Write, RenderGraph::Load::None, RenderGraph::Store::Preserve
            });
            readUses.push_back({
                res, RHI::RHIResourceLayout::ShaderResource,
                RenderGraph::Access::Read, RenderGraph::Load::None, RenderGraph::Store::Preserve
            });
        }

        graph.AddPass("LightFunctionAtlas", std::move(writeUses));
        graph.AddPass("LightFunctionAtlasPublish", std::move(readUses), { "LightFunctionAtlas" });
    }

    RenderPassResult LightFunctionAtlasPass::Prepare(const RenderPassContext& context) {
        if (m_PendingDispatches.empty()) return {};
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        if (!bindless.IsInitialized() || !m_Device || !context.Graph) {
            return RenderPassResult::Failed("LightFunctionAtlas: missing bindless or RenderGraph");
        }

        uint32_t chosenSlot = UINT32_MAX;
        for (uint32_t step = 0u; step < kFrameSlotCount; ++step) {
            const uint32_t candidate = (m_ActiveFrameSlot + step) % kFrameSlotCount;
            const auto& tok = m_FrameSlotTokens[candidate];
            if (!tok || m_Device->IsCompleted(tok)) {
                chosenSlot = candidate;
                break;
            }
        }
        if (chosenSlot == UINT32_MAX) {
            // Reusing oldest rotating pool slot after GPU completes it (only if > 8 concurrent in-flight frames).
            chosenSlot = m_ActiveFrameSlot % kFrameSlotCount;
            if (m_FrameSlotTokens[chosenSlot]) {
                (void)m_Device->WaitIdle();
                m_FrameSlotTokens.fill({});
            }
        }
        m_PreparedFrameSlotIdx = chosenSlot;
        m_ActiveFrameSlot = (chosenSlot + 1u) % kFrameSlotCount;

        auto& frameCBs = m_FrameEvalCBs[chosenSlot];
        if (frameCBs.size() < m_PendingDispatches.size()) {
            const size_t prev = frameCBs.size();
            frameCBs.resize(m_PendingDispatches.size());
            for (size_t i = prev; i < frameCBs.size(); ++i) {
                if (!frameCBs[i].Init(RHI::RHIBufferDesc::Constant(
                        256u, RHI::RHIMemoryLocation::HostUpload, "LightFunctionEvalCB"))) {
                    return RenderPassResult::Failed("LightFunctionAtlas: failed creating eval CB");
                }
            }
        }
        for (size_t i = 0u; i < m_PendingDispatches.size(); ++i) {
            if (!frameCBs[i].UpdateData(&m_PendingDispatches[i].Constants, sizeof(LightFunctionEvalCB), 0ull)) {
                return RenderPassResult::Failed("LightFunctionAtlas: failed uploading LightFunctionEvalCB");
            }
            if (!context.Graph->DeclareBuffer("LightFunctionAtlas", frameCBs[i].AcquireLease(), RHI::RHIAccess::ConstantBuffer)) {
                return RenderPassResult::Failed("LightFunctionAtlas: failed declaring EvalCB buffer");
            }
        }
        if (bindless.GetMaterialHeapBuffer().IsValid() &&
            !context.Graph->DeclareBuffer("LightFunctionAtlas",
                                          bindless.GetMaterialHeapBuffer().AcquireLease(),
                                          RHI::RHIAccess::ShaderResourceRead)) {
            return RenderPassResult::Failed("LightFunctionAtlas: failed declaring bindless material heap");
        }
        if (bindless.GetMaterialGraphParamHeapBuffer().IsValid() &&
            !context.Graph->DeclareBuffer("LightFunctionAtlas",
                                          bindless.GetMaterialGraphParamHeapBuffer().AcquireLease(),
                                          RHI::RHIAccess::ShaderResourceRead)) {
            return RenderPassResult::Failed("LightFunctionAtlas: failed declaring bindless param heap");
        }
        if (bindless.GetMaterialReliefHeapBuffer().IsValid() &&
            !context.Graph->DeclareBuffer("LightFunctionAtlas",
                                          bindless.GetMaterialReliefHeapBuffer().AcquireLease(),
                                          RHI::RHIAccess::ShaderResourceRead)) {
            return RenderPassResult::Failed("LightFunctionAtlas: failed declaring bindless relief heap");
        }

        // Declare reads for material-referenced bindless SRVs while skipping AtlasSlots currently being written.
        std::unordered_set<nri::Descriptor*> ownSlotSRVs;
        ownSlotSRVs.reserve(kMaxLightFunctionAtlasSlots);
        for (const auto& s : m_Slots) {
            if (s.Texture && s.Texture->IsValid() && s.Texture->GetSRV()) {
                ownSlotSRVs.insert(s.Texture->GetSRV());
            }
        }
        for (nri::Descriptor* srv : bindless.CollectActiveTextureSRVs()) {
            if (srv && !ownSlotSRVs.contains(srv)) {
                if (!context.Graph->DeclareRead("LightFunctionAtlas", srv)) {
                    return RenderPassResult::Failed("LightFunctionAtlas: failed declaring bindless texture read");
                }
            }
        }

        if (!bindless.PopulateSpace9DescriptorSet(m_Pool, m_FrameSpace9Sets[m_PreparedFrameSlotIdx])) {
            return RenderPassResult::Failed("LightFunctionAtlas: failed populating space9 descriptor set");
        }
        // Replace all dynamic LightFunctionAtlas slot SRVs inside this pass's space9 descriptor set
        // with the black fallback SRV so LightFunctionAtlas never binds a writable slot as SHADER_RESOURCE.
        auto fallbackTex = RHI::RHIMaterial::GetDefaultBlackTexture();
        if (!fallbackTex || !fallbackTex->IsValid() || !fallbackTex->GetSRV()) {
            return RenderPassResult::Failed("LightFunctionAtlas: missing default black fallback SRV");
        }
        for (const auto& s : m_Slots) {
            if (s.BindlessIndex > 0u) {
                if (!m_Pool.UpdateTexture(m_FrameSpace9Sets[m_PreparedFrameSlotIdx], 0u, s.BindlessIndex, fallbackTex->GetSRV())) {
                    return RenderPassResult::Failed("LightFunctionAtlas: failed scrubbing atlas slot from space9 set");
                }
            }
        }
        m_HasPendingPoolWait = true;
        return {};
    }

    RenderPassResult LightFunctionAtlasPass::Record(const RenderPassContext& context) {
        if (m_PendingDispatches.empty()) return {};
        if (!context.Commands || !context.Graph) {
            return RenderPassResult::Failed("LightFunctionAtlas: missing command buffer");
        }
        m_Recorder.SetContext(&context);
        if (!m_Recorder.BeginPass("LightFunctionAtlas")) {
            return RenderPassResult::Failed("LightFunctionAtlas: RenderGraph BeginPass failed");
        }

        auto& frameCBs = m_FrameEvalCBs[m_PreparedFrameSlotIdx];
        if (frameCBs.size() < m_PendingDispatches.size()) {
            return RenderPassResult::Failed("LightFunctionAtlas: missing prepared EvalCB");
        }

        auto& cmd = *context.Commands;
        auto& bindless = RHI::RHIBindlessRegistry::Get();
        cmd.KeepAlive(m_Pool.AcquireLease());
        if (bindless.IsInitialized()) {
            if (bindless.GetMaterialHeapBuffer().IsValid()) {
                cmd.KeepAlive(bindless.GetMaterialHeapBuffer().AcquireLease());
            }
            if (bindless.GetMaterialGraphParamHeapBuffer().IsValid()) {
                cmd.KeepAlive(bindless.GetMaterialGraphParamHeapBuffer().AcquireLease());
            }
            if (bindless.GetMaterialReliefHeapBuffer().IsValid()) {
                cmd.KeepAlive(bindless.GetMaterialReliefHeapBuffer().AcquireLease());
            }
        }

        cmd.SetPipelineLayout(nri::BindPoint::COMPUTE, m_EvalLayout);
        m_Pool.Bind(cmd.GetNative());
        RHI::RHIDescriptorPool::BindDescriptorSet(
            cmd.GetNative(), 1u, m_FrameSpace9Sets[m_PreparedFrameSlotIdx], nri::BindPoint::COMPUTE);

        const uint32_t groupsXY = (kLightFunctionSlotResolution + 7u) / 8u;
        for (size_t i = 0u; i < m_PendingDispatches.size(); ++i) {
            auto& pd = m_PendingDispatches[i];
            auto& slot = m_Slots[pd.SlotIdx];
            auto& evalCB = frameCBs[i];
            cmd.KeepAlive(evalCB.AcquireLease());
            cmd.KeepAlive(slot.Texture->AcquireLease());
            for (RHI::RHITexture* matTex : pd.RequiredMaterialTextures) {
                if (matTex && matTex->IsValid()) {
                    cmd.KeepAlive(matTex->AcquireLease());
                }
            }
            RHI::RHIDescriptorPool::BindDescriptorSet(cmd.GetNative(), 0u, slot.Space2Set, nri::BindPoint::COMPUTE);
            cmd.SetRootDescriptor(0u, evalCB.GetCBV(), 0u, nri::BindPoint::COMPUTE);
            const uint32_t push[4] = { pd.ParamByteOffset, pd.LightKind, kLightFunctionSlotResolution, 0u };
            cmd.SetRootConstants(0u, push, sizeof(push), nri::BindPoint::COMPUTE);
            cmd.SetPipeline(pd.ComputePSO);
            cmd.Dispatch(groupsXY, groupsXY, 1u);

            slot.HasRenderedOnce = true;
            if (!pd.UsesTime) {
                slot.LastStaticHash = pd.StaticHash;
            }
        }

        if (!cmd.IsRecording()) {
            return RenderPassResult::Failed(context.Graph->GetError().empty() ? "LightFunctionAtlas: GPU command error" : context.Graph->GetError());
        }
        if (!m_Recorder.BeginPass("LightFunctionAtlasPublish")) {
            return RenderPassResult::Failed("LightFunctionAtlasPublish: RenderGraph BeginPass failed");
        }
        return cmd.IsRecording()
            ? RenderPassResult{}
            : RenderPassResult::Failed(context.Graph->GetError().empty() ? "LightFunctionAtlas: GPU command error" : context.Graph->GetError());
    }

    void LightFunctionAtlasPass::Finalize(const RenderPassContext&, const RenderPassResult&) {
        m_Recorder.Reset();
        m_PendingDispatches.clear();
        m_PendingSlotResources.clear();
    }

} // namespace Kite::Passes
