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
    kite_add_plugin_module(AIRuntime runtime
        Runtime/src/AIPluginRuntime.cpp
        Runtime/src/BehaviorTreeAsset.cpp
        Runtime/src/BehaviorTreeVM.cpp
        Runtime/src/AIPatrolNavigation.cpp
        Runtime/src/AIPerceptionSystem.cpp
        Runtime/src/AIEnvironmentQuery.cpp
        Runtime/src/AIRuntimeExports.cpp
    )
    if(TARGET AIRuntime)
        target_include_directories(AIRuntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
        target_compile_definitions(AIRuntime PRIVATE KITE_AI_HAS_PERCEPTION=1 KITE_AI_HAS_EQS=1)
    endif()
    kite_add_plugin_module(AIEditor editor
        Editor/src/AIPluginEditor.cpp
        Editor/src/AIDebugPanel.cpp
        Editor/src/AIDebugOverlay.cpp
    )
    if(TARGET AIEditor)
        target_include_directories(AIEditor PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Runtime/include")
        target_link_libraries(AIEditor PRIVATE AIRuntime)
    endif()
    return()
endif()
