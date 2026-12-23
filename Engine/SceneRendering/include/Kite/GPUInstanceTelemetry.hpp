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

#include <cstdint>

namespace Kite {
    // Mirrors g_QueueCounts[16..31]. Counts are per DAG input (including submesh splits).
    struct GPUInstanceCounters {
        uint32_t GPUInstancesTested = 0;
        uint32_t CulledDistance = 0;
        uint32_t CulledMinScreenSize = 0;
        uint32_t CulledFrustum = 0;
        uint32_t Visible = 0;
        uint32_t AdmittedRoots = 0;
        uint32_t DeferredAttempts = 0;
        uint32_t Recovered = 0;
        uint32_t CulledHiZ = 0;
        uint32_t RetestOverflow = 0;
        uint32_t Compacted = 0;
        uint32_t SeedGroups = 0;
        uint32_t CulledFoliage = 0;
        uint32_t SeedThreads = 0;
        uint32_t QueueOverflow = 0;
        uint32_t DrawOverflow = 0;

        bool Reconciles() const {
            return GPUInstancesTested == Visible + CulledDistance + CulledMinScreenSize +
                CulledFrustum + CulledHiZ + CulledFoliage &&
                DeferredAttempts == RetestOverflow + Recovered + CulledHiZ;
        }
    };
    static_assert(sizeof(GPUInstanceCounters) == 64);

    struct GPUInstanceTelemetry {
        uint64_t ViewKey = 0, Frame = 0, Generation = 0;
        uint32_t Requested = 0, CapacityFallback = 0;
        GPUInstanceCounters Counters{};
        bool Valid = false;
    };
}
