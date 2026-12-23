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

#pragma once

#include "PassShaderUtils.hpp"
#include <Kite/CustomMaterialProgram.hpp>
#include <Kite/FileSystem.hpp>
#include <Kite/LightingService.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/MaterialLightFunctionDomain.hpp>
#include <Kite/MaterialTextureCache.hpp>
#include <Kite/RenderDiagnostics.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderPass.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite::Passes {

    /**
     * @brief Dynamic 512x512 RGBA16_FLOAT atlas evaluating Domain="LightFunction"
     *        material graphs into bindless space9 textures consumed via existing
     *        light cookie channels. Static graphs render once and skip repeat frames;
     *        animated graphs execute up to 8 slots per frame with round-robin fairness.
     */
    class LightFunctionAtlasPass final : public IRenderPass {
    public:
        static constexpr uint32_t kFrameSlotCount = 8u;

        LightFunctionAtlasPass() = default;
        ~LightFunctionAtlasPass() override;

        LightFunctionAtlasPass(const LightFunctionAtlasPass&) = delete;
        LightFunctionAtlasPass& operator=(const LightFunctionAtlasPass&) = delete;

        bool Init(RHI::RHIDevice& device);
        void Shutdown();
        bool IsInitialized() const { return m_Initialized; }

        /// Pre-resolves LightFunction materials, assigns atlas slots, enforces the 8/frame animated
        /// budget (with round-robin scheduling), populates frame cookie lookups, and flushes any
        /// bindless material graph parameter updates before RenderGraph command recording begins.
        void PreResolveFrameLightFunctions(const RenderWorld& world,
                                           MaterialTextureCache* materialTextures,
                                           const CustomProgramCache* programCache,
                                           float timeSeconds,
                                           RenderDiagnostics* diagnostics);

        uint32_t ResolveFrameCookie(uint32_t lightKind, uint64_t stableKey) const;
        void StampCompletion(RHI::RHICompletionToken token);
        LightFunctionAtlasTelemetry GetLatestTelemetry() const { return m_LatestTelemetry; }

        const char* GetName() const override { return "LightFunctionAtlas"; }
        RenderPassResult Configure(const RenderPassContext& context) override;
        void Declare(RenderGraph& graph) override;
        RenderPassResult Prepare(const RenderPassContext& context) override;
        RenderPassResult Record(const RenderPassContext& context) override;
        void Finalize(const RenderPassContext& context, const RenderPassResult& result) override;

    private:
        struct LightFunctionEvalCB {
            glm::vec4 LightPosAndScale{ 0.0f };
            glm::vec4 LightDirAndCosOuter{ 0.0f, -1.0f, 0.0f, 0.0f };
            glm::vec4 LightRightAndTime{ 1.0f, 0.0f, 0.0f, 0.0f };
            glm::vec4 LightUpAndTanOuter{ 0.0f, 1.0f, 0.0f, 1.0f };
        };
        static_assert(sizeof(LightFunctionEvalCB) == 64u);

        struct CachedLightFunctionMaterial {
            bool Eligible = false;
            bool UsesTime = false;
            uint64_t ResolvedSourceGen = 0ull;
            uint64_t PublishedRevision = 0ull;
            std::filesystem::path ResolvedPath;
            FileSystem::FileStatResult LastStat{};
            RHI::BindlessResourceHandle GraphParamHandle{};
            uint32_t GraphParamByteOffset = 0u;
            uint64_t MaterialHash = 0ull;
            nri::Pipeline* ComputePSO = nullptr;
            std::vector<RHI::BindlessResourceHandle> TextureHandles;
            std::vector<std::shared_ptr<RHI::RHITexture>> TextureLeases;
            std::string Diagnostic;
        };

        struct AtlasSlot {
            bool InUse = false;
            uint32_t LightKind = 0u;
            uint64_t StableKey = 0ull;
            uint64_t LastUsedFrame = 0ull;
            bool HasRenderedOnce = false;
            uint64_t LastStaticHash = 0ull;
            std::shared_ptr<RHI::RHITexture> Texture;
            RHI::BindlessResourceHandle BindlessHandle{};
            uint32_t BindlessIndex = 0u;
            nri::DescriptorSet* Space2Set = nullptr;
        };

        struct PendingDispatch {
            uint32_t SlotIdx = 0u;
            uint32_t LightKind = 0u;
            uint64_t StableKey = 0ull;
            uint32_t ParamByteOffset = 0u;
            bool UsesTime = false;
            uint64_t StaticHash = 0ull;
            nri::Pipeline* ComputePSO = nullptr;
            LightFunctionEvalCB Constants{};
            std::vector<RHI::RHITexture*> RequiredMaterialTextures;
        };

        struct RetiredLeaseGroup {
            RHI::RHICompletionToken Token{};
            std::vector<std::shared_ptr<RHI::RHITexture>> Leases;
        };

        struct SlotKey {
            uint32_t LightKind = 0u;
            uint64_t StableKey = 0ull;
            bool operator==(const SlotKey&) const = default;
        };
        struct SlotKeyHash {
            size_t operator()(const SlotKey& k) const noexcept {
                size_t h = std::hash<uint32_t>{}(k.LightKind);
                h ^= std::hash<uint64_t>{}(k.StableKey) + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                return h;
            }
        };

        bool EnsureDescPoolInitialized();
        bool EnsureAtlasSlotReady(uint32_t slotIdx);
        uint32_t AllocateOrFindAtlasSlot(uint32_t lightKind, uint64_t stableKey);
        bool ResolveLightFunctionMaterial(const std::string& materialPath,
                                          MaterialTextureCache* materialTextures,
                                          const CustomProgramCache* programCache,
                                          const CachedLightFunctionMaterial*& outEntry,
                                          std::string& outDiagnostic);
        void RetireMaterialEntry(CachedLightFunctionMaterial& entry, RHI::RHICompletionToken token);
        void RetireAllResources(RHI::RHICompletionToken token);
        void PollRetiredLeases();

        RHI::RHIDevice* m_Device = nullptr;
        bool m_Initialized = false;
        RHI::BindlessTierBudget m_Space9Budget{};
        RHI::RHIPipelineLayout m_EvalLayout;
        RHI::RHIDescriptorPool m_Pool;
        std::array<std::vector<RHI::RHIBuffer>, kFrameSlotCount> m_FrameEvalCBs;
        std::array<nri::DescriptorSet*, kFrameSlotCount> m_FrameSpace9Sets{};
        std::array<RHI::RHICompletionToken, kFrameSlotCount> m_FrameSlotTokens{};
        uint32_t m_ActiveFrameSlot = 0u;
        bool m_HasPendingPoolWait = false;

        std::array<AtlasSlot, kMaxLightFunctionAtlasSlots> m_Slots{};
        std::unordered_map<std::string, CachedLightFunctionMaterial> m_MaterialCache;
        std::unordered_set<std::string> m_ReportedDiagnostics;
        std::vector<RetiredLeaseGroup> m_RetiredLeases;
        std::unordered_map<SlotKey, uint32_t, SlotKeyHash> m_ResolvedFrameCookies;
        std::vector<PendingDispatch> m_PendingDispatches;
        std::vector<RenderGraph::Resource> m_PendingSlotResources;
        uint32_t m_PreparedFrameSlotIdx = 0u;
        uint64_t m_FrameCounter = 0ull;
        uint64_t m_RoundRobinCursor = 0ull;
        uint64_t m_CachedDeviceEpoch = 0ull;
        uint64_t m_CachedBindlessGen = 0ull;
        RHI::RHICompletionToken m_LastSubmittedToken{};
        LightFunctionAtlasTelemetry m_LatestTelemetry{};
        PassRecorder m_Recorder;
    };

} // namespace Kite::Passes
