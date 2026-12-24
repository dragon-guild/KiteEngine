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
    kite_add_plugin_module(SplineRuntime runtime
        Runtime/src/SplineRuntimeCore.cpp
        Runtime/src/SplineRuntimeBusAndQueries.cpp
        Runtime/src/SplineRuntimeJunctionAndWater.cpp
        Runtime/src/SplineRuntimeScatter.cpp
        Runtime/src/SplineRuntimeExtrudeAndDeformer.cpp
        Runtime/src/SplineRuntimeExports.cpp
        Runtime/src/SplineRuntimeExportsV2.cpp
        Runtime/src/SplineCurve.cpp
        Runtime/src/SplineExtruder.cpp
        Runtime/src/SplineMeshDeformer.cpp
        Runtime/src/SplineScatter.cpp
        Runtime/src/SplineFollower.cpp
        Runtime/src/SplineJunction.cpp
        Runtime/src/SplineWaterRibbon.cpp
    )
    if(TARGET SplineRuntime)
        target_include_directories(SplineRuntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
    endif()
    kite_add_plugin_module(SplineEditor editor
        Editor/src/SplinePluginEditor.cpp
        Editor/src/SplineEditorViewportTool.cpp
        Editor/src/SplineEditorSnapAndHandles.cpp
        Editor/src/SplineEditorJunctionTool.cpp
        Editor/src/SplineEditorInspectors.cpp
    )
    if(TARGET SplineEditor)
        target_include_directories(SplineEditor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
        target_link_libraries(SplineEditor PRIVATE SplineRuntime)
    endif()
    return()
endif()
