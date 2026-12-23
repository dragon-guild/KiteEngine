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

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Kite {
    class Skeleton;
    class AnimationClip;
    class CompiledControllerProgram;
    class CompiledMontage;
}

struct AssetCompilerStatus {
    bool Active = false;
    bool Completed = false;
    bool Cancelled = false;
    uint32_t CompletedCount = 0;
    uint32_t TotalCount = 0;
    uint32_t CompiledMeshes = 0;
    uint32_t CompiledClips = 0;
    uint32_t CompiledControllers = 0;
    uint32_t CompiledMontages = 0;
    float ElapsedSeconds = 0.0f;
    std::string CurrentStage;
    std::string CurrentAsset;
};

/// UE5-style non-blocking background project asset compiler / DDC pre-warmer.
/// Keeps compiled animation resources pinned for the Editor session so
/// AnimationResourceCache weak_ptr entries survive script hot-reloads and Play/Stop cycles.
class EditorAssetCompiler {
public:
    EditorAssetCompiler() = default;
    ~EditorAssetCompiler();

    EditorAssetCompiler(const EditorAssetCompiler&) = delete;
    EditorAssetCompiler& operator=(const EditorAssetCompiler&) = delete;

    void StartForDirectory(const std::filesystem::path& assetDirectory);
    void CancelAndWait();
    void ClearPinnedResources();

    bool IsActive() const;
    AssetCompilerStatus GetStatusSnapshot() const;

private:
    void RunWorker(std::filesystem::path assetDirectory);
    void SetStageAndAsset(const std::string& stage, const std::string& asset);
    void SetCurrentAsset(const std::string& asset);

    std::atomic<bool> m_CancelRequested{ false };
    std::atomic<bool> m_Active{ false };
    std::atomic<bool> m_Completed{ false };
    std::atomic<bool> m_Cancelled{ false };
    std::atomic<uint32_t> m_CompletedCount{ 0 };
    std::atomic<uint32_t> m_TotalCount{ 0 };
    std::atomic<uint32_t> m_CompiledMeshes{ 0 };
    std::atomic<uint32_t> m_CompiledClips{ 0 };
    std::atomic<uint32_t> m_CompiledControllers{ 0 };
    std::atomic<uint32_t> m_CompiledMontages{ 0 };
    std::atomic<float> m_ElapsedSeconds{ 0.0f };

    mutable std::mutex m_StatusMutex;
    std::string m_CurrentStage;
    std::string m_CurrentAsset;

    std::mutex m_PinMutex;
    std::vector<std::shared_ptr<const Kite::Skeleton>> m_PinnedSkeletons;
    std::vector<std::shared_ptr<const Kite::AnimationClip>> m_PinnedClips;
    std::vector<std::shared_ptr<const Kite::CompiledControllerProgram>> m_PinnedPrograms;
    std::vector<std::shared_ptr<const Kite::CompiledMontage>> m_PinnedMontages;

    std::thread m_WorkerThread;
};
