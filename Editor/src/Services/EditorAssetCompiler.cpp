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

#include "EditorAssetCompiler.hpp"

#include <Kite/AnimationAssetCodec.hpp>
#include <Kite/AnimationMontage.hpp>
#include <Kite/AnimationResources.hpp>
#include <Kite/AssetDSL.hpp>
#include <Kite/AssetSerializer.hpp>
#include <Kite/CompiledControllerProgram.hpp>
#include <Kite/Log.hpp>
#include <Kite/Path.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string_view>
#include <unordered_set>

namespace {

    std::string ToLowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        return s;
    }

    std::string NormalizeDedupKey(std::string s) {
        std::replace(s.begin(), s.end(), '\\', '/');
#ifdef _WIN32
        s = ToLowerAscii(std::move(s));
#endif
        return s;
    }

    bool ShouldSkipDirectory(const std::filesystem::path& dirPath) {
        const std::string name = ToLowerAscii(Kite::PathToUtf8(dirPath.filename()));
        return name == "intermediate" || name == ".git" || name == "binaries" || name == "saved";
    }

    bool IsModelPackageFile(const std::filesystem::path& path) {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        std::string line;
        for (int i = 0; i < 8 && std::getline(in, line); ++i) {
            if (line.starts_with("Package:") || line.find("AssetType: ModelPackage") != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    struct ClipWorkItem {
        std::string ResolvedPath;
        std::string DisplayName;
        std::shared_ptr<const Kite::Skeleton> Rig;
    };

    struct AssetWorkItem {
        std::string Path;
        std::string DisplayName;
        std::shared_ptr<const Kite::Skeleton> Rig;
    };

} // namespace

EditorAssetCompiler::~EditorAssetCompiler() {
    CancelAndWait();
}

void EditorAssetCompiler::StartForDirectory(const std::filesystem::path& assetDirectory) {
    CancelAndWait();

    const char* skipEnv = std::getenv("KITE_SKIP_BACKGROUND_ASSET_COMPILE");
    if (skipEnv && std::string_view(skipEnv) == "1") {
        return;
    }

    std::error_code ec;
    if (assetDirectory.empty() || !std::filesystem::exists(assetDirectory, ec) || ec) {
        return;
    }

    m_CancelRequested.store(false, std::memory_order_release);
    m_Completed.store(false, std::memory_order_release);
    m_Cancelled.store(false, std::memory_order_release);
    m_CompletedCount.store(0u, std::memory_order_release);
    m_TotalCount.store(0u, std::memory_order_release);
    m_CompiledMeshes.store(0u, std::memory_order_release);
    m_CompiledClips.store(0u, std::memory_order_release);
    m_CompiledControllers.store(0u, std::memory_order_release);
    m_CompiledMontages.store(0u, std::memory_order_release);
    m_ElapsedSeconds.store(0.0f, std::memory_order_release);
    SetStageAndAsset("Scanning Project Assets", {});
    m_Active.store(true, std::memory_order_release);

    m_WorkerThread = std::thread([this, assetDirectory]() {
        RunWorker(assetDirectory);
    });
}

void EditorAssetCompiler::CancelAndWait() {
    m_CancelRequested.store(true, std::memory_order_release);
    if (m_WorkerThread.joinable()) {
        m_WorkerThread.join();
    }
    m_Active.store(false, std::memory_order_release);
    ClearPinnedResources();
}

void EditorAssetCompiler::ClearPinnedResources() {
    std::lock_guard<std::mutex> lock(m_PinMutex);
    m_PinnedMontages.clear();
    m_PinnedPrograms.clear();
    m_PinnedClips.clear();
    m_PinnedSkeletons.clear();
}

bool EditorAssetCompiler::IsActive() const {
    return m_Active.load(std::memory_order_acquire);
}

AssetCompilerStatus EditorAssetCompiler::GetStatusSnapshot() const {
    AssetCompilerStatus s;
    s.Active = m_Active.load(std::memory_order_acquire);
    s.Completed = m_Completed.load(std::memory_order_acquire);
    s.Cancelled = m_Cancelled.load(std::memory_order_acquire);
    s.CompletedCount = m_CompletedCount.load(std::memory_order_acquire);
    s.TotalCount = m_TotalCount.load(std::memory_order_acquire);
    s.CompiledMeshes = m_CompiledMeshes.load(std::memory_order_acquire);
    s.CompiledClips = m_CompiledClips.load(std::memory_order_acquire);
    s.CompiledControllers = m_CompiledControllers.load(std::memory_order_acquire);
    s.CompiledMontages = m_CompiledMontages.load(std::memory_order_acquire);
    s.ElapsedSeconds = m_ElapsedSeconds.load(std::memory_order_acquire);
    {
        std::lock_guard<std::mutex> lock(m_StatusMutex);
        s.CurrentStage = m_CurrentStage;
        s.CurrentAsset = m_CurrentAsset;
    }
    return s;
}

void EditorAssetCompiler::SetStageAndAsset(const std::string& stage, const std::string& asset) {
    std::lock_guard<std::mutex> lock(m_StatusMutex);
    m_CurrentStage = stage;
    m_CurrentAsset = asset;
}

void EditorAssetCompiler::SetCurrentAsset(const std::string& asset) {
    std::lock_guard<std::mutex> lock(m_StatusMutex);
    m_CurrentAsset = asset;
}

void EditorAssetCompiler::RunWorker(std::filesystem::path assetDirectory) {
    const auto startTime = std::chrono::steady_clock::now();

    std::vector<std::filesystem::path> staleMeshes;
    std::vector<std::filesystem::path> controllers;
    std::vector<std::filesystem::path> montages;

    // Stage 1: Fast discovery scan across project Content directory.
    std::error_code ec;
    std::filesystem::recursive_directory_iterator it(
        assetDirectory,
        std::filesystem::directory_options::skip_permission_denied,
        ec);
    const std::filesystem::recursive_directory_iterator end;
    while (!ec && it != end) {
        if (m_CancelRequested.load(std::memory_order_acquire)) {
            break;
        }
        const auto& entry = *it;
        if (entry.is_directory(ec)) {
            if (ShouldSkipDirectory(entry.path())) {
                it.disable_recursion_pending();
            }
            it.increment(ec);
            continue;
        }
        if (entry.is_regular_file(ec)) {
            const auto& path = entry.path();
            const std::string ext = ToLowerAscii(Kite::PathToUtf8(path.extension()));
            if (ext == ".kiteasset") {
                const std::string pathUtf8 = Kite::PathToUtf8(path);
                const Kite::AssetKind kind = Kite::AssetDSL::PeekAssetKindFromFile(pathUtf8);
                if (kind == Kite::AssetKind::AnimatorController) {
                    controllers.push_back(path);
                } else if (kind == Kite::AssetKind::AnimationMontage) {
                    montages.push_back(path);
                } else if (kind == Kite::AssetKind::Mesh && !IsModelPackageFile(path)) {
                    const std::filesystem::path cachePath = Kite::AssetSerializer::GetCachePathFor(path);
                    std::error_code statEc;
                    bool needRebake = !std::filesystem::exists(cachePath, statEc) || statEc ||
                        (std::filesystem::last_write_time(path, statEc) > std::filesystem::last_write_time(cachePath, statEc)) ||
                        statEc;
                    if (!needRebake) {
                        const std::string geomRef = Kite::AssetSerializer::PeekMeshGeometryRef(path);
                        if (!geomRef.empty()) {
                            const std::filesystem::path sidecarPath = Kite::AssetSerializer::ResolveMeshSidecarPath(path, geomRef);
                            if (std::filesystem::exists(sidecarPath, statEc) && !statEc) {
                                if (std::filesystem::last_write_time(sidecarPath, statEc) >
                                        std::filesystem::last_write_time(cachePath, statEc) ||
                                    statEc) {
                                    needRebake = true;
                                }
                            }
                        }
                    }
                    if (needRebake) {
                        staleMeshes.push_back(path);
                    }
                }
            }
        }
        it.increment(ec);
    }

    auto finishCancelled = [&]() {
        const auto elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        m_ElapsedSeconds.store(elapsed, std::memory_order_release);
        m_Cancelled.store(true, std::memory_order_release);
        m_Completed.store(false, std::memory_order_release);
        m_Active.store(false, std::memory_order_release);
    };

    if (m_CancelRequested.load(std::memory_order_acquire)) {
        finishCancelled();
        return;
    }

    // Stage 2: Pre-plan granular deduplicated animation work items.
    std::vector<ClipWorkItem> clipJobs;
    std::vector<AssetWorkItem> controllerJobs;
    std::vector<AssetWorkItem> montageJobs;
    std::unordered_set<std::string> seenClipKeys;
    std::unordered_set<const Kite::Skeleton*> pinnedSkelPtrs;

    auto pinSkeleton = [&](const std::shared_ptr<const Kite::Skeleton>& skel) {
        if (!skel) return;
        if (pinnedSkelPtrs.insert(skel.get()).second) {
            std::lock_guard<std::mutex> lock(m_PinMutex);
            m_PinnedSkeletons.push_back(skel);
        }
    };

    auto enqueueClip = [&](const std::string& clipRef,
                           const std::string& ownerPath,
                           const std::shared_ptr<const Kite::Skeleton>& rig) {
        if (clipRef.empty() || !rig) return;
        const std::string resolved = Kite::ResolveAnimationReference(clipRef, ownerPath);
        if (resolved.empty()) return;
        const std::string sig = Kite::SkeletonDefinition::ComputeSignature(rig->GetBones());
        const std::string key = NormalizeDedupKey(resolved) + "|" + sig;
        if (seenClipKeys.insert(key).second) {
            ClipWorkItem item;
            item.ResolvedPath = resolved;
            item.DisplayName = Kite::PathToUtf8(Kite::PathFromUtf8(resolved).stem());
            item.Rig = rig;
            clipJobs.push_back(std::move(item));
        }
    };

    for (const auto& ctrlPath : controllers) {
        if (m_CancelRequested.load(std::memory_order_acquire)) {
            finishCancelled();
            return;
        }
        const std::string ctrlPathStr = Kite::PathToUtf8(ctrlPath);
        Kite::AnimatorControllerDefinition def;
        if (!Kite::AnimationAssetCodec::LoadAnimatorController(ctrlPathStr, def, nullptr)) {
            continue;
        }
        auto rig = Kite::LoadAnimationSkeleton(def.SkeletonRef, ctrlPathStr, nullptr);
        if (!rig || !rig->IsValid()) {
            continue;
        }
        pinSkeleton(rig);

        for (const auto& state : def.States) {
            if (state.NodeType == Kite::AnimationNodeType::Clip) {
                enqueueClip(state.MotionAssetRef, ctrlPathStr, rig);
            } else {
                for (const auto& pt : state.BlendPoints) {
                    enqueueClip(pt.ClipRef, ctrlPathStr, rig);
                }
            }
        }
        for (const auto& layer : def.Layers) {
            enqueueClip(layer.ClipRef, ctrlPathStr, rig);
            enqueueClip(layer.ReferencePoseClipRef, ctrlPathStr, rig);
            for (const auto& pt : layer.BlendPoints) {
                enqueueClip(pt.ClipRef, ctrlPathStr, rig);
            }
        }
        for (const auto& action : def.Actions) {
            enqueueClip(action.ClipRef, ctrlPathStr, rig);
        }

        AssetWorkItem job;
        job.Path = ctrlPathStr;
        job.DisplayName = Kite::PathToUtf8(ctrlPath.stem());
        job.Rig = rig;
        controllerJobs.push_back(std::move(job));
    }

    for (const auto& mtgPath : montages) {
        if (m_CancelRequested.load(std::memory_order_acquire)) {
            finishCancelled();
            return;
        }
        const std::string mtgPathStr = Kite::PathToUtf8(mtgPath);
        Kite::AnimationMontageDefinition def;
        if (!Kite::AnimationAssetCodec::LoadAnimationMontage(mtgPathStr, def, nullptr)) {
            continue;
        }
        auto rig = Kite::LoadAnimationSkeleton(def.SkeletonRef, mtgPathStr, nullptr);
        if (!rig || !rig->IsValid()) {
            continue;
        }
        pinSkeleton(rig);
        enqueueClip(def.ClipRef, mtgPathStr, rig);

        AssetWorkItem job;
        job.Path = mtgPathStr;
        job.DisplayName = Kite::PathToUtf8(mtgPath.stem());
        job.Rig = rig;
        montageJobs.push_back(std::move(job));
    }

    const uint32_t totalWork = static_cast<uint32_t>(
        staleMeshes.size() + clipJobs.size() + controllerJobs.size() + montageJobs.size());
    m_TotalCount.store(totalWork, std::memory_order_release);

    if (totalWork == 0u) {
        const auto elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        m_ElapsedSeconds.store(elapsed, std::memory_order_release);
        m_Completed.store(true, std::memory_order_release);
        m_Cancelled.store(false, std::memory_order_release);
        m_Active.store(false, std::memory_order_release);
        return;
    }

    // Stage 3a: Rebuild stale static mesh binary caches (.kitebin).
    if (!staleMeshes.empty()) {
        SetStageAndAsset("Compiling Meshes", {});
        for (const auto& meshPath : staleMeshes) {
            if (m_CancelRequested.load(std::memory_order_acquire)) {
                finishCancelled();
                return;
            }
            SetCurrentAsset(Kite::PathToUtf8(meshPath.stem()));
            Kite::KiteMeshSource source;
            if (Kite::AssetSerializer::LoadFromKiteText(meshPath, source)) {
                const std::filesystem::path cachePath = Kite::AssetSerializer::GetCachePathFor(meshPath);
                if (Kite::AssetSerializer::SaveToKiteBinary(cachePath, source)) {
                    m_CompiledMeshes.fetch_add(1u, std::memory_order_relaxed);
                }
            }
            m_CompletedCount.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    // Stage 3b: Pre-warm animation clips via bounded local worker pool so JobSystem & viewport stay responsive.
    if (!clipJobs.empty()) {
        SetStageAndAsset("Compiling Animations", {});
        const size_t hw = std::max<size_t>(1u, std::thread::hardware_concurrency());
        const size_t workerCount = std::min<size_t>({ clipJobs.size(), std::clamp<size_t>(hw / 2u, 1u, 4u) });
        std::atomic<size_t> nextIdx{ 0u };
        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (size_t w = 0; w < workerCount; ++w) {
            workers.emplace_back([&]() {
                for (;;) {
                    if (m_CancelRequested.load(std::memory_order_acquire)) break;
                    const size_t idx = nextIdx.fetch_add(1u, std::memory_order_relaxed);
                    if (idx >= clipJobs.size()) break;
                    const auto& job = clipJobs[idx];
                    SetCurrentAsset(job.DisplayName);
                    auto clip = Kite::LoadAnimationClipResource(job.ResolvedPath, job.Rig, {}, nullptr);
                    if (clip) {
                        std::lock_guard<std::mutex> lock(m_PinMutex);
                        m_PinnedClips.push_back(std::move(clip));
                        m_CompiledClips.fetch_add(1u, std::memory_order_relaxed);
                    }
                    m_CompletedCount.fetch_add(1u, std::memory_order_relaxed);
                }
            });
        }
        for (auto& t : workers) {
            if (t.joinable()) t.join();
        }
        if (m_CancelRequested.load(std::memory_order_acquire)) {
            finishCancelled();
            return;
        }
    }

    // Stage 3c: Compile animator controller programs (clips are already pinned in RAM cache).
    if (!controllerJobs.empty()) {
        SetStageAndAsset("Compiling Anim Controllers", {});
        for (const auto& job : controllerJobs) {
            if (m_CancelRequested.load(std::memory_order_acquire)) {
                finishCancelled();
                return;
            }
            SetCurrentAsset(job.DisplayName);
            auto prog = Kite::LoadCompiledControllerProgram(job.Path, job.Rig, {}, nullptr);
            if (prog) {
                std::lock_guard<std::mutex> lock(m_PinMutex);
                m_PinnedPrograms.push_back(std::move(prog));
                m_CompiledControllers.fetch_add(1u, std::memory_order_relaxed);
            }
            m_CompletedCount.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    // Stage 3d: Compile animation montages.
    if (!montageJobs.empty()) {
        SetStageAndAsset("Compiling Montages", {});
        for (const auto& job : montageJobs) {
            if (m_CancelRequested.load(std::memory_order_acquire)) {
                finishCancelled();
                return;
            }
            SetCurrentAsset(job.DisplayName);
            auto mtg = Kite::LoadAnimationMontageResource(job.Path, job.Rig, {}, nullptr);
            if (mtg) {
                std::lock_guard<std::mutex> lock(m_PinMutex);
                m_PinnedMontages.push_back(std::move(mtg));
                m_CompiledMontages.fetch_add(1u, std::memory_order_relaxed);
            }
            m_CompletedCount.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    const auto elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
    m_ElapsedSeconds.store(elapsed, std::memory_order_release);
    m_Completed.store(true, std::memory_order_release);
    m_Cancelled.store(false, std::memory_order_release);
    m_Active.store(false, std::memory_order_release);

    KITE_INFO("EditorAssetCompiler: Pre-warmed {0} clips, {1} controllers, {2} montages, {3} meshes in {4:.2f}s",
              m_CompiledClips.load(std::memory_order_relaxed),
              m_CompiledControllers.load(std::memory_order_relaxed),
              m_CompiledMontages.load(std::memory_order_relaxed),
              m_CompiledMeshes.load(std::memory_order_relaxed),
              elapsed);
}
