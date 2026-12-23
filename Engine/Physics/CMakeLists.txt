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

add_library(KitePhysics OBJECT
    src/PhysicsEngine.cpp
    src/PhysicsMaterial.cpp
    src/KiteJoltMaterial.cpp
    src/PhysicsShapeSerializer.cpp
    src/PhysicsSceneCore.cpp
    src/PhysicsShapes.cpp
    src/PhysicsBodyState.cpp
    src/PhysicsStaticWorldShapes.cpp
    src/PhysicsConstraints.cpp
    src/PhysicsQueries.cpp
    src/PhysicsDebugDraw.cpp
    src/PhysicsRagdoll.cpp
    src/JobSystemEnkiTS.cpp
    src/CharacterController.cpp
)
add_library(Kite::Physics ALIAS KitePhysics)

target_include_directories(KitePhysics PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(KitePhysics
    PUBLIC
        Kite::Core
        Jolt
)

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KitePhysics PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
