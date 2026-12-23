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
#include <string>
#include <vector>

namespace Kite {
    struct RenderFeatureRequests {
        bool Worker = true, TransientAliasing = true;
        bool AllowFallback = true;
        bool operator==(const RenderFeatureRequests&) const = default;
    };
    struct RenderProductRollout {
        RenderFeatureRequests Requested;
        bool CanStart = true, FellBack = false;
        bool Worker = true, TransientAliasing = true;
        std::vector<std::string> Reasons;
        std::string Summary;
    };
    // Transactional parsing; unrelated product arguments are ignored, unknown
    // --render-* requests fail. Strict mode wins regardless of argument order.
    KITE_API bool ParseRenderFeatureArguments(int argc, char* const* argv, RenderFeatureRequests& output, std::string& error);
    // Product readiness reflects live M37B RenderWorker ownership and M54
    // non-history transient aliasing defaults while preserving --sync-render
    // and --render-transient-aliasing=off opt-outs.
    KITE_API RenderProductRollout EvaluateRenderProductRollout(const RenderFeatureRequests& requests);
}
