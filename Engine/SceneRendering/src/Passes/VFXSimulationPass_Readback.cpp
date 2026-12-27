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

#include "VFXSimulationPassInternal.hpp"

namespace Kite::Passes {
    using namespace Kite::RHI;
    using namespace Kite::Passes::Detail;

    bool VFXSimulationPass::ReadbackPoolDiagnosticsForTest(uint64_t poolKey, VFXGpuPoolCountersReadback& out) const {
        out = {};
        if (!m_Initialized || !m_Device) return false;
        const auto it = m_Pools.find(poolKey);
        if (it == m_Pools.end()) return false;
        const GpuPool& pool = it->second;

        m_Device->WaitIdle();

        RHIBufferDesc rbFreeDesc{};
        rbFreeDesc.Size = 16u;
        rbFreeDesc.Usage = RHIBufferUsage::None;
        rbFreeDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbFreeDesc.DebugName = "VFXTest_FreeCountRB";

        RHIBufferDesc rbCntDesc{};
        rbCntDesc.Size = 16u;
        rbCntDesc.Usage = RHIBufferUsage::None;
        rbCntDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbCntDesc.DebugName = "VFXTest_CountersRB";

        RHIBufferDesc rbArgsDesc{};
        rbArgsDesc.Size = sizeof(nri::DrawIndexedDesc);
        rbArgsDesc.Usage = RHIBufferUsage::None;
        rbArgsDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbArgsDesc.DebugName = "VFXTest_ArgsRB";

        RHIBuffer rbFree;
        RHIBuffer rbCnt;
        RHIBuffer rbArgs;
        if (!rbFree.Init(rbFreeDesc) || !rbCnt.Init(rbCntDesc) || !rbArgs.Init(rbArgsDesc)) {
            return false;
        }

        RHICommandBuffer copyCmd;
        if (!copyCmd.Init() || !copyCmd.Reset() || !copyCmd.Begin()) {
            return false;
        }
        copyCmd.CopyBuffer(*rbFree.GetNative(), 0u, *pool.FreeCountBuffer.GetNative(), 0u, 16u);
        copyCmd.CopyBuffer(*rbCnt.GetNative(), 0u, *pool.CountersBuffer.GetNative(), 0u, 16u);
        copyCmd.CopyBuffer(*rbArgs.GetNative(), 0u, *pool.IndirectArgsBuffer.GetNative(), 0u, sizeof(nri::DrawIndexedDesc));

        if (!copyCmd.End() || !copyCmd.Submit()) {
            return false;
        }
        m_Device->WaitIdle();

        uint32_t freeWords[4]{};
        uint32_t cntWords[4]{};
        nri::DrawIndexedDesc argDesc{};
        if (const void* p = rbFree.Map()) {
            std::memcpy(freeWords, p, sizeof(freeWords));
            rbFree.Unmap();
        }
        if (const void* p = rbCnt.Map()) {
            std::memcpy(cntWords, p, sizeof(cntWords));
            rbCnt.Unmap();
        }
        if (const void* p = rbArgs.Map()) {
            std::memcpy(&argDesc, p, sizeof(argDesc));
            rbArgs.Unmap();
        }

        out.Valid = true;
        out.FreeCount = freeWords[0];
        out.AliveCount = cntWords[0];
        out.Capacity = pool.Capacity;
        out.IndirectIndexNum = argDesc.indexNum;
        out.IndirectInstanceNum = argDesc.instanceNum;
        return true;
    }

    bool VFXSimulationPass::ReadbackRenderParticlesForTest(uint64_t poolKey,
                                                           std::vector<VFXRenderParticle>& outParticles) const {
        outParticles.clear();
        if (!m_Initialized || !m_Device) return false;
        const auto it = m_Pools.find(poolKey);
        if (it == m_Pools.end()) return false;
        const GpuPool& pool = it->second;
        if (pool.Capacity == 0u || !pool.RenderParticlesBuffer.IsValid()) return false;

        m_Device->WaitIdle();

        RHIBufferDesc rbDesc{};
        rbDesc.Size = static_cast<uint64_t>(pool.Capacity) * sizeof(VFXRenderParticle);
        rbDesc.Usage = RHIBufferUsage::None;
        rbDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbDesc.DebugName = "VFXTest_RenderParticlesRB";

        RHIBuffer rb;
        if (!rb.Init(rbDesc)) return false;

        RHICommandBuffer copyCmd;
        if (!copyCmd.Init() || !copyCmd.Reset() || !copyCmd.Begin()) return false;
        copyCmd.CopyBuffer(*rb.GetNative(), 0u, *pool.RenderParticlesBuffer.GetNative(), 0u, rbDesc.Size);
        if (!copyCmd.End() || !copyCmd.Submit()) return false;
        m_Device->WaitIdle();

        outParticles.resize(pool.Capacity);
        if (const void* p = rb.Map()) {
            std::memcpy(outParticles.data(), p, rbDesc.Size);
            rb.Unmap();
            return true;
        }
        return false;
    }

    bool VFXSimulationPass::ReadbackRibbonDiagnosticsForTest(uint64_t poolKey,
                                                             VFXGpuRibbonDiagnosticsReadback& out) const {
        out = {};
        if (!m_Initialized || !m_Device) return false;
        const auto it = m_Pools.find(poolKey);
        if (it == m_Pools.end()) return false;
        const GpuPool& pool = it->second;
        if (!pool.IsRibbon || !pool.RibbonCountersBuffer.IsValid() ||
            !pool.IndirectArgsBuffer.IsValid() || !pool.RibbonNodesBuffer.IsValid() ||
            !pool.RibbonIndicesBuffer.IsValid()) {
            return false;
        }

        m_Device->WaitIdle();

        RHIBufferDesc rbCntDesc{};
        rbCntDesc.Size = 16u;
        rbCntDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbCntDesc.DebugName = "VFXTest_RibbonCntRB";

        RHIBufferDesc rbArgsDesc{};
        rbArgsDesc.Size = sizeof(nri::DrawIndexedDesc);
        rbArgsDesc.MemoryLocation = RHIMemoryLocation::HostReadback;
        rbArgsDesc.DebugName = "VFXTest_RibbonArgsRB";

        RHIBuffer rbCnt;
        RHIBuffer rbArgs;
        if (!rbCnt.Init(rbCntDesc) || !rbArgs.Init(rbArgsDesc)) {
            return false;
        }

        RHICommandBuffer cmd;
        if (!cmd.Init() || !cmd.Reset() || !cmd.Begin()) return false;
        cmd.CopyBuffer(*rbCnt.GetNative(), 0u, *pool.RibbonCountersBuffer.GetNative(), 0u, 16u);
        cmd.CopyBuffer(*rbArgs.GetNative(), 0u, *pool.IndirectArgsBuffer.GetNative(), 0u, sizeof(nri::DrawIndexedDesc));
        if (!cmd.End() || !cmd.Submit()) return false;
        m_Device->WaitIdle();

        uint32_t cntWords[4]{};
        nri::DrawIndexedDesc argDesc{};
        if (const void* p = rbCnt.Map()) {
            std::memcpy(cntWords, p, sizeof(cntWords));
            rbCnt.Unmap();
        }
        if (const void* p = rbArgs.Map()) {
            std::memcpy(&argDesc, p, sizeof(argDesc));
            rbArgs.Unmap();
        }

        const uint32_t maxNodes = std::clamp(pool.RibbonMaxNodesPerTrail, 2u, 64u);
        const uint32_t capNodes = pool.Capacity * maxNodes;
        const uint32_t capIndices = pool.Capacity * (maxNodes - 1u) * 6u;
        const uint32_t totalNodes = std::min(cntWords[1], capNodes);
        const uint32_t totalIndices = std::min(cntWords[2], capIndices);

        out.Valid = true;
        out.PoolCapacity = pool.Capacity;
        out.MaxNodesPerTrail = maxNodes;
        out.ActiveTrails = cntWords[0];
        out.TotalNodes = totalNodes;
        out.TotalIndices = totalIndices;
        out.IndirectIndexNum = argDesc.indexNum;
        out.IndirectInstanceNum = argDesc.instanceNum;

        if (totalNodes > 0u || totalIndices > 0u) {
            RHIBuffer rbNodes;
            RHIBuffer rbIndices;
            if (totalNodes > 0u) {
                RHIBufferDesc d{};
                d.Size = static_cast<uint64_t>(totalNodes) * sizeof(VFXRibbonNode);
                d.MemoryLocation = RHIMemoryLocation::HostReadback;
                d.DebugName = "VFXTest_RibbonNodesRB";
                if (!rbNodes.Init(d)) return false;
            }
            if (totalIndices > 0u) {
                RHIBufferDesc d{};
                d.Size = static_cast<uint64_t>(totalIndices) * sizeof(uint32_t);
                d.MemoryLocation = RHIMemoryLocation::HostReadback;
                d.DebugName = "VFXTest_RibbonIndicesRB";
                if (!rbIndices.Init(d)) return false;
            }

            RHICommandBuffer dataCmd;
            if (!dataCmd.Init() || !dataCmd.Reset() || !dataCmd.Begin()) return false;
            if (totalNodes > 0u) {
                dataCmd.CopyBuffer(*rbNodes.GetNative(), 0u, *pool.RibbonNodesBuffer.GetNative(), 0u,
                                   static_cast<uint64_t>(totalNodes) * sizeof(VFXRibbonNode));
            }
            if (totalIndices > 0u) {
                dataCmd.CopyBuffer(*rbIndices.GetNative(), 0u, *pool.RibbonIndicesBuffer.GetNative(), 0u,
                                   static_cast<uint64_t>(totalIndices) * sizeof(uint32_t));
            }
            if (!dataCmd.End() || !dataCmd.Submit()) return false;
            m_Device->WaitIdle();

            if (totalNodes > 0u) {
                out.Nodes.resize(totalNodes);
                if (const void* p = rbNodes.Map()) {
                    std::memcpy(out.Nodes.data(), p, static_cast<size_t>(totalNodes) * sizeof(VFXRibbonNode));
                    rbNodes.Unmap();
                }
            }
            if (totalIndices > 0u) {
                out.Indices.resize(totalIndices);
                if (const void* p = rbIndices.Map()) {
                    std::memcpy(out.Indices.data(), p, static_cast<size_t>(totalIndices) * sizeof(uint32_t));
                    rbIndices.Unmap();
                }
            }
        }
        return true;
    }

    RenderPassResult VFXSimulationPass::DepthHistoryCopyStage::Configure(const RenderPassContext& context) {
        (void)context;
        if (!m_Inputs.Enabled || !m_Inputs.SceneDepthNative ||
            !m_Inputs.DestHistoryTex || !m_Inputs.DestHistoryTex->IsValid() ||
            m_Inputs.SceneDepthRes == UINT32_MAX) {
            return {RenderPassStatus::Disabled, "VFXDepthHistoryCopy: disabled"};
        }
        return {};
    }

    void VFXSimulationPass::DepthHistoryCopyStage::Declare(RenderGraph& graph) {
        if (!m_Inputs.Enabled || !m_Inputs.SceneDepthNative ||
            !m_Inputs.DestHistoryTex || !m_Inputs.DestHistoryTex->IsValid() ||
            m_Inputs.SceneDepthRes == UINT32_MAX) {
            return;
        }
        const RenderGraph::Resource histRes = graph.Import(
            "VFXFallbackDepthHistory", m_Inputs.DestHistoryTex->GetNative(), false);
        if (histRes == UINT32_MAX) return;
        graph.AddPass(GetName(), RenderGraph::PassQueue::Graphics, {
            { m_Inputs.SceneDepthRes, RHIResourceLayout::CopySource, RenderGraph::Access::Read },
            { histRes, RHIResourceLayout::CopyDest, RenderGraph::Access::Write }
        });
    }

    RenderPassResult VFXSimulationPass::DepthHistoryCopyStage::Prepare(const RenderPassContext& context) {
        (void)context;
        return {};
    }

    RenderPassResult VFXSimulationPass::DepthHistoryCopyStage::Record(const RenderPassContext& context) {
        if (!m_Inputs.Enabled || !m_Inputs.SceneDepthNative ||
            !m_Inputs.DestHistoryTex || !m_Inputs.DestHistoryTex->IsValid()) {
            return {RenderPassStatus::Disabled, "VFXDepthHistoryCopy: skipped"};
        }
        m_Recorder.Reset(&context);
        if (!m_Recorder.BeginPass(GetName())) {
            return RenderPassResult::Failed("VFXDepthHistoryCopy: BeginPass failed");
        }
        m_Recorder.Commands().CopyTexture(*m_Inputs.DestHistoryTex->GetNative(), nullptr, *m_Inputs.SceneDepthNative, nullptr);
        if (m_Inputs.OutCopiedFlag) {
            *m_Inputs.OutCopiedFlag = true;
        }
        return {};
    }

    void VFXSimulationPass::DepthHistoryCopyStage::Finalize(const RenderPassContext& context, const RenderPassResult& result) {
        (void)context;
        (void)result;
        m_Recorder.Reset();
    }

} // namespace Kite::Passes
