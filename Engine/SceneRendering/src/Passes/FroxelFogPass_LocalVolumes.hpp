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

#include <Kite/FroxelShaderConstants.hpp>
#include <Kite/MaterialGraphProgram.hpp>
#include <Kite/RenderGraph.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/ViewContext.hpp>
#include <Kite/RHI/RHIBindless.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHITexture.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Kite {
    class CustomProgramCache;
    class MaterialTextureCache;
}

namespace Kite::Passes {

    class LocalFogVolumeExecutor {
    public:
        static constexpr uint32_t kFrameSlotCount = 4u;

        LocalFogVolumeExecutor() = default;
        ~LocalFogVolumeExecutor() { Shutdown(); }

        LocalFogVolumeExecutor(const LocalFogVolumeExecutor&) = delete;
        LocalFogVolumeExecutor& operator=(const LocalFogVolumeExecutor&) = delete;

        bool Init(RHI::RHIDevice& device);
        void Shutdown();
        bool IsInitialized() const { return m_Initialized; }

        void PreResolveFrameVolumes(const RenderWorld& world,
                                    MaterialTextureCache* materialTextures,
                                    const CustomProgramCache* programCache,
                                    float sceneTime,
                                    RenderDiagnostics* diag);

        bool HasActiveVolumes() const { return !m_PreparedVolumes.empty(); }
        RHI::RHITexture* EnsureVolumeCountTextureForDeclare(uint32_t w, uint32_t h, uint32_t d);
        bool IsVolumeCountInitialized() const { return m_VolumeCountInitialized; }

        bool Prepare(RenderGraph& graph,
                     const char* passName,
                     const RHI::RHITexture* scatteringTex);

        bool RecordInlineInFogInject(RHI::RHICommandBuffer& cmd,
                                     const FroxelFogContract::FroxelShaderConstants& constants,
                                     nri::Descriptor* fogCBV,
                                     nri::Descriptor* lightCBV,
                                     const RHI::RHITexture& scatteringTex,
                                     uint32_t& dispatchCount);

        void StampCompletion(RHI::RHICompletionToken token);
        void PollCompletedTelemetry() const;
        LocalFogVolumeTelemetry GetLatestTelemetry() const;

    private:
        struct CachedVolumeMaterial {
            bool Eligible = false;
            std::string Diagnostic;
            uint64_t SourceGeneration = 0ull;
            uint64_t PublishedRevision = 0ull;
            uint64_t OverrideHash = 0ull;
            nri::Pipeline* ComputePSO = nullptr;
            RHI::BindlessResourceHandle GraphParamHandle{};
            uint32_t GraphParamByteOffset = 0u;
            std::vector<RHI::BindlessResourceHandle> TextureHandles;
            std::vector<std::shared_ptr<RHI::RHITexture>> TextureLeases;
        };

        struct PreparedVolume {
            RenderLocalFogVolume Volume;
            nri::Pipeline* ComputePSO = nullptr;
            uint32_t ParamByteOffset = 0u;
            std::vector<RHI::RHITexture*> RequiredTextures;
        };

        struct RetiredLeaseGroup {
            RHI::RHICompletionToken Token{};
            std::vector<std::shared_ptr<RHI::RHITexture>> Textures;
        };

        struct TelemetrySlot {
            RHI::RHIBuffer Readback;
            RHI::RHIBuffer TimestampReadback;
            nri::QueryPool* QueryPool = nullptr;
            RHI::RHICompletionToken Token{};
            bool Pending = false;
            uint32_t ActiveVolumeCount = 0u;
            uint32_t DispatchedVolumeCount = 0u;
            uint32_t FallbackCount = 0u;
        };

        bool CompileClearShader();
        bool CreatePipelineLayoutsAndClearPSO();
        bool EnsurePoolInitialized();
        bool EnsureVolumeCountTexture(uint32_t w, uint32_t h, uint32_t d);
        void RetireMaterialEntry(CachedVolumeMaterial& entry, RHI::RHICompletionToken token);
        void RetireAllResources(RHI::RHICompletionToken token);
        void PollRetiredLeases();
        bool ResolveVolumeMaterial(const RenderLocalFogVolume& vol,
                                   MaterialTextureCache* materialTextures,
                                   const CustomProgramCache* programCache,
                                   const CachedVolumeMaterial*& outEntry,
                                   std::string& outDiagnostic);
        static bool ComputeTightFroxelAABB(const RenderLocalFogVolume& vol,
                                           const FroxelFogContract::FroxelShaderConstants& constants,
                                           uint32_t gridW, uint32_t gridH, uint32_t gridD,
                                           glm::uvec3& outMin, glm::uvec3& outMax);

        RHI::RHIDevice* m_Device = nullptr;
        uint64_t m_CachedDeviceEpoch = 0ull;
        RHI::BindlessTierBudget m_Space9Budget{};

        RHI::RHIShaderBytecode m_ClearShader;
        RHI::RHIPipelineLayout m_ClearLayout;
        RHI::RHIResourceRef<nri::Pipeline> m_ClearPSO;
        RHI::RHIPipelineLayout m_EvalLayout;

        RHI::RHIDescriptorPool m_Pool;
        std::array<nri::DescriptorSet*, kFrameSlotCount> m_FrameClearSets{};
        std::array<nri::DescriptorSet*, kFrameSlotCount> m_FrameSpace2Sets{};
        std::array<nri::DescriptorSet*, kFrameSlotCount> m_FrameSpace9Sets{};
        std::array<RHI::RHIBuffer, kFrameSlotCount> m_FrameClearCBs;
        std::array<std::vector<RHI::RHIBuffer>, kFrameSlotCount> m_FrameEvalCBs;
        std::array<RHI::RHICompletionToken, kFrameSlotCount> m_FrameSlotTokens{};
        mutable std::array<TelemetrySlot, kFrameSlotCount> m_TelemetrySlots{};

        std::shared_ptr<RHI::RHITexture> m_VolumeCountTex;
        bool m_VolumeCountInitialized = false;
        RHI::RHIBuffer m_TelemetryBuffer;
        bool m_TelemetryBufferInitialized = false;

        std::unordered_map<std::string, CachedVolumeMaterial> m_MaterialCache;
        std::vector<RetiredLeaseGroup> m_RetiredLeases;
        std::unordered_set<std::string> m_ReportedDiagnostics;

        std::vector<PreparedVolume> m_PreparedVolumes;
        float m_SceneTime = 0.0f;
        uint32_t m_FrameCursor = 0u;
        uint32_t m_PreparedSlotIdx = 0u;
        bool m_HasPendingRecord = false;
        uint32_t m_LastActiveVolumeCount = 0u;
        uint32_t m_LastDispatchedVolumeCount = 0u;
        uint32_t m_LastFallbackCount = 0u;
        mutable LocalFogVolumeTelemetry m_LatestTelemetry{};
        RHI::RHICompletionToken m_LastSubmittedToken{};
        bool m_Initialized = false;
    };

} // namespace Kite::Passes
