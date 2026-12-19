#pragma once

#include <cstdint>

namespace Kite {

    struct MaterialPreviewScheduleInput {
        bool Dirty = false;
        bool HasValidFrame = false;
        bool SizeChanged = false;
        bool DeviceChanged = false;
        bool OrbitingOrTurntable = false;
        bool MatchSceneActive = false;
        bool MainViewportInteracting = false;
        bool HasDisplacementOutput = false;
        double NowSeconds = 0.0;
        double OrbitMinIntervalSeconds = 0.05; // 20 Hz max while orbiting / MatchScene
    };

    class MaterialPreviewScheduler {
    public:
        bool ShouldRender(const MaterialPreviewScheduleInput& input);
        bool ShouldEnableTessellation(bool userRequested, bool hasDisplacementOutput) const noexcept {
            return userRequested && hasDisplacementOutput;
        }
        void MarkRendered(double nowSeconds) noexcept { m_LastRenderSeconds = nowSeconds; }
        void Reset() noexcept { m_LastRenderSeconds = -1e9; m_DeferredByMainViewportCount = 0; }
        uint64_t DeferredByMainViewportCount() const noexcept { return m_DeferredByMainViewportCount; }
        double LastRenderSeconds() const noexcept { return m_LastRenderSeconds; }

    private:
        double m_LastRenderSeconds = -1e9;
        uint64_t m_DeferredByMainViewportCount = 0;
    };

} // namespace Kite
