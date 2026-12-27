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

add_library(KiteAsset OBJECT
    src/AssetSerializer.cpp
    src/BuiltinMeshSource.cpp
    src/AssetMetadataSerializer.cpp
    src/AssetManager.cpp
    src/AssetDSL.cpp
    src/MaterialGraph.cpp
    src/MaterialGraphSchemaV2.cpp
    src/MaterialUsageFlags.cpp
    src/MaterialGraphTextureObjects.cpp
    src/MaterialCustomHLSL.cpp
    src/MaterialSwitchAndDerivatives.cpp
    src/MaterialInstanceAndCustomUV.cpp
    src/MaterialShadingModelFromExpression.cpp
    src/MaterialPostProcessDomain.cpp
    src/MaterialDecalDomain.cpp
    src/MaterialLightFunctionDomain.cpp
    src/MaterialUIDomain.cpp
    src/MaterialVolumeDomain.cpp
    src/MaterialNodeRegistry.cpp
    src/BuiltinMaterialNodes.cpp
    src/BuiltinMaterialSamplingNodes.cpp
    src/MaterialGraphHLSL.cpp
    src/MaterialGraphResources.cpp
    src/BuiltinMaterialLowerings.cpp
    src/BuiltinMaterialLowerings_Terrain.cpp
    src/MaterialGraphSession.cpp
    src/MaterialGraphStudioTools.cpp
    src/MaterialInstance.cpp
    src/MaterialFunction.cpp
    src/MaterialLayer.cpp
    src/MaterialParameterCollection.cpp
    src/SubsurfaceProfile.cpp
    src/WeatherProfile.cpp
    src/VehicleBlueprint.cpp
    src/AirfoilProfile.cpp
    src/DestructibleMeshAsset.cpp
    src/BuiltinMasterMaterials.cpp
    src/TextureDescriptor.cpp
    src/ImageSource.cpp
    src/TerrainAsset.cpp
    src/FoliageSpeciesAsset.cpp
    src/StaticMeshLODBuilder.cpp
    src/StaticHLODSimplifier.cpp
    src/StaticMeshletBuilder.cpp
    src/StaticClusterDAGBuilder.cpp
    src/StaticClusterDAGBuilder_Foliage.cpp
    src/StaticClusterDAGBuilder_Helpers.cpp
    src/StaticClusterDAGBuilder_Validate.cpp
    src/StaticClusterDAGBuilder_Serialize.cpp
    src/StaticClusterDAGBuilder_Pack.cpp
    src/VirtualGeometryPageBuilder.cpp
    src/StaticRTFallbackProxy.cpp
    ${CMAKE_SOURCE_DIR}/ThirdParty/ufbx/ufbx.c
)
add_library(Kite::Asset ALIAS KiteAsset)

target_include_directories(KiteAsset PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/cgltf>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/ufbx>
)

target_link_libraries(KiteAsset
    PUBLIC
        Kite::Core
    PRIVATE
        KiteMeshOptimizer
)

set_source_files_properties(${CMAKE_SOURCE_DIR}/ThirdParty/ufbx/ufbx.c PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
kite_target_pch(KiteAsset CORE)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteAsset PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
