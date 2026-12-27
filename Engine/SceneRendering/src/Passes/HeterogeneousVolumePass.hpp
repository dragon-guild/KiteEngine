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

#include <Kite/Export.hpp>
#include <Kite/VFXVolumeSequence.hpp>
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <glm/glm.hpp>
#include <cstdint>

namespace Kite::RHI { class RHIDevice; }

namespace Kite::Passes {

    struct HeterogeneousVolumeParams {
        bool Enabled = false;
        glm::mat4 InvViewProj{1.0f};
        glm::vec3 CameraPos{0.0f, 1.5f, 4.0f};
        float TimeSeconds = 0.0f;
        glm::vec3 BoundsMin{-1.25f, 0.0f, -1.25f};
        glm::vec3 BoundsMax{1.25f, 3.0f, 1.25f};
        float DensityScale = 1.5f;
        uint32_t RaymarchSteps = 32u;
        glm::vec3 SunDirection{0.4f, 0.8f, 0.3f};
        float ShadowStrength = 0.85f;
        glm::vec3 SunColor{3.0f, 2.8f, 2.5f};
        float BlackbodyTemperatureScale = 3200.0f;
        float BlackbodyIntensity = 2.5f;
        glm::vec3 FogColor{0.45f, 0.50f, 0.58f};
        float FogBlend = 0.15f;
        uint32_t OutputWidth = 128u;
        uint32_t OutputHeight = 128u;
        const RHI::RHITexture* OpaqueDepth = nullptr;
    };

    class HeterogeneousVolumePass {
    public:
        HeterogeneousVolumePass() = default;
        ~HeterogeneousVolumePass() { Shutdown(); }

        HeterogeneousVolumePass(const HeterogeneousVolumePass&) = delete;
        HeterogeneousVolumePass& operator=(const HeterogeneousVolumePass&) = delete;

        KITE_API bool Init(RHI::RHIDevice& device);
        KITE_API void Shutdown();

        bool IsInitialized() const { return m_Initialized; }
        KITE_API bool HasAllocatedTargets() const { return m_AllocatedVramBytes > 0ull; }
        KITE_API uint64_t GetAllocatedVramBytes() const { return m_AllocatedVramBytes; }
        KITE_API uint32_t GetLastRootDwords() const { return m_RootDwords; }

        KITE_API bool UploadVolumeFrame(const VFXVolumeSequence& sequence, uint32_t frameIdx);
        KITE_API bool RecordRaymarch(RHI::RHICommandBuffer& cmd, const HeterogeneousVolumeParams& params);

        KITE_API const RHI::RHITexture* GetOutputTexture() const {
            return m_OutTex.IsValid() ? &m_OutTex : nullptr;
        }
        const RHI::RHITexture* GetVolumeTexture() const {
            return m_VolumeTex.IsValid() ? &m_VolumeTex : nullptr;
        }

    private:
        struct VolumeCB {
            glm::mat4 InvViewProj;
            glm::vec4 CameraPosAndTime;
            glm::vec4 BoundsMinAndDensity;
            glm::vec4 BoundsMaxAndStep;
            glm::vec4 SunDirAndShadow;
            glm::vec4 SunColorAndTempScale;
            glm::vec4 FogColorAndIntensity;
            glm::vec4 ViewportAndFlags;
            glm::vec4 Padding[5];
        };
        static_assert(sizeof(VolumeCB) == 256u, "VolumeCB must be 256 bytes");

        bool EnsureOutputTargets(uint32_t width, uint32_t height);
        bool EnsureFallbackDepth();
        void ReleaseTargets();

        RHI::RHIDevice* m_Device = nullptr;
        bool m_Initialized = false;
        uint32_t m_RootDwords = 0u;
        uint64_t m_AllocatedVramBytes = 0ull;
        uint64_t m_VolumeVramBytes = 0ull;
        uint64_t m_OutputVramBytes = 0ull;
        uint64_t m_FallbackDepthVramBytes = 0ull;
        uint32_t m_OutWidth = 0u;
        uint32_t m_OutHeight = 0u;
        uint32_t m_VolX = 0u, m_VolY = 0u, m_VolZ = 0u;

        RHI::RHIShaderBytecode m_RaymarchCS;
        RHI::RHIShaderBytecode m_CompositeCS;
        RHI::RHIPipelineLayout m_Layout;
        nri::Pipeline* m_RaymarchPipe = nullptr;
        nri::Pipeline* m_CompositePipe = nullptr;

        RHI::RHIBuffer m_ConstantsCB;
        RHI::RHISampler m_LinearClamp;
        RHI::RHIDescriptorPool m_DescPool;
        nri::DescriptorSet* m_Set = nullptr;

        RHI::RHITexture m_VolumeTex;
        RHI::RHITexture m_OutTex;
        RHI::RHITexture m_FallbackDepth;
        bool m_FallbackDepthUploaded = false;
    };

} // namespace Kite::Passes
