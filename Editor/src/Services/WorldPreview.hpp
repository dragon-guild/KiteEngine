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
#include <Kite/WorldPartitionBuilder.hpp>
#include <Kite/WorldStream.hpp>
#include <future>
#include <Kite/Scene.hpp>
#include <atomic>
#include <filesystem>

namespace Kite::Editor {
    struct WorldPreview {
        struct Build {
            WorldBuild Product;
            SHA256Digest Source;
            bool Success = false;
            std::atomic<bool> Cancelled{false};
            double Millis = 0;
            uint64_t Hits = 0;
            std::string Error;
        };
        std::shared_ptr<Build> Active, Pending;
        std::future<void> Job;
        bool Complete() const {
            return Job.valid() && Job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        }
        std::shared_ptr<Scene> Live;
        std::map<WorldCellKey,uint64_t> Pinned;
        uint64_t Serial = 0;
        double PumpMs = 0;
        bool Streaming = false;
        glm::dvec3 Position{0};
        std::string Message;
        ~WorldPreview();
        bool Start(std::string source, const std::filesystem::path& cacheRoot, bool rebuild);
        bool Finish(std::string_view current, const std::filesystem::path& output);
        void Cancel() { if (Pending) Pending->Cancelled = true; }
        WorldStream* Stream() { return Live ? WorldStream::Get(*Live) : nullptr; }
        bool Pin(WorldCellKey key, bool enabled);
        void LoadAll();
        void Pump();
    };
    int VerifyWorldPartition(const std::filesystem::path& output);
}
