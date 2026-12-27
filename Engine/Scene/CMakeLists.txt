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

add_library(KiteScene OBJECT
    src/Scene.cpp
    src/ScriptableEntity.cpp
    src/ScriptableEntity_Subsystems.cpp
    src/RuntimeEntity.cpp
    src/RuntimeComponentCodec.cpp
    src/SceneComponentCodecs.cpp
    src/WorldPartitionCodecs.cpp
    src/ScenePhysicsBridge.cpp
    src/SceneDestructionSystem.cpp
    src/SceneDestructionSystem_Physics.cpp
    src/SceneNavigationBridge.cpp
    src/ScenePluginContractBridge.cpp
    src/WorldQueryRegistry.cpp
    src/WindField.cpp
    src/SceneWeatherState.cpp
    src/SceneWeatherBridge.cpp
    src/SceneReplicationManager.cpp
    src/NetworkPrediction.cpp
    src/NetworkRpcAndSync.cpp
    src/SceneJointBridge.cpp
    src/SceneRagdollBridge.cpp
    src/ScenePhysicsQueries.cpp
    src/WorldPartitionSystem.cpp
    src/WorldPartitionSystem_Planner.cpp
    src/WorldPartitionSystem_Staging.cpp
    src/WorldPartitionSystem_Lifecycle.cpp
    src/WorldPartitionSystem_Host.cpp
    src/WorldPartitionSystem_Persistence.cpp
    src/SceneAudioBridge.cpp
    src/SceneAudioAcoustics.cpp
    src/SceneAudioEvents.cpp
    src/SceneScriptBridge.cpp
    src/SceneCharacterBridge.cpp
    src/SceneAnimationSystem.cpp
    src/SceneAnimationPresentation.cpp
    src/SceneAnimationProceduralIK.cpp
    src/SceneAnimationLocomotion.cpp
    src/SceneAnimationComponentCodecs.cpp
    src/SceneMotionTrajectory.cpp
    src/SceneInteractionMotionMatch.cpp
    src/SceneAnimationMorphs.cpp
    src/SceneUISystem.cpp
    src/CameraDirector.cpp
    src/MeshResourceResolver.cpp
    src/AnimationSceneBinding.cpp
    src/SceneSerializer.cpp
    src/PrefabSerializer.cpp
    src/PrefabComposer.cpp
    src/SceneTransactionHistory.cpp
    src/MaterialComponentCodec.cpp
    src/DynamicMaterialInstance.cpp
    src/ScriptRegistry.cpp
    src/ScriptHotReloadManager.cpp
    src/CharacterVFX.cpp
    src/VFXInstanceRegistry.cpp
    src/VFXSimulationDriver.cpp
    src/VFXTelemetryCollector.cpp
    src/VFXSceneBinding.cpp
    src/SimulationClock.cpp
    src/SimulationInput.cpp
    src/SimulationDriver.cpp
    src/SceneSpatialGrid.cpp
    src/SceneSignificance.cpp
    src/SceneScheduler.cpp
    src/SceneInterpolation.cpp
    src/DecalProjectionHelper.cpp
)
add_library(Kite::Scene ALIAS KiteScene)

target_include_directories(KiteScene PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/entt/src>
)

target_link_libraries(KiteScene
    PUBLIC
        Kite::SceneData
        Kite::Core
        Kite::RHI
        Kite::Renderer
        Kite::MaterialGraphCompiler
        Kite::Animation
        Kite::Physics
        Kite::Navigation
        Kite::Asset
        Kite::Audio
        Kite::Network
        Kite::VFX
        Kite::UI2D
)

if (MSVC)
    target_compile_options(KiteScene PRIVATE /FS /bigobj)
endif()

kite_target_pch(KiteScene SCENE)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteScene PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
