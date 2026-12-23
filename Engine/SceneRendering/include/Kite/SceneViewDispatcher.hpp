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

#include <Kite/PerspectiveCamera.hpp>
#include <Kite/SceneRenderSettings.hpp>
#include <Kite/RenderWorld.hpp>
#include <Kite/ViewRequest.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Kite {

    class Scene;
    class PhysicsScene;

    namespace RHI {
        class RHITexture;
        class RHIViewTargets;
    }

    struct ViewDispatchParams {
        uint32_t Width = 1280;
        uint32_t Height = 720;
        SceneRenderSettings BaseSettings;
        PhysicsScene* Physics = nullptr;
        RHI::RHITexture* MainColorTarget = nullptr;
        RHI::RHITexture* MainDepthTarget = nullptr;
        std::shared_ptr<RHI::RHIViewTargets> MainViewTargets;
        bool IsGameplayView = true;
        bool TransformsCurrent = true;
        float DeltaTime = 1.0f / 60.0f;
        const PerspectiveCamera* MainCameraOverride = nullptr;
        bool ForceMainCameraCut = false;
        const std::vector<RenderDebugLine>* MainExtraDebugLines = nullptr;
        bool RenderTargetTexturesOnlyWhenActive = false;
        uint64_t ProfilerFrameIndex = 0;
        std::optional<float> SceneTimeOverride;
        std::optional<float> PrevSceneTimeOverride;
    };

    /**
     * Consumes pure-simulation CameraDirector descriptors from Engine/Scene,
     * acquires GPU/offscreen render targets from RuntimeRenderTargetRegistry,
     * and dispatches ordered views through RenderService::RenderView().
     */
    class SceneViewDispatcher {
    public:
        KITE_API static RenderResult SubmitViews(Scene& scene, const ViewDispatchParams& params);
    };

} // namespace Kite
