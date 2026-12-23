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

#include "VisibilityBufferScenePassInternal.hpp"

namespace Kite::Passes {

    bool VisibilityBufferScenePass::EnsureSceneCapacities(uint32_t instanceEstimate, uint32_t clusterBudget) {
        const uint32_t reqInstances = std::clamp(instanceEstimate, 8192u, kClusterDAGMaxInstances);
        const uint32_t reqClusters = std::clamp(clusterBudget, 32768u, kVisBufferMaxDrawRecords);

        if (!m_DAGSelector.EnsureCapacity(reqInstances, reqClusters)) {
            return false;
        }
        const uint32_t activeClusterCap = m_DAGSelector.GetMaxOutputClusters();
        if (!m_Pass.EnsureDrawRecordCapacity(activeClusterCap)) {
            return false;
        }
        for (auto& c : m_Cullers) {
            if (c.IsValid() && !c.EnsureCapacity(activeClusterCap, activeClusterCap)) {
                return false;
            }
        }
        for (auto& w : m_WPOCullers) {
            if (w.IsValid() && !w.EnsureCapacity(activeClusterCap, activeClusterCap)) {
                return false;
            }
        }
        for (auto& d : m_DeformedCullers) {
            if (d.IsValid() && !d.EnsureCapacity(activeClusterCap, activeClusterCap)) {
                return false;
            }
        }
        return true;
    }

} // namespace Kite::Passes
