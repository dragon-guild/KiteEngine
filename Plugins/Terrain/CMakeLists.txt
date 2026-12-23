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

if(COMMAND kite_add_plugin_module)
    kite_add_plugin_module(TerrainRuntime runtime
        Runtime/src/TerrainPluginRuntime.cpp
        Runtime/src/TerrainRuntimeCore.cpp
        Runtime/src/TerrainRuntimeQueries.cpp
        Runtime/src/TerrainRuntimeAuthoringApi.cpp
        Runtime/src/TerrainContainer.cpp
        Runtime/src/TerrainContainerStream.cpp
        Runtime/src/TerrainErosion.cpp
        Runtime/src/TerrainHeightmapIO.cpp
        Runtime/src/TerrainLayerStack.cpp
        Runtime/src/TerrainMeshBuilder.cpp
        Runtime/src/TerrainMaterialAssetSync.cpp
        Runtime/src/TerrainMaterialSync.cpp
        Runtime/src/TerrainQuery.cpp
        Runtime/src/TerrainPhysics.cpp
        Runtime/src/TerrainSplineCarver.cpp
        Runtime/src/TerrainBasinCarver.cpp
        Runtime/src/TerrainJunctionCarver.cpp
        Runtime/src/TerrainStreamPager.cpp
        Runtime/src/TerrainWorldGrid.cpp
        Runtime/src/TerrainHeightfieldAtlas.cpp
        Runtime/src/TerrainDeformCoupling.cpp
        Runtime/src/TerrainHLOD.cpp
        Runtime/src/TerrainNaniteBridge.cpp
    )
    if(TARGET TerrainRuntime)
        target_include_directories(TerrainRuntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
    endif()
    kite_add_plugin_module(TerrainEditor editor
        Editor/src/TerrainPluginEditor.cpp
        Editor/src/TerrainEditorViewport.cpp
        Editor/src/TerrainCreationWizard.cpp
        Editor/src/TerrainMaterialEditorPanel.cpp
        Editor/src/TerrainSplineCarvePanel.cpp
        Editor/src/TerrainBrushes.cpp
        Editor/src/TerrainAutoSplat.cpp
        Editor/src/TerrainLayerPanel.cpp
    )
    if(TARGET TerrainEditor)
        target_include_directories(TerrainEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/Editor/include"
        )
        target_link_libraries(TerrainEditor PRIVATE TerrainRuntime)
    endif()
    return()
endif()
