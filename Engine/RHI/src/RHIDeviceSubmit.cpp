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

#include <Kite/RHI/RHIDevice.hpp>
#include <Kite/Profiler.hpp>
#include <Kite/RHI/RHICommandBuffer.hpp>
#include <Kite/RHI/RHIFaultInjection.hpp>
#include <Kite/RHI/RHIDiagnostics.hpp>
#include <Kite/RHI/RHIMaterial.hpp>
#include <Kite/RHI/RHIPipeline.hpp>
#include <Kite/RHI/RHITransientResources.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>

#include <cstring>
#include <algorithm>
#include <chrono>
#include <thread>
#include <atomic>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef ERROR // WinGDI macro collides with nri::Message::ERROR.
#endif

namespace Kite::RHI {
    static void SleepForFencePoll(std::chrono::steady_clock::duration remaining) {
        using namespace std::chrono;
        const auto delay = std::min(remaining, steady_clock::duration(microseconds(250)));
#ifdef _WIN32
        // Sleep(1) can round up to a full scheduler tick at each fence. A local
        // waitable timer keeps polling bounded without changing the process timer period.
        static thread_local const std::unique_ptr<void, decltype(&CloseHandle)> timer(
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                   TIMER_MODIFY_STATE | SYNCHRONIZE), CloseHandle);
        LARGE_INTEGER due{};
        due.QuadPart = -std::max<int64_t>(1, duration_cast<nanoseconds>(delay).count() / 100);
        if (timer && SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE) &&
            WaitForSingleObject(timer.get(), 1) != WAIT_FAILED) return;
#endif
        std::this_thread::sleep_for(delay);
    }

    bool RHIDevice::WaitForFence(nri::Fence* fence, uint64_t value, uint32_t timeoutMilliseconds) {
        KITE_PROFILE_SCOPE_CAT("RHI::WaitForFence", "Render");
        if (!value) return true;
        if (!m_Resources.IsOwnerThread()) return false;
        if (!IsNativeReady() || !fence || GetState() == RHIDeviceState::Lost) return false;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMilliseconds);
        bool usedNativeWait = false;
        do {
            uint64_t completed = 0;
            const auto result = ScopedRHIFault::Invoke("WaitFence", [&] {
                completed = m_NRI.Core.GetFenceValue(*fence);
                return completed == UINT64_MAX ? nri::Result::DEVICE_LOST : nri::Result::SUCCESS;
            });
            if (result != nri::Result::SUCCESS) return false;
            if (completed >= value) return true;
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) break;
            if (!usedNativeWait && m_NRI.Core.Wait && timeoutMilliseconds >= 5000u) {
                usedNativeWait = true;
                m_NRI.Core.Wait(*fence, value);
                continue;
            }
            SleepForFencePoll(deadline - now);
        } while (true);
        return ObserveResult(nri::Result::NOT_READY, "WaitFence", "completion deadline", true);
    }

    nri::Queue* RHIDevice::GetQueue(RHIQueueType type) const {
        switch (type) {
            case RHIQueueType::AsyncCompute: return GetComputeQueue();
            case RHIQueueType::AsyncCopy:    return GetCopyQueue();
            case RHIQueueType::Graphics:
            default:                         return m_GraphicsQueue;
        }
    }

    RHIQueueType RHIDevice::ResolveQueueType(const nri::Queue* queue) const {
        if (!queue || queue == m_GraphicsQueue) return RHIQueueType::Graphics;
        if (queue == m_ComputeQueue) return RHIQueueType::AsyncCompute;
        if (queue == m_CopyQueue) return RHIQueueType::AsyncCopy;
        return RHIQueueType::Graphics;
    }

    nri::Fence* RHIDevice::GetQueueTimelineFence(RHIQueueType type) {
        if (!m_Device) return nullptr;
        const RHIQueueType resolved = ResolveQueueType(GetQueue(type));
        auto& tl = m_QueueTimelines[QueueIndex(resolved)];
        if (!tl.Fence && CanCreateResources()) {
            ScopedRHIFault::Invoke("CreateSubmissionFence", [&] {
                return m_NRI.Core.CreateFence(*m_Device, 0, tl.Fence);
            });
        }
        return tl.Fence;
    }

    uint64_t RHIDevice::GetQueueSubmittedValue(RHIQueueType type) const {
        const RHIQueueType resolved = ResolveQueueType(GetQueue(type));
        return m_QueueTimelines[QueueIndex(resolved)].SubmittedValue;
    }

    uint64_t RHIDevice::GetCompletedSubmissionValue(RHIQueueType type) const {
        const RHIQueueType resolved = ResolveQueueType(GetQueue(type));
        return m_QueueTimelines[QueueIndex(resolved)].CompletedValue;
    }

    RHICompletionToken RHIDevice::GetLastSubmittedToken(RHIQueueType type) const {
        const RHIQueueType resolved = ResolveQueueType(GetQueue(type));
        return {GetEpoch(), m_QueueTimelines[QueueIndex(resolved)].SubmittedValue, resolved};
    }

    bool RHIDevice::WaitIdle(uint32_t timeoutMilliseconds) {
        if (!m_Device) return true;
        if (!m_Resources.IsOwnerThread()) return false;
        if (!IsNativeReady() || GetState() == RHIDeviceState::Lost) return false;
        if (!m_IdleFence) {
            const auto result = ScopedRHIFault::Invoke("CreateIdleFence", [&] { return m_NRI.Core.CreateFence(*m_Device, 0, m_IdleFence); });
            if (result != nri::Result::SUCCESS || !m_IdleFence) return false;
        }
        nri::Queue* queues[3] = {m_GraphicsQueue, nullptr, nullptr};
        uint32_t queueCount = 1;
        if (m_ComputeQueue && m_ComputeQueue != m_GraphicsQueue) {
            queues[queueCount++] = m_ComputeQueue;
        }
        if (m_CopyQueue && m_CopyQueue != m_GraphicsQueue && m_CopyQueue != m_ComputeQueue) {
            queues[queueCount++] = m_CopyQueue;
        }
        ++m_QueueDrainCount;
        for (uint32_t qi = 0; qi < queueCount; ++qi) {
            nri::FenceSubmitDesc signal{};
            signal.fence = m_IdleFence;
            signal.value = m_IdleValue + 1;
            signal.stages = nri::StageBits::ALL;
            nri::QueueSubmitDesc submit{};
            submit.signalFences = &signal;
            submit.signalFenceNum = 1;
            const auto result = ScopedRHIFault::Invoke("QueueDrain", [&] { return m_NRI.Core.QueueSubmit(*queues[qi], submit); });
            if (result != nri::Result::SUCCESS) return false;
            m_IdleValue = signal.value;
            if (!WaitForFence(m_IdleFence, m_IdleValue, timeoutMilliseconds)) return false;
        }
        m_UnresolvedWork = false;
        for (auto& tl : m_QueueTimelines) {
            tl.CompletedValue = tl.SubmittedValue;
            tl.PendingSubmissions.clear();
        }
        m_AmbiguousSubmissions.clear();
        while (!m_DeferredCleanup.empty()) {
            auto releases = std::move(m_DeferredCleanup);
            m_DeferredCleanup.clear();
            for (auto& release : releases) release();
        }
        m_Resources.CollectAfterDrain();
        return true;
    }

    bool RHIDevice::PrepareCrossQueueSubmitHandoff(RHIQueueType qType, const nri::QueueSubmitDesc& desc) {
        if (m_CrossQueueSyncMode != RHICrossQueueSyncMode::HostGuardedComputeToGraphicsHandoff ||
            (qType != RHIQueueType::Graphics && qType != RHIQueueType::AsyncCompute) ||
            desc.commandBufferNum == 0 ||
            desc.waitFenceNum == 0 ||
            !desc.waitFences ||
            !m_NRI.Core.GetFenceValue) {
            return true;
        }

        // D3D12 cross-queue hardening: on NVIDIA RTX 3070 driver 32.0.16.1088 without the Debug Layer,
        // ExecuteCommandLists can synchronously transition GetDeviceRemovedReason() to
        // DXGI_ERROR_DEVICE_REMOVED (0x887A0005) when submitting a command list that waits on an
        // unsignaled timeline fence from the peer queue (Graphics <-> AsyncCompute). All dependencies
        // of the waited batch are already submitted, so host-waiting here is deadlock-free and keeps
        // GPU waitFences intact for ordering/validation.
        const RHIQueueType peerType = (qType == RHIQueueType::Graphics)
            ? RHIQueueType::AsyncCompute
            : RHIQueueType::Graphics;
        auto& peerTimeline = m_QueueTimelines[QueueIndex(peerType)];
        auto& selfTimeline = m_QueueTimelines[QueueIndex(qType)];
        if (!peerTimeline.Fence || peerTimeline.Queue == selfTimeline.Queue || peerTimeline.Fence == selfTimeline.Fence) {
            return true;
        }

        uint64_t requiredPeerWait = 0;
        for (uint32_t i = 0; i < desc.waitFenceNum; ++i) {
            const auto& w = desc.waitFences[i];
            if (w.fence == peerTimeline.Fence && w.value > requiredPeerWait && w.value <= peerTimeline.SubmittedValue) {
                requiredPeerWait = w.value;
            }
        }
        if (requiredPeerWait == 0) {
            return true;
        }

        const uint64_t completedPeer = m_NRI.Core.GetFenceValue(*peerTimeline.Fence);
        if (completedPeer == UINT64_MAX) {
            return ObserveResult(nri::Result::DEVICE_LOST, "QueueSubmit", "Cross-queue peer fence lost");
        }
        if (completedPeer >= requiredPeerWait) {
            if (completedPeer > peerTimeline.CompletedValue) {
                peerTimeline.CompletedValue = completedPeer;
            }
            ++m_CrossQueueSyncTelemetry.HostGuardedHandoffAlreadyComplete;
            return true;
        }

        const auto t0 = std::chrono::steady_clock::now();
        if (!WaitForFence(peerTimeline.Fence, requiredPeerWait, 5000u)) {
            return false;
        }
        if (requiredPeerWait > peerTimeline.CompletedValue) {
            peerTimeline.CompletedValue = requiredPeerWait;
        }
        ++m_CrossQueueSyncTelemetry.HostGuardedHandoffWaits;
        m_CrossQueueSyncTelemetry.TotalHostWaitMicroseconds += static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        return true;
    }

    bool RHIDevice::Submit(const nri::QueueSubmitDesc& desc, nri::Queue* queue, RHICompletionToken* completion, RHIRecordingLease externalUses) {
        if (completion) *completion = {};
        if (!queue) queue = m_GraphicsQueue;
        const bool knownQueue = queue && (queue == m_GraphicsQueue || queue == m_ComputeQueue || queue == m_CopyQueue);
        if (!CanSubmit() || !knownQueue ||
            (desc.commandBufferNum && !desc.commandBuffers) || (desc.signalFenceNum && !desc.signalFences) ||
            (desc.waitFenceNum && !desc.waitFences) || (!externalUses.Empty() && !externalUses.IsLive())) return false;
        const RHIQueueType qType = ResolveQueueType(queue);
        auto& timeline = m_QueueTimelines[QueueIndex(qType)];
        if (timeline.SubmittedValue == UINT64_MAX) return false;
        if (!PrepareCrossQueueSubmitHandoff(qType, desc)) return false;

        std::vector<const void*> commands;
        for (uint32_t i = 0; i < desc.commandBufferNum; ++i) commands.push_back(desc.commandBuffers[i]);
        RHIRecordingLease uses = std::move(externalUses);
        if (!m_Resources.SnapshotSubmission(commands.data(), desc.commandBufferNum, uses)) return false;
        auto states = m_Resources.PrepareSubmissionStates(commands.data(), desc.commandBufferNum);
        if (!states) return ObserveResult(nri::Result::INVALID_ARGUMENT, "SubmitResourceStates", "stale recording state");
        if (!timeline.Fence) {
            const auto result = ScopedRHIFault::Invoke("CreateSubmissionFence", [&] { return m_NRI.Core.CreateFence(*m_Device, 0, timeline.Fence); });
            if (result != nri::Result::SUCCESS || !timeline.Fence) return false;
        }
        std::vector<nri::FenceSubmitDesc> signals;
        if (desc.signalFenceNum) signals.assign(desc.signalFences, desc.signalFences + desc.signalFenceNum);
        nri::FenceSubmitDesc signal{};
        signal.fence = timeline.Fence;
        signal.value = timeline.SubmittedValue + 1;
        signal.stages = nri::StageBits::ALL;
        signals.push_back(signal);
        timeline.PendingSubmissions.reserve(timeline.PendingSubmissions.size() + 1);
        m_AmbiguousSubmissions.reserve(m_AmbiguousSubmissions.size() + 1);
        auto submit = desc; submit.signalFences = signals.data(); submit.signalFenceNum = static_cast<uint32_t>(signals.size());
        const auto result = ScopedRHIFault::Invoke("QueueSubmit", [&] { return m_NRI.Core.QueueSubmit(*queue, submit); });
        if (result != nri::Result::SUCCESS) {
            m_AmbiguousSubmissions.push_back(std::move(uses));
            return false;
        }
        timeline.SubmittedValue = signal.value;
        RHICompletionToken token{GetEpoch(), signal.value, qType};
        timeline.PendingSubmissions.push_back({token, std::move(uses)});
        m_Resources.CommitSubmissionStates(states);
        m_Resources.MarkSubmitted(commands.data(), desc.commandBufferNum);
        if (completion) *completion = token;
        return true;
    }

    bool RHIDevice::SubmitWithWaits(const std::vector<const nri::CommandBuffer*>& commandBuffers,
                                    nri::Queue* queue,
                                    const std::vector<RHIQueueWaitDesc>& waits,
                                    RHICompletionToken* completion,
                                    RHIRecordingLease externalUses) {
        KITE_PROFILE_SCOPE_CAT("RHI::SubmitWithWaits", "Render");
        if (completion) *completion = {};
        if (!queue) queue = m_GraphicsQueue;
        std::vector<nri::FenceSubmitDesc> nriWaits;
        nriWaits.reserve(waits.size());
        for (const auto& w : waits) {
            if (!w.Fence || w.Value == 0) continue;
            auto it = std::find_if(nriWaits.begin(), nriWaits.end(), [&](const nri::FenceSubmitDesc& existing) {
                return existing.fence == w.Fence;
            });
            if (it != nriWaits.end()) {
                it->value = std::max(it->value, w.Value);
                if (it->stages == nri::StageBits::ALL || w.Stages == nri::StageBits::ALL) {
                    it->stages = nri::StageBits::ALL;
                } else if (it->stages == nri::StageBits::NONE) {
                    it->stages = w.Stages;
                } else if (w.Stages != nri::StageBits::NONE) {
                    it->stages = static_cast<nri::StageBits>(
                        static_cast<uint32_t>(it->stages) | static_cast<uint32_t>(w.Stages));
                }
            } else {
                nri::FenceSubmitDesc fd{};
                fd.fence = w.Fence;
                fd.value = w.Value;
                fd.stages = w.Stages;
                nriWaits.push_back(fd);
            }
        }
        nri::QueueSubmitDesc submitDesc{};
        submitDesc.commandBuffers = commandBuffers.empty() ? nullptr : commandBuffers.data();
        submitDesc.commandBufferNum = static_cast<uint32_t>(commandBuffers.size());
        submitDesc.waitFences = nriWaits.empty() ? nullptr : nriWaits.data();
        submitDesc.waitFenceNum = static_cast<uint32_t>(nriWaits.size());
        return Submit(submitDesc, queue, completion, std::move(externalUses));
    }

    bool RHIDevice::RetainExternalSubmission(RHIRecordingLease uses, RHICompletionToken* completion) {
        if (completion) *completion = {};
        if (uses.Empty()) return true;
        // Native UI submission may already have happened even when its result or
        // subsequent present fails. Keep the pins on every failure path.
        if (!CanSubmit()) { m_AmbiguousSubmissions.push_back(std::move(uses)); return false; }
        auto retained = uses;
        nri::QueueSubmitDesc submit{};
        if (!Submit(submit, nullptr, completion, std::move(uses))) {
            m_AmbiguousSubmissions.push_back(std::move(retained));
            ObserveResult(nri::Result::FAILURE, "QueueSubmit", "external completion tracking");
            return false;
        }
        return true;
    }

    uint64_t RHIDevice::PollCompletedSubmissions() {
        const uint64_t epoch = GetEpoch();
        for (auto& tl : m_QueueTimelines) {
            if (tl.Fence && m_NRI.Core.GetFenceValue && IsNativeReady()) {
                const uint64_t value = m_NRI.Core.GetFenceValue(*tl.Fence);
                if (value != UINT64_MAX && value > tl.CompletedValue) {
                    tl.CompletedValue = value;
                }
            }
            std::erase_if(tl.PendingSubmissions, [&](const PendingSubmission& pending) {
                return pending.Token.Epoch != epoch || pending.Token.Value <= tl.CompletedValue;
            });
        }
        if (IsNativeReady() && m_Resources.IsOwnerThread()) {
            m_Resources.CollectAfterDrain();
        }
        return m_QueueTimelines[0].CompletedValue;
    }

    bool RHIDevice::IsCompleted(RHICompletionToken token) {
        if (!token) return true;
        if (token.Epoch != GetEpoch()) return true;
        auto& tl = m_QueueTimelines[QueueIndex(token.Queue)];
        if (token.Value <= tl.CompletedValue) return true;
        PollCompletedSubmissions();
        return token.Value <= tl.CompletedValue;
    }

    bool RHIDevice::WaitForCompletion(RHICompletionToken token, uint32_t timeoutMilliseconds) {
        if (!token || token.Epoch != GetEpoch()) return false;
        auto& tl = m_QueueTimelines[QueueIndex(token.Queue)];
        if (token.Value > tl.SubmittedValue || !tl.Fence) return false;
        if (!WaitForFence(tl.Fence, token.Value, timeoutMilliseconds)) return false;
        if (token.Value > tl.CompletedValue) tl.CompletedValue = token.Value;
        PollCompletedSubmissions();
        return true;
    }

    nri::Result RHIDevice::UploadData(const nri::TextureUploadDesc* textures, uint32_t textureNum,
        const nri::BufferUploadDesc* buffers, uint32_t bufferNum) {
        if (!CanCreateResources() || (textureNum && !textures) || (bufferNum && !buffers)) return nri::Result::INVALID_ARGUMENT;
        RHIRecordingLease uses;
        for (uint32_t i = 0; i < textureNum; ++i) {
            auto lease = m_Resources.AcquireNative(textures[i].texture);
            if (!lease.IsLive() || m_Resources.IsInUse(lease) || !m_Resources.GetTextureState(lease.GetHandle())) return nri::Result::INVALID_ARGUMENT;
            if (!m_Resources.AppendPin(uses, lease)) return nri::Result::INVALID_ARGUMENT;
        }
        for (uint32_t i = 0; i < bufferNum; ++i) {
            auto lease = m_Resources.AcquireNative(buffers[i].buffer);
            if (!lease.IsLive() || m_Resources.IsInUse(lease) || !m_Resources.GetBufferState(lease.GetHandle())) return nri::Result::INVALID_ARGUMENT;
            if (!m_Resources.AppendPin(uses, lease)) return nri::Result::INVALID_ARGUMENT;
        }
        // Reserve before the helper can submit: ambiguous failure must retain pins
        // without allocating after native work may have reached the queue.
        m_AmbiguousSubmissions.reserve(m_AmbiguousSubmissions.size() + 1);
        bool nativeCalled = false;
        const auto result = ScopedRHIFault::Invoke("UploadData", [&] {
            nativeCalled = true;
            return m_NRI.Helper.UploadData(*m_GraphicsQueue, textures, textureNum, buffers, bufferNum);
        });
        if (result != nri::Result::SUCCESS) {
            if (nativeCalled) {
                m_AmbiguousSubmissions.push_back(std::move(uses));
                ObserveResult(result, "QueueSubmit", "UploadData helper failure");
            }
            return result;
        }
        uses.Reset();
        for (uint32_t i = 0; i < textureNum; ++i)
            if (!m_Resources.SetTextureState(m_Resources.AcquireNative(textures[i].texture), textures[i].after,
                0, nri::REMAINING, 0, nri::REMAINING, textures[i].planes)) return nri::Result::FAILURE;
        for (uint32_t i = 0; i < bufferNum; ++i)
            if (!m_Resources.SetBufferState(m_Resources.AcquireNative(buffers[i].buffer), buffers[i].after)) return nri::Result::FAILURE;
        return nri::Result::SUCCESS;
    }

    bool RHIDevice::SaveDriverPipelineCache(bool force) {
        if (!IsNativeReady() || GetState() == RHIDeviceState::Lost) {
            return false;
        }
        return m_DriverPipelineCache.Save(m_NRI.Core, force);
    }

    std::filesystem::path RHIDevice::GetDefaultDriverPipelineCacheDirectory() {
        return RHIDriverPipelineCache::GetDefaultDirectory();
    }

    uint32_t RHIDevice::StampBreadcrumbBegin(const RHICommandBuffer& cmd, std::string_view passName, uint64_t frameIndex) {
        if (!IsNativeReady() || !CanSubmit() || !m_BreadcrumbTracker.IsInitialized() || !cmd.IsRecording()) {
            return 0u;
        }
        nri::CommandBuffer* nativeCmd = cmd.GetNative();
        if (!nativeCmd) {
            return 0u;
        }
        return m_BreadcrumbTracker.StampPassBegin(m_NRI.Core, nativeCmd, cmd.GetQueueType(), passName, frameIndex);
    }

    uint32_t RHIDevice::StampBreadcrumbEnd(const RHICommandBuffer& cmd, std::string_view passName, uint64_t frameIndex) {
        if (!IsNativeReady() || !CanSubmit() || !m_BreadcrumbTracker.IsInitialized() || !cmd.IsRecording()) {
            return 0u;
        }
        nri::CommandBuffer* nativeCmd = cmd.GetNative();
        if (!nativeCmd) {
            return 0u;
        }
        return m_BreadcrumbTracker.StampPassEnd(m_NRI.Core, nativeCmd, cmd.GetQueueType(), passName, frameIndex);
    }

    RHIGPUBreadcrumbReport RHIDevice::CaptureBreadcrumbReport() const {
        if (!m_BreadcrumbTracker.IsInitialized()) {
            return {};
        }
        return m_BreadcrumbTracker.ReadbackReport(GetEpoch());
    }

    void RHIDevice::ReleaseNative(std::function<void()> release) {
        if (m_UnresolvedWork && GetState() == RHIDeviceState::Stopping) m_DeferredCleanup.push_back(std::move(release));
        else release();
    }

    bool RHIDevice::Shutdown() {
        if (!m_Initialized) return true;
        if (!m_Resources.IsOwnerThread()) return false;

        KITE_CORE_INFO("Shutting down RHI Device ({0})...", RHITypeToString(m_Capabilities.ActiveBackend));

        if (GetState() != RHIDeviceState::Lost && !WaitIdle()) {
            SetState(GetState() == RHIDeviceState::Lost ? RHIDeviceState::Lost : RHIDeviceState::Stopping);
            if (GetState() != RHIDeviceState::Lost) {
                KITE_CORE_ERROR("RHI shutdown retained native owners: queue completion is unresolved");
                return false;
            }
        }
        m_UnresolvedWork = false;
        for (auto& tl : m_QueueTimelines) {
            tl.CompletedValue = tl.SubmittedValue;
            tl.PendingSubmissions.clear();
        }
        m_AmbiguousSubmissions.clear();
        while (!m_DeferredCleanup.empty()) {
            auto releases = std::move(m_DeferredCleanup); m_DeferredCleanup.clear();
            for (auto& release : releases) release();
        }
        SetState(GetState() == RHIDeviceState::Lost ? RHIDeviceState::Lost : RHIDeviceState::Stopping);

        RHIPipelineCache::Get().WaitForAsyncPipelines();
        if (GetState() != RHIDeviceState::Lost && m_Device) {
            m_DriverPipelineCache.Save(m_NRI.Core, false);
        }

        m_Resources.PrepareDeviceClose();
        RHIPipelineCache::Get().Clear();

        RHIMaterial::ReleaseDefaultTextures();

        if (!WaitIdle() && GetState() != RHIDeviceState::Lost) return false;

        m_DriverPipelineCache.Shutdown(m_NRI.Core);
        m_BreadcrumbTracker.Shutdown(m_NRI.Core);

        if (m_IdleFence) { m_NRI.Core.DestroyFence(m_IdleFence); m_IdleFence = nullptr; }
        for (auto& tl : m_QueueTimelines) {
            if (tl.Fence) { m_NRI.Core.DestroyFence(tl.Fence); tl.Fence = nullptr; }
            tl.Queue = nullptr;
            tl.SubmittedValue = 0;
            tl.CompletedValue = 0;
            tl.PendingSubmissions.clear();
        }
        m_IdleValue = 0;
        m_QueueDrainCount = 0;
        m_CrossQueueSyncMode = RHICrossQueueSyncMode::GpuTimelineWait;
        m_CrossQueueSyncTelemetry = {};
        m_Resources.CloseAfterDrain();
        m_Device = nullptr;

        m_GraphicsQueue = nullptr;
        m_ComputeQueue = nullptr;
        m_CopyQueue = nullptr;
        m_NRI = {};
        m_Capabilities = {};
        m_Adapters.clear();
        m_Initialized = false;
        m_ContextReady = false;
        SetState(RHIDeviceState::Uninitialized);

        KITE_CORE_INFO("RHI Device successfully shut down.");
        return true;
    }

    uint32_t ConvertNRIFormatToVK(nri::Format format) {
        return static_cast<uint32_t>(nri::nriConvertNRIFormatToVK(format));
    }

    std::string_view& ScopedRHIOperation::CurrentResource() {
        thread_local std::string_view resource;
        return resource;
    }

    ScopedRHIFault::Hook& ScopedRHIFault::CurrentHook() {
        thread_local Hook hook;
        return hook;
    }

}
