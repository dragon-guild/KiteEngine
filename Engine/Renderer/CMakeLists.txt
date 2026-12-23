# Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

add_library(KiteRenderer OBJECT
    src/MaterialSurfaceShader.cpp
    src/PerspectiveCamera.cpp
    src/PerspectiveCameraController.cpp
    src/CascadedShadowMap.cpp
    src/LocalShadowMap.cpp
    src/EnvironmentBake.cpp
    src/ImageTextureCache.cpp
    src/Material.cpp
    src/Material_Persistence.cpp
    src/ShaderPropertyReflection.cpp
    src/ShaderPropertyPersistence.cpp
    src/MaterialBindingPlan.cpp
    src/CustomShaderInterface.cpp
    src/ShaderDragDropDecoder.cpp
    src/RHIECSStreamer.cpp
    src/MaterialCache.cpp
    src/RenderCapabilities.cpp
    src/RenderContracts.cpp
    src/RenderContracts_Reflections.cpp
    src/RenderContracts_PlanarReflection.cpp
    src/RenderContracts_FroxelAndGI.cpp
    src/CanvasMaterial.cpp
    src/CanvasRenderer.cpp
    src/CanvasRenderer_Materials.cpp
    src/CanvasRenderPacket.cpp
    src/RenderGraph.cpp
    src/RenderGraphCompile.cpp
    src/RenderGraphExecute.cpp
    src/RenderTransientGraph.cpp
    src/RenderTransientFrame.cpp
    src/RenderTransientFrameExecution.cpp
    src/RenderPass.cpp
    src/LightingService.cpp
    src/IESProfile.cpp
    src/ColorGradingLUT.cpp
    src/ReflectionService.cpp
    src/GIService.cpp
    src/ResolvedSurface.cpp
    src/ShaderSurface.cpp
    src/TemporalService.cpp
    src/PostProcessService.cpp
    src/RenderDiagnostics.cpp
    src/RenderBackendPolicy.cpp
    src/GeometryVisibilityPolicy.cpp
    src/GeometryVisibilityPolicy_Audit.cpp
    src/RenderQualityPreset.cpp
    src/LODSelection.cpp
    src/ViewContext.cpp
    src/RuntimeRenderTargetRegistry.cpp
)
add_library(Kite::Renderer ALIAS KiteRenderer)

target_include_directories(KiteRenderer PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/stb>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/entt/src>
)

target_link_libraries(KiteRenderer
    PUBLIC
        Kite::Core
        Kite::Platform
        Kite::RHI
)

kite_target_pch(KiteRenderer CORE)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteRenderer PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
