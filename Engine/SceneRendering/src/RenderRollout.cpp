#include <Kite/RenderRollout.hpp>
#include <string_view>

namespace Kite {
    bool ParseRenderFeatureArguments(int argc, char* const* argv, RenderFeatureRequests& output, std::string& error) {
        auto candidate = output;
        if (argc < 0 || (argc && !argv)) { error = "Invalid render argument array"; return false; }
        auto toggle = [](std::string_view value, bool& target) {
            if (value != "on" && value != "off") return false;
            target = value == "on"; return true;
        };
        for (int i = 1; i < argc; ++i) {
            if (!argv[i]) { error = "Null render argument"; return false; }
            const std::string_view arg(argv[i]);
            if (arg == "--strict-render-features") { candidate.AllowFallback = false; continue; }
            if (arg == "--sync-render") { candidate.Worker = false; continue; }
            bool valid = true;
            if (arg.starts_with("--render-thread=")) {
                const auto value = arg.substr(std::string_view("--render-thread=").size());
                valid = value == "sync" || value == "worker";
                if (valid) candidate.Worker = value == "worker";
            } else if (arg.starts_with("--render-worker=")) {
                valid = toggle(arg.substr(std::string_view("--render-worker=").size()), candidate.Worker);
            } else if (arg.starts_with("--render-parallel-recording=")) {
                valid = toggle(arg.substr(std::string_view("--render-parallel-recording=").size()), candidate.ParallelRecording);
            } else if (arg.starts_with("--render-transient-aliasing=")) {
                valid = toggle(arg.substr(std::string_view("--render-transient-aliasing=").size()), candidate.TransientAliasing);
            } else if (arg.starts_with("--render-")) valid = false;
            if (!valid) { error = "Invalid or unknown render feature argument: " + std::string(arg); return false; }
        }
        output = candidate; error.clear(); return true;
    }
    RenderProductRollout EvaluateRenderProductRollout(const RenderFeatureRequests& requests) {
        RenderProductRollout result; result.Requested = requests;
        result.Worker = requests.Worker;
        result.TransientAliasing = requests.TransientAliasing;
        result.ParallelRecording = false;
        if (requests.ParallelRecording) result.Reasons.push_back("Product native parallel recording is deferred: awaiting Wave 3 CommandRecordMs evaluation.");
        result.CanStart = result.Reasons.empty() || requests.AllowFallback;
        result.FellBack = !result.Reasons.empty() && requests.AllowFallback;
        result.Summary = "RENDER_PRODUCT_POLICY";
        result.Summary += result.Worker ? " mode=pipelined worker=on" : " mode=synchronous worker=off";
        result.Summary += " parallel_recording=off";
        result.Summary += result.TransientAliasing ? " transient_aliasing=on" : " transient_aliasing=off";
        result.Summary += result.CanStart ? result.FellBack ? " fallback=explicit" : " fallback=none" : " startup=rejected";
        return result;
    }
}
