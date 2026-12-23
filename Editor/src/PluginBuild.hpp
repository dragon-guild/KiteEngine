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
#include <Kite/Plugin.hpp>
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include <memory>
#include <mutex>
namespace Kite {
struct PluginBuildProgress {
    mutable std::mutex Mutex;
    std::string Stage;
    std::filesystem::path Log;
    float Fraction = 0.0f;
    std::function<void(const std::string&)> OnStage;
    std::function<void(float, const std::string&)> OnProgress;
    void Set(std::string stage, std::filesystem::path log = {}, float fraction = -1.0f) {
        std::function<void(const std::string&)> stageCb;
        std::function<void(float, const std::string&)> progCb;
        float outFrac = 0.0f;
        {
            std::lock_guard lock(Mutex);
            Stage = stage;
            if (!log.empty()) Log = std::move(log);
            if (fraction >= 0.0f) Fraction = fraction;
            outFrac = Fraction;
            stageCb = OnStage;
            progCb = OnProgress;
        }
        if (stageCb) stageCb(stage);
        if (progCb) progCb(outFrac, stage);
    }
};
struct PluginBuildRequest {
    std::filesystem::path CMake;
    std::filesystem::path ProjectDirectory;
    std::filesystem::path BuildDirectory; // generated root, never active artifacts
    std::filesystem::path SdkDirectory;
    std::string Generator;
    std::string GeneratorToolset;
    std::filesystem::path GeneratorInstance;
    Plugin::BuildPlan Plan;
    std::shared_ptr<PluginBuildProgress> Progress;
};
struct PluginBuildResult {
    bool Success = false;
    bool UpToDate = false;
    bool Cancelled = false;
    int ExitCode = -1;
    std::filesystem::path LogPath;
    std::filesystem::path GenerationDirectory;
    std::vector<std::filesystem::path> PublishedReceipts;
    std::string Error;
};
bool IsPluginBuildInProgress();
PluginBuildResult BuildPlugins(const PluginBuildRequest& request, const std::atomic_bool& cancel);
}
