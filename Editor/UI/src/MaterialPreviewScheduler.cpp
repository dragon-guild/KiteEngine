#include <Kite/MaterialPreviewScheduler.hpp>

namespace Kite {

    bool MaterialPreviewScheduler::ShouldRender(const MaterialPreviewScheduleInput& input) {
        // Always allow initial render or explicit resize/device recreation when main viewport is idle.
        const bool mustRender = !input.HasValidFrame || input.SizeChanged || input.DeviceChanged;
        if (input.MainViewportInteracting && !mustRender) {
            ++m_DeferredByMainViewportCount;
            return false;
        }
        if (mustRender || input.Dirty) {
            return true;
        }
        if (input.OrbitingOrTurntable || input.MatchSceneActive) {
            return (input.NowSeconds - m_LastRenderSeconds) >= input.OrbitMinIntervalSeconds;
        }
        return false;
    }

} // namespace Kite
