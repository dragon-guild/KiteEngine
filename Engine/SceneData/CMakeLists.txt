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

add_library(KiteSceneData OBJECT
    src/SceneData.cpp
    src/SceneExtension.cpp
    src/ExtensionDocument.cpp
    src/PropertyReflection.cpp
    src/ReflectedComponentCodec.cpp
    src/ComponentCodec.cpp
    src/SceneComponentCodec.cpp
    src/Entity.cpp
    src/SceneCommandBuffer.cpp
    src/SceneDataDocument.cpp
    src/WorldPartitionDocument.cpp
    src/WorldRecords.cpp
    src/WorldManifest.cpp
)
add_library(Kite::SceneData ALIAS KiteSceneData)
target_include_directories(KiteSceneData PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/entt/src>
)
target_link_libraries(KiteSceneData PUBLIC Kite::Core)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteSceneData PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
