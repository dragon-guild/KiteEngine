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

add_library(KiteAnimation OBJECT
    src/Skeleton.cpp
    src/AnimationClip.cpp
    src/AnimationPose.cpp
    src/AnimationPoseSIMD.cpp
    src/AnimationPoseSIMD_AVX2.cpp
    src/QuantizedAnimationClip.cpp
    src/BlendSpace1D.cpp
    src/BlendSpace2D.cpp
    src/SyncGroupRuntime.cpp
    src/DistanceMatching.cpp
    src/ControllerHierarchyFlattener.cpp
    src/ControllerCompiler.cpp
    src/ActionLayerRuntime.cpp
    src/PoseInertializer.cpp
    src/PoseVMExecutor.cpp
    src/PoseVMExecutor_MotionMatchOps.cpp
    src/AnimationStateMachine.cpp
    src/Animator.cpp
    src/AnimationIK.cpp
    src/AnimationIK_Procedural.cpp
    src/LocomotionWarping.cpp
    src/OffsetRootBone.cpp
    src/MotionWarping.cpp
    src/SpringBoneSolver.cpp
    src/SkeletalMesh.cpp
    src/SkeletalMeshLODBuilder.cpp
    src/SkeletalMeshImporter.cpp
    src/GltfSkeletalImporter.cpp
    src/FbxSkeletalImporter.cpp
    src/FbxCurveBaker.cpp
    src/AnimationDefinition.cpp
    src/AnimationAssetCodec.cpp
    src/AnimationMontage.cpp
    src/AnimationControllerCompiler.cpp
    src/AnimationResources.cpp
    src/SkeletalClusterBuilder.cpp
    src/SkeletalMorphTargets.cpp
    src/SkeletalGeometryCodec.cpp
    src/AnimationRetargeter.cpp
    src/RuntimeRetargetTable.cpp
    src/PoseSearchSchema.cpp
    src/PoseSearchNormalizationSet.cpp
    src/PoseHistory.cpp
    src/MirrorDataTable.cpp
    src/ChooserTable.cpp
    src/ChooserAssetCodec.cpp
    src/MotionMatchBlendStack.cpp
    src/MotionMatchDebugRecorder.cpp
    src/MotionMatchReplication.cpp
    src/PoseSearchDatabase.cpp
    src/PoseSearchSIMD.cpp
    src/PoseSearchSIMD_AVX2.cpp
    src/PoseSearchBlendSpace.cpp
    src/PoseSearchPCAPQ.cpp
    src/PoseSearchInteraction.cpp
    src/PoseSearchAssetCodec.cpp
    src/RigGraphCompiler.cpp
    src/RigGraphAssetCodec.cpp
    src/RigGraphVM.cpp
    src/RigGraphVM_Controls.cpp
    src/RigGraphVM_Solvers.cpp
    src/RigGraphSequence.cpp
    src/RigGraphEditorDocument.cpp
    src/RetargetEditorDocument.cpp
    src/AnimationEditorDocument.cpp
    src/AnimatorEditorDocument.cpp
)
add_library(Kite::Animation ALIAS KiteAnimation)

target_include_directories(KiteAnimation PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/ThirdParty/glm>
)

target_include_directories(KiteAnimation PRIVATE
    ${CMAKE_SOURCE_DIR}/ThirdParty/cgltf
    ${CMAKE_SOURCE_DIR}/ThirdParty/ufbx
)

target_link_libraries(KiteAnimation
    PUBLIC
        Kite::Core
        Kite::Asset
    PRIVATE
        KiteMeshOptimizer
)

kite_target_pch(KiteAnimation CORE)

if(MSVC)
    set_source_files_properties(src/AnimationPoseSIMD_AVX2.cpp src/PoseSearchSIMD_AVX2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i.86")
    set_source_files_properties(src/AnimationPoseSIMD_AVX2.cpp src/PoseSearchSIMD_AVX2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
endif()

if(KITE_BUILD_SHARED_ENGINE)
    target_compile_definitions(KiteAnimation PRIVATE KITE_BUILDING_ENGINE_DLL)
endif()
