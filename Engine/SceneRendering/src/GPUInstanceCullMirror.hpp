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

#include <Kite/GPUInstanceData.hpp>
#include <Kite/RenderWorld.hpp>
#include <cmath>
#include <vector>

namespace Kite::Detail {
    inline GPUInstanceCullMeta PackCullMeta(const RenderMeshInstance& mesh) {
        GPUInstanceCullMeta result;
        if (std::isfinite(mesh.MaxDrawDistance) && mesh.MaxDrawDistance > 0.0f)
            result.MaxDrawDistance = mesh.MaxDrawDistance;
        if (std::isfinite(mesh.MinScreenSizePx))
            result.MinScreenSizePx = mesh.MinScreenSizePx;
        result.CullFlags = (mesh.IsHLODProxy ? kGPUCullIsHLODProxy : 0u) |
                           (mesh.DisableHiZInstanceCull ? kGPUCullDisableHiZ : 0u) |
                           (mesh.DisableShadowDistanceCull ? kGPUCullDisableShadowDistance : 0u);
        return result;
    }

    // Each ring slot can lag the mirror by a different number of mutations.
    struct InstanceCullMirror {
        std::vector<GPUInstanceCullMeta> Records;
        std::vector<uint64_t> Changed;
        size_t NonNeutral = 0;

        void Resize(size_t count) {
            for (size_t i = count; i < Records.size(); ++i)
                if (Records[i] != GPUInstanceCullMeta{}) --NonNeutral;
            Records.resize(count);
            Changed.resize(count);
        }

        bool Set(size_t index, const GPUInstanceCullMeta& meta, uint64_t epoch) {
            if (index >= Records.size()) Resize(index + 1u);
            if (Records[index] == meta && Changed[index] != 0) return false;
            if (Records[index] != GPUInstanceCullMeta{}) --NonNeutral;
            if (meta != GPUInstanceCullMeta{}) ++NonNeutral;
            Records[index] = meta;
            Changed[index] = epoch;
            return true;
        }

        template<class Write>
        bool Upload(uint64_t syncedEpoch, Write write) const {
            if (Records.empty()) return true;
            if (!syncedEpoch) return write(0u, Records.data(), Records.size());
            for (size_t i = 0; i < Records.size();) {
                if (Changed[i] <= syncedEpoch) { ++i; continue; }
                const size_t start = i++;
                while (i < Records.size() && Changed[i] > syncedEpoch) ++i;
                if (!write(start, Records.data() + start, i - start)) return false;
            }
            return true;
        }
    };

    // Per-instance custom data CPU mirror (32 B / instance) backing DeviceLocal GPU uploads.
    struct InstanceCustomDataMirror {
        std::vector<GPUInstanceCustomData> Records;
        std::vector<uint64_t> Changed;

        void Resize(size_t count) {
            Records.resize(count);
            Changed.resize(count);
        }

        bool Set(size_t index, const GPUInstanceCustomData& data, uint64_t epoch) {
            if (index >= Records.size()) Resize(index + 1u);
            if (Records[index] == data && Changed[index] != 0) return false;
            Records[index] = data;
            Changed[index] = epoch;
            return true;
        }

        template<class Write>
        bool Upload(uint64_t syncedEpoch, Write write) const {
            if (Records.empty()) return true;
            if (!syncedEpoch) return write(0u, Records.data(), Records.size());
            for (size_t i = 0; i < Records.size();) {
                if (Changed[i] <= syncedEpoch) { ++i; continue; }
                const size_t start = i++;
                while (i < Records.size() && Changed[i] > syncedEpoch) ++i;
                if (!write(start, Records.data() + start, i - start)) return false;
            }
            return true;
        }
    };
}
