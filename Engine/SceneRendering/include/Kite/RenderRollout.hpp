#pragma once
#include <Kite/Export.hpp>
#include <string>
#include <vector>

namespace Kite {
    struct RenderFeatureRequests {
        bool Worker = true, ParallelRecording = false, TransientAliasing = true;
        bool AllowFallback = true;
        bool operator==(const RenderFeatureRequests&) const = default;
    };
    struct RenderProductRollout {
        RenderFeatureRequests Requested;
        bool CanStart = true, FellBack = false;
        bool Worker = true, ParallelRecording = false, TransientAliasing = true;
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
