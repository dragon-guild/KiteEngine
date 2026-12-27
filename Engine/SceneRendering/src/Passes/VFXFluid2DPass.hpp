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
#include <Kite/RHI/RHIBuffer.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIDescriptorPool.hpp>
#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHISampler.hpp>
#include <Kite/RHI/RHIShader.hpp>
#include <Kite/RHI/RHITexture.hpp>
#include <glm/glm.hpp>
#include <cstdint>

namespace Kite::Passes {

    struct VFXFluid2DStepParams {
        bool Enabled = false;
        uint32_t Resolution = 128u;
        float DeltaTime = 1.0f / 60.0f;
        float Dissipation = 0.985f;
        float Vorticity = 4.0f;
        bool HasSplat = false;
        glm::vec2 SplatUV{0.5f, 0.5f};
        float SplatRadius = 0.08f;
        glm::vec2 SplatForce{0.0f, 10.0f};
        float SplatDensity = 1.0f;
    };

    // M69-C0: Opt-in 2D Eulerian grid fluid solver pass.
    // Lazy-allocates ZERO VRAM until an active emitter requests Fluid2DEnabled == true.
    class VFXFluid2DPass {
    public:
        VFXFluid2DPass() = default;
        ~VFXFluid2DPass() { Shutdown(); }

        VFXFluid2DPass(const VFXFluid2DPass&) = delete;
        VFXFluid2DPass& operator=(const VFXFluid2DPass&) = delete;

        KITE_API bool Init(RHI::RHIDevice& device);
        KITE_API void Shutdown();

        bool IsInitialized() const { return m_Initialized; }
        bool HasAllocatedTargets() const { return m_AllocatedResolution > 0u; }
        uint64_t GetAllocatedVramBytes() const { return m_AllocatedVramBytes; }
        uint32_t GetResolution() const { return m_AllocatedResolution; }

        KITE_API bool RecordStep(RHI::RHICommandBuffer& cmd, const VFXFluid2DStepParams& params);

        const RHI::RHITexture* GetVelocityTexture() const {
            return m_AllocatedResolution > 0u ? &m_VelTex[m_VelParity] : nullptr;
        }
        const RHI::RHITexture* GetDensityTexture() const {
            return m_AllocatedResolution > 0u ? &m_DensityTex[m_VelParity] : nullptr;
        }
        const RHI::RHITexture* GetDivergenceTexture() const {
            return m_AllocatedResolution > 0u ? &m_DivergenceTex : nullptr;
        }
        uint32_t GetLastRootDwords() const { return m_RootDwords; }

    private:
        struct alignas(256) FluidCB {
            glm::vec4 GridAndDt{128.0f, 128.0f, 1.0f / 128.0f, 1.0f / 128.0f};
            glm::vec4 SimParams{1.0f / 60.0f, 0.985f, 4.0f, 0.99f};
            glm::vec4 SplatPosAndRad{0.5f, 0.5f, 0.08f, 0.0f};
            glm::vec4 SplatForceCol{0.0f, 0.0f, 0.0f, 0.0f};
            glm::vec4 Padding[12]{};
        };
        static_assert(sizeof(FluidCB) == 256, "FluidCB must be 256 bytes");

        bool EnsureTargets(uint32_t resolution);
        void ReleaseTargets();
        bool BindAndDispatch(RHI::RHICommandBuffer& cmd,
                             nri::Pipeline* pipeline,
                             nri::Descriptor* srcVel,
                             nri::Descriptor* srcDens,
                             nri::Descriptor* srcScA,
                             nri::Descriptor* srcScB,
                             nri::Descriptor* dstVel,
                             nri::Descriptor* dstDens,
                             nri::Descriptor* dstSc,
                             nri::DescriptorSet* set,
                             uint32_t groupsX,
                             uint32_t groupsY);

        RHI::RHIDevice* m_Device = nullptr;
        bool m_Initialized = false;
        uint32_t m_RootDwords = 0u;
        uint32_t m_AllocatedResolution = 0u;
        uint64_t m_AllocatedVramBytes = 0ull;
        uint32_t m_VelParity = 0u;

        RHI::RHIShaderBytecode m_SplatCS;
        RHI::RHIShaderBytecode m_VorticityCS;
        RHI::RHIShaderBytecode m_DivergenceCS;
        RHI::RHIShaderBytecode m_JacobiCS;
        RHI::RHIShaderBytecode m_SubGradCS;
        RHI::RHIShaderBytecode m_AdvectCS;

        RHI::RHIPipelineLayout m_Layout;
        nri::Pipeline* m_SplatPipe = nullptr;
        nri::Pipeline* m_VorticityPipe = nullptr;
        nri::Pipeline* m_DivergencePipe = nullptr;
        nri::Pipeline* m_JacobiPipe = nullptr;
        nri::Pipeline* m_SubGradPipe = nullptr;
        nri::Pipeline* m_AdvectPipe = nullptr;

        RHI::RHIBuffer m_ConstantsCB;
        RHI::RHISampler m_LinearClamp;
        RHI::RHIDescriptorPool m_DescPool;
        nri::DescriptorSet* m_Sets[16]{};

        RHI::RHITexture m_VelTex[2];
        RHI::RHITexture m_DensityTex[2];
        RHI::RHITexture m_PressureTex[2];
        RHI::RHITexture m_DivergenceTex;
        RHI::RHITexture m_CurlTex;
    };

} // namespace Kite::Passes
