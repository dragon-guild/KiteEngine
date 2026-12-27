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

add_library(KiteCookerLib STATIC
    src/AnimationClipCooker.cpp
    src/AnimationImporter.cpp
    src/AssetImportCommon.cpp
    src/AssetImporter.cpp
    src/AssetLinter.cpp
    src/AssetLinter_Animation.cpp
    src/AssetLinter_MotionMatching.cpp
    src/AssetLinter_Atmosphere.cpp
    src/AssetLinter_OpenWorld.cpp
    src/AssetLinter_Material.cpp
    src/AssetLinter_MaterialGraph.cpp
    src/AssetLinter_Nanite.cpp
    src/AssetLinter_RayTracing.cpp
    src/AICooker.cpp
    src/AssetLinter_AI.cpp
    src/AudioCooker.cpp
    src/AssetLinter_Audio.cpp
    src/WeatherCooker.cpp
    src/AssetLinter_Weather.cpp
    src/AssetLinter_Network.cpp
    src/AssetLinter_Plugin.cpp
    src/VehicleCooker.cpp
    src/AssetLinter_Vehicle.cpp
    src/AssetLinter_Destruction.cpp
    src/AssetLinter_Terrain.cpp
    src/AssetLinter_Water.cpp
    src/AssetLinter_VFX.cpp
    src/CookGraphBuilder.cpp
    src/DerivedCacheStore.cpp
    src/DestructionCooker.cpp
    src/FoliageCooker.cpp
    src/FoliageImporter.cpp
    src/FoliageImpostorBaker.cpp
    src/FractureGenerator.cpp
    src/GeometryCooker.cpp
    src/HeightFromNormalSolver.cpp
    src/MaterialImporter.cpp
    src/MediaImporter.cpp
    src/ModelImporter.cpp
    src/MontageCooker.cpp
    src/NavigationCooker.cpp
    src/NavigationGeometryAdapter.cpp
    src/PhysicsShapeCooker.cpp
    src/PoseSearchCooker.cpp
    src/RigGraphCooker.cpp
    src/ProjectCooker.cpp
    src/WorldPartitionBuilder.cpp
    src/WorldProxyBuilder.cpp
    src/StaticMeshHLODBaker.cpp
    src/ShaderPrewarmer.cpp
    src/ShaderPrewarmer_OpenWorld.cpp
    src/ShaderPrewarmer_Material.cpp
    src/ShaderPrewarmer_MaterialDomains.cpp
    src/ShaderPrewarmer_RayTracing.cpp
    src/ShaderPrewarmer_Terrain.cpp
    src/ShaderPrewarmer_VFX.cpp
    src/ShaderPrewarmer_Water.cpp
    src/SplineCooker.cpp
    src/TerrainCooker.cpp
    src/TerrainCooker_Nanite.cpp
    src/TerrainImporter.cpp
    src/TextureCooker.cpp
    src/VectorFieldCooker.cpp
    src/VolumeImporter.cpp
    src/WaterCooker.cpp
)
add_library(Kite::Cooker ALIAS KiteCookerLib)

target_include_directories(KiteCookerLib PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(KiteCookerLib
    PUBLIC
        Kite::Engine
    PRIVATE
        KiteBCnEncode
)

if(MSVC)
    target_compile_options(KiteCookerLib PRIVATE /FS)
endif()

kite_target_pch(KiteCookerLib CORE)
