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

# ==============================================================================
# KiteEngine Clean-Slate Test Suite (M24+ Public Kite::Engine Boundary)
# ==============================================================================
find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_test(NAME M52MeasurementContracts COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/test_m52.py")
set_tests_properties(M52MeasurementContracts PROPERTIES LABELS "m52;cpu" TIMEOUT 30)

add_test(NAME M53Contracts COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/test_m53.py")
set_tests_properties(M53Contracts PROPERTIES LABELS "m53;cpu" TIMEOUT 30)

add_test(
    NAME ArchitectureBoundaryChecks
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/check_architecture.py" --root "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(ArchitectureBoundaryChecks PROPERTIES LABELS "architecture;cpu" TIMEOUT 60)

if(KITE_BUILD_SHARED_ENGINE)
    add_library(KiteTestScriptsValid SHARED
        src/Test_EngineHostBoundary_ValidScriptDll.cpp
    )
    target_compile_definitions(KiteTestScriptsValid PRIVATE
        KITE_SCRIPTS_DLL
        KITE_SCRIPT_BUILD_DLL
    )
    target_link_libraries(KiteTestScriptsValid PRIVATE
        Kite::Engine
    )
    if(MSVC)
        target_compile_options(KiteTestScriptsValid PRIVATE /FS)
    endif()

    add_library(KiteTestScriptsBadBuildId SHARED
        src/Test_EngineHostBoundary_BadBuildIdDll.cpp
    )
    target_compile_definitions(KiteTestScriptsBadBuildId PRIVATE
        KITE_SCRIPTS_DLL
        KITE_SCRIPT_BUILD_DLL
    )
    target_link_libraries(KiteTestScriptsBadBuildId PRIVATE
        Kite::Engine
    )
    if(MSVC)
        target_compile_options(KiteTestScriptsBadBuildId PRIVATE /FS)
    endif()

    add_executable(KiteEngineHostBoundaryTests
        src/Test_EngineHostBoundary.cpp
    )
    target_link_libraries(KiteEngineHostBoundaryTests PRIVATE
        Kite::Engine
    )
    target_compile_definitions(KiteEngineHostBoundaryTests PRIVATE
        KITE_TEST_VALID_SCRIPTS_DLL="$<TARGET_FILE:KiteTestScriptsValid>"
        KITE_TEST_BAD_BUILD_ID_SCRIPTS_DLL="$<TARGET_FILE:KiteTestScriptsBadBuildId>"
    )
    add_dependencies(KiteEngineHostBoundaryTests
        KiteTestScriptsValid
        KiteTestScriptsBadBuildId
    )
    kite_stage_runtime_dlls(KiteEngineHostBoundaryTests)
    if(MSVC)
        target_compile_options(KiteEngineHostBoundaryTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteEngineHostBoundaryTests
        COMMAND KiteEngineHostBoundaryTests
    )
    set_tests_properties(KiteEngineHostBoundaryTests PROPERTIES LABELS "boundary;cpu" TIMEOUT 120)
endif()

add_executable(KiteShaderCacheAndParallelTests
    src/Test_ShaderCacheAndParallel.cpp
)
target_link_libraries(KiteShaderCacheAndParallelTests PRIVATE
    Kite::Engine
)
kite_stage_runtime_dlls(KiteShaderCacheAndParallelTests WITH_DXC)
if(MSVC)
    target_compile_options(KiteShaderCacheAndParallelTests PRIVATE /FS)
endif()

add_test(
    NAME KiteShaderCacheAndParallelTests
    COMMAND KiteShaderCacheAndParallelTests
)
set_tests_properties(KiteShaderCacheAndParallelTests PROPERTIES LABELS "rhi;cpu" TIMEOUT 120)

add_executable(KiteRenderDiagnosticsTests
    src/Test_RenderDiagnostics.cpp
    src/Test_ProfilerPanelHeaderGuard.cpp
)
target_include_directories(KiteRenderDiagnosticsTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Editor/UI/include
)
target_link_libraries(KiteRenderDiagnosticsTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteRenderDiagnosticsTests)
endif()
if(MSVC)
    target_compile_options(KiteRenderDiagnosticsTests PRIVATE /FS)
endif()

add_test(
    NAME KiteRenderDiagnosticsTests
    COMMAND KiteRenderDiagnosticsTests
)
set_tests_properties(KiteRenderDiagnosticsTests PROPERTIES LABELS "diagnostics;cpu" TIMEOUT 120)

add_executable(KiteProfilerCoreTests
    src/Test_ProfilerCore.cpp
    src/Test_ProfilerDisabledTU.cpp
)
set_source_files_properties(src/Test_ProfilerDisabledTU.cpp PROPERTIES
    COMPILE_DEFINITIONS "KITE_ENABLE_PROFILER=0"
)
target_link_libraries(KiteProfilerCoreTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteProfilerCoreTests)
endif()
if(MSVC)
    target_compile_options(KiteProfilerCoreTests PRIVATE /FS)
endif()

add_test(
    NAME KiteProfilerCoreTests
    COMMAND KiteProfilerCoreTests
)
set_tests_properties(KiteProfilerCoreTests PROPERTIES LABELS "profiler;cpu" TIMEOUT 120)

add_executable(KiteReflectionAndSerializationTests
    src/Test_PropertyReflection.cpp
)
target_link_libraries(KiteReflectionAndSerializationTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteReflectionAndSerializationTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteReflectionAndSerializationTests)
endif()
if(MSVC)
    target_compile_options(KiteReflectionAndSerializationTests PRIVATE /FS)
endif()

add_test(
    NAME ReflectionAndSerializationTests
    COMMAND KiteReflectionAndSerializationTests
)
set_tests_properties(ReflectionAndSerializationTests PROPERTIES LABELS "reflection;serialization;cpu" TIMEOUT 120)

add_executable(KitePluginBatchTests
    src/Test_PluginBatchPerformance.cpp
)
target_link_libraries(KitePluginBatchTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KitePluginBatchTests)
    add_custom_command(TARGET KitePluginBatchTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KitePluginBatchTests>"
        VERBATIM
    )
endif()
if(MSVC)
    target_compile_options(KitePluginBatchTests PRIVATE /FS)
endif()

add_test(
    NAME PluginBatchPerformanceTests
    COMMAND KitePluginBatchTests
)
set_tests_properties(PluginBatchPerformanceTests PROPERTIES LABELS "plugins;performance;cpu" TIMEOUT 180)

add_executable(KiteM26ContractAndPolicyTests
    src/Test_M26ContractAndPolicy.cpp
)
target_link_libraries(KiteM26ContractAndPolicyTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26ContractAndPolicyTests)
endif()
if(MSVC)
    target_compile_options(KiteM26ContractAndPolicyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26ContractAndPolicyTests
    COMMAND KiteM26ContractAndPolicyTests
)
set_tests_properties(KiteM26ContractAndPolicyTests PROPERTIES LABELS "m26;nanite;gpu" TIMEOUT 300)

add_executable(KiteM26Int64AtomicProbesTests
    src/Test_M26Int64AtomicProbes.cpp
)
target_link_libraries(KiteM26Int64AtomicProbesTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM26Int64AtomicProbesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26Int64AtomicProbesTests)
endif()
if(MSVC)
    target_compile_options(KiteM26Int64AtomicProbesTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26Int64AtomicProbesTests
    COMMAND KiteM26Int64AtomicProbesTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26Int64AtomicProbesTests PROPERTIES LABELS "m26;nanite;gpu;validation" TIMEOUT 180)

add_executable(KiteM26MeshShaderAndVisIDTests
    src/Test_M26MeshShaderAndVisID.cpp
)
target_link_libraries(KiteM26MeshShaderAndVisIDTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM26MeshShaderAndVisIDTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26MeshShaderAndVisIDTests)
endif()
if(MSVC)
    target_compile_options(KiteM26MeshShaderAndVisIDTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26MeshShaderAndVisIDTests
    COMMAND KiteM26MeshShaderAndVisIDTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26MeshShaderAndVisIDTests PROPERTIES LABELS "m26;nanite;gpu;validation" TIMEOUT 180)

add_executable(KiteM26ResolveAndMaterialsTests
    src/Test_M26ResolveAndMaterials.cpp
)
target_link_libraries(KiteM26ResolveAndMaterialsTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM26ResolveAndMaterialsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26ResolveAndMaterialsTests)
endif()
if(MSVC)
    target_compile_options(KiteM26ResolveAndMaterialsTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26ResolveAndMaterialsTests
    COMMAND KiteM26ResolveAndMaterialsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26ResolveAndMaterialsTests PROPERTIES LABELS "m26;nanite;gpu;validation" TIMEOUT 600)

add_executable(KiteM26ClusterCookerTests
    src/Test_M26ClusterCooker.cpp
)
target_link_libraries(KiteM26ClusterCookerTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM26ClusterCookerTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26ClusterCookerTests)
endif()
if(MSVC)
    target_compile_options(KiteM26ClusterCookerTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26ClusterCookerTests
    COMMAND KiteM26ClusterCookerTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26ClusterCookerTests PROPERTIES LABELS "m26;nanite;cooker;cpu" TIMEOUT 180)

add_executable(KiteM26RasterAndCullTests
    src/Test_M26RasterAndCull.cpp
)
target_link_libraries(KiteM26RasterAndCullTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM26RasterAndCullTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26RasterAndCullTests)
endif()
if(MSVC)
    target_compile_options(KiteM26RasterAndCullTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26RasterAndCullTests
    COMMAND KiteM26RasterAndCullTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26RasterAndCullTests PROPERTIES LABELS "m26;nanite;gpu;validation" TIMEOUT 240)

add_executable(KiteM26StreamingTests
    src/Test_M26Streaming.cpp
)
target_link_libraries(KiteM26StreamingTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM26StreamingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26StreamingTests)
endif()
if(MSVC)
    target_compile_options(KiteM26StreamingTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26StreamingTests
    COMMAND KiteM26StreamingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26StreamingTests PROPERTIES LABELS "m26;nanite;streaming;gpu;validation" TIMEOUT 240)

add_executable(KiteM26DiagnosticsAndLintTests
    src/Test_M26DiagnosticsAndLint.cpp
)
target_link_libraries(KiteM26DiagnosticsAndLintTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM26DiagnosticsAndLintTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26DiagnosticsAndLintTests)
endif()
if(MSVC)
    target_compile_options(KiteM26DiagnosticsAndLintTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26DiagnosticsAndLintTests
    COMMAND KiteM26DiagnosticsAndLintTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26DiagnosticsAndLintTests PROPERTIES LABELS "m26;nanite;diagnostics;lint;gpu;validation" TIMEOUT 360)

add_executable(KiteCookerLintTests
    src/Test_CookerLint.cpp
    src/Test_CookerLint_OpenWorld.cpp
    src/Test_CookerLint_M51.cpp
    src/Test_CookerLint_ModularImporters.cpp
    src/Test_CookerLint_RayTracing.cpp
    src/Test_CookerLint_Terrain.cpp
    src/Test_CookerLint_Water.cpp
)
target_link_libraries(KiteCookerLintTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteCookerLintTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteCookerLintTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteCookerLintTests PRIVATE /FS)
endif()

add_test(
    NAME KiteCookerLintTests
    COMMAND KiteCookerLintTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteCookerLintTests PROPERTIES LABELS "cooker;lint;m26;cpu" TIMEOUT 300)

add_executable(KiteM26NaniteScorecardTests
    src/Test_M26NaniteScorecard.cpp
)
target_link_libraries(KiteM26NaniteScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM26NaniteScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM26NaniteScorecardTests)
endif()
if(MSVC)
    target_compile_options(KiteM26NaniteScorecardTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM26NaniteScorecardTests
    COMMAND KiteM26NaniteScorecardTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM26NaniteScorecardTests PROPERTIES LABELS "m26;nanite;scorecard;gpu;validation" TIMEOUT 1200)

add_executable(KiteNavigationCoreTests
    src/Test_NavigationCore.cpp
)
target_link_libraries(KiteNavigationCoreTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteNavigationCoreTests)
endif()
if(MSVC)
    target_compile_options(KiteNavigationCoreTests PRIVATE /FS)
endif()

add_test(
    NAME NavigationCoreUnitTests
    COMMAND KiteNavigationCoreTests
)
set_tests_properties(NavigationCoreUnitTests PROPERTIES LABELS "navigation;cpu" TIMEOUT 120)

add_executable(KiteWindFieldTests
    src/Test_WindField.cpp
)
target_link_libraries(KiteWindFieldTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteWindFieldTests)
endif()
if(MSVC)
    target_compile_options(KiteWindFieldTests PRIVATE /FS)
endif()

add_test(
    NAME WindFieldUnitTests
    COMMAND KiteWindFieldTests
)
set_tests_properties(WindFieldUnitTests PROPERTIES LABELS "wind;cpu" TIMEOUT 120)

add_executable(KiteM29DPhysicsHotPathAndConcurrencyTests
    src/Test_M29DPhysicsHotPathAndConcurrency.cpp
)
target_link_libraries(KiteM29DPhysicsHotPathAndConcurrencyTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29DPhysicsHotPathAndConcurrencyTests)
endif()
if(MSVC)
    target_compile_options(KiteM29DPhysicsHotPathAndConcurrencyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29DPhysicsHotPathAndConcurrencyTests
    COMMAND KiteM29DPhysicsHotPathAndConcurrencyTests
)
set_tests_properties(KiteM29DPhysicsHotPathAndConcurrencyTests PROPERTIES LABELS "cpu;physics;m29d" TIMEOUT 120)

add_executable(KiteM29DPhysicsScaleBenchmarkTests
    src/Test_M29DPhysicsScaleBenchmark.cpp
)
target_link_libraries(KiteM29DPhysicsScaleBenchmarkTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29DPhysicsScaleBenchmarkTests)
endif()
if(MSVC)
    target_compile_options(KiteM29DPhysicsScaleBenchmarkTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29DPhysicsScaleBenchmarkTests
    COMMAND KiteM29DPhysicsScaleBenchmarkTests
)
set_tests_properties(KiteM29DPhysicsScaleBenchmarkTests PROPERTIES LABELS "cpu;physics;m29d" TIMEOUT 120)

add_executable(KiteM29DDoublePrecisionTests
    src/Test_M29DDoublePrecision.cpp
)
target_link_libraries(KiteM29DDoublePrecisionTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29DDoublePrecisionTests)
endif()
if(MSVC)
    target_compile_options(KiteM29DDoublePrecisionTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29DDoublePrecisionTests
    COMMAND KiteM29DDoublePrecisionTests
)
set_tests_properties(KiteM29DDoublePrecisionTests PROPERTIES LABELS "cpu;physics;m29d" TIMEOUT 120)

add_executable(KiteM29CAnimationModularityAndIKTests
    src/Test_M29CAnimationModularityAndIK.cpp
)
target_link_libraries(KiteM29CAnimationModularityAndIKTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29CAnimationModularityAndIKTests)
endif()
if(MSVC)
    target_compile_options(KiteM29CAnimationModularityAndIKTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29CAnimationModularityAndIKTests
    COMMAND KiteM29CAnimationModularityAndIKTests
)
set_tests_properties(KiteM29CAnimationModularityAndIKTests PROPERTIES LABELS "cpu;animation;m29c" TIMEOUT 120)

add_executable(KiteM29CCompressionAndVertex48BTests
    src/Test_M29CCompressionAndVertex48B.cpp
)
target_link_libraries(KiteM29CCompressionAndVertex48BTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM29CCompressionAndVertex48BTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29CCompressionAndVertex48BTests)
endif()
if(MSVC)
    target_compile_options(KiteM29CCompressionAndVertex48BTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29CCompressionAndVertex48BTests
    COMMAND KiteM29CCompressionAndVertex48BTests
)
set_tests_properties(KiteM29CCompressionAndVertex48BTests PROPERTIES LABELS "m29c;animation;gpu;validation" TIMEOUT 240)

add_executable(KiteM29CSIMDPoseAndCrowdTests
    src/Test_M29CSIMDPoseAndCrowd.cpp
)
target_link_libraries(KiteM29CSIMDPoseAndCrowdTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29CSIMDPoseAndCrowdTests)
endif()
if(MSVC)
    target_compile_options(KiteM29CSIMDPoseAndCrowdTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29CSIMDPoseAndCrowdTests
    COMMAND KiteM29CSIMDPoseAndCrowdTests
)
set_tests_properties(KiteM29CSIMDPoseAndCrowdTests PROPERTIES LABELS "cpu;animation;m29c" TIMEOUT 120)

add_executable(KiteM29BFeatureModularityTests
    src/Test_M29BFeatureModularity.cpp
)
target_link_libraries(KiteM29BFeatureModularityTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM29BFeatureModularityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29BFeatureModularityTests)
endif()
if(MSVC)
    target_compile_options(KiteM29BFeatureModularityTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29BFeatureModularityTests
    COMMAND KiteM29BFeatureModularityTests
)
set_tests_properties(KiteM29BFeatureModularityTests PROPERTIES LABELS "m29b;renderer;gpu;validation" TIMEOUT 240)

add_executable(KiteM29BExtractionAndDeltaUploadTests
    src/Test_M29BExtractionAndDeltaUpload.cpp
)
target_link_libraries(KiteM29BExtractionAndDeltaUploadTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29BExtractionAndDeltaUploadTests)
endif()
if(MSVC)
    target_compile_options(KiteM29BExtractionAndDeltaUploadTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29BExtractionAndDeltaUploadTests
    COMMAND KiteM29BExtractionAndDeltaUploadTests
)
set_tests_properties(KiteM29BExtractionAndDeltaUploadTests PROPERTIES LABELS "m29b;renderer;gpu;validation" TIMEOUT 240)

add_executable(KiteM29BUnifiedRDGAndAliasingTests
    src/Test_M29BUnifiedRDGAndAliasing.cpp
)
target_link_libraries(KiteM29BUnifiedRDGAndAliasingTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29BUnifiedRDGAndAliasingTests)
endif()
if(MSVC)
    target_compile_options(KiteM29BUnifiedRDGAndAliasingTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29BUnifiedRDGAndAliasingTests
    COMMAND KiteM29BUnifiedRDGAndAliasingTests
)
set_tests_properties(KiteM29BUnifiedRDGAndAliasingTests PROPERTIES LABELS "m29b;renderer;gpu;validation" TIMEOUT 240)

add_executable(KiteM29BMultiQueueAndConcurrencyTests
    src/Test_M29BMultiQueueAndConcurrency.cpp
)
target_link_libraries(KiteM29BMultiQueueAndConcurrencyTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29BMultiQueueAndConcurrencyTests)
endif()
if(MSVC)
    target_compile_options(KiteM29BMultiQueueAndConcurrencyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29BMultiQueueAndConcurrencyTests
    COMMAND KiteM29BMultiQueueAndConcurrencyTests
)
set_tests_properties(KiteM29BMultiQueueAndConcurrencyTests PROPERTIES LABELS "m29b;renderer;gpu;validation" TIMEOUT 300)

add_executable(KiteM29ECpuVfxConcurrencyTests
    src/Test_M29ECpuVfxConcurrency.cpp
)
target_link_libraries(KiteM29ECpuVfxConcurrencyTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29ECpuVfxConcurrencyTests)
endif()
if(MSVC)
    target_compile_options(KiteM29ECpuVfxConcurrencyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29ECpuVfxConcurrencyTests
    COMMAND KiteM29ECpuVfxConcurrencyTests
)
set_tests_properties(KiteM29ECpuVfxConcurrencyTests PROPERTIES LABELS "cpu;vfx;m29e" TIMEOUT 120)

add_executable(KiteM29EGpuSimAndExposedCBVTests
    src/Test_M29EGpuSimAndExposedCBV.cpp
)
target_link_libraries(KiteM29EGpuSimAndExposedCBVTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM29EGpuSimAndExposedCBVTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29EGpuSimAndExposedCBVTests)
endif()
if(MSVC)
    target_compile_options(KiteM29EGpuSimAndExposedCBVTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29EGpuSimAndExposedCBVTests
    COMMAND KiteM29EGpuSimAndExposedCBVTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29EGpuSimAndExposedCBVTests PROPERTIES LABELS "gpu;vfx;m29e;validation" TIMEOUT 300)

add_executable(KiteM29ERadixSortAndClusteredVFXTests
    src/Test_M29ERadixSortAndClusteredVFX.cpp
)
target_link_libraries(KiteM29ERadixSortAndClusteredVFXTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM29ERadixSortAndClusteredVFXTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29ERadixSortAndClusteredVFXTests)
endif()
if(MSVC)
    target_compile_options(KiteM29ERadixSortAndClusteredVFXTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29ERadixSortAndClusteredVFXTests
    COMMAND KiteM29ERadixSortAndClusteredVFXTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29ERadixSortAndClusteredVFXTests PROPERTIES LABELS "gpu;vfx;m29e;validation" TIMEOUT 300)

add_executable(KiteM39GpuParityAndCurvesTests
    src/Test_M39GpuParityAndCurves.cpp
)
target_link_libraries(KiteM39GpuParityAndCurvesTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM39GpuParityAndCurvesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM39GpuParityAndCurvesTests)
endif()
if(MSVC)
    target_compile_options(KiteM39GpuParityAndCurvesTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM39GpuParityAndCurvesTests
    COMMAND KiteM39GpuParityAndCurvesTests --cpu-only
)
set_tests_properties(KiteM39GpuParityAndCurvesTests PROPERTIES LABELS "cpu;vfx;m39" TIMEOUT 120)

add_test(
    NAME KiteM39GpuParityAndCurvesTests_GPU
    COMMAND KiteM39GpuParityAndCurvesTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM39GpuParityAndCurvesTests_GPU PROPERTIES LABELS "gpu;vfx;m39;validation" TIMEOUT 300)

add_executable(KiteM39DepthCollisionSubEmittersRibbonsTests
    src/Test_M39DepthCollisionSubEmittersRibbons.cpp
)
target_link_libraries(KiteM39DepthCollisionSubEmittersRibbonsTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM39DepthCollisionSubEmittersRibbonsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM39DepthCollisionSubEmittersRibbonsTests)
endif()
if(MSVC)
    target_compile_options(KiteM39DepthCollisionSubEmittersRibbonsTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM39DepthCollisionSubEmittersRibbonsTests
    COMMAND KiteM39DepthCollisionSubEmittersRibbonsTests --cpu-only
)
set_tests_properties(KiteM39DepthCollisionSubEmittersRibbonsTests PROPERTIES LABELS "cpu;vfx;m39" TIMEOUT 120)

add_test(
    NAME KiteM39DepthCollisionSubEmittersRibbonsTests_GPU
    COMMAND KiteM39DepthCollisionSubEmittersRibbonsTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM39DepthCollisionSubEmittersRibbonsTests_GPU PROPERTIES LABELS "gpu;vfx;m39;validation" TIMEOUT 300)

add_executable(KiteM39HalfResLightsVectorFieldsTests
    src/Test_M39HalfResLightsVectorFields.cpp
)
target_link_libraries(KiteM39HalfResLightsVectorFieldsTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM39HalfResLightsVectorFieldsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM39HalfResLightsVectorFieldsTests)
endif()
if(MSVC)
    target_compile_options(KiteM39HalfResLightsVectorFieldsTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM39HalfResLightsVectorFieldsTests
    COMMAND KiteM39HalfResLightsVectorFieldsTests --cpu-only
)
set_tests_properties(KiteM39HalfResLightsVectorFieldsTests PROPERTIES LABELS "cpu;vfx;m39" TIMEOUT 120)

add_test(
    NAME KiteM39HalfResLightsVectorFieldsTests_GPU
    COMMAND KiteM39HalfResLightsVectorFieldsTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM39HalfResLightsVectorFieldsTests_GPU PROPERTIES LABELS "gpu;vfx;m39;validation" TIMEOUT 300)

add_executable(KiteM39MeshSurfaceBeamDecalTests
    src/Test_M39MeshSurfaceBeamDecal.cpp
)
target_link_libraries(KiteM39MeshSurfaceBeamDecalTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM39MeshSurfaceBeamDecalTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM39MeshSurfaceBeamDecalTests)
endif()
if(MSVC)
    target_compile_options(KiteM39MeshSurfaceBeamDecalTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM39MeshSurfaceBeamDecalTests
    COMMAND KiteM39MeshSurfaceBeamDecalTests --cpu-only
)
set_tests_properties(KiteM39MeshSurfaceBeamDecalTests PROPERTIES LABELS "cpu;vfx;m39" TIMEOUT 120)

add_test(
    NAME KiteM39MeshSurfaceBeamDecalTests_GPU
    COMMAND KiteM39MeshSurfaceBeamDecalTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM39MeshSurfaceBeamDecalTests_GPU PROPERTIES LABELS "gpu;vfx;m39;validation" TIMEOUT 300)

add_executable(KiteM69ShadingAndDistortionTests
    src/Test_M69ShadingAndDistortion.cpp
)
target_link_libraries(KiteM69ShadingAndDistortionTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM69ShadingAndDistortionTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM69ShadingAndDistortionTests)
endif()
if(MSVC)
    target_compile_options(KiteM69ShadingAndDistortionTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM69ShadingAndDistortionTests
    COMMAND KiteM69ShadingAndDistortionTests --cpu-only
)
set_tests_properties(KiteM69ShadingAndDistortionTests PROPERTIES LABELS "cpu;vfx;m69" TIMEOUT 120)

add_test(
    NAME KiteM69ShadingAndDistortionTests_GPU
    COMMAND KiteM69ShadingAndDistortionTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM69ShadingAndDistortionTests_GPU PROPERTIES LABELS "gpu;vfx;m69;validation" TIMEOUT 300)

add_executable(KiteM69GraphPerfAndLintTests
    src/Test_M69GraphPerfAndLint.cpp
)
target_link_libraries(KiteM69GraphPerfAndLintTests PRIVATE
    Kite::Cooker
    Kite::Engine
)
target_compile_definitions(KiteM69GraphPerfAndLintTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM69GraphPerfAndLintTests)
endif()
if(MSVC)
    target_compile_options(KiteM69GraphPerfAndLintTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM69GraphPerfAndLintTests
    COMMAND KiteM69GraphPerfAndLintTests --cpu-only
)
set_tests_properties(KiteM69GraphPerfAndLintTests PROPERTIES LABELS "cpu;vfx;m69" TIMEOUT 120)

add_test(
    NAME KiteM69GraphPerfAndLintTests_GPU
    COMMAND KiteM69GraphPerfAndLintTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM69GraphPerfAndLintTests_GPU PROPERTIES LABELS "gpu;vfx;m69;validation" TIMEOUT 300)

add_executable(KiteM69FluidsAndStagesTests
    src/Test_M69FluidsAndStages.cpp
)
target_link_libraries(KiteM69FluidsAndStagesTests PRIVATE
    Kite::Engine
)
target_include_directories(KiteM69FluidsAndStagesTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/SceneRendering/src/Passes"
)
target_compile_definitions(KiteM69FluidsAndStagesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM69FluidsAndStagesTests)
endif()
if(MSVC)
    target_compile_options(KiteM69FluidsAndStagesTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM69FluidsAndStagesTests
    COMMAND KiteM69FluidsAndStagesTests --cpu-only
)
set_tests_properties(KiteM69FluidsAndStagesTests PROPERTIES LABELS "cpu;vfx;m69" TIMEOUT 120)

add_test(
    NAME KiteM69FluidsAndStagesTests_GPU
    COMMAND KiteM69FluidsAndStagesTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM69FluidsAndStagesTests_GPU PROPERTIES LABELS "gpu;vfx;m69;validation" TIMEOUT 300)

add_executable(KiteM69HeterogeneousVolumeTests
    src/Test_M69HeterogeneousVolume.cpp
)
target_link_libraries(KiteM69HeterogeneousVolumeTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_include_directories(KiteM69HeterogeneousVolumeTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/SceneRendering/src/Passes"
)
target_compile_definitions(KiteM69HeterogeneousVolumeTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM69HeterogeneousVolumeTests)
endif()
if(MSVC)
    target_compile_options(KiteM69HeterogeneousVolumeTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM69HeterogeneousVolumeTests
    COMMAND KiteM69HeterogeneousVolumeTests --cpu-only
)
set_tests_properties(KiteM69HeterogeneousVolumeTests PROPERTIES LABELS "cpu;vfx;m69" TIMEOUT 120)

add_test(
    NAME KiteM69HeterogeneousVolumeTests_GPU
    COMMAND KiteM69HeterogeneousVolumeTests --gpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM69HeterogeneousVolumeTests_GPU PROPERTIES LABELS "gpu;vfx;m69;validation" TIMEOUT 300)

add_executable(KiteM70FractureCodecTests
    src/Test_M70FractureCodec.cpp
)
target_link_libraries(KiteM70FractureCodecTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM70FractureCodecTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM70FractureCodecTests)
endif()
if(MSVC)
    target_compile_options(KiteM70FractureCodecTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM70FractureCodecTests
    COMMAND KiteM70FractureCodecTests
)
set_tests_properties(KiteM70FractureCodecTests PROPERTIES LABELS "cpu;destruction;m70" TIMEOUT 120)

add_executable(KiteM70ClusterGraphTests
    src/Test_M70ClusterGraph.cpp
)
target_link_libraries(KiteM70ClusterGraphTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM70ClusterGraphTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM70ClusterGraphTests)
endif()
if(MSVC)
    target_compile_options(KiteM70ClusterGraphTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM70ClusterGraphTests
    COMMAND KiteM70ClusterGraphTests
)
set_tests_properties(KiteM70ClusterGraphTests PROPERTIES LABELS "cpu;destruction;m70" TIMEOUT 120)

add_executable(KiteM70PhysicsAndRenderTests
    src/Test_M70PhysicsAndRender.cpp
)
target_link_libraries(KiteM70PhysicsAndRenderTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM70PhysicsAndRenderTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM70PhysicsAndRenderTests)
endif()
if(MSVC)
    target_compile_options(KiteM70PhysicsAndRenderTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM70PhysicsAndRenderTests
    COMMAND KiteM70PhysicsAndRenderTests
)
set_tests_properties(KiteM70PhysicsAndRenderTests PROPERTIES LABELS "cpu;destruction;m70" TIMEOUT 120)
add_test(
    NAME KiteM70PhysicsAndRenderTests_GPU
    COMMAND KiteM70PhysicsAndRenderTests --gpu
)
set_tests_properties(KiteM70PhysicsAndRenderTests_GPU PROPERTIES LABELS "gpu;destruction;m70;validation" TIMEOUT 300)

add_executable(KiteM70ToolingAndCookerTests
    src/Test_M70ToolingAndCooker.cpp
)
target_link_libraries(KiteM70ToolingAndCookerTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM70ToolingAndCookerTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM70ToolingAndCookerTests)
endif()
if(MSVC)
    target_compile_options(KiteM70ToolingAndCookerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM70ToolingAndCookerTests
    COMMAND KiteM70ToolingAndCookerTests
)
set_tests_properties(KiteM70ToolingAndCookerTests PROPERTIES LABELS "cpu;destruction;m70" TIMEOUT 120)

add_executable(KiteM28ContractAndPolicyTests
    src/Test_M28ContractAndPolicy.cpp
)
target_link_libraries(KiteM28ContractAndPolicyTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28ContractAndPolicyTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28ContractAndPolicyTests)
endif()
if(MSVC)
    target_compile_options(KiteM28ContractAndPolicyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28ContractAndPolicyTests
    COMMAND KiteM28ContractAndPolicyTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28ContractAndPolicyTests PROPERTIES LABELS "m28;cpu" TIMEOUT 120)

add_executable(KiteM28ReflectionProbesTests
    src/Test_M28ReflectionProbes.cpp
)
target_link_libraries(KiteM28ReflectionProbesTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28ReflectionProbesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28ReflectionProbesTests)
endif()
if(MSVC)
    target_compile_options(KiteM28ReflectionProbesTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28ReflectionProbesTests
    COMMAND KiteM28ReflectionProbesTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28ReflectionProbesTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 600)

add_executable(KiteM28OctahedralEvalTests
    src/Test_M28OctahedralEval.cpp
)
target_link_libraries(KiteM28OctahedralEvalTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28OctahedralEvalTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28OctahedralEvalTests)
endif()
if(MSVC)
    target_compile_options(KiteM28OctahedralEvalTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28OctahedralEvalTests
    COMMAND KiteM28OctahedralEvalTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28OctahedralEvalTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 600)

add_executable(KiteM28DecalBufferTests
    src/Test_M28DecalBuffer.cpp
)
target_link_libraries(KiteM28DecalBufferTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28DecalBufferTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28DecalBufferTests)
endif()
if(MSVC)
    target_compile_options(KiteM28DecalBufferTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28DecalBufferTests
    COMMAND KiteM28DecalBufferTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28DecalBufferTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 600)

add_executable(KiteM28RouteUnificationTests
    src/Test_M28RouteUnification.cpp
)
target_link_libraries(KiteM28RouteUnificationTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28RouteUnificationTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28RouteUnificationTests)
endif()
if(MSVC)
    target_compile_options(KiteM28RouteUnificationTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28RouteUnificationTests
    COMMAND KiteM28RouteUnificationTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28RouteUnificationTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 600)

add_executable(KiteM28CompatAndLifecycleTests
    src/Test_M28CompatAndLifecycle.cpp
)
target_link_libraries(KiteM28CompatAndLifecycleTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28CompatAndLifecycleTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28CompatAndLifecycleTests)
endif()
if(MSVC)
    target_compile_options(KiteM28CompatAndLifecycleTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28CompatAndLifecycleTests
    COMMAND KiteM28CompatAndLifecycleTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28CompatAndLifecycleTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 900)

add_executable(KiteM28AcceptanceAndScorecardTests
    src/Test_M28AcceptanceAndScorecard.cpp
)
target_include_directories(KiteM28AcceptanceAndScorecardTests PRIVATE
    ${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps
)
target_link_libraries(KiteM28AcceptanceAndScorecardTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM28AcceptanceAndScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM28AcceptanceAndScorecardTests)
endif()
if(MSVC)
    target_compile_options(KiteM28AcceptanceAndScorecardTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM28AcceptanceAndScorecardTests
    COMMAND KiteM28AcceptanceAndScorecardTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM28AcceptanceAndScorecardTests PROPERTIES LABELS "m28;gpu;validation" TIMEOUT 900)

add_executable(KiteM29ContractAndPolicyTests
    src/Test_M29ContractAndPolicy.cpp
)
target_link_libraries(KiteM29ContractAndPolicyTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29ContractAndPolicyTests)
endif()
if(MSVC)
    target_compile_options(KiteM29ContractAndPolicyTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29ContractAndPolicyTests
    COMMAND KiteM29ContractAndPolicyTests
)
set_tests_properties(KiteM29ContractAndPolicyTests PROPERTIES LABELS "m29;cpu" TIMEOUT 120)

add_executable(KiteM29VSMTests
    src/Test_M29VSM.cpp
)
target_link_libraries(KiteM29VSMTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM29VSMTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29VSMTests)
endif()
if(MSVC)
    target_compile_options(KiteM29VSMTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29VSMTests
    COMMAND KiteM29VSMTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29VSMTests PROPERTIES LABELS "m29;gpu;validation" TIMEOUT 600)

add_executable(KiteM29SkeletalNaniteTests
    src/Test_M29SkeletalNanite.cpp
)
target_link_libraries(KiteM29SkeletalNaniteTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM29SkeletalNaniteTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29SkeletalNaniteTests)
endif()
if(MSVC)
    target_compile_options(KiteM29SkeletalNaniteTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29SkeletalNaniteTests
    COMMAND KiteM29SkeletalNaniteTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29SkeletalNaniteTests PROPERTIES LABELS "m29;skeletal;gpu;validation" TIMEOUT 600)

add_executable(KiteM29DiagnosticsAndLintTests
    src/Test_M29DiagnosticsAndLint.cpp
)
target_link_libraries(KiteM29DiagnosticsAndLintTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM29DiagnosticsAndLintTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29DiagnosticsAndLintTests)
endif()
if(MSVC)
    target_compile_options(KiteM29DiagnosticsAndLintTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29DiagnosticsAndLintTests
    COMMAND KiteM29DiagnosticsAndLintTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29DiagnosticsAndLintTests PROPERTIES LABELS "m29;diagnostics;lint;gpu;validation" TIMEOUT 480)

add_executable(KiteM29ScorecardTests
    src/Test_M29Scorecard.cpp
)
target_link_libraries(KiteM29ScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM29ScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM29ScorecardTests)
endif()
if(MSVC)
    target_compile_options(KiteM29ScorecardTests PRIVATE /FS)
endif()

add_test(
    NAME KiteM29ScorecardTests
    COMMAND KiteM29ScorecardTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM29ScorecardTests PROPERTIES LABELS "m29;scorecard;gpu;validation" TIMEOUT 600)

add_executable(KiteWorldAuthoringSDKTests
    src/Test_WorldAuthoringSDK.cpp
)
target_link_libraries(KiteWorldAuthoringSDKTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteWorldAuthoringSDKTests)
    add_custom_command(TARGET KiteWorldAuthoringSDKTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteWorldAuthoringSDKTests>"
        VERBATIM
    )
endif()
if(MSVC)
    target_compile_options(KiteWorldAuthoringSDKTests PRIVATE /FS)
endif()

add_test(
    NAME WorldAuthoringSDKTests
    COMMAND KiteWorldAuthoringSDKTests
)
set_tests_properties(WorldAuthoringSDKTests PROPERTIES LABELS "world;sdk;cpu" TIMEOUT 180)

add_executable(KiteWorldAuthoringGPUParityTests
    src/Test_WorldAuthoringGPUParity.cpp
)
target_link_libraries(KiteWorldAuthoringGPUParityTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteWorldAuthoringGPUParityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteWorldAuthoringGPUParityTests)
    add_custom_command(TARGET KiteWorldAuthoringGPUParityTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteWorldAuthoringGPUParityTests>"
        VERBATIM
    )
endif()
if(MSVC)
    target_compile_options(KiteWorldAuthoringGPUParityTests PRIVATE /FS)
endif()

add_test(
    NAME WorldAuthoringGPUParityTests
    COMMAND KiteWorldAuthoringGPUParityTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(WorldAuthoringGPUParityTests PROPERTIES LABELS "world;gpu" TIMEOUT 240)

if(KITE_BUILD_EDITOR)
    add_library(KiteTestSplineRuntimeDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeCore.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeBusAndQueries.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeJunctionAndWater.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeScatter.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeExtrudeAndDeformer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeExports.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineRuntimeExportsV2.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineExtruder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineMeshDeformer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineScatter.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineFollower.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineJunction.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineWaterRibbon.cpp
    )
    target_include_directories(KiteTestSplineRuntimeDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include"
    )
    target_link_libraries(KiteTestSplineRuntimeDll PRIVATE
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteTestSplineRuntimeDll PRIVATE
        KITE_PLUGIN_ID="kite.spline"
        KITE_PLUGIN_MODULE_NAME="SplineRuntime"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestSplineRuntimeDll PRIVATE /FS)
    endif()

    add_library(KiteTestSplineEditorDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Editor/src/SplinePluginEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Editor/src/SplineEditorViewportTool.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Editor/src/SplineEditorSnapAndHandles.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Editor/src/SplineEditorJunctionTool.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Editor/src/SplineEditorInspectors.cpp
    )
    target_include_directories(KiteTestSplineEditorDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include"
    )
    target_link_libraries(KiteTestSplineEditorDll PRIVATE
        Kite::EditorHost
        KiteTestSplineRuntimeDll
    )
    target_compile_definitions(KiteTestSplineEditorDll PRIVATE
        KITE_PLUGIN_ID="kite.spline"
        KITE_PLUGIN_MODULE_NAME="SplineEditor"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestSplineEditorDll PRIVATE /FS)
    endif()

    add_executable(KiteSplinePluginTests
        src/Test_SplinePlugin.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
    )
    add_dependencies(KiteSplinePluginTests
        KiteTestSplineRuntimeDll
        KiteTestSplineEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteSplinePluginTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include"
    )
    target_link_libraries(KiteSplinePluginTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteSplinePluginTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_SPLINE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestSplineEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteSplinePluginTests)
    endif()
    add_custom_command(TARGET KiteSplinePluginTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteSplinePluginTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteSplinePluginTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteSplinePluginTests PRIVATE /FS)
    endif()

    add_test(
        NAME SplinePluginTests
        COMMAND KiteSplinePluginTests
    )
    set_tests_properties(SplinePluginTests PROPERTIES LABELS "plugins;spline;cpu" TIMEOUT 90)

    add_executable(KiteM42SplineMathAndCacheTests
        src/Test_M42SplineMathAndCache.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineMeshDeformer.cpp
    )
    add_dependencies(KiteM42SplineMathAndCacheTests
        KiteTestSplineRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM42SplineMathAndCacheTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include"
    )
    target_link_libraries(KiteM42SplineMathAndCacheTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM42SplineMathAndCacheTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM42SplineMathAndCacheTests)
    endif()
    add_custom_command(TARGET KiteM42SplineMathAndCacheTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineMathAndCacheTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM42SplineMathAndCacheTests PRIVATE /FS)
    endif()

    add_test(
        NAME M42SplineMathAndCacheTests
        COMMAND KiteM42SplineMathAndCacheTests
    )
    set_tests_properties(M42SplineMathAndCacheTests PROPERTIES LABELS "plugins;spline;cpu;m42" TIMEOUT 90)

    add_executable(KiteM42SplineEditorAuthoringTests
        src/Test_M42SplineEditorAuthoring.cpp
    )
    add_dependencies(KiteM42SplineEditorAuthoringTests
        KiteTestSplineRuntimeDll
        KiteTestSplineEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM42SplineEditorAuthoringTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include
    )
    target_link_libraries(KiteM42SplineEditorAuthoringTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM42SplineEditorAuthoringTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_SPLINE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestSplineEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM42SplineEditorAuthoringTests)
    endif()
    add_custom_command(TARGET KiteM42SplineEditorAuthoringTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineEditorAuthoringTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineEditorAuthoringTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM42SplineEditorAuthoringTests PRIVATE /FS)
    endif()

    add_test(
        NAME M42SplineEditorAuthoringTests
        COMMAND KiteM42SplineEditorAuthoringTests
    )
    set_tests_properties(M42SplineEditorAuthoringTests PROPERTIES LABELS "plugins;spline;cpu;m42" TIMEOUT 90)

    add_executable(KiteM60SplineUxAndNetworkTests
        src/Test_M60SplineUxAndNetwork.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineJunction.cpp
    )
    add_dependencies(KiteM60SplineUxAndNetworkTests
        KiteTestSplineRuntimeDll
        KiteTestSplineEditorDll
        KiteRuntimeHost
        KiteEditorHost
        KiteCooker
    )
    target_include_directories(KiteM60SplineUxAndNetworkTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include
    )
    target_link_libraries(KiteM60SplineUxAndNetworkTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM60SplineUxAndNetworkTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_SPLINE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestSplineEditorDll>"
        KITE_TEST_COOKER_EXE_PATH="$<TARGET_FILE:KiteCooker>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM60SplineUxAndNetworkTests)
    endif()
    add_custom_command(TARGET KiteM60SplineUxAndNetworkTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM60SplineUxAndNetworkTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM60SplineUxAndNetworkTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM60SplineUxAndNetworkTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteM60SplineUxAndNetworkTests
        COMMAND KiteM60SplineUxAndNetworkTests
    )
    set_tests_properties(KiteM60SplineUxAndNetworkTests PROPERTIES LABELS "plugins;spline;m60;cpu" TIMEOUT 90)

    # M60 SDK-Native AI Plugin Test DLLs
    add_library(KiteTestAIRuntimeDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/AIPluginRuntime.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeAsset.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeVM.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/AIPatrolNavigation.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/AIPerceptionSystem.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/AIEnvironmentQuery.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/AIRuntimeExports.cpp
    )
    target_include_directories(KiteTestAIRuntimeDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/include"
    )
    target_link_libraries(KiteTestAIRuntimeDll PRIVATE
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteTestAIRuntimeDll PRIVATE
        KITE_AI_HAS_PERCEPTION=1
        KITE_AI_HAS_EQS=1
        KITE_PLUGIN_ID="kite.ai"
        KITE_PLUGIN_MODULE_NAME="AIRuntime"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestAIRuntimeDll PRIVATE /FS)
    endif()

    add_library(KiteTestAIEditorDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Editor/src/AIPluginEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Editor/src/AIDebugPanel.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Editor/src/AIDebugOverlay.cpp
    )
    target_include_directories(KiteTestAIEditorDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/include"
    )
    target_link_libraries(KiteTestAIEditorDll PRIVATE
        Kite::EditorHost
        KiteTestAIRuntimeDll
    )
    target_compile_definitions(KiteTestAIEditorDll PRIVATE
        KITE_PLUGIN_ID="kite.ai"
        KITE_PLUGIN_MODULE_NAME="AIEditor"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestAIEditorDll PRIVATE /FS)
    endif()

    add_executable(KiteM60BehaviorTreeAndPatrolTests
        src/Test_M60BehaviorTreeAndPatrol.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeAsset.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeVM.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineJunction.cpp
    )
    add_dependencies(KiteM60BehaviorTreeAndPatrolTests
        KiteTestSplineRuntimeDll
        KiteTestAIRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM60BehaviorTreeAndPatrolTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/include
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include
    )
    target_link_libraries(KiteM60BehaviorTreeAndPatrolTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM60BehaviorTreeAndPatrolTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_AI_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestAIRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM60BehaviorTreeAndPatrolTests)
    endif()
    add_custom_command(TARGET KiteM60BehaviorTreeAndPatrolTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM60BehaviorTreeAndPatrolTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM60BehaviorTreeAndPatrolTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM60BehaviorTreeAndPatrolTests
        COMMAND KiteM60BehaviorTreeAndPatrolTests
    )
    set_tests_properties(KiteM60BehaviorTreeAndPatrolTests PROPERTIES LABELS "plugins;ai;m60;cpu" TIMEOUT 90)

    add_executable(KiteM60PerceptionAndEqsTests
        src/Test_M60PerceptionAndEqs.cpp
    )
    add_dependencies(KiteM60PerceptionAndEqsTests
        KiteTestAIRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM60PerceptionAndEqsTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/include
    )
    target_link_libraries(KiteM60PerceptionAndEqsTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM60PerceptionAndEqsTests PRIVATE
        KITE_TEST_AI_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestAIRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM60PerceptionAndEqsTests)
    endif()
    add_custom_command(TARGET KiteM60PerceptionAndEqsTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM60PerceptionAndEqsTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM60PerceptionAndEqsTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM60PerceptionAndEqsTests
        COMMAND KiteM60PerceptionAndEqsTests
    )
    set_tests_properties(KiteM60PerceptionAndEqsTests PROPERTIES LABELS "plugins;ai;m60;cpu" TIMEOUT 90)

    add_executable(KiteM60AICookerAndEditorTests
        src/Test_M60AICookerAndEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeAsset.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/src/BehaviorTreeVM.cpp
    )
    add_dependencies(KiteM60AICookerAndEditorTests
        KiteTestAIRuntimeDll
        KiteTestAIEditorDll
        KiteRuntimeHost
        KiteEditorHost
        KiteCooker
    )
    target_include_directories(KiteM60AICookerAndEditorTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Engine/Cooker/include
        ${CMAKE_SOURCE_DIR}/Plugins/AI/Runtime/include
    )
    target_link_libraries(KiteM60AICookerAndEditorTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM60AICookerAndEditorTests PRIVATE
        KITE_TEST_AI_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestAIRuntimeDll>"
        KITE_TEST_AI_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestAIEditorDll>"
        KITE_TEST_COOKER_EXE_PATH="$<TARGET_FILE:KiteCooker>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM60AICookerAndEditorTests)
    endif()
    add_custom_command(TARGET KiteM60AICookerAndEditorTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM60AICookerAndEditorTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM60AICookerAndEditorTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM60AICookerAndEditorTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM60AICookerAndEditorTests
        COMMAND KiteM60AICookerAndEditorTests
    )
    set_tests_properties(KiteM60AICookerAndEditorTests PROPERTIES LABELS "plugins;ai;m60;cpu" TIMEOUT 90)

    add_executable(KiteM42SplineOpenWorldTests
        src/Test_M42SplineOpenWorld.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineExtruder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineMeshDeformer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineScatter.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineFollower.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineJunction.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineWaterRibbon.cpp
    )
    add_dependencies(KiteM42SplineOpenWorldTests
        KiteTestSplineRuntimeDll
        KiteTestSplineEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM42SplineOpenWorldTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include
    )
    target_link_libraries(KiteM42SplineOpenWorldTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM42SplineOpenWorldTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_SPLINE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestSplineEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM42SplineOpenWorldTests)
    endif()
    add_custom_command(TARGET KiteM42SplineOpenWorldTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineOpenWorldTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineOpenWorldTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM42SplineOpenWorldTests PRIVATE /FS)
    endif()

    add_test(
        NAME M42SplineOpenWorldTests
        COMMAND KiteM42SplineOpenWorldTests
    )
    set_tests_properties(M42SplineOpenWorldTests PROPERTIES LABELS "plugins;spline;cpu;m42" TIMEOUT 90)

    add_executable(KiteM42SplineGameplayAndCookerTests
        src/Test_M42SplineGameplayAndCooker.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
    )
    add_dependencies(KiteM42SplineGameplayAndCookerTests
        KiteTestSplineRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM42SplineGameplayAndCookerTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
        ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
        ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include
    )
    target_link_libraries(KiteM42SplineGameplayAndCookerTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM42SplineGameplayAndCookerTests PRIVATE
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM42SplineGameplayAndCookerTests)
    endif()
    add_custom_command(TARGET KiteM42SplineGameplayAndCookerTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM42SplineGameplayAndCookerTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM42SplineGameplayAndCookerTests PRIVATE /FS)
    endif()

    add_test(
        NAME M42SplineGameplayAndCookerTests
        COMMAND KiteM42SplineGameplayAndCookerTests
    )
    set_tests_properties(M42SplineGameplayAndCookerTests PROPERTIES LABELS "plugins;spline;cpu;m42" TIMEOUT 90)

    add_library(KiteTestTerrainRuntimeDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainPluginRuntime.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainRuntimeCore.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainRuntimeQueries.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainRuntimeAuthoringApi.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainErosion.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHeightmapIO.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMeshBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainQuery.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainPhysics.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainSplineCarver.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainBasinCarver.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainJunctionCarver.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainStreamPager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainWorldGrid.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHeightfieldAtlas.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainDeformCoupling.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainNaniteBridge.cpp
    )
    target_include_directories(KiteTestTerrainRuntimeDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteTestTerrainRuntimeDll PRIVATE
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteTestTerrainRuntimeDll PRIVATE
        KITE_PLUGIN_ID="kite.terrain"
        KITE_PLUGIN_MODULE_NAME="TerrainRuntime"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestTerrainRuntimeDll PRIVATE /FS)
    endif()

    add_library(KiteTestTerrainEditorDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainPluginEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainEditorViewport.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainCreationWizard.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainMaterialEditorPanel.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainSplineCarvePanel.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainBrushes.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainAutoSplat.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/src/TerrainLayerPanel.cpp
    )
    target_include_directories(KiteTestTerrainEditorDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/include"
    )
    target_link_libraries(KiteTestTerrainEditorDll PRIVATE
        Kite::EditorHost
        KiteTestTerrainRuntimeDll
    )
    target_compile_definitions(KiteTestTerrainEditorDll PRIVATE
        KITE_PLUGIN_ID="kite.terrain"
        KITE_PLUGIN_MODULE_NAME="TerrainEditor"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestTerrainEditorDll PRIVATE /FS)
    endif()

    add_library(KiteTestFoliageRuntimeDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePluginRuntime.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageScatterEngine.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageProceduralGrass.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageCellManager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePhysicsPool.cpp
    )
    target_include_directories(KiteTestFoliageRuntimeDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteTestFoliageRuntimeDll PRIVATE
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteTestFoliageRuntimeDll PRIVATE
        KITE_PLUGIN_ID="kite.foliage"
        KITE_PLUGIN_MODULE_NAME="FoliageRuntime"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestFoliageRuntimeDll PRIVATE /FS)
    endif()

    add_library(KiteTestFoliageEditorDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliagePluginEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageSpeciesPalettePanel.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageBrushes.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageSelection.cpp
    )
    target_include_directories(KiteTestFoliageEditorDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/include"
    )
    target_link_libraries(KiteTestFoliageEditorDll PRIVATE
        Kite::EditorHost
        KiteTestFoliageRuntimeDll
    )
    target_compile_definitions(KiteTestFoliageEditorDll PRIVATE
        KITE_PLUGIN_ID="kite.foliage"
        KITE_PLUGIN_MODULE_NAME="FoliageEditor"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestFoliageEditorDll PRIVATE /FS)
    endif()

    add_library(KiteTestWaterRuntimeDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterPersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterSpatialIndex.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterBuoyancySystem.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterClipmapBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterLakeMeshBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterRuntimeExports.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterPluginRuntime.cpp
    )
    target_include_directories(KiteTestWaterRuntimeDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/include"
    )
    target_link_libraries(KiteTestWaterRuntimeDll PRIVATE
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteTestWaterRuntimeDll PRIVATE
        KITE_WATER_RUNTIME_EXPORTS
        KITE_PLUGIN_ID="kite.water"
        KITE_PLUGIN_MODULE_NAME="WaterRuntime"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestWaterRuntimeDll PRIVATE /FS)
    endif()

    add_library(KiteTestWaterEditorDll SHARED
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Editor/src/WaterPluginEditor.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Editor/src/WaterEditorInspectors.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Editor/src/WaterEditorViewportTool.cpp
    )
    target_include_directories(KiteTestWaterEditorDll PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Water/Editor/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Water/Editor/src"
    )
    target_link_libraries(KiteTestWaterEditorDll PRIVATE
        Kite::EditorHost
        KiteTestWaterRuntimeDll
    )
    target_compile_definitions(KiteTestWaterEditorDll PRIVATE
        KITE_PLUGIN_ID="kite.water"
        KITE_PLUGIN_MODULE_NAME="WaterEditor"
        KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
        KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
        KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    )
    if(MSVC)
        target_compile_options(KiteTestWaterEditorDll PRIVATE /FS)
    endif()

    add_executable(KiteM48WaterFoundationAndBuoyancyTests
        src/Test_M48WaterFoundationAndBuoyancy.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterPersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterClipmapBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterLakeMeshBuilder.cpp
    )
    add_dependencies(KiteM48WaterFoundationAndBuoyancyTests
        KiteTestWaterRuntimeDll
        KiteTestWaterEditorDll
        KiteTestSplineRuntimeDll
        KiteTestTerrainRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM48WaterFoundationAndBuoyancyTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/include"
    )
    target_link_libraries(KiteM48WaterFoundationAndBuoyancyTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM48WaterFoundationAndBuoyancyTests PRIVATE
        KITE_TEST_WATER_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestWaterRuntimeDll>"
        KITE_TEST_WATER_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestWaterEditorDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM48WaterFoundationAndBuoyancyTests)
    endif()
    add_custom_command(TARGET KiteM48WaterFoundationAndBuoyancyTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM48WaterFoundationAndBuoyancyTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM48WaterFoundationAndBuoyancyTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM48WaterFoundationAndBuoyancyTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteM48WaterFoundationAndBuoyancyTests
        COMMAND KiteM48WaterFoundationAndBuoyancyTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM48WaterFoundationAndBuoyancyTests PROPERTIES LABELS "plugins;water;cpu;m48" TIMEOUT 120)

    add_executable(KiteTerrainPluginTests
        src/Test_TerrainPlugin.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHeightmapIO.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    )
    add_dependencies(KiteTerrainPluginTests
        KiteTestTerrainRuntimeDll
        KiteTestTerrainEditorDll
        KiteTestSplineRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteTerrainPluginTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteTerrainPluginTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteTerrainPluginTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_TERRAIN_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestTerrainEditorDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteTerrainPluginTests)
    endif()
    add_custom_command(TARGET KiteTerrainPluginTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteTerrainPluginTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteTerrainPluginTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteTerrainPluginTests PRIVATE /FS)
    endif()

    add_test(
        NAME TerrainPluginTests
        COMMAND KiteTerrainPluginTests
    )
    set_tests_properties(TerrainPluginTests PROPERTIES LABELS "plugins;terrain;cpu" TIMEOUT 120)

    add_executable(KiteTerrainGPUParityTests
        src/Test_TerrainGPUParity.cpp
    )
    target_link_libraries(KiteTerrainGPUParityTests PRIVATE
        Kite::Engine
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteTerrainGPUParityTests)
    endif()
    if(MSVC)
        target_compile_options(KiteTerrainGPUParityTests PRIVATE /FS)
    endif()

    add_test(
        NAME TerrainGPUParityTests
        COMMAND KiteTerrainGPUParityTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(TerrainGPUParityTests PROPERTIES LABELS "plugins;terrain;gpu" TIMEOUT 180)

    add_executable(KiteTerrainLayerAndErosionTests
        src/Test_TerrainLayersAndErosion.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    )
    add_dependencies(KiteTerrainLayerAndErosionTests
        KiteTestTerrainRuntimeDll
        KiteTestTerrainEditorDll
        KiteTestSplineRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteTerrainLayerAndErosionTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteTerrainLayerAndErosionTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteTerrainLayerAndErosionTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_TERRAIN_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestTerrainEditorDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteTerrainLayerAndErosionTests)
    endif()
    add_custom_command(TARGET KiteTerrainLayerAndErosionTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteTerrainLayerAndErosionTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteTerrainLayerAndErosionTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteTerrainLayerAndErosionTests PRIVATE /FS)
    endif()

    add_test(
        NAME TerrainLayerAndErosionTests
        COMMAND KiteTerrainLayerAndErosionTests
    )
    set_tests_properties(TerrainLayerAndErosionTests PROPERTIES LABELS "plugins;terrain;cpu;m34" TIMEOUT 120)

    add_executable(KiteSplineNetworkAndWaterTests
        src/Test_SplineNetworkAndWater.cpp
    )
    add_dependencies(KiteSplineNetworkAndWaterTests
        KiteTestTerrainRuntimeDll
        KiteTestSplineRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_link_libraries(KiteSplineNetworkAndWaterTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteSplineNetworkAndWaterTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteSplineNetworkAndWaterTests)
    endif()
    add_custom_command(TARGET KiteSplineNetworkAndWaterTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteSplineNetworkAndWaterTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteSplineNetworkAndWaterTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteSplineNetworkAndWaterTests PRIVATE /FS)
    endif()

    add_test(
        NAME SplineNetworkAndWaterTests
        COMMAND KiteSplineNetworkAndWaterTests
    )
    set_tests_properties(SplineNetworkAndWaterTests PROPERTIES LABELS "plugins;spline;cpu;m34" TIMEOUT 120)

    add_test(
        NAME SplineNetworkAndWaterTests_GPU
        COMMAND KiteSplineNetworkAndWaterTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(SplineNetworkAndWaterTests_GPU PROPERTIES LABELS "plugins;spline;gpu;m34" TIMEOUT 180)

    add_executable(KiteWorldStreamingTests
        src/Test_WorldStreaming.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    )
    add_dependencies(KiteWorldStreamingTests
        KiteTestTerrainRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteWorldStreamingTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteWorldStreamingTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteWorldStreamingTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteWorldStreamingTests)
    endif()
    add_custom_command(TARGET KiteWorldStreamingTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteWorldStreamingTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteWorldStreamingTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteWorldStreamingTests PRIVATE /FS)
    endif()

    add_test(
        NAME WorldStreamingTests
        COMMAND KiteWorldStreamingTests
    )
    set_tests_properties(WorldStreamingTests PROPERTIES LABELS "plugins;terrain;cpu;m34" TIMEOUT 180)

    add_test(
        NAME WorldStreamingTests_GPU
        COMMAND KiteWorldStreamingTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(WorldStreamingTests_GPU PROPERTIES LABELS "plugins;terrain;gpu;m34" TIMEOUT 180)

    add_executable(KiteM43WorldPartitionAndGridTests
        src/Test_M43WorldPartitionAndGrid.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainWorldGrid.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainStreamPager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMeshBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    )
    add_dependencies(KiteM43WorldPartitionAndGridTests
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM43WorldPartitionAndGridTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteM43WorldPartitionAndGridTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM43WorldPartitionAndGridTests)
    endif()
    add_custom_command(TARGET KiteM43WorldPartitionAndGridTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM43WorldPartitionAndGridTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM43WorldPartitionAndGridTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM43WorldPartitionAndGridTests PRIVATE /FS)
    endif()

    add_test(
        NAME M43WorldPartitionAndGridTests
        COMMAND KiteM43WorldPartitionAndGridTests
    )
    set_tests_properties(M43WorldPartitionAndGridTests PROPERTIES LABELS "plugins;terrain;world;cpu;m43" TIMEOUT 90)

    add_executable(KiteM43TerrainStreamingAndLayerTests
        src/Test_M43TerrainStreamingAndLayer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainWorldGrid.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainStreamPager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialSync.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMeshBuilder.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainQuery.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainPhysics.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainErosion.cpp
    )
    add_dependencies(KiteM43TerrainStreamingAndLayerTests
        KiteTestTerrainRuntimeDll
        KiteTestTerrainEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM43TerrainStreamingAndLayerTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    )
    target_link_libraries(KiteM43TerrainStreamingAndLayerTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM43TerrainStreamingAndLayerTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_TERRAIN_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestTerrainEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM43TerrainStreamingAndLayerTests)
    endif()
    add_custom_command(TARGET KiteM43TerrainStreamingAndLayerTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM43TerrainStreamingAndLayerTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM43TerrainStreamingAndLayerTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM43TerrainStreamingAndLayerTests PRIVATE /FS)
    endif()

    add_test(
        NAME M43TerrainStreamingAndLayerTests
        COMMAND KiteM43TerrainStreamingAndLayerTests
    )
    set_tests_properties(M43TerrainStreamingAndLayerTests PROPERTIES LABELS "plugins;terrain;cpu;m43" TIMEOUT 90)

    add_test(
        NAME M43TerrainStreamingAndLayerTests_GPU
        COMMAND KiteM43TerrainStreamingAndLayerTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M43TerrainStreamingAndLayerTests_GPU PROPERTIES LABELS "plugins;terrain;gpu;m43" TIMEOUT 180)

    add_executable(KiteM43TerrainAuthoringAndSplineCarveTests
        src/Test_M43TerrainAuthoringAndSplineCarve.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    )
    add_dependencies(KiteM43TerrainAuthoringAndSplineCarveTests
        KiteTestTerrainRuntimeDll
        KiteTestTerrainEditorDll
        KiteTestSplineRuntimeDll
        KiteTestFoliageRuntimeDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM43TerrainAuthoringAndSplineCarveTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Editor/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteM43TerrainAuthoringAndSplineCarveTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM43TerrainAuthoringAndSplineCarveTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_TERRAIN_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestTerrainEditorDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM43TerrainAuthoringAndSplineCarveTests)
    endif()
    add_custom_command(TARGET KiteM43TerrainAuthoringAndSplineCarveTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM43TerrainAuthoringAndSplineCarveTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM43TerrainAuthoringAndSplineCarveTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM43TerrainAuthoringAndSplineCarveTests PRIVATE /FS)
    endif()

    add_test(
        NAME M43TerrainAuthoringAndSplineCarveTests
        COMMAND KiteM43TerrainAuthoringAndSplineCarveTests
    )
    set_tests_properties(M43TerrainAuthoringAndSplineCarveTests PROPERTIES LABELS "plugins;terrain;spline;foliage;cpu;m43" TIMEOUT 90)

    add_executable(KiteM43InfiniteOpenWorldCPUTests
        src/Test_M43InfiniteOpenWorldCPUTests.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainWorldGrid.cpp
    )
    add_dependencies(KiteM43InfiniteOpenWorldCPUTests
        KiteTestTerrainRuntimeDll
        KiteTestSplineRuntimeDll
        KiteTestFoliageRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM43InfiniteOpenWorldCPUTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteM43InfiniteOpenWorldCPUTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM43InfiniteOpenWorldCPUTests PRIVATE
        KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
        KITE_TEST_SPLINE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestSplineRuntimeDll>"
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM43InfiniteOpenWorldCPUTests)
    endif()
    add_custom_command(TARGET KiteM43InfiniteOpenWorldCPUTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM43InfiniteOpenWorldCPUTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM43InfiniteOpenWorldCPUTests PRIVATE /FS)
    endif()

    add_test(
        NAME M43InfiniteOpenWorldCPUTests
        COMMAND KiteM43InfiniteOpenWorldCPUTests
    )
    set_tests_properties(M43InfiniteOpenWorldCPUTests PROPERTIES LABELS "plugins;terrain;spline;foliage;world;cooker;cpu;m43" TIMEOUT 120)

    add_executable(KiteFoliageSDKTests
        src/Test_FoliageSDK.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
    )
    add_dependencies(KiteFoliageSDKTests
        KiteTestFoliageRuntimeDll
        KiteTestFoliageEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteFoliageSDKTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteFoliageSDKTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteFoliageSDKTests PRIVATE
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
        KITE_TEST_FOLIAGE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestFoliageEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteFoliageSDKTests)
    endif()
    add_custom_command(TARGET KiteFoliageSDKTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteFoliageSDKTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteFoliageSDKTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteFoliageSDKTests PRIVATE /FS)
    endif()

    add_test(
        NAME FoliageSDKTests
        COMMAND KiteFoliageSDKTests
    )
    set_tests_properties(FoliageSDKTests PROPERTIES LABELS "plugins;foliage;cpu;m35" TIMEOUT 120)

    add_test(
        NAME FoliageSDKTests_GPU
        COMMAND KiteFoliageSDKTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(FoliageSDKTests_GPU PROPERTIES LABELS "plugins;foliage;gpu;m35" TIMEOUT 180)

    add_executable(KiteFoliageScatterTests
        src/Test_FoliageScatter.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageScatterEngine.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageProceduralGrass.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageCellManager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageBrushes.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageSelection.cpp
    )
    add_dependencies(KiteFoliageScatterTests
        KiteTestFoliageRuntimeDll
        KiteTestFoliageEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteFoliageScatterTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/include"
    )
    target_link_libraries(KiteFoliageScatterTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteFoliageScatterTests PRIVATE
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
        KITE_TEST_FOLIAGE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestFoliageEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteFoliageScatterTests)
    endif()
    add_custom_command(TARGET KiteFoliageScatterTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteFoliageScatterTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteFoliageScatterTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteFoliageScatterTests PRIVATE /FS)
    endif()

    add_test(
        NAME FoliageScatterTests
        COMMAND KiteFoliageScatterTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(FoliageScatterTests PROPERTIES LABELS "plugins;foliage;cpu;m35" TIMEOUT 120)

    add_executable(KiteFoliageRenderingTests
        src/Test_FoliageRendering.cpp
    )
    target_link_libraries(KiteFoliageRenderingTests PRIVATE
        Kite::Engine
        Kite::Cooker
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteFoliageRenderingTests)
    endif()
    if(MSVC)
        target_compile_options(KiteFoliageRenderingTests PRIVATE /FS)
    endif()

    add_test(
        NAME FoliageRenderingTests
        COMMAND KiteFoliageRenderingTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(FoliageRenderingTests PROPERTIES LABELS "plugins;foliage;cpu;m35" TIMEOUT 120)

    add_test(
        NAME FoliageRenderingTests_GPU
        COMMAND KiteFoliageRenderingTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(FoliageRenderingTests_GPU PROPERTIES LABELS "plugins;foliage;gpu;m35" TIMEOUT 180)

    add_executable(KiteFoliagePhysicsAndInteractionTests
        src/Test_FoliagePhysicsAndInteraction.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePhysicsPool.cpp
    )
    add_dependencies(KiteFoliagePhysicsAndInteractionTests
        KiteTestFoliageRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteFoliagePhysicsAndInteractionTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteFoliagePhysicsAndInteractionTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteFoliagePhysicsAndInteractionTests PRIVATE
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteFoliagePhysicsAndInteractionTests)
    endif()
    add_custom_command(TARGET KiteFoliagePhysicsAndInteractionTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteFoliagePhysicsAndInteractionTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteFoliagePhysicsAndInteractionTests PRIVATE /FS)
    endif()

    add_test(
        NAME FoliagePhysicsAndInteractionTests
        COMMAND KiteFoliagePhysicsAndInteractionTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(FoliagePhysicsAndInteractionTests PROPERTIES LABELS "plugins;foliage;cpu;m35" TIMEOUT 120)

    add_executable(KiteM45FoliagePersistenceAndBrushesTests
        src/Test_M45FoliagePersistenceAndBrushes.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageScatterEngine.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageProceduralGrass.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageBrushes.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/src/FoliageSelection.cpp
    )
    add_dependencies(KiteM45FoliagePersistenceAndBrushesTests
        KiteTestFoliageRuntimeDll
        KiteTestFoliageEditorDll
        KiteRuntimeHost
        KiteEditorHost
    )
    target_include_directories(KiteM45FoliagePersistenceAndBrushesTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Editor/include"
    )
    target_link_libraries(KiteM45FoliagePersistenceAndBrushesTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
        Kite::EditorHost
    )
    target_compile_definitions(KiteM45FoliagePersistenceAndBrushesTests PRIVATE
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
        KITE_TEST_FOLIAGE_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestFoliageEditorDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM45FoliagePersistenceAndBrushesTests)
    endif()
    add_custom_command(TARGET KiteM45FoliagePersistenceAndBrushesTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM45FoliagePersistenceAndBrushesTests>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteEditorHost>"
            "$<TARGET_FILE_DIR:KiteM45FoliagePersistenceAndBrushesTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM45FoliagePersistenceAndBrushesTests PRIVATE /FS)
    endif()

    add_test(
        NAME M45FoliagePersistenceAndBrushesTests
        COMMAND KiteM45FoliagePersistenceAndBrushesTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M45FoliagePersistenceAndBrushesTests PROPERTIES LABELS "plugins;foliage;cpu;m45" TIMEOUT 120)

    add_executable(KiteM45FoliageProceduralGrassAndStreamingTests
        src/Test_M45FoliageProceduralGrassAndStreaming.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageScatterEngine.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageProceduralGrass.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageCellManager.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePhysicsPool.cpp
    )
    add_dependencies(KiteM45FoliageProceduralGrassAndStreamingTests
        KiteTestFoliageRuntimeDll
        KiteRuntimeHost
    )
    target_include_directories(KiteM45FoliageProceduralGrassAndStreamingTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteM45FoliageProceduralGrassAndStreamingTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM45FoliageProceduralGrassAndStreamingTests PRIVATE
        KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM45FoliageProceduralGrassAndStreamingTests)
    endif()
    add_custom_command(TARGET KiteM45FoliageProceduralGrassAndStreamingTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM45FoliageProceduralGrassAndStreamingTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM45FoliageProceduralGrassAndStreamingTests PRIVATE /FS)
    endif()

    add_test(
        NAME M45FoliageProceduralGrassAndStreamingTests
        COMMAND KiteM45FoliageProceduralGrassAndStreamingTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M45FoliageProceduralGrassAndStreamingTests PROPERTIES LABELS "plugins;foliage;cpu;m45" TIMEOUT 120)

    add_executable(KiteM45Foliage2ScorecardTests
        src/Test_M45Foliage2Scorecard.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageContainer.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliagePersistence.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageVolumeDsl.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageScatterEngine.cpp
        ${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/src/FoliageProceduralGrass.cpp
    )
    add_dependencies(KiteM45Foliage2ScorecardTests
        KiteRuntimeHost
    )
    target_include_directories(KiteM45Foliage2ScorecardTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Plugins/Foliage/Runtime/include"
    )
    target_link_libraries(KiteM45Foliage2ScorecardTests PRIVATE
        Kite::Engine
        Kite::Cooker
        Kite::PluginServices
        Kite::RuntimeHost
    )
    target_compile_definitions(KiteM45Foliage2ScorecardTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM45Foliage2ScorecardTests WITH_DXC)
    endif()
    add_custom_command(TARGET KiteM45Foliage2ScorecardTests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:KiteRuntimeHost>"
            "$<TARGET_FILE_DIR:KiteM45Foliage2ScorecardTests>"
        VERBATIM
    )
    if(MSVC)
        target_compile_options(KiteM45Foliage2ScorecardTests PRIVATE /FS)
    endif()

    add_test(
        NAME M45Foliage2ScorecardTests
        COMMAND KiteM45Foliage2ScorecardTests --cpu-only
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M45Foliage2ScorecardTests PROPERTIES LABELS "foliage;scorecard;cpu;m45" TIMEOUT 120)

    add_test(
        NAME M45Foliage2ScorecardTests_D3D12
        COMMAND KiteM45Foliage2ScorecardTests --gpu --backend d3d12
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M45Foliage2ScorecardTests_D3D12 PROPERTIES LABELS "foliage;scorecard;gpu;d3d12;m45;validation" TIMEOUT 300)

    add_test(
        NAME M45Foliage2ScorecardTests_Vulkan
        COMMAND KiteM45Foliage2ScorecardTests --gpu --backend vulkan
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(M45Foliage2ScorecardTests_Vulkan PROPERTIES LABELS "foliage;scorecard;gpu;vulkan;m45;validation" TIMEOUT 300)
endif()

add_executable(KiteM45FoliageGPUInstancingTests
    src/Test_M45FoliageGPUInstancing.cpp
)
target_link_libraries(KiteM45FoliageGPUInstancingTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM45FoliageGPUInstancingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM45FoliageGPUInstancingTests PRIVATE /FS)
endif()

add_test(
    NAME M45FoliageGPUInstancingTests
    COMMAND KiteM45FoliageGPUInstancingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M45FoliageGPUInstancingTests PROPERTIES LABELS "foliage;gpu_instancing;cpu;m45" TIMEOUT 120)

add_test(
    NAME M45FoliageGPUInstancingTests_D3D12
    COMMAND KiteM45FoliageGPUInstancingTests --gpu --backend d3d12
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M45FoliageGPUInstancingTests_D3D12 PROPERTIES LABELS "foliage;gpu_instancing;gpu;d3d12;m45;validation" TIMEOUT 180)

add_test(
    NAME M45FoliageGPUInstancingTests_Vulkan
    COMMAND KiteM45FoliageGPUInstancingTests --gpu --backend vulkan
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M45FoliageGPUInstancingTests_Vulkan PROPERTIES LABELS "foliage;gpu_instancing;gpu;vulkan;m45;validation" TIMEOUT 180)

if(KITE_BUILD_EDITOR)
    add_executable(KiteM40EditorIconRasterTests
        src/Test_M40EditorIconRaster.cpp
    )
    target_link_libraries(KiteM40EditorIconRasterTests PRIVATE
        Kite::EditorUI
    )
    target_compile_definitions(KiteM40EditorIconRasterTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM40EditorIconRasterTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM40EditorIconRasterTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteM40EditorIconRasterTests
        COMMAND KiteM40EditorIconRasterTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM40EditorIconRasterTests PROPERTIES LABELS "editor-ui;cpu;m40" TIMEOUT 60)

    add_executable(KiteM56ThemeAndWidgetsTests
        src/Test_EditorThemeAndWidgets.cpp
    )
    target_link_libraries(KiteM56ThemeAndWidgetsTests PRIVATE
        Kite::EditorUI
    )
    target_compile_definitions(KiteM56ThemeAndWidgetsTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM56ThemeAndWidgetsTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM56ThemeAndWidgetsTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM56ThemeAndWidgetsTests
        COMMAND KiteM56ThemeAndWidgetsTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM56ThemeAndWidgetsTests PROPERTIES LABELS "editor-ui;cpu;m56" TIMEOUT 60)

    add_executable(KiteM56WorkspaceChromeTests
        src/Test_EditorWorkspaceChrome.cpp
    )
    target_link_libraries(KiteM56WorkspaceChromeTests PRIVATE
        Kite::EditorUI
    )
    target_compile_definitions(KiteM56WorkspaceChromeTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM56WorkspaceChromeTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM56WorkspaceChromeTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM56WorkspaceChromeTests
        COMMAND KiteM56WorkspaceChromeTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM56WorkspaceChromeTests PROPERTIES LABELS "editor-ui;cpu;m56" TIMEOUT 60)

    add_executable(KiteM56LayoutContractTests
        src/Test_EditorLayoutContracts.cpp
    )
    target_link_libraries(KiteM56LayoutContractTests PRIVATE
        Kite::EditorUI
    )
    target_compile_definitions(KiteM56LayoutContractTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM56LayoutContractTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM56LayoutContractTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM56LayoutContractTests
        COMMAND KiteM56LayoutContractTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM56LayoutContractTests PROPERTIES LABELS "editor-ui;cpu;m56" TIMEOUT 60)

    add_executable(KitePerformanceOverlayTests
        src/Test_PerformanceOverlay.cpp
    )
    target_link_libraries(KitePerformanceOverlayTests PRIVATE
        Kite::EditorUI
        Kite::Engine
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KitePerformanceOverlayTests)
    endif()
    if(MSVC)
        target_compile_options(KitePerformanceOverlayTests PRIVATE /FS)
    endif()
    add_test(
        NAME KitePerformanceOverlayTests
        COMMAND KitePerformanceOverlayTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KitePerformanceOverlayTests PROPERTIES LABELS "editor-ui;diagnostics;cpu" TIMEOUT 60)

    add_executable(KiteM41PluginPanelContractTests
        src/Test_M41PluginPanelContract.cpp
    )
    target_link_libraries(KiteM41PluginPanelContractTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM41PluginPanelContractTests)
        add_custom_command(TARGET KiteM41PluginPanelContractTests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KiteRuntimeHost>"
                "$<TARGET_FILE_DIR:KiteM41PluginPanelContractTests>"
            VERBATIM
        )
    endif()
    if(MSVC)
        target_compile_options(KiteM41PluginPanelContractTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteM41PluginPanelContractTests
        COMMAND KiteM41PluginPanelContractTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM41PluginPanelContractTests PROPERTIES LABELS "m41;plugins;editor-ui;cpu" TIMEOUT 60)

    add_executable(KiteM41ActivityRailLifecycleTests
        src/Test_M41ActivityRailLifecycle.cpp
    )
    target_link_libraries(KiteM41ActivityRailLifecycleTests PRIVATE
        Kite::Engine
        Kite::PluginServices
        Kite::RuntimeHost
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM41ActivityRailLifecycleTests)
        add_custom_command(TARGET KiteM41ActivityRailLifecycleTests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:KiteRuntimeHost>"
                "$<TARGET_FILE_DIR:KiteM41ActivityRailLifecycleTests>"
            VERBATIM
        )
    endif()
    if(MSVC)
        target_compile_options(KiteM41ActivityRailLifecycleTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteM41ActivityRailLifecycleTests
        COMMAND KiteM41ActivityRailLifecycleTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM41ActivityRailLifecycleTests PROPERTIES LABELS "m41;plugins;editor-ui;cpu" TIMEOUT 60)

    add_executable(KiteInspectorTransactionScopingTests
        src/Test_InspectorTransactionScoping.cpp
    )
    target_link_libraries(KiteInspectorTransactionScopingTests PRIVATE
        Kite::Engine
        Kite::EditorUI
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteInspectorTransactionScopingTests)
    endif()
    if(MSVC)
        target_compile_options(KiteInspectorTransactionScopingTests PRIVATE /FS)
    endif()

    add_test(
        NAME KiteInspectorTransactionScopingTests
        COMMAND KiteInspectorTransactionScopingTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteInspectorTransactionScopingTests PROPERTIES LABELS "editor-ui;cpu" TIMEOUT 60)
endif()

add_executable(KiteM30ParityHelperTests
    src/Test_M30ParityHelper.cpp
)
target_include_directories(KiteM30ParityHelperTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
if(MSVC)
    target_compile_options(KiteM30ParityHelperTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30ParityHelperTests
    COMMAND KiteM30ParityHelperTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30ParityHelperTests PROPERTIES LABELS "m30;parity;cpu" TIMEOUT 60)

add_executable(KiteM30BenchmarkTests
    src/Test_M30BenchmarkSuite.cpp
)
target_include_directories(KiteM30BenchmarkTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM30BenchmarkTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30BenchmarkTests)
endif()
if(MSVC)
    target_compile_options(KiteM30BenchmarkTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30BenchmarkTests
    COMMAND KiteM30BenchmarkTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30BenchmarkTests PROPERTIES LABELS "m30;benchmark;gpu;validation" TIMEOUT 300)

add_executable(KiteM30OpenWorldTests
    src/Test_M30OpenWorldBenchmark.cpp
)
target_include_directories(KiteM30OpenWorldTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM30OpenWorldTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30OpenWorldTests)
endif()
if(MSVC)
    target_compile_options(KiteM30OpenWorldTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30OpenWorldTests
    COMMAND KiteM30OpenWorldTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30OpenWorldTests PROPERTIES LABELS "m30;benchmark;openworld;gpu;validation" TIMEOUT 300)

add_executable(KiteM30ParityMatrixTests
    src/Test_M30ParityMatrix.cpp
)
target_include_directories(KiteM30ParityMatrixTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM30ParityMatrixTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30ParityMatrixTests)
endif()
if(MSVC)
    target_compile_options(KiteM30ParityMatrixTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30ParityMatrixTests
    COMMAND KiteM30ParityMatrixTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30ParityMatrixTests PROPERTIES LABELS "m30;parity;gpu;validation" TIMEOUT 300)

add_executable(KiteM30ReliabilityTests
    src/Test_M30ReliabilityAndDeviceLoss.cpp
)
target_include_directories(KiteM30ReliabilityTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM30ReliabilityTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM30ReliabilityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteM30ReliabilityTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteM30ReliabilityTests PRIVATE KITE_M30_HAS_EDITOR_UI=1)
endif()
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30ReliabilityTests)
endif()
if(MSVC)
    target_compile_options(KiteM30ReliabilityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30ReliabilityTests
    COMMAND KiteM30ReliabilityTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30ReliabilityTests PROPERTIES LABELS "m30;reliability;gpu;validation" TIMEOUT 600)

add_executable(KiteM30SoakTests
    src/Test_M30SoakTests.cpp
)
target_include_directories(KiteM30SoakTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM30SoakTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM30SoakTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30SoakTests)
endif()
if(MSVC)
    target_compile_options(KiteM30SoakTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30SoakTests
    COMMAND KiteM30SoakTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30SoakTests PROPERTIES LABELS "m30;soak;gpu;validation" TIMEOUT 300)

add_executable(KiteM30QualityPresetTests
    src/Test_M30QualityPresetTests.cpp
)
target_link_libraries(KiteM30QualityPresetTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM30QualityPresetTests)
endif()
if(MSVC)
    target_compile_options(KiteM30QualityPresetTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM30QualityPresetTests
    COMMAND KiteM30QualityPresetTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM30QualityPresetTests PROPERTIES LABELS "m30;cpu" TIMEOUT 120)

add_executable(KiteMaterialInstanceTests
    src/Test_MaterialInstance.cpp
)
target_link_libraries(KiteMaterialInstanceTests PRIVATE Kite::Engine)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteMaterialInstanceTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteMaterialInstanceTests PRIVATE KITE_HAS_EDITOR_UI=1)
endif()
target_compile_definitions(KiteMaterialInstanceTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteMaterialInstanceTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteMaterialInstanceTests PRIVATE /FS)
endif()
add_test(
    NAME KiteMaterialInstanceTests
    COMMAND KiteMaterialInstanceTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMaterialInstanceTests PROPERTIES LABELS "m36;material;gpu" TIMEOUT 300)

add_executable(KiteMaterialFunctionsAndCutoutVisTests
    src/Test_MaterialFunctionsAndCutoutVis.cpp
)
target_link_libraries(KiteMaterialFunctionsAndCutoutVisTests PRIVATE Kite::Engine)
target_compile_definitions(KiteMaterialFunctionsAndCutoutVisTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
kite_stage_runtime_dlls(KiteMaterialFunctionsAndCutoutVisTests WITH_DXC)
if(MSVC)
    target_compile_options(KiteMaterialFunctionsAndCutoutVisTests PRIVATE /FS)
endif()
add_test(
    NAME KiteMaterialFunctionsAndCutoutVisTests
    COMMAND KiteMaterialFunctionsAndCutoutVisTests
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)
set_tests_properties(KiteMaterialFunctionsAndCutoutVisTests PROPERTIES LABELS "m36;material;gpu" TIMEOUT 300)

add_executable(KiteMaterialGraphNodesTests
    src/Test_MaterialGraphNodes.cpp
)
target_link_libraries(KiteMaterialGraphNodesTests PRIVATE Kite::Engine)
target_compile_definitions(KiteMaterialGraphNodesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
kite_stage_runtime_dlls(KiteMaterialGraphNodesTests WITH_DXC)
if(MSVC)
    target_compile_options(KiteMaterialGraphNodesTests PRIVATE /FS)
endif()
add_test(
    NAME KiteMaterialGraphNodesTests
    COMMAND KiteMaterialGraphNodesTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMaterialGraphNodesTests PROPERTIES LABELS "m36;material;cpu" TIMEOUT 180)

add_executable(KiteTextureStreamingAndMaterial2Tests
    src/Test_TextureStreamingAndMaterial2.cpp
)
target_link_libraries(KiteTextureStreamingAndMaterial2Tests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteTextureStreamingAndMaterial2Tests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteTextureStreamingAndMaterial2Tests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteTextureStreamingAndMaterial2Tests PRIVATE /FS)
endif()
add_test(
    NAME KiteTextureStreamingAndMaterial2Tests
    COMMAND KiteTextureStreamingAndMaterial2Tests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteTextureStreamingAndMaterial2Tests PROPERTIES LABELS "m36;material;gpu" TIMEOUT 300)

add_executable(KiteM36BVSMAndVulkanPerfTests
    src/Test_M36BVSMAndVulkanPerf.cpp
)
target_link_libraries(KiteM36BVSMAndVulkanPerfTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM36BVSMAndVulkanPerfTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM36BVSMAndVulkanPerfTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM36BVSMAndVulkanPerfTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM36BVSMAndVulkanPerfTests
    COMMAND KiteM36BVSMAndVulkanPerfTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM36BVSMAndVulkanPerfTests PROPERTIES LABELS "m36b;gpu" TIMEOUT 300)

add_executable(KiteReversedZPrecisionTests
    src/Test_ReversedZPrecision.cpp
)
target_link_libraries(KiteReversedZPrecisionTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteReversedZPrecisionTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteReversedZPrecisionTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteReversedZPrecisionTests PRIVATE /FS)
endif()
add_test(
    NAME KiteReversedZPrecisionTests
    COMMAND KiteReversedZPrecisionTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteReversedZPrecisionTests PROPERTIES LABELS "m36b;gpu;validation" TIMEOUT 300)

add_executable(KiteM36BBlackboardAndZeroAllocTests
    src/Test_M36BBlackboardAndZeroAlloc.cpp
)
target_link_libraries(KiteM36BBlackboardAndZeroAllocTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM36BBlackboardAndZeroAllocTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM36BBlackboardAndZeroAllocTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM36BBlackboardAndZeroAllocTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM36BBlackboardAndZeroAllocTests
    COMMAND KiteM36BBlackboardAndZeroAllocTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM36BBlackboardAndZeroAllocTests PROPERTIES LABELS "m36b;gpu;validation" TIMEOUT 300)

add_executable(KitePhysicalAtmosphereAndCloudsTests
    src/Test_PhysicalAtmosphereAndClouds.cpp
)
target_link_libraries(KitePhysicalAtmosphereAndCloudsTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KitePhysicalAtmosphereAndCloudsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KitePhysicalAtmosphereAndCloudsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KitePhysicalAtmosphereAndCloudsTests PRIVATE /FS)
endif()
add_test(
    NAME KitePhysicalAtmosphereAndCloudsTests
    COMMAND KitePhysicalAtmosphereAndCloudsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KitePhysicalAtmosphereAndCloudsTests PROPERTIES LABELS "m37;gpu;validation" TIMEOUT 300)

add_executable(KiteMultiCascadeDDGITests
    src/Test_MultiCascadeDDGI.cpp
)
target_link_libraries(KiteMultiCascadeDDGITests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteMultiCascadeDDGITests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteMultiCascadeDDGITests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteMultiCascadeDDGITests PRIVATE /FS)
endif()
add_test(
    NAME KiteMultiCascadeDDGITests
    COMMAND KiteMultiCascadeDDGITests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMultiCascadeDDGITests PROPERTIES LABELS "m37;gpu;validation" TIMEOUT 300)

add_executable(KiteIESCookiesAndLightChannelsTests
    src/Test_IESCookiesAndLightChannels.cpp
)
target_link_libraries(KiteIESCookiesAndLightChannelsTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteIESCookiesAndLightChannelsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteIESCookiesAndLightChannelsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteIESCookiesAndLightChannelsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteIESCookiesAndLightChannelsTests
    COMMAND KiteIESCookiesAndLightChannelsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteIESCookiesAndLightChannelsTests PROPERTIES LABELS "m37;lighting;gpu;validation" TIMEOUT 300)

add_executable(KiteAreaShadowSSRAndLightingControlsTests
    src/Test_AreaShadowSSRAndLightingControls.cpp
)
target_link_libraries(KiteAreaShadowSSRAndLightingControlsTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteAreaShadowSSRAndLightingControlsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteAreaShadowSSRAndLightingControlsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteAreaShadowSSRAndLightingControlsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteAreaShadowSSRAndLightingControlsTests
    COMMAND KiteAreaShadowSSRAndLightingControlsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteAreaShadowSSRAndLightingControlsTests PROPERTIES LABELS "m37;lighting;gpu;validation" TIMEOUT 300)

add_executable(KiteM44LiveVPAGAndLWCTests
    src/Test_M44LiveVPAGAndLWC.cpp
)
target_link_libraries(KiteM44LiveVPAGAndLWCTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM44LiveVPAGAndLWCTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM44LiveVPAGAndLWCTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM44LiveVPAGAndLWCTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM44LiveVPAGAndLWCTests
    COMMAND KiteM44LiveVPAGAndLWCTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44LiveVPAGAndLWCTests PROPERTIES LABELS "m44;nanite;lwc;cpu" TIMEOUT 120)
add_test(
    NAME KiteM44LiveVPAGAndLWCTests_GPU
    COMMAND KiteM44LiveVPAGAndLWCTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44LiveVPAGAndLWCTests_GPU PROPERTIES LABELS "m44;nanite;lwc;gpu" TIMEOUT 180)

add_executable(KiteM44NaniteLandscapeTests
    src/Test_M44NaniteLandscape.cpp
)
target_link_libraries(KiteM44NaniteLandscapeTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM44NaniteLandscapeTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM44NaniteLandscapeTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM44NaniteLandscapeTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM44NaniteLandscapeTests
    COMMAND KiteM44NaniteLandscapeTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44NaniteLandscapeTests PROPERTIES LABELS "m44;nanite;terrain;cpu" TIMEOUT 120)
add_test(
    NAME KiteM44NaniteLandscapeTests_GPU
    COMMAND KiteM44NaniteLandscapeTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44NaniteLandscapeTests_GPU PROPERTIES LABELS "m44;nanite;terrain;gpu" TIMEOUT 180)
set_tests_properties(KiteM44LiveVPAGAndLWCTests_GPU PROPERTIES LABELS "m44;nanite;lwc;gpu;validation" TIMEOUT 300)

add_executable(KiteM44NaniteFoliageAndSplineTests
    src/Test_M44NaniteFoliageAndSpline.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineCurve.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/src/SplineMeshDeformer.cpp
)
target_include_directories(KiteM44NaniteFoliageAndSplineTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Spline/Runtime/include"
)
target_link_libraries(KiteM44NaniteFoliageAndSplineTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM44NaniteFoliageAndSplineTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM44NaniteFoliageAndSplineTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM44NaniteFoliageAndSplineTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM44NaniteFoliageAndSplineTests
    COMMAND KiteM44NaniteFoliageAndSplineTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44NaniteFoliageAndSplineTests PROPERTIES LABELS "m44;nanite;foliage;spline;cpu" TIMEOUT 120)
add_test(
    NAME KiteM44NaniteFoliageAndSplineTests_GPU
    COMMAND KiteM44NaniteFoliageAndSplineTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44NaniteFoliageAndSplineTests_GPU PROPERTIES LABELS "m44;nanite;foliage;spline;gpu;validation" TIMEOUT 300)

add_executable(KiteM44Nanite2ScorecardTests
    src/Test_M44Nanite2Scorecard.cpp
)
target_link_libraries(KiteM44Nanite2ScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM44Nanite2ScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM44Nanite2ScorecardTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM44Nanite2ScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM44Nanite2ScorecardTests
    COMMAND KiteM44Nanite2ScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44Nanite2ScorecardTests PROPERTIES LABELS "m44;nanite;scorecard;cpu" TIMEOUT 120)
add_test(
    NAME KiteM44Nanite2ScorecardTests_GPU
    COMMAND KiteM44Nanite2ScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM44Nanite2ScorecardTests_GPU PROPERTIES LABELS "m44;nanite;scorecard;gpu;validation" TIMEOUT 300)

add_executable(KiteCinemaColorAndPostProcessTests
    src/Test_CinemaColorAndPostProcess.cpp
)
target_link_libraries(KiteCinemaColorAndPostProcessTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteCinemaColorAndPostProcessTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteCinemaColorAndPostProcessTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteCinemaColorAndPostProcessTests PRIVATE /FS)
endif()
add_test(
    NAME KiteCinemaColorAndPostProcessTests
    COMMAND KiteCinemaColorAndPostProcessTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteCinemaColorAndPostProcessTests PROPERTIES LABELS "m37;postprocess;gpu;validation" TIMEOUT 300)

add_executable(KiteM37BVisDeferredBinningTests
    src/Test_M37BVisDeferredBinning.cpp
)
target_link_libraries(KiteM37BVisDeferredBinningTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM37BVisDeferredBinningTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM37BVisDeferredBinningTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM37BVisDeferredBinningTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM37BVisDeferredBinningTests
    COMMAND KiteM37BVisDeferredBinningTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM37BVisDeferredBinningTests PROPERTIES LABELS "m37b;visbuffer;lighting;gpu;validation" TIMEOUT 300)

add_executable(KiteM37BLiveRenderWorkerTests
    src/Test_M37BLiveRenderWorker.cpp
)
target_include_directories(KiteM37BLiveRenderWorkerTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM37BLiveRenderWorkerTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM37BLiveRenderWorkerTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteM37BLiveRenderWorkerTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteM37BLiveRenderWorkerTests PRIVATE KITE_M37B_HAS_EDITOR_UI=1)
endif()
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM37BLiveRenderWorkerTests)
endif()
if(MSVC)
    target_compile_options(KiteM37BLiveRenderWorkerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM37BLiveRenderWorkerTests
    COMMAND KiteM37BLiveRenderWorkerTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM37BLiveRenderWorkerTests PROPERTIES LABELS "m37b;concurrency;gpu;validation" TIMEOUT 600)

add_executable(KiteM38MorphTargetsTests
    src/Test_M38MorphTargets.cpp
)
target_link_libraries(KiteM38MorphTargetsTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM38MorphTargetsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM38MorphTargetsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM38MorphTargetsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM38MorphTargetsTests
    COMMAND KiteM38MorphTargetsTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38MorphTargetsTests PROPERTIES LABELS "m38;animation;morph;cpu" TIMEOUT 120)
add_test(
    NAME KiteM38MorphTargetsTests_GPU
    COMMAND KiteM38MorphTargetsTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38MorphTargetsTests_GPU PROPERTIES LABELS "m38;animation;morph;gpu;validation" TIMEOUT 300)

add_executable(KiteM38ProceduralIKAndSpringsTests
    src/Test_M38ProceduralIKAndSprings.cpp
)
target_link_libraries(KiteM38ProceduralIKAndSpringsTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM38ProceduralIKAndSpringsTests)
endif()
if(MSVC)
    target_compile_options(KiteM38ProceduralIKAndSpringsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM38ProceduralIKAndSpringsTests
    COMMAND KiteM38ProceduralIKAndSpringsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38ProceduralIKAndSpringsTests PROPERTIES LABELS "m38;animation;ik;spring;cpu" TIMEOUT 120)

add_executable(KiteM38DQSAndLocomotionWarpingTests
    src/Test_M38DQSAndLocomotionWarping.cpp
)
target_link_libraries(KiteM38DQSAndLocomotionWarpingTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM38DQSAndLocomotionWarpingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM38DQSAndLocomotionWarpingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM38DQSAndLocomotionWarpingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM38DQSAndLocomotionWarpingTests
    COMMAND KiteM38DQSAndLocomotionWarpingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38DQSAndLocomotionWarpingTests PROPERTIES LABELS "m38;animation;dqs;warping;cpu" TIMEOUT 120)
add_test(
    NAME KiteM38DQSAndLocomotionWarpingTests_GPU
    COMMAND KiteM38DQSAndLocomotionWarpingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38DQSAndLocomotionWarpingTests_GPU PROPERTIES LABELS "m38;animation;dqs;warping;gpu;validation" TIMEOUT 300)

add_executable(KiteM38RuntimeRetargetAndMotionMatchTests
    src/Test_M38RuntimeRetargetAndMotionMatch.cpp
)
target_link_libraries(KiteM38RuntimeRetargetAndMotionMatchTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteM38RuntimeRetargetAndMotionMatchTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteM38RuntimeRetargetAndMotionMatchTests PRIVATE KITE_TEST_HAS_EDITOR_UI=1)
endif()
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM38RuntimeRetargetAndMotionMatchTests)
endif()
if(MSVC)
    target_compile_options(KiteM38RuntimeRetargetAndMotionMatchTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM38RuntimeRetargetAndMotionMatchTests
    COMMAND KiteM38RuntimeRetargetAndMotionMatchTests --frames 30 --actors 500
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM38RuntimeRetargetAndMotionMatchTests PROPERTIES LABELS "m38;animation;retarget;motionmatch;cpu" TIMEOUT 180)

add_executable(KiteM64MotionMatchingCoreTests
    src/Test_M64MotionMatchingCore.cpp
)
target_link_libraries(KiteM64MotionMatchingCoreTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64MotionMatchingCoreTests)
endif()
if(MSVC)
    target_compile_options(KiteM64MotionMatchingCoreTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64MotionMatchingCoreTests
    COMMAND KiteM64MotionMatchingCoreTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64MotionMatchingCoreTests PROPERTIES LABELS "m64;animation;motionmatch;cpu" TIMEOUT 120)

add_executable(KiteM64BlendStackAndChooserTests
    src/Test_M64BlendStackAndChooser.cpp
)
target_link_libraries(KiteM64BlendStackAndChooserTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64BlendStackAndChooserTests)
endif()
if(MSVC)
    target_compile_options(KiteM64BlendStackAndChooserTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64BlendStackAndChooserTests
    COMMAND KiteM64BlendStackAndChooserTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64BlendStackAndChooserTests PROPERTIES LABELS "m64;animation;motionmatch;chooser;cpu" TIMEOUT 120)

add_executable(KiteM64SteeringAndToolingTests
    src/Test_M64SteeringAndTooling.cpp
)
target_link_libraries(KiteM64SteeringAndToolingTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteM64SteeringAndToolingTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteM64SteeringAndToolingTests PRIVATE KITE_TEST_HAS_EDITOR_UI=1)
endif()
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64SteeringAndToolingTests)
endif()
if(MSVC)
    target_compile_options(KiteM64SteeringAndToolingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64SteeringAndToolingTests
    COMMAND KiteM64SteeringAndToolingTests --cooker-exe $<TARGET_FILE:KiteCooker>
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64SteeringAndToolingTests PROPERTIES LABELS "m64;animation;motionmatch;cooker;linter;cpu" TIMEOUT 120)

add_executable(KiteM64GASPShowcaseTests
    src/Test_M64GASPShowcase.cpp
)
target_link_libraries(KiteM64GASPShowcaseTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64GASPShowcaseTests)
endif()
if(MSVC)
    target_compile_options(KiteM64GASPShowcaseTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64GASPShowcaseTests
    COMMAND KiteM64GASPShowcaseTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64GASPShowcaseTests PROPERTIES LABELS "m64;animation;motionmatch;gasp;cpu" TIMEOUT 120)

add_executable(KiteM64Wave5AdvancedTests
    src/Test_M64Wave5AdvancedTests.cpp
)
target_link_libraries(KiteM64Wave5AdvancedTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64Wave5AdvancedTests)
endif()
if(MSVC)
    target_compile_options(KiteM64Wave5AdvancedTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64Wave5AdvancedTests
    COMMAND KiteM64Wave5AdvancedTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64Wave5AdvancedTests PROPERTIES LABELS "m64;animation;motionmatch;wave5;cpu" TIMEOUT 120)

add_executable(KiteM64BNormalizationAndWiringTests
    src/Test_M64BNormalizationAndWiring.cpp
)
target_link_libraries(KiteM64BNormalizationAndWiringTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64BNormalizationAndWiringTests)
endif()
if(MSVC)
    target_compile_options(KiteM64BNormalizationAndWiringTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64BNormalizationAndWiringTests
    COMMAND KiteM64BNormalizationAndWiringTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64BNormalizationAndWiringTests PROPERTIES LABELS "m64b;m64;animation;motionmatch;cpu" TIMEOUT 120)

add_executable(KiteM64BTrajectoryPlayRateAndSimdTests
    src/Test_M64BTrajectoryPlayRateAndSimd.cpp
)
target_link_libraries(KiteM64BTrajectoryPlayRateAndSimdTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64BTrajectoryPlayRateAndSimdTests)
endif()
if(MSVC)
    target_compile_options(KiteM64BTrajectoryPlayRateAndSimdTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64BTrajectoryPlayRateAndSimdTests
    COMMAND KiteM64BTrajectoryPlayRateAndSimdTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64BTrajectoryPlayRateAndSimdTests PROPERTIES LABELS "m64b;m64;animation;motionmatch;cpu" TIMEOUT 120)

if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    add_executable(KiteM64BRewindDebuggerTests
        src/Test_M64BRewindDebugger.cpp
    )
    target_link_libraries(KiteM64BRewindDebuggerTests PRIVATE Kite::Engine Kite::EditorUI)
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM64BRewindDebuggerTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM64BRewindDebuggerTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM64BRewindDebuggerTests
        COMMAND KiteM64BRewindDebuggerTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM64BRewindDebuggerTests PROPERTIES LABELS "m64b;m64;animation;motionmatch;editor;cpu" TIMEOUT 120)
endif()

add_executable(KiteM64BInteractionAndParityTests
    src/Test_M64BInteractionAndParity.cpp
)
target_link_libraries(KiteM64BInteractionAndParityTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM64BInteractionAndParityTests)
endif()
if(MSVC)
    target_compile_options(KiteM64BInteractionAndParityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM64BInteractionAndParityTests
    COMMAND KiteM64BInteractionAndParityTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM64BInteractionAndParityTests PROPERTIES LABELS "m64b;m64;animation;motionmatch;cpu" TIMEOUT 120)

add_executable(KiteM55ComposablePoseVMTests
    src/Test_M55ComposablePoseVM.cpp
)
target_link_libraries(KiteM55ComposablePoseVMTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM55ComposablePoseVMTests)
endif()
if(MSVC)
    target_compile_options(KiteM55ComposablePoseVMTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM55ComposablePoseVMTests
    COMMAND KiteM55ComposablePoseVMTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM55ComposablePoseVMTests PROPERTIES LABELS "m55;animation;posevm;cpu" TIMEOUT 120)

add_executable(KiteM55SyncAndMotionWarpTests
    src/Test_M55SyncAndMotionWarp.cpp
)
target_link_libraries(KiteM55SyncAndMotionWarpTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM55SyncAndMotionWarpTests)
endif()
if(MSVC)
    target_compile_options(KiteM55SyncAndMotionWarpTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM55SyncAndMotionWarpTests
    COMMAND KiteM55SyncAndMotionWarpTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM55SyncAndMotionWarpTests PROPERTIES LABELS "m55;animation;sync;motionwarp;cpu" TIMEOUT 120)

add_executable(KiteM55MontageAndNotifyStateTests
    src/Test_M55MontageAndNotifyState.cpp
)
target_link_libraries(KiteM55MontageAndNotifyStateTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM55MontageAndNotifyStateTests)
endif()
if(MSVC)
    target_compile_options(KiteM55MontageAndNotifyStateTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM55MontageAndNotifyStateTests
    COMMAND KiteM55MontageAndNotifyStateTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM55MontageAndNotifyStateTests PROPERTIES LABELS "m55;animation;montage;notifystate;cpu" TIMEOUT 120)

add_executable(KiteM55LinkedLayersAndRigVMTests
    src/Test_M55LinkedLayersAndRigVM.cpp
)
target_link_libraries(KiteM55LinkedLayersAndRigVMTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM55LinkedLayersAndRigVMTests)
endif()
if(MSVC)
    target_compile_options(KiteM55LinkedLayersAndRigVMTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM55LinkedLayersAndRigVMTests
    COMMAND KiteM55LinkedLayersAndRigVMTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM55LinkedLayersAndRigVMTests PROPERTIES LABELS "m55;animation;linkedlayer;rigvm;cpu" TIMEOUT 120)

add_executable(KiteM55ClosureAndShowcaseTests
    src/Test_M55ClosureAndShowcase.cpp
)
target_link_libraries(KiteM55ClosureAndShowcaseTests PRIVATE Kite::Engine Kite::Cooker)
target_compile_definitions(KiteM55ClosureAndShowcaseTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(KiteM55ClosureAndShowcaseTests PRIVATE Kite::EditorUI)
    target_compile_definitions(KiteM55ClosureAndShowcaseTests PRIVATE KITE_TEST_HAS_EDITOR_UI=1)
endif()
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM55ClosureAndShowcaseTests)
endif()
if(MSVC)
    target_compile_options(KiteM55ClosureAndShowcaseTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM55ClosureAndShowcaseTests
    COMMAND KiteM55ClosureAndShowcaseTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM55ClosureAndShowcaseTests PROPERTIES LABELS "m55;animation;cooker;linter;showcase;cpu" TIMEOUT 180)

add_executable(KiteM57ControlRigRuntimeTests
    src/Test_M57ControlRigRuntime.cpp
)
target_link_libraries(KiteM57ControlRigRuntimeTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM57ControlRigRuntimeTests)
endif()
if(MSVC)
    target_compile_options(KiteM57ControlRigRuntimeTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM57ControlRigRuntimeTests
    COMMAND KiteM57ControlRigRuntimeTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM57ControlRigRuntimeTests PROPERTIES LABELS "m57;animation;controlrig;cpu" TIMEOUT 120)

if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    add_executable(KiteM57ControlRigUITests
        src/Test_M57ControlRigUI.cpp
    )
    target_link_libraries(KiteM57ControlRigUITests PRIVATE Kite::Engine Kite::EditorUI)
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM57ControlRigUITests)
    endif()
    if(MSVC)
        target_compile_options(KiteM57ControlRigUITests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM57ControlRigUITests
        COMMAND KiteM57ControlRigUITests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM57ControlRigUITests PROPERTIES LABELS "m57;editor-ui;controlrig;cpu" TIMEOUT 120)
endif()

add_executable(KiteM57ControlRigBakingAndLinterTests
    src/Test_M57ControlRigBakingAndLinter.cpp
)
target_link_libraries(KiteM57ControlRigBakingAndLinterTests PRIVATE Kite::Engine Kite::Cooker)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM57ControlRigBakingAndLinterTests)
endif()
if(MSVC)
    target_compile_options(KiteM57ControlRigBakingAndLinterTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM57ControlRigBakingAndLinterTests
    COMMAND KiteM57ControlRigBakingAndLinterTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM57ControlRigBakingAndLinterTests PROPERTIES LABELS "m57;animation;controlrig;cooker;linter;cpu" TIMEOUT 180)

if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    add_executable(KiteM58AnimationStudioSuiteTests
        src/Test_M58AnimationStudioSuite.cpp
    )
    target_link_libraries(KiteM58AnimationStudioSuiteTests PRIVATE Kite::Engine Kite::EditorUI)
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM58AnimationStudioSuiteTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM58AnimationStudioSuiteTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM58AnimationStudioSuiteTests
        COMMAND KiteM58AnimationStudioSuiteTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM58AnimationStudioSuiteTests PROPERTIES LABELS "m58;editor-ui;animation;cpu" TIMEOUT 120)

    add_executable(KiteM59AnimatorArchitectureTests
        src/Test_M59AnimatorArchitecture.cpp
    )
    target_link_libraries(KiteM59AnimatorArchitectureTests PRIVATE Kite::Engine Kite::EditorUI Kite::Cooker)
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM59AnimatorArchitectureTests)
    endif()
    if(MSVC)
        target_compile_options(KiteM59AnimatorArchitectureTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM59AnimatorArchitectureTests
        COMMAND KiteM59AnimatorArchitectureTests
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM59AnimatorArchitectureTests PROPERTIES LABELS "m59;editor-ui;animation;cooker;linter;cpu" TIMEOUT 120)
endif()

add_executable(KiteGeometrySurfaceSteadyStateTests
    src/Test_GeometrySurfaceSteadyState.cpp
)
target_link_libraries(KiteGeometrySurfaceSteadyStateTests PRIVATE Kite::Engine)
target_compile_definitions(KiteGeometrySurfaceSteadyStateTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteGeometrySurfaceSteadyStateTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteGeometrySurfaceSteadyStateTests PRIVATE /FS)
endif()
add_test(
    NAME KiteGeometrySurfaceSteadyStateTests
    COMMAND KiteGeometrySurfaceSteadyStateTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteGeometrySurfaceSteadyStateTests PROPERTIES LABELS "render;gpu;validation" TIMEOUT 300)

add_executable(KiteM46AtmosphereBugfixParityTests
    src/Test_M46AtmosphereBugfixParity.cpp
)
target_link_libraries(KiteM46AtmosphereBugfixParityTests PRIVATE Kite::Engine)
if(WIN32)
    target_link_libraries(KiteM46AtmosphereBugfixParityTests PRIVATE d3d12)
endif()
target_compile_definitions(KiteM46AtmosphereBugfixParityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM46AtmosphereBugfixParityTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM46AtmosphereBugfixParityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM46AtmosphereBugfixParityTests
    COMMAND KiteM46AtmosphereBugfixParityTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46AtmosphereBugfixParityTests PROPERTIES LABELS "atmosphere;skybox;cpu;m46" TIMEOUT 120)
add_test(
    NAME KiteM46AtmosphereBugfixParityTests_GPU
    COMMAND KiteM46AtmosphereBugfixParityTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46AtmosphereBugfixParityTests_GPU PROPERTIES LABELS "atmosphere;skybox;gpu;m46;validation" TIMEOUT 300)

add_executable(KiteM46SunlightCouplingTests
    src/Test_M46SunlightCoupling.cpp
)
target_link_libraries(KiteM46SunlightCouplingTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM46SunlightCouplingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM46SunlightCouplingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM46SunlightCouplingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM46SunlightCouplingTests
    COMMAND KiteM46SunlightCouplingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46SunlightCouplingTests PROPERTIES LABELS "atmosphere;lighting;vsm;cpu;m46" TIMEOUT 120)
add_test(
    NAME KiteM46SunlightCouplingTests_GPU
    COMMAND KiteM46SunlightCouplingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46SunlightCouplingTests_GPU PROPERTIES LABELS "atmosphere;lighting;vsm;gpu;m46;validation" TIMEOUT 300)

add_executable(KiteM46SkyAtmosphereQualityTests
    src/Test_M46SkyAtmosphereQuality.cpp
)
target_link_libraries(KiteM46SkyAtmosphereQualityTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM46SkyAtmosphereQualityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM46SkyAtmosphereQualityTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM46SkyAtmosphereQualityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM46SkyAtmosphereQualityTests
    COMMAND KiteM46SkyAtmosphereQualityTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46SkyAtmosphereQualityTests PROPERTIES LABELS "atmosphere;skybox;clouds;cpu;m46" TIMEOUT 120)
add_test(
    NAME KiteM46SkyAtmosphereQualityTests_GPU
    COMMAND KiteM46SkyAtmosphereQualityTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46SkyAtmosphereQualityTests_GPU PROPERTIES LABELS "atmosphere;skybox;clouds;gpu;m46;validation" TIMEOUT 300)

add_executable(KiteM46AtmosphereScorecardTests
    src/Test_M46AtmosphereScorecard.cpp
)
target_link_libraries(KiteM46AtmosphereScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM46AtmosphereScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM46AtmosphereScorecardTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM46AtmosphereScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM46AtmosphereScorecardTests
    COMMAND KiteM46AtmosphereScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46AtmosphereScorecardTests PROPERTIES LABELS "atmosphere;cooker;lint;cpu;m46" TIMEOUT 180)
add_test(
    NAME KiteM46AtmosphereScorecardTests_GPU
    COMMAND KiteM46AtmosphereScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM46AtmosphereScorecardTests_GPU PROPERTIES LABELS "atmosphere;cooker;gpu;m46;validation" TIMEOUT 300)

add_executable(KiteM47RayTracingFoundationTests
    src/Test_M47RayTracingFoundation.cpp
)
target_link_libraries(KiteM47RayTracingFoundationTests PRIVATE Kite::Engine)
if(WIN32)
    target_link_libraries(KiteM47RayTracingFoundationTests PRIVATE d3d12)
endif()
target_compile_definitions(KiteM47RayTracingFoundationTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM47RayTracingFoundationTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM47RayTracingFoundationTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM47RayTracingFoundationTests
    COMMAND KiteM47RayTracingFoundationTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracingFoundationTests PROPERTIES LABELS "raytracing;cpu;m47" TIMEOUT 120)
add_test(
    NAME KiteM47RayTracingFoundationTests_GPU
    COMMAND KiteM47RayTracingFoundationTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracingFoundationTests_GPU PROPERTIES LABELS "raytracing;gpu;m47;validation" TIMEOUT 300)

add_executable(KiteM47SceneTLASAndMaterialTests
    src/Test_M47SceneTLASAndMaterial.cpp
)
target_link_libraries(KiteM47SceneTLASAndMaterialTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM47SceneTLASAndMaterialTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM47SceneTLASAndMaterialTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM47SceneTLASAndMaterialTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM47SceneTLASAndMaterialTests
    COMMAND KiteM47SceneTLASAndMaterialTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47SceneTLASAndMaterialTests PROPERTIES LABELS "raytracing;cpu;m47" TIMEOUT 120)
add_test(
    NAME KiteM47SceneTLASAndMaterialTests_GPU
    COMMAND KiteM47SceneTLASAndMaterialTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47SceneTLASAndMaterialTests_GPU PROPERTIES LABELS "raytracing;gpu;m47;validation" TIMEOUT 300)

add_executable(KiteM47RayTracedEffectsTests
    src/Test_M47RayTracedEffects.cpp
)
target_include_directories(KiteM47RayTracedEffectsTests PRIVATE
    ${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps
)
target_link_libraries(KiteM47RayTracedEffectsTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM47RayTracedEffectsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM47RayTracedEffectsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM47RayTracedEffectsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM47RayTracedEffectsTests
    COMMAND KiteM47RayTracedEffectsTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracedEffectsTests PROPERTIES LABELS "raytracing;cpu;m47" TIMEOUT 120)
add_test(
    NAME KiteM47RayTracedEffectsTests_GPU
    COMMAND KiteM47RayTracedEffectsTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracedEffectsTests_GPU PROPERTIES LABELS "raytracing;gpu;m47;validation" TIMEOUT 300)

add_executable(KiteM47RayTracingScorecardTests
    src/Test_M47RayTracingScorecard.cpp
)
target_link_libraries(KiteM47RayTracingScorecardTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM47RayTracingScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM47RayTracingScorecardTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM47RayTracingScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM47RayTracingScorecardTests
    COMMAND KiteM47RayTracingScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracingScorecardTests PROPERTIES LABELS "raytracing;cpu;m47" TIMEOUT 120)
add_test(
    NAME KiteM47RayTracingScorecardTests_GPU
    COMMAND KiteM47RayTracingScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM47RayTracingScorecardTests_GPU PROPERTIES LABELS "raytracing;gpu;m47;validation" TIMEOUT 600)

add_executable(KiteM48WaterOpticalAndReflectionTests
    src/Test_M48WaterOpticalAndReflection.cpp
)
target_link_libraries(KiteM48WaterOpticalAndReflectionTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM48WaterOpticalAndReflectionTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM48WaterOpticalAndReflectionTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM48WaterOpticalAndReflectionTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM48WaterOpticalAndReflectionTests
    COMMAND KiteM48WaterOpticalAndReflectionTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterOpticalAndReflectionTests PROPERTIES LABELS "water;cpu;m48" TIMEOUT 120)
add_test(
    NAME KiteM48WaterOpticalAndReflectionTests_GPU
    COMMAND KiteM48WaterOpticalAndReflectionTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterOpticalAndReflectionTests_GPU PROPERTIES LABELS "water;gpu;m48;validation" TIMEOUT 300)

add_executable(KiteM48WaterDynamicsAndUnderwaterTests
    src/Test_M48WaterDynamicsAndUnderwater.cpp
)
target_include_directories(KiteM48WaterDynamicsAndUnderwaterTests PRIVATE
    ${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps
)
target_link_libraries(KiteM48WaterDynamicsAndUnderwaterTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM48WaterDynamicsAndUnderwaterTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM48WaterDynamicsAndUnderwaterTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM48WaterDynamicsAndUnderwaterTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM48WaterDynamicsAndUnderwaterTests
    COMMAND KiteM48WaterDynamicsAndUnderwaterTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterDynamicsAndUnderwaterTests PROPERTIES LABELS "water;cpu;m48" TIMEOUT 120)
add_test(
    NAME KiteM48WaterDynamicsAndUnderwaterTests_GPU
    COMMAND KiteM48WaterDynamicsAndUnderwaterTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterDynamicsAndUnderwaterTests_GPU PROPERTIES LABELS "water;gpu;m48;validation" TIMEOUT 300)

add_executable(KiteM48WaterScorecardTests
    src/Test_M48WaterScorecard.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterPersistence.cpp
)
add_dependencies(KiteM48WaterScorecardTests
    KiteTestWaterRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM48WaterScorecardTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/include"
)
target_link_libraries(KiteM48WaterScorecardTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM48WaterScorecardTests PRIVATE
    KITE_TEST_WATER_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestWaterRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM48WaterScorecardTests WITH_DXC)
endif()
add_custom_command(TARGET KiteM48WaterScorecardTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM48WaterScorecardTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM48WaterScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM48WaterScorecardTests
    COMMAND KiteM48WaterScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterScorecardTests PROPERTIES LABELS "water;cpu;m48" TIMEOUT 120)
add_test(
    NAME KiteM48WaterScorecardTests_GPU
    COMMAND KiteM48WaterScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM48WaterScorecardTests_GPU PROPERTIES LABELS "water;gpu;m48;validation" TIMEOUT 600)

add_executable(KiteM49TerrainContractsAndStagingTests
    src/Test_M49TerrainContractsAndStaging.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
)
add_dependencies(KiteM49TerrainContractsAndStagingTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM49TerrainContractsAndStagingTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
)
target_link_libraries(KiteM49TerrainContractsAndStagingTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM49TerrainContractsAndStagingTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM49TerrainContractsAndStagingTests)
endif()
add_custom_command(TARGET KiteM49TerrainContractsAndStagingTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM49TerrainContractsAndStagingTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM49TerrainContractsAndStagingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM49TerrainContractsAndStagingTests
    COMMAND KiteM49TerrainContractsAndStagingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainContractsAndStagingTests PROPERTIES LABELS "plugins;terrain;cpu;m49" TIMEOUT 120)

add_executable(KiteM49TerrainClipmapRenderingTests
    src/Test_M49TerrainClipmapRendering.cpp
    src/Test_M49AsyncRenderWorkerTerrain.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
)
add_dependencies(KiteM49TerrainClipmapRenderingTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM49TerrainClipmapRenderingTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
)
target_link_libraries(KiteM49TerrainClipmapRenderingTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM49TerrainClipmapRenderingTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM49TerrainClipmapRenderingTests)
endif()
add_custom_command(TARGET KiteM49TerrainClipmapRenderingTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM49TerrainClipmapRenderingTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM49TerrainClipmapRenderingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM49TerrainClipmapRenderingTests
    COMMAND KiteM49TerrainClipmapRenderingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainClipmapRenderingTests PROPERTIES LABELS "plugins;terrain;cpu;m49" TIMEOUT 120)
add_test(
    NAME KiteM49TerrainClipmapRenderingTests_GPU
    COMMAND KiteM49TerrainClipmapRenderingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainClipmapRenderingTests_GPU PROPERTIES LABELS "plugins;terrain;gpu;m49;validation" TIMEOUT 600)

add_executable(KiteM49TerrainRealtimeDeformTests
    src/Test_M49TerrainRealtimeDeform.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/src/WaterPersistence.cpp
)
add_dependencies(KiteM49TerrainRealtimeDeformTests
    KiteTestTerrainRuntimeDll
    KiteTestWaterRuntimeDll
    KiteTestFoliageRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM49TerrainRealtimeDeformTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Water/Runtime/include"
)
target_link_libraries(KiteM49TerrainRealtimeDeformTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM49TerrainRealtimeDeformTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_TEST_WATER_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestWaterRuntimeDll>"
    KITE_TEST_FOLIAGE_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestFoliageRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM49TerrainRealtimeDeformTests)
endif()
add_custom_command(TARGET KiteM49TerrainRealtimeDeformTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM49TerrainRealtimeDeformTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM49TerrainRealtimeDeformTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM49TerrainRealtimeDeformTests
    COMMAND KiteM49TerrainRealtimeDeformTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainRealtimeDeformTests PROPERTIES LABELS "plugins;terrain;cpu;m49" TIMEOUT 120)
add_test(
    NAME KiteM49TerrainRealtimeDeformTests_GPU
    COMMAND KiteM49TerrainRealtimeDeformTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainRealtimeDeformTests_GPU PROPERTIES LABELS "plugins;terrain;gpu;m49;validation" TIMEOUT 600)

add_executable(KiteM49TerrainScorecardTests
    src/Test_M49TerrainScorecard.cpp
    src/Test_M49TerrainScorecard_CPU.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
)
add_dependencies(KiteM49TerrainScorecardTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM49TerrainScorecardTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
)
target_link_libraries(KiteM49TerrainScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM49TerrainScorecardTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM49TerrainScorecardTests WITH_DXC)
endif()
add_custom_command(TARGET KiteM49TerrainScorecardTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM49TerrainScorecardTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM49TerrainScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM49TerrainScorecardTests
    COMMAND KiteM49TerrainScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainScorecardTests PROPERTIES LABELS "plugins;terrain;cpu;m49" TIMEOUT 180)
add_test(
    NAME KiteM49TerrainScorecardTests_GPU
    COMMAND KiteM49TerrainScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM49TerrainScorecardTests_GPU PROPERTIES LABELS "plugins;terrain;gpu;m49;validation" TIMEOUT 600)

add_executable(KiteM50CullingContractsAndBroadphaseTests
    src/Test_M50CullingContractsAndBroadphase.cpp
    src/Test_M50CullingScale.cpp
)
target_link_libraries(KiteM50CullingContractsAndBroadphaseTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM50CullingContractsAndBroadphaseTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM50CullingContractsAndBroadphaseTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM50CullingContractsAndBroadphaseTests
    COMMAND KiteM50CullingContractsAndBroadphaseTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM50CullingContractsAndBroadphaseTests PROPERTIES LABELS "world;cpu;m50" TIMEOUT 120)
foreach(layout IN ITEMS dense sparse large)
    add_test(
        NAME KiteM50CullingContractsAndBroadphaseTests_${layout}
        COMMAND KiteM50CullingContractsAndBroadphaseTests --scale ${layout}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM50CullingContractsAndBroadphaseTests_${layout}
        PROPERTIES LABELS "world;cpu;m50;scale" RUN_SERIAL TRUE TIMEOUT 120)
endforeach()

add_executable(KiteM50OpenWorldScaleScorecardTests src/Test_M50OpenWorldScaleScorecard.cpp
    src/Test_M50OpenWorldGPU.cpp
    src/Test_M50WorldTrial.cpp)
foreach(backend IN ITEMS D3D12 Vulkan)
    add_test(NAME KiteM50OpenWorldScaleScorecardTests_GPU_${backend}
        COMMAND KiteM50OpenWorldScaleScorecardTests --gpu ${backend}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(KiteM50OpenWorldScaleScorecardTests_GPU_${backend}
        PROPERTIES LABELS "world;gpu;m50;validation" TIMEOUT 360 RUN_SERIAL TRUE)
endforeach()
target_link_libraries(KiteM50OpenWorldScaleScorecardTests PRIVATE Kite::Engine Kite::Cooker)
if(COMMAND kite_stage_runtime_dlls)
    kite_stage_runtime_dlls(KiteM50OpenWorldScaleScorecardTests WITH_DXC)
endif()
add_test(NAME KiteM50OpenWorldScaleScorecardTests COMMAND KiteM50OpenWorldScaleScorecardTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_tests_properties(KiteM50OpenWorldScaleScorecardTests PROPERTIES LABELS "world;cpu;m50" TIMEOUT 120)

add_executable(KiteM50WorldPartitionStreamingTests src/Test_M50WorldPartitionStreaming.cpp)
target_link_libraries(KiteM50WorldPartitionStreamingTests PRIVATE Kite::Engine Kite::Cooker)
if(COMMAND kite_stage_runtime_dlls)
    kite_stage_runtime_dlls(KiteM50WorldPartitionStreamingTests WITH_DXC)
endif()
add_test(NAME KiteM50WorldPartitionStreamingTests COMMAND KiteM50WorldPartitionStreamingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_tests_properties(KiteM50WorldPartitionStreamingTests PROPERTIES LABELS "world;cpu;m50" TIMEOUT 120)

add_executable(KiteM50GPUInstancePreCullTests src/Test_M50GPUInstancePreCull.cpp)
target_link_libraries(KiteM50GPUInstancePreCullTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM50GPUInstancePreCullTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM50GPUInstancePreCullTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM50GPUInstancePreCullTests PRIVATE /FS)
endif()
add_test(NAME KiteM50GPUInstancePreCullTests COMMAND KiteM50GPUInstancePreCullTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_tests_properties(KiteM50GPUInstancePreCullTests PROPERTIES LABELS "world;cpu;m50" TIMEOUT 120)
foreach(backend IN ITEMS D3D12 Vulkan)
    add_test(NAME KiteM50GPUInstancePreCullTests_GPU_${backend}
        COMMAND KiteM50GPUInstancePreCullTests --gpu ${backend}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(KiteM50GPUInstancePreCullTests_GPU_${backend}
        PROPERTIES LABELS "world;gpu;m50;validation" TIMEOUT 360 RUN_SERIAL TRUE)
endforeach()

add_executable(KiteM51MaterialContractsAndImporterTests
    src/Test_M51MaterialContractsAndImporter.cpp
)
target_link_libraries(KiteM51MaterialContractsAndImporterTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM51MaterialContractsAndImporterTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51MaterialContractsAndImporterTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM51MaterialContractsAndImporterTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51MaterialContractsAndImporterTests
    COMMAND KiteM51MaterialContractsAndImporterTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51MaterialContractsAndImporterTests PROPERTIES LABELS "material;cooker;cpu;m51" TIMEOUT 120)

add_executable(KiteM51MaterialParallaxParityTests
    src/Test_M51MaterialParallaxParity.cpp
)
target_link_libraries(KiteM51MaterialParallaxParityTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM51MaterialParallaxParityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51MaterialParallaxParityTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM51MaterialParallaxParityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51MaterialParallaxParityTests
    COMMAND KiteM51MaterialParallaxParityTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51MaterialParallaxParityTests PROPERTIES LABELS "material;cpu;m51" TIMEOUT 120)
add_test(
    NAME KiteM51MaterialParallaxParityTests_GPU
    COMMAND KiteM51MaterialParallaxParityTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51MaterialParallaxParityTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)
add_test(
    NAME M52POMBudgetTests_GPU
    COMMAND KiteM51MaterialParallaxParityTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52POMBudgetTests_GPU PROPERTIES LABELS "material;gpu;m52;validation" TIMEOUT 360)

add_executable(KiteM51UEFidelityTests
    src/Test_M51UEFidelity.cpp
)
target_link_libraries(KiteM51UEFidelityTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM51UEFidelityTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51UEFidelityTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM51UEFidelityTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51UEFidelityTests
    COMMAND KiteM51UEFidelityTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51UEFidelityTests PROPERTIES LABELS "material;cpu;m51" TIMEOUT 180)
add_test(
    NAME KiteM51UEFidelityTests_GPU
    COMMAND KiteM51UEFidelityTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51UEFidelityTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)

add_executable(KiteM51TessellationAndTerrainSyncTests
    src/Test_M51TessellationAndTerrainSync.cpp
    src/Test_M51TessellationAndTerrainSync_GPU.cpp
    src/Test_M51TessellationAndTerrainSync_TerrainGPU.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
)
add_dependencies(KiteM51TessellationAndTerrainSyncTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM51TessellationAndTerrainSyncTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
)
target_link_libraries(KiteM51TessellationAndTerrainSyncTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM51TessellationAndTerrainSyncTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51TessellationAndTerrainSyncTests WITH_DXC)
endif()
add_custom_command(TARGET KiteM51TessellationAndTerrainSyncTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM51TessellationAndTerrainSyncTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM51TessellationAndTerrainSyncTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51TessellationAndTerrainSyncTests
    COMMAND KiteM51TessellationAndTerrainSyncTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51TessellationAndTerrainSyncTests PROPERTIES LABELS "plugins;terrain;material;cpu;m51" TIMEOUT 120)
add_test(
    NAME KiteM51TessellationAndTerrainSyncTests_GPU
    COMMAND KiteM51TessellationAndTerrainSyncTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51TessellationAndTerrainSyncTests_GPU PROPERTIES LABELS "plugins;terrain;material;gpu;m51;validation" TIMEOUT 360)

add_test(
    NAME M52TessellationBudgetTests_GPU
    COMMAND KiteM51TessellationAndTerrainSyncTests --m52-budget
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52TessellationBudgetTests_GPU PROPERTIES LABELS "material;gpu;m52;validation" TIMEOUT 360)

add_executable(KiteM51MaterialScorecardTests
    src/Test_M51MaterialScorecard.cpp
)
target_include_directories(KiteM51MaterialScorecardTests PRIVATE
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM51MaterialScorecardTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM51MaterialScorecardTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51MaterialScorecardTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM51MaterialScorecardTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51MaterialScorecardTests
    COMMAND KiteM51MaterialScorecardTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51MaterialScorecardTests PROPERTIES LABELS "material;cooker;cpu;m51" TIMEOUT 180)
add_test(
    NAME KiteM51MaterialScorecardTests_GPU
    COMMAND KiteM51MaterialScorecardTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51MaterialScorecardTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 600)

add_executable(KiteM51NaniteDisplacementSilhouetteTests
    src/Test_M51NaniteDisplacementSilhouette.cpp
)
target_link_libraries(KiteM51NaniteDisplacementSilhouetteTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM51NaniteDisplacementSilhouetteTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM51NaniteDisplacementSilhouetteTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM51NaniteDisplacementSilhouetteTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM51NaniteDisplacementSilhouetteTests
    COMMAND KiteM51NaniteDisplacementSilhouetteTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51NaniteDisplacementSilhouetteTests PROPERTIES LABELS "material;cpu;m51" TIMEOUT 180)
add_test(
    NAME KiteM51NaniteDisplacementSilhouetteTests_GPU
    COMMAND KiteM51NaniteDisplacementSilhouetteTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM51NaniteDisplacementSilhouetteTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)

if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    add_executable(KiteM51StudioPreviewTests
        src/Test_M51StudioPreview.cpp
    )
    target_link_libraries(KiteM51StudioPreviewTests PRIVATE
        Kite::Engine
        Kite::EditorUI
    )
    target_compile_definitions(KiteM51StudioPreviewTests PRIVATE
        KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        KITE_HAS_EDITOR_UI=1
    )
    if(KITE_BUILD_SHARED_ENGINE)
        kite_stage_runtime_dlls(KiteM51StudioPreviewTests WITH_DXC)
    endif()
    if(MSVC)
        target_compile_options(KiteM51StudioPreviewTests PRIVATE /FS)
    endif()
    add_test(
        NAME KiteM51StudioPreviewTests
        COMMAND KiteM51StudioPreviewTests --cpu-only
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM51StudioPreviewTests PROPERTIES LABELS "material;cpu;m51" TIMEOUT 180)
    add_test(
        NAME KiteM51StudioPreviewTests_GPU
        COMMAND KiteM51StudioPreviewTests --gpu
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_tests_properties(KiteM51StudioPreviewTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)
endif()

add_executable(KiteMasterMaterialsAndFabImportTests
    src/Test_MasterMaterialsAndFabImport.cpp
)
target_link_libraries(KiteMasterMaterialsAndFabImportTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteMasterMaterialsAndFabImportTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteMasterMaterialsAndFabImportTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteMasterMaterialsAndFabImportTests PRIVATE /FS)
endif()
add_test(
    NAME KiteMasterMaterialsAndFabImportTests
    COMMAND KiteMasterMaterialsAndFabImportTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMasterMaterialsAndFabImportTests PROPERTIES LABELS "material;cooker;cpu;m51" TIMEOUT 180)
add_test(
    NAME KiteMasterMaterialsAndFabImportTests_GPU
    COMMAND KiteMasterMaterialsAndFabImportTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMasterMaterialsAndFabImportTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)

add_executable(KiteMaterialCollectionsAndDynamicInstancesTests
    src/Test_MaterialCollectionsAndDynamicInstances.cpp
)
target_link_libraries(KiteMaterialCollectionsAndDynamicInstancesTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteMaterialCollectionsAndDynamicInstancesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteMaterialCollectionsAndDynamicInstancesTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteMaterialCollectionsAndDynamicInstancesTests PRIVATE /FS)
endif()
add_test(
    NAME KiteMaterialCollectionsAndDynamicInstancesTests
    COMMAND KiteMaterialCollectionsAndDynamicInstancesTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMaterialCollectionsAndDynamicInstancesTests PROPERTIES LABELS "material;cooker;cpu;m51" TIMEOUT 180)
add_test(
    NAME KiteMaterialCollectionsAndDynamicInstancesTests_GPU
    COMMAND KiteMaterialCollectionsAndDynamicInstancesTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteMaterialCollectionsAndDynamicInstancesTests_GPU PROPERTIES LABELS "material;gpu;m51;validation" TIMEOUT 360)

add_executable(M52MaterialLayersTests
    src/Test_M52MaterialLayers.cpp
)
target_link_libraries(M52MaterialLayersTests PRIVATE Kite::Engine)
target_compile_definitions(M52MaterialLayersTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52MaterialLayersTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52MaterialLayersTests PRIVATE /FS)
endif()
add_test(
    NAME M52MaterialLayersTests
    COMMAND M52MaterialLayersTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52MaterialLayersTests PROPERTIES LABELS "m52;material;cpu" TIMEOUT 120)

add_executable(M52InstanceLayerStackTests
    src/Test_M52InstanceLayerStack.cpp
)
target_link_libraries(M52InstanceLayerStackTests PRIVATE Kite::Engine)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(M52InstanceLayerStackTests PRIVATE Kite::EditorUI)
    target_compile_definitions(M52InstanceLayerStackTests PRIVATE KITE_HAS_EDITOR_UI=1)
endif()
target_compile_definitions(M52InstanceLayerStackTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52InstanceLayerStackTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52InstanceLayerStackTests PRIVATE /FS)
endif()
add_test(
    NAME M52InstanceLayerStackTests
    COMMAND M52InstanceLayerStackTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52InstanceLayerStackTests PROPERTIES LABELS "m52;material;cpu" TIMEOUT 180)

add_executable(M52ShaderDiagnosticsTests
    src/Test_M52ShaderDiagnostics.cpp
)
target_link_libraries(M52ShaderDiagnosticsTests PRIVATE Kite::Engine)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(M52ShaderDiagnosticsTests PRIVATE Kite::EditorUI)
    target_compile_definitions(M52ShaderDiagnosticsTests PRIVATE KITE_HAS_EDITOR_UI=1)
endif()
target_compile_definitions(M52ShaderDiagnosticsTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52ShaderDiagnosticsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52ShaderDiagnosticsTests PRIVATE /FS)
endif()
add_test(
    NAME M52ShaderDiagnosticsTests
    COMMAND M52ShaderDiagnosticsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52ShaderDiagnosticsTests PROPERTIES LABELS "m52;material;cpu" TIMEOUT 180)

add_executable(M52AuthoringRuntimeTests
    src/Test_M52AuthoringRuntime.cpp
)
target_link_libraries(M52AuthoringRuntimeTests PRIVATE Kite::Engine)
if(KITE_BUILD_EDITOR AND TARGET KiteEditorUI)
    target_link_libraries(M52AuthoringRuntimeTests PRIVATE Kite::EditorUI)
    target_compile_definitions(M52AuthoringRuntimeTests PRIVATE KITE_HAS_EDITOR_UI=1)
endif()
target_compile_definitions(M52AuthoringRuntimeTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52AuthoringRuntimeTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52AuthoringRuntimeTests PRIVATE /FS)
endif()
add_test(
    NAME M52AuthoringRuntimeTests
    COMMAND M52AuthoringRuntimeTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52AuthoringRuntimeTests PROPERTIES LABELS "m52;material;cpu" TIMEOUT 120)
add_test(
    NAME M52AuthoringRuntimeTests_GPU
    COMMAND M52AuthoringRuntimeTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52AuthoringRuntimeTests_GPU PROPERTIES LABELS "m52;material;gpu;validation" TIMEOUT 360)

add_executable(M52StreamingResidencyTests
    src/Test_M52StreamingResidency.cpp
)
target_link_libraries(M52StreamingResidencyTests PRIVATE Kite::Engine Kite::Cooker)
target_compile_definitions(M52StreamingResidencyTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52StreamingResidencyTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52StreamingResidencyTests PRIVATE /FS)
endif()
add_test(
    NAME M52StreamingResidencyTests
    COMMAND M52StreamingResidencyTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52StreamingResidencyTests PROPERTIES LABELS "m52;material;world;cpu" TIMEOUT 120)
add_test(
    NAME M52StreamingResidencyTests_GPU
    COMMAND M52StreamingResidencyTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52StreamingResidencyTests_GPU PROPERTIES LABELS "m52;material;world;gpu;validation" TIMEOUT 360 RUN_SERIAL TRUE)

add_executable(M52LegacyCompatibilityTests
    src/Test_M52LegacyCompatibility.cpp
)
target_link_libraries(M52LegacyCompatibilityTests PRIVATE Kite::Engine Kite::Cooker)
target_compile_definitions(M52LegacyCompatibilityTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52LegacyCompatibilityTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52LegacyCompatibilityTests PRIVATE /FS)
endif()
add_test(
    NAME M52LegacyCompatibilityTests
    COMMAND M52LegacyCompatibilityTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52LegacyCompatibilityTests PROPERTIES LABELS "m52;material;cooker;cpu" TIMEOUT 180)

add_executable(M52ExportAndShippingTests
    src/Test_M52ExportAndShipping.cpp
)
target_link_libraries(M52ExportAndShippingTests PRIVATE Kite::Engine Kite::Cooker)
target_compile_definitions(M52ExportAndShippingTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(M52ExportAndShippingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(M52ExportAndShippingTests PRIVATE /FS)
endif()
add_test(
    NAME M52ExportAndShippingTests
    COMMAND M52ExportAndShippingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52ExportAndShippingTests PROPERTIES LABELS "m52;material;cooker;cpu" TIMEOUT 360)
add_test(
    NAME M52ExportAndShippingTests_GPU
    COMMAND M52ExportAndShippingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(M52ExportAndShippingTests_GPU PROPERTIES LABELS "m52;material;cooker;gpu;validation" TIMEOUT 360 RUN_SERIAL TRUE)

add_executable(KiteM54PerformanceContractsTests
    src/Test_M54PerformanceContracts.cpp
)
target_link_libraries(KiteM54PerformanceContractsTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM54PerformanceContractsTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM54PerformanceContractsTests)
endif()
if(MSVC)
    target_compile_options(KiteM54PerformanceContractsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM54PerformanceContractsTests
    COMMAND KiteM54PerformanceContractsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54PerformanceContractsTests PROPERTIES LABELS "m54;performance;cpu" TIMEOUT 120)

add_executable(KiteM54ExtractionAndStreamingTests
    src/Test_M54ExtractionAndStreaming.cpp
)
target_link_libraries(KiteM54ExtractionAndStreamingTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM54ExtractionAndStreamingTests PRIVATE KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM54ExtractionAndStreamingTests)
endif()
if(MSVC)
    target_compile_options(KiteM54ExtractionAndStreamingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM54ExtractionAndStreamingTests
    COMMAND KiteM54ExtractionAndStreamingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54ExtractionAndStreamingTests PROPERTIES LABELS "m54;performance;world;cpu" TIMEOUT 120)

add_executable(KiteM54BindlessMaterialAndTerrainTests
    src/Test_M54BindlessMaterialAndTerrain.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
)
add_dependencies(KiteM54BindlessMaterialAndTerrainTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM54BindlessMaterialAndTerrainTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM54BindlessMaterialAndTerrainTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM54BindlessMaterialAndTerrainTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM54BindlessMaterialAndTerrainTests WITH_DXC)
endif()
add_custom_command(TARGET KiteM54BindlessMaterialAndTerrainTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM54BindlessMaterialAndTerrainTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM54BindlessMaterialAndTerrainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM54BindlessMaterialAndTerrainTests
    COMMAND KiteM54BindlessMaterialAndTerrainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54BindlessMaterialAndTerrainTests PROPERTIES LABELS "m54;material;terrain;cpu" TIMEOUT 120)
add_test(
    NAME KiteM54BindlessMaterialAndTerrainTests_GPU
    COMMAND KiteM54BindlessMaterialAndTerrainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54BindlessMaterialAndTerrainTests_GPU PROPERTIES LABELS "m54;material;terrain;gpu;validation" TIMEOUT 360)

add_executable(KiteM54RenderPolicyAndAliasingTests
    src/Test_M54RenderPolicyAndAliasing.cpp
)
target_link_libraries(KiteM54RenderPolicyAndAliasingTests PRIVATE Kite::Engine)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM54RenderPolicyAndAliasingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM54RenderPolicyAndAliasingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM54RenderPolicyAndAliasingTests
    COMMAND KiteM54RenderPolicyAndAliasingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54RenderPolicyAndAliasingTests PROPERTIES LABELS "m54;renderer;policy;cpu" TIMEOUT 120)
add_test(
    NAME KiteM54RenderPolicyAndAliasingTests_GPU
    COMMAND KiteM54RenderPolicyAndAliasingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54RenderPolicyAndAliasingTests_GPU PROPERTIES LABELS "m54;renderer;policy;aliasing;gpu;validation" TIMEOUT 360)

add_executable(KiteM54TerrainRVTTests
    src/Test_M54TerrainRVT.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainer.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainContainerStream.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainHLOD.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainLayerStack.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/src/TerrainMaterialAssetSync.cpp
)
add_dependencies(KiteM54TerrainRVTTests
    KiteTestTerrainRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM54TerrainRVTTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Terrain/Runtime/include"
    "${CMAKE_SOURCE_DIR}/ThirdParty/glfw/deps"
)
target_link_libraries(KiteM54TerrainRVTTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM54TerrainRVTTests PRIVATE
    KITE_TEST_TERRAIN_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestTerrainRuntimeDll>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM54TerrainRVTTests WITH_DXC)
endif()
add_custom_command(TARGET KiteM54TerrainRVTTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM54TerrainRVTTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM54TerrainRVTTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM54TerrainRVTTests
    COMMAND KiteM54TerrainRVTTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54TerrainRVTTests PROPERTIES LABELS "m54;terrain;rvt;cpu" TIMEOUT 120)
add_test(
    NAME KiteM54TerrainRVTTests_GPU
    COMMAND KiteM54TerrainRVTTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM54TerrainRVTTests_GPU PROPERTIES LABELS "m54;terrain;rvt;gpu;validation" TIMEOUT 360)

add_executable(KiteM53CapabilityProbeTests
    src/Test_M53CapabilityProbe.cpp
)
target_link_libraries(KiteM53CapabilityProbeTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53CapabilityProbeTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53CapabilityProbeTests)
endif()
if(MSVC)
    target_compile_options(KiteM53CapabilityProbeTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53CapabilityProbeTests
    COMMAND KiteM53CapabilityProbeTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CapabilityProbeTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 60)

add_executable(KiteM53SchemaV2Tests
    src/Test_M53SchemaV2.cpp
)
target_link_libraries(KiteM53SchemaV2Tests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53SchemaV2Tests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53SchemaV2Tests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53SchemaV2Tests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53SchemaV2Tests
    COMMAND KiteM53SchemaV2Tests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SchemaV2Tests PROPERTIES LABELS "m53;material;schema;cpu" TIMEOUT 60)

add_executable(KiteM53BaselineAndLedgerTests
    src/Test_M53BaselineAndLedger.cpp
)
target_link_libraries(KiteM53BaselineAndLedgerTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53BaselineAndLedgerTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53BaselineAndLedgerTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53BaselineAndLedgerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53BaselineAndLedgerTests
    COMMAND KiteM53BaselineAndLedgerTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53BaselineAndLedgerTests PROPERTIES LABELS "m53;material;ledger;cpu" TIMEOUT 120)
add_test(
    NAME KiteM53BaselineAndLedgerTests_GPU
    COMMAND KiteM53BaselineAndLedgerTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53BaselineAndLedgerTests_GPU PROPERTIES LABELS "m53;material;baseline;gpu;validation" TIMEOUT 300)

add_executable(KiteM53BindlessHeapTests
    src/Test_M53BindlessHeap.cpp
)
target_link_libraries(KiteM53BindlessHeapTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53BindlessHeapTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53BindlessHeapTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53BindlessHeapTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53BindlessHeapTests
    COMMAND KiteM53BindlessHeapTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53BindlessHeapTests PROPERTIES LABELS "m53;rhi;bindless;cpu" TIMEOUT 60)
add_test(
    NAME KiteM53BindlessHeapTests_GPU
    COMMAND KiteM53BindlessHeapTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53BindlessHeapTests_GPU PROPERTIES LABELS "m53;rhi;bindless;gpu;validation" TIMEOUT 240)

add_executable(KiteM53TextureObjectsTests
    src/Test_M53TextureObjects.cpp
)
target_link_libraries(KiteM53TextureObjectsTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53TextureObjectsTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53TextureObjectsTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53TextureObjectsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53TextureObjectsTests
    COMMAND KiteM53TextureObjectsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TextureObjectsTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 120)

add_executable(KiteM53TextureSamplingTests
    src/Test_M53TextureSampling.cpp
)
target_link_libraries(KiteM53TextureSamplingTests PRIVATE Kite::Engine)
target_compile_definitions(KiteM53TextureSamplingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53TextureSamplingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53TextureSamplingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53TextureSamplingTests
    COMMAND KiteM53TextureSamplingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TextureSamplingTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53TextureSamplingTests_GPU
    COMMAND KiteM53TextureSamplingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TextureSamplingTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 300)

add_executable(KiteM53TextureBudget16Tests
    src/Test_M53TextureBudget16.cpp
)
target_link_libraries(KiteM53TextureBudget16Tests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53TextureBudget16Tests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53TextureBudget16Tests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53TextureBudget16Tests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53TextureBudget16Tests
    COMMAND KiteM53TextureBudget16Tests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TextureBudget16Tests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53TextureBudget16Tests_GPU
    COMMAND KiteM53TextureBudget16Tests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TextureBudget16Tests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 300)

add_executable(KiteM53CustomHLSLTests
    src/Test_MaterialCustomHLSL.cpp
)
target_link_libraries(KiteM53CustomHLSLTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53CustomHLSLTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53CustomHLSLTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53CustomHLSLTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53CustomHLSLTests
    COMMAND KiteM53CustomHLSLTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomHLSLTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53CustomHLSLTests_GPU
    COMMAND KiteM53CustomHLSLTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomHLSLTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 300)

add_executable(KiteM53SwitchesAndDerivativesTests
    src/Test_MaterialSwitchesAndDerivatives.cpp
)
target_link_libraries(KiteM53SwitchesAndDerivativesTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53SwitchesAndDerivativesTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53SwitchesAndDerivativesTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53SwitchesAndDerivativesTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53SwitchesAndDerivativesTests
    COMMAND KiteM53SwitchesAndDerivativesTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SwitchesAndDerivativesTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53SwitchesAndDerivativesTests_GPU
    COMMAND KiteM53SwitchesAndDerivativesTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SwitchesAndDerivativesTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53CustomUVAndInstanceDataTests
    src/Test_MaterialCustomUVAndInstanceData.cpp
)
target_link_libraries(KiteM53CustomUVAndInstanceDataTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53CustomUVAndInstanceDataTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53CustomUVAndInstanceDataTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53CustomUVAndInstanceDataTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53CustomUVAndInstanceDataTests
    COMMAND KiteM53CustomUVAndInstanceDataTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomUVAndInstanceDataTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53CustomUVAndInstanceDataTests_GPU
    COMMAND KiteM53CustomUVAndInstanceDataTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomUVAndInstanceDataTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53ShadingModelsAndGBufferTests
    src/Test_ShadingModelsAndGBufferMeta.cpp
)
target_link_libraries(KiteM53ShadingModelsAndGBufferTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53ShadingModelsAndGBufferTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53ShadingModelsAndGBufferTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53ShadingModelsAndGBufferTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53ShadingModelsAndGBufferTests
    COMMAND KiteM53ShadingModelsAndGBufferTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53ShadingModelsAndGBufferTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53ShadingModelsAndGBufferTests_GPU
    COMMAND KiteM53ShadingModelsAndGBufferTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53ShadingModelsAndGBufferTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53EnergyCompAndFromExpressionTests
    src/Test_EnergyCompAndFromExpression.cpp
)
target_link_libraries(KiteM53EnergyCompAndFromExpressionTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53EnergyCompAndFromExpressionTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53EnergyCompAndFromExpressionTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53EnergyCompAndFromExpressionTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53EnergyCompAndFromExpressionTests
    COMMAND KiteM53EnergyCompAndFromExpressionTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53EnergyCompAndFromExpressionTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53EnergyCompAndFromExpressionTests_GPU
    COMMAND KiteM53EnergyCompAndFromExpressionTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53EnergyCompAndFromExpressionTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53SubsurfaceProfileTests
    src/Test_SubsurfaceProfile.cpp
)
target_link_libraries(KiteM53SubsurfaceProfileTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53SubsurfaceProfileTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53SubsurfaceProfileTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53SubsurfaceProfileTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53SubsurfaceProfileTests
    COMMAND KiteM53SubsurfaceProfileTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SubsurfaceProfileTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53SubsurfaceProfileTests_GPU
    COMMAND KiteM53SubsurfaceProfileTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SubsurfaceProfileTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53EyeShadingTests
    src/Test_EyeShading.cpp
)
target_link_libraries(KiteM53EyeShadingTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53EyeShadingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53EyeShadingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53EyeShadingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53EyeShadingTests
    COMMAND KiteM53EyeShadingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53EyeShadingTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53EyeShadingTests_GPU
    COMMAND KiteM53EyeShadingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53EyeShadingTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53HairShadingTests
    src/Test_HairShading.cpp
)
target_link_libraries(KiteM53HairShadingTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53HairShadingTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53HairShadingTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53HairShadingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53HairShadingTests
    COMMAND KiteM53HairShadingTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53HairShadingTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53HairShadingTests_GPU
    COMMAND KiteM53HairShadingTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53HairShadingTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53SingleLayerWaterTests
    src/Test_SingleLayerWater.cpp
)
target_link_libraries(KiteM53SingleLayerWaterTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53SingleLayerWaterTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53SingleLayerWaterTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53SingleLayerWaterTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53SingleLayerWaterTests
    COMMAND KiteM53SingleLayerWaterTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SingleLayerWaterTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53SingleLayerWaterTests_GPU
    COMMAND KiteM53SingleLayerWaterTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53SingleLayerWaterTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53TranslucencyBlendAndSortTests
    src/Test_TranslucencyBlendAndSort.cpp
)
target_link_libraries(KiteM53TranslucencyBlendAndSortTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53TranslucencyBlendAndSortTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53TranslucencyBlendAndSortTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53TranslucencyBlendAndSortTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53TranslucencyBlendAndSortTests
    COMMAND KiteM53TranslucencyBlendAndSortTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TranslucencyBlendAndSortTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53TranslucencyBlendAndSortTests_GPU
    COMMAND KiteM53TranslucencyBlendAndSortTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TranslucencyBlendAndSortTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53TranslucencyLightingAndAfterDOFTests
    src/Test_TranslucencyLightingAndAfterDOF.cpp
)
target_link_libraries(KiteM53TranslucencyLightingAndAfterDOFTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53TranslucencyLightingAndAfterDOFTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53TranslucencyLightingAndAfterDOFTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53TranslucencyLightingAndAfterDOFTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53TranslucencyLightingAndAfterDOFTests
    COMMAND KiteM53TranslucencyLightingAndAfterDOFTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TranslucencyLightingAndAfterDOFTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53TranslucencyLightingAndAfterDOFTests_GPU
    COMMAND KiteM53TranslucencyLightingAndAfterDOFTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53TranslucencyLightingAndAfterDOFTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53ThinTranslucentTests
    src/Test_ThinTranslucent.cpp
)
target_link_libraries(KiteM53ThinTranslucentTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53ThinTranslucentTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53ThinTranslucentTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53ThinTranslucentTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53ThinTranslucentTests
    COMMAND KiteM53ThinTranslucentTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53ThinTranslucentTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53ThinTranslucentTests_GPU
    COMMAND KiteM53ThinTranslucentTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53ThinTranslucentTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53CustomDepthAndStencilTests
    src/Test_CustomDepthAndStencil.cpp
)
target_link_libraries(KiteM53CustomDepthAndStencilTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53CustomDepthAndStencilTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53CustomDepthAndStencilTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53CustomDepthAndStencilTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53CustomDepthAndStencilTests
    COMMAND KiteM53CustomDepthAndStencilTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomDepthAndStencilTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53CustomDepthAndStencilTests_GPU
    COMMAND KiteM53CustomDepthAndStencilTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CustomDepthAndStencilTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53PostProcessDomainTests
    src/Test_PostProcessDomain.cpp
)
target_link_libraries(KiteM53PostProcessDomainTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53PostProcessDomainTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53PostProcessDomainTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53PostProcessDomainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53PostProcessDomainTests
    COMMAND KiteM53PostProcessDomainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53PostProcessDomainTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53PostProcessDomainTests_GPU
    COMMAND KiteM53PostProcessDomainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53PostProcessDomainTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53DeferredDecalDomainTests
    src/Test_DeferredDecalDomain.cpp
)
target_link_libraries(KiteM53DeferredDecalDomainTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53DeferredDecalDomainTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53DeferredDecalDomainTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53DeferredDecalDomainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53DeferredDecalDomainTests
    COMMAND KiteM53DeferredDecalDomainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53DeferredDecalDomainTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53DeferredDecalDomainTests_GPU
    COMMAND KiteM53DeferredDecalDomainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53DeferredDecalDomainTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53LightFunctionDomainTests
    src/Test_LightFunctionDomain.cpp
)
target_link_libraries(KiteM53LightFunctionDomainTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53LightFunctionDomainTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53LightFunctionDomainTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53LightFunctionDomainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53LightFunctionDomainTests
    COMMAND KiteM53LightFunctionDomainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53LightFunctionDomainTests PROPERTIES LABELS "m53;material;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53LightFunctionDomainTests_GPU
    COMMAND KiteM53LightFunctionDomainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53LightFunctionDomainTests_GPU PROPERTIES LABELS "m53;material;gpu;validation" TIMEOUT 420)

add_executable(KiteM53UIDomainTests
    src/Test_UIDomain.cpp
)
target_link_libraries(KiteM53UIDomainTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53UIDomainTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53UIDomainTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53UIDomainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53UIDomainTests
    COMMAND KiteM53UIDomainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53UIDomainTests PROPERTIES LABELS "m53;material;ui;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53UIDomainTests_GPU
    COMMAND KiteM53UIDomainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53UIDomainTests_GPU PROPERTIES LABELS "m53;material;ui;gpu;validation" TIMEOUT 420)

add_executable(KiteM53VolumeDomainTests
    src/Test_VolumeDomain.cpp
)
target_link_libraries(KiteM53VolumeDomainTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53VolumeDomainTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53VolumeDomainTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53VolumeDomainTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53VolumeDomainTests
    COMMAND KiteM53VolumeDomainTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53VolumeDomainTests PROPERTIES LABELS "m53;material;volume;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53VolumeDomainTests_GPU
    COMMAND KiteM53VolumeDomainTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53VolumeDomainTests_GPU PROPERTIES LABELS "m53;material;volume;gpu;validation" TIMEOUT 420)

add_executable(KiteM53UsageFlagsAndLedgerTests
    src/Test_UsageFlagsAndLedger.cpp
    ${CMAKE_SOURCE_DIR}/Editor/UI/src/MaterialUsageEditorService.cpp
)
target_include_directories(KiteM53UsageFlagsAndLedgerTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Editor/UI/include
)
target_link_libraries(KiteM53UsageFlagsAndLedgerTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53UsageFlagsAndLedgerTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53UsageFlagsAndLedgerTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53UsageFlagsAndLedgerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53UsageFlagsAndLedgerTests
    COMMAND KiteM53UsageFlagsAndLedgerTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53UsageFlagsAndLedgerTests PROPERTIES LABELS "m53;material;usage;cpu" TIMEOUT 240)
add_test(
    NAME KiteM53UsageFlagsAndLedgerTests_GPU
    COMMAND KiteM53UsageFlagsAndLedgerTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53UsageFlagsAndLedgerTests_GPU PROPERTIES LABELS "m53;material;usage;gpu;validation" TIMEOUT 420)

add_executable(KiteM53MaterialDebugViewTests
    src/Test_MaterialDebugViews.cpp
)
target_link_libraries(KiteM53MaterialDebugViewTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53MaterialDebugViewTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53MaterialDebugViewTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53MaterialDebugViewTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53MaterialDebugViewTests
    COMMAND KiteM53MaterialDebugViewTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53MaterialDebugViewTests PROPERTIES LABELS "m53;material;debug;cpu" TIMEOUT 120)
add_test(
    NAME KiteM53MaterialDebugViewTests_GPU
    COMMAND KiteM53MaterialDebugViewTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53MaterialDebugViewTests_GPU PROPERTIES LABELS "m53;material;debug;gpu;validation" TIMEOUT 300)

add_executable(KiteM53MaterialStudioAndAnalyzerTests
    src/Test_MaterialStudioAndAnalyzer.cpp
    ${CMAKE_SOURCE_DIR}/Editor/UI/src/MaterialPreviewScheduler.cpp
)
target_include_directories(KiteM53MaterialStudioAndAnalyzerTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Editor/UI/include
)
target_link_libraries(KiteM53MaterialStudioAndAnalyzerTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53MaterialStudioAndAnalyzerTests)
endif()
if(MSVC)
    target_compile_options(KiteM53MaterialStudioAndAnalyzerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53MaterialStudioAndAnalyzerTests
    COMMAND KiteM53MaterialStudioAndAnalyzerTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53MaterialStudioAndAnalyzerTests PROPERTIES LABELS "m53;material;studio;cpu" TIMEOUT 120)

add_executable(KiteM53HeroGalleryTests
    src/Test_HeroGalleryAcceptance.cpp
)
target_link_libraries(KiteM53HeroGalleryTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53HeroGalleryTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53HeroGalleryTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53HeroGalleryTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53HeroGalleryTests
    COMMAND KiteM53HeroGalleryTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53HeroGalleryTests PROPERTIES LABELS "m53;material;hero;cpu" TIMEOUT 120)
add_test(
    NAME KiteM53HeroGalleryTests_GPU
    COMMAND KiteM53HeroGalleryTests --gpu
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53HeroGalleryTests_GPU PROPERTIES LABELS "m53;material;hero;gpu;validation" TIMEOUT 300)

add_executable(KiteM53CombinedTimingAndSoakTests
    src/Test_CombinedTimingAndSoak.cpp
)
target_link_libraries(KiteM53CombinedTimingAndSoakTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM53CombinedTimingAndSoakTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53CombinedTimingAndSoakTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53CombinedTimingAndSoakTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53CombinedTimingAndSoakTests
    COMMAND KiteM53CombinedTimingAndSoakTests --cpu-only
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CombinedTimingAndSoakTests PROPERTIES LABELS "m53;material;soak;cpu" TIMEOUT 120)
add_test(
    NAME KiteM53CombinedTimingAndSoakTests_GPU
    COMMAND KiteM53CombinedTimingAndSoakTests --gpu --warmup 8 --frames 32 --soak-frames 40
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53CombinedTimingAndSoakTests_GPU PROPERTIES LABELS "m53;material;soak;gpu;validation" TIMEOUT 300)

add_executable(KiteM53ClosureAuditTests
    src/Test_M53ClosureAudit.cpp
)
target_link_libraries(KiteM53ClosureAuditTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM53ClosureAuditTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM53ClosureAuditTests WITH_DXC)
endif()
if(MSVC)
    target_compile_options(KiteM53ClosureAuditTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM53ClosureAuditTests
    COMMAND KiteM53ClosureAuditTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM53ClosureAuditTests PROPERTIES LABELS "m53;material;cooker;closure;cpu" TIMEOUT 180)

add_executable(KiteM61SoundCueAndVoiceTests
    src/Test_M61SoundCueAndVoice.cpp
)
target_link_libraries(KiteM61SoundCueAndVoiceTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM61SoundCueAndVoiceTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM61SoundCueAndVoiceTests)
endif()
if(MSVC)
    target_compile_options(KiteM61SoundCueAndVoiceTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM61SoundCueAndVoiceTests
    COMMAND KiteM61SoundCueAndVoiceTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM61SoundCueAndVoiceTests PROPERTIES LABELS "m61;audio;cpu" TIMEOUT 120)

add_executable(KiteM61AcousticsAndOcclusionTests
    src/Test_M61AcousticsAndOcclusion.cpp
)
target_link_libraries(KiteM61AcousticsAndOcclusionTests PRIVATE
    Kite::Engine
)
target_compile_definitions(KiteM61AcousticsAndOcclusionTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM61AcousticsAndOcclusionTests)
endif()
if(MSVC)
    target_compile_options(KiteM61AcousticsAndOcclusionTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM61AcousticsAndOcclusionTests
    COMMAND KiteM61AcousticsAndOcclusionTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM61AcousticsAndOcclusionTests PROPERTIES LABELS "m61;audio;cpu" TIMEOUT 120)

add_executable(KiteM61AudioCookerAndBridgeTests
    src/Test_M61AudioCookerAndBridge.cpp
)
target_link_libraries(KiteM61AudioCookerAndBridgeTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
target_compile_definitions(KiteM61AudioCookerAndBridgeTests PRIVATE
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM61AudioCookerAndBridgeTests)
endif()
if(MSVC)
    target_compile_options(KiteM61AudioCookerAndBridgeTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM61AudioCookerAndBridgeTests
    COMMAND KiteM61AudioCookerAndBridgeTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM61AudioCookerAndBridgeTests PROPERTIES LABELS "m61;audio;cooker;cpu" TIMEOUT 120)

add_executable(KiteM62WeatherCoreTests
    src/Test_M62WeatherCore.cpp
)
target_include_directories(KiteM62WeatherCoreTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
)
target_link_libraries(KiteM62WeatherCoreTests PRIVATE
    Kite::Engine
    Kite::PluginServices
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM62WeatherCoreTests)
endif()
if(MSVC)
    target_compile_options(KiteM62WeatherCoreTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM62WeatherCoreTests
    COMMAND KiteM62WeatherCoreTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM62WeatherCoreTests PROPERTIES LABELS "m62;weather;cpu" TIMEOUT 120)

# M62 SDK-Native Weather Plugin Test DLLs & Tests
add_library(KiteTestWeatherRuntimeDll SHARED
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/src/WeatherPluginRuntime.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/src/WeatherSimulation.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/src/WeatherVolumes.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/src/WeatherLightning.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/src/WeatherRuntimeExports.cpp
)
target_include_directories(KiteTestWeatherRuntimeDll PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/include"
)
target_link_libraries(KiteTestWeatherRuntimeDll PRIVATE
    Kite::RuntimeHost
)
target_compile_definitions(KiteTestWeatherRuntimeDll PRIVATE
    KITE_PLUGIN_ID="kite.weather"
    KITE_PLUGIN_MODULE_NAME="WeatherRuntime"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
)
if(MSVC)
    target_compile_options(KiteTestWeatherRuntimeDll PRIVATE /FS)
endif()

add_executable(KiteM62WeatherPluginTests
    src/Test_M62WeatherPlugin.cpp
)
add_dependencies(KiteM62WeatherPluginTests
    KiteTestWeatherRuntimeDll
    KiteRuntimeHost
)
target_include_directories(KiteM62WeatherPluginTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
    ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/include
)
target_link_libraries(KiteM62WeatherPluginTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM62WeatherPluginTests PRIVATE
    KITE_TEST_WEATHER_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestWeatherRuntimeDll>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM62WeatherPluginTests)
endif()
add_custom_command(TARGET KiteM62WeatherPluginTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteTestWeatherRuntimeDll>"
        "$<TARGET_FILE_DIR:KiteM62WeatherPluginTests>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM62WeatherPluginTests>"
)
if(MSVC)
    target_compile_options(KiteM62WeatherPluginTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM62WeatherPluginTests
    COMMAND KiteM62WeatherPluginTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM62WeatherPluginTests PROPERTIES LABELS "plugins;weather;m62;cpu" TIMEOUT 120)

add_executable(KiteM62WeatherCouplingTests
    src/Test_M62WeatherCoupling.cpp
)
target_include_directories(KiteM62WeatherCouplingTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
)
target_link_libraries(KiteM62WeatherCouplingTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM62WeatherCouplingTests)
endif()
if(MSVC)
    target_compile_options(KiteM62WeatherCouplingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM62WeatherCouplingTests
    COMMAND KiteM62WeatherCouplingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM62WeatherCouplingTests PROPERTIES LABELS "plugins;weather;m62;cpu" TIMEOUT 120)

add_library(KiteTestWeatherEditorDll SHARED
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Editor/src/WeatherPluginEditor.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Editor/src/WeatherStudioPanel.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Editor/src/WeatherDebugOverlay.cpp
)
target_include_directories(KiteTestWeatherEditorDll PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/include"
)
target_link_libraries(KiteTestWeatherEditorDll PRIVATE
    Kite::EditorHost
    KiteTestWeatherRuntimeDll
)
target_compile_definitions(KiteTestWeatherEditorDll PRIVATE
    KITE_PLUGIN_ID="kite.weather"
    KITE_PLUGIN_MODULE_NAME="WeatherEditor"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
)
if(MSVC)
    target_compile_options(KiteTestWeatherEditorDll PRIVATE /FS)
endif()

add_executable(KiteM62WeatherCookerAndEditorTests
    src/Test_M62WeatherCookerAndEditor.cpp
)
add_dependencies(KiteM62WeatherCookerAndEditorTests
    KiteTestWeatherRuntimeDll
    KiteTestWeatherEditorDll
    KiteRuntimeHost
    KiteEditorHost
)
target_include_directories(KiteM62WeatherCookerAndEditorTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
    ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
    ${CMAKE_SOURCE_DIR}/Engine/Cooker/include
    ${CMAKE_SOURCE_DIR}/Plugins/Weather/Runtime/include
)
target_link_libraries(KiteM62WeatherCookerAndEditorTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
    Kite::EditorHost
)
target_compile_definitions(KiteM62WeatherCookerAndEditorTests PRIVATE
    KITE_TEST_WEATHER_RUNTIME_DLL_PATH="$<TARGET_FILE:KiteTestWeatherRuntimeDll>"
    KITE_TEST_WEATHER_EDITOR_DLL_PATH="$<TARGET_FILE:KiteTestWeatherEditorDll>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM62WeatherCookerAndEditorTests)
endif()
add_custom_command(TARGET KiteM62WeatherCookerAndEditorTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteTestWeatherRuntimeDll>"
        "$<TARGET_FILE_DIR:KiteM62WeatherCookerAndEditorTests>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteTestWeatherEditorDll>"
        "$<TARGET_FILE_DIR:KiteM62WeatherCookerAndEditorTests>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM62WeatherCookerAndEditorTests>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteEditorHost>"
        "$<TARGET_FILE_DIR:KiteM62WeatherCookerAndEditorTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM62WeatherCookerAndEditorTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM62WeatherCookerAndEditorTests
    COMMAND KiteM62WeatherCookerAndEditorTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM62WeatherCookerAndEditorTests PROPERTIES LABELS "plugins;weather;cooker;m62;cpu" TIMEOUT 120)

add_library(KiteTestNetENetRuntimeDll SHARED
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/Runtime/src/NetENetPluginRuntime.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/Runtime/src/ENetTransportBridge.cpp
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/callbacks.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/compress.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/host.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/list.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/packet.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/peer.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/protocol.c
    ${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/win32.c
)
target_include_directories(KiteTestNetENetRuntimeDll PRIVATE
    "${CMAKE_SOURCE_DIR}/Plugins/NetENet/ThirdParty/enet/include"
)
target_link_libraries(KiteTestNetENetRuntimeDll PRIVATE
    Kite::RuntimeHost
)
target_compile_definitions(KiteTestNetENetRuntimeDll PRIVATE
    KITE_PLUGIN_ID="kite.net.enet"
    KITE_PLUGIN_MODULE_NAME="NetENetRuntime"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
)
if(MSVC)
    target_compile_options(KiteTestNetENetRuntimeDll PRIVATE /FS)
endif()

add_executable(KiteM63TransportTests
    src/Test_M63Transport.cpp
)
add_dependencies(KiteM63TransportTests
    KiteRuntimeHost
    KiteTestNetENetRuntimeDll
)
target_include_directories(KiteM63TransportTests PRIVATE
    ${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include
    ${CMAKE_SOURCE_DIR}/Engine/PluginServices/include
)
target_link_libraries(KiteM63TransportTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM63TransportTests PRIVATE
    KITE_TEST_NET_ENET_DLL_PATH="$<TARGET_FILE:KiteTestNetENetRuntimeDll>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM63TransportTests)
endif()
add_custom_command(TARGET KiteM63TransportTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM63TransportTests>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:KiteTestNetENetRuntimeDll>"
        "$<TARGET_FILE_DIR:KiteM63TransportTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM63TransportTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM63TransportTests
    COMMAND KiteM63TransportTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM63TransportTests PROPERTIES LABELS "m63;network;cpu" TIMEOUT 120)

add_executable(KiteM63ReplicationTests
    src/Test_M63Replication.cpp
)
target_link_libraries(KiteM63ReplicationTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM63ReplicationTests)
endif()
if(MSVC)
    target_compile_options(KiteM63ReplicationTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM63ReplicationTests
    COMMAND KiteM63ReplicationTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM63ReplicationTests PROPERTIES LABELS "m63;network;cpu" TIMEOUT 120)

add_executable(KiteM63PredictionAndRpcTests
    src/Test_M63PredictionAndRpc.cpp
)
target_link_libraries(KiteM63PredictionAndRpcTests PRIVATE
    Kite::Engine
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM63PredictionAndRpcTests)
endif()
if(MSVC)
    target_compile_options(KiteM63PredictionAndRpcTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM63PredictionAndRpcTests
    COMMAND KiteM63PredictionAndRpcTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM63PredictionAndRpcTests PROPERTIES LABELS "m63;network;cpu" TIMEOUT 120)

add_executable(KiteM63NetworkCookerAndSoakTests
    src/Test_M63NetworkCookerAndSoak.cpp
)
target_link_libraries(KiteM63NetworkCookerAndSoakTests PRIVATE
    Kite::Engine
    Kite::Cooker
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM63NetworkCookerAndSoakTests)
endif()
if(MSVC)
    target_compile_options(KiteM63NetworkCookerAndSoakTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM63NetworkCookerAndSoakTests
    COMMAND KiteM63NetworkCookerAndSoakTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM63NetworkCookerAndSoakTests PROPERTIES LABELS "m63;network;cooker;cpu" TIMEOUT 120)

add_executable(KiteM65PluginHostHygieneTests
    src/Test_M65PluginHostHygiene.cpp
)
add_dependencies(KiteM65PluginHostHygieneTests KiteRuntimeHost)
target_include_directories(KiteM65PluginHostHygieneTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
)
target_link_libraries(KiteM65PluginHostHygieneTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM65PluginHostHygieneTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM65PluginHostHygieneTests)
endif()
add_custom_command(TARGET KiteM65PluginHostHygieneTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM65PluginHostHygieneTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM65PluginHostHygieneTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM65PluginHostHygieneTests
    COMMAND KiteM65PluginHostHygieneTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM65PluginHostHygieneTests PROPERTIES LABELS "m65;plugins;cpu" TIMEOUT 120)

add_executable(KiteM65HandleLookupBenchmarkTests
    src/Test_M65HandleLookupBenchmark.cpp
)
add_dependencies(KiteM65HandleLookupBenchmarkTests KiteRuntimeHost)
target_include_directories(KiteM65HandleLookupBenchmarkTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
)
target_link_libraries(KiteM65HandleLookupBenchmarkTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM65HandleLookupBenchmarkTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM65HandleLookupBenchmarkTests)
endif()
add_custom_command(TARGET KiteM65HandleLookupBenchmarkTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM65HandleLookupBenchmarkTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM65HandleLookupBenchmarkTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM65HandleLookupBenchmarkTests
    COMMAND KiteM65HandleLookupBenchmarkTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM65HandleLookupBenchmarkTests PROPERTIES LABELS "m65;plugins;cpu" TIMEOUT 120)

add_executable(KiteM65PodReflectionTests
    src/Test_M65PodReflection.cpp
)
add_dependencies(KiteM65PodReflectionTests KiteRuntimeHost)
target_include_directories(KiteM65PodReflectionTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
)
target_link_libraries(KiteM65PodReflectionTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM65PodReflectionTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM65PodReflectionTests)
endif()
add_custom_command(TARGET KiteM65PodReflectionTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM65PodReflectionTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM65PodReflectionTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM65PodReflectionTests
    COMMAND KiteM65PodReflectionTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM65PodReflectionTests PROPERTIES LABELS "m65;plugins;cpu" TIMEOUT 120)

add_executable(KiteM65ScriptContractAndTemplateTests
    src/Test_M65ScriptContractAndTemplate.cpp
)
add_dependencies(KiteM65ScriptContractAndTemplateTests KiteRuntimeHost KiteCooker)
target_include_directories(KiteM65ScriptContractAndTemplateTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
)
target_link_libraries(KiteM65ScriptContractAndTemplateTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
    Kite::Cooker
)
target_compile_definitions(KiteM65ScriptContractAndTemplateTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_COOKER_EXE="$<TARGET_FILE:KiteCooker>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM65ScriptContractAndTemplateTests)
endif()
add_custom_command(TARGET KiteM65ScriptContractAndTemplateTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM65ScriptContractAndTemplateTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM65ScriptContractAndTemplateTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM65ScriptContractAndTemplateTests
    COMMAND KiteM65ScriptContractAndTemplateTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM65ScriptContractAndTemplateTests PROPERTIES LABELS "m65;plugins;cpu" TIMEOUT 120)

add_executable(KiteM66VehicleAssemblyCoreTests
    src/Test_M66VehicleAssemblyCore.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
)
add_dependencies(KiteM66VehicleAssemblyCoreTests KiteRuntimeHost)
target_include_directories(KiteM66VehicleAssemblyCoreTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66VehicleAssemblyCoreTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66VehicleAssemblyCoreTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66VehicleAssemblyCoreTests)
endif()
add_custom_command(TARGET KiteM66VehicleAssemblyCoreTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66VehicleAssemblyCoreTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66VehicleAssemblyCoreTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66VehicleAssemblyCoreTests
    COMMAND KiteM66VehicleAssemblyCoreTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66VehicleAssemblyCoreTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM66PowertrainGraphTests
    src/Test_M66PowertrainGraph.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
)
add_dependencies(KiteM66PowertrainGraphTests KiteRuntimeHost)
target_include_directories(KiteM66PowertrainGraphTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66PowertrainGraphTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66PowertrainGraphTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66PowertrainGraphTests)
endif()
add_custom_command(TARGET KiteM66PowertrainGraphTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66PowertrainGraphTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66PowertrainGraphTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66PowertrainGraphTests
    COMMAND KiteM66PowertrainGraphTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66PowertrainGraphTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM66SuspensionTireAndBusTests
    src/Test_M66SuspensionTireAndBus.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelRuntime.cpp"
)
add_dependencies(KiteM66SuspensionTireAndBusTests KiteRuntimeHost)
target_include_directories(KiteM66SuspensionTireAndBusTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66SuspensionTireAndBusTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66SuspensionTireAndBusTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66SuspensionTireAndBusTests)
endif()
add_custom_command(TARGET KiteM66SuspensionTireAndBusTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66SuspensionTireAndBusTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66SuspensionTireAndBusTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66SuspensionTireAndBusTests
    COMMAND KiteM66SuspensionTireAndBusTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66SuspensionTireAndBusTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM66TrackedVehicleTests
    src/Test_M66TrackedVehicle.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackVisuals.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackRuntime.cpp"
)
add_dependencies(KiteM66TrackedVehicleTests KiteRuntimeHost)
target_include_directories(KiteM66TrackedVehicleTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66TrackedVehicleTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66TrackedVehicleTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66TrackedVehicleTests)
endif()
add_custom_command(TARGET KiteM66TrackedVehicleTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66TrackedVehicleTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66TrackedVehicleTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66TrackedVehicleTests
    COMMAND KiteM66TrackedVehicleTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66TrackedVehicleTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM66CraftingCookerAndToolingTests
    src/Test_M66CraftingCookerAndTooling.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackVisuals.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleContraptionBuilder.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleRotorBEMT.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleJetAndFCS.cpp"
)
add_dependencies(KiteM66CraftingCookerAndToolingTests KiteRuntimeHost KiteCooker)
target_include_directories(KiteM66CraftingCookerAndToolingTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66CraftingCookerAndToolingTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66CraftingCookerAndToolingTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    KITE_COOKER_EXE="$<TARGET_FILE:KiteCooker>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66CraftingCookerAndToolingTests)
endif()
add_custom_command(TARGET KiteM66CraftingCookerAndToolingTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66CraftingCookerAndToolingTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66CraftingCookerAndToolingTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66CraftingCookerAndToolingTests
    COMMAND KiteM66CraftingCookerAndToolingTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66CraftingCookerAndToolingTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM66EcosystemAndNetTests
    src/Test_M66EcosystemAndNet.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleEcosystemCoupling.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleNetReplication.cpp"
)
add_dependencies(KiteM66EcosystemAndNetTests KiteRuntimeHost)
target_include_directories(KiteM66EcosystemAndNetTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM66EcosystemAndNetTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM66EcosystemAndNetTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM66EcosystemAndNetTests)
endif()
add_custom_command(TARGET KiteM66EcosystemAndNetTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM66EcosystemAndNetTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM66EcosystemAndNetTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM66EcosystemAndNetTests
    COMMAND KiteM66EcosystemAndNetTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM66EcosystemAndNetTests PROPERTIES LABELS "m66;plugins;vehicle;cpu" TIMEOUT 120)

add_executable(KiteM67FixedWingAerodynamicsTests
    src/Test_M67FixedWingAerodynamics.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp"
)
add_dependencies(KiteM67FixedWingAerodynamicsTests KiteRuntimeHost)
target_include_directories(KiteM67FixedWingAerodynamicsTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM67FixedWingAerodynamicsTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM67FixedWingAerodynamicsTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM67FixedWingAerodynamicsTests)
endif()
add_custom_command(TARGET KiteM67FixedWingAerodynamicsTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM67FixedWingAerodynamicsTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM67FixedWingAerodynamicsTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM67FixedWingAerodynamicsTests
    COMMAND KiteM67FixedWingAerodynamicsTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM67FixedWingAerodynamicsTests PROPERTIES LABELS "m67;plugins;vehicle;aero;cpu" TIMEOUT 120)

add_executable(KiteM67RotaryWingBEMTTests
    src/Test_M67RotaryWingBEMT.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleRotorBEMT.cpp"
)
add_dependencies(KiteM67RotaryWingBEMTTests KiteRuntimeHost)
target_include_directories(KiteM67RotaryWingBEMTTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM67RotaryWingBEMTTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM67RotaryWingBEMTTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM67RotaryWingBEMTTests)
endif()
add_custom_command(TARGET KiteM67RotaryWingBEMTTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM67RotaryWingBEMTTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM67RotaryWingBEMTTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM67RotaryWingBEMTTests
    COMMAND KiteM67RotaryWingBEMTTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM67RotaryWingBEMTTests PROPERTIES LABELS "m67;plugins;vehicle;aero;cpu" TIMEOUT 120)

add_executable(KiteM67PropulsionAndFCSTests
    src/Test_M67PropulsionAndFCS.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleJetAndFCS.cpp"
)
add_dependencies(KiteM67PropulsionAndFCSTests KiteRuntimeHost)
target_include_directories(KiteM67PropulsionAndFCSTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM67PropulsionAndFCSTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM67PropulsionAndFCSTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM67PropulsionAndFCSTests)
endif()
add_custom_command(TARGET KiteM67PropulsionAndFCSTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM67PropulsionAndFCSTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM67PropulsionAndFCSTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM67PropulsionAndFCSTests
    COMMAND KiteM67PropulsionAndFCSTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM67PropulsionAndFCSTests PROPERTIES LABELS "m67;plugins;vehicle;aero;cpu" TIMEOUT 120)

add_executable(KiteM67AeroToolingAndCookerTests
    src/Test_M67AeroToolingAndCooker.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAssemblySolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleModularRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehiclePowertrainRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleWheelRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackSolver.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackVisuals.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleTrackRuntime.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleAeroWing.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleRotorBEMT.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleJetAndFCS.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleContraptionBuilder.cpp"
)
add_dependencies(KiteM67AeroToolingAndCookerTests KiteRuntimeHost KiteCooker)
target_include_directories(KiteM67AeroToolingAndCookerTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM67AeroToolingAndCookerTests PRIVATE
    Kite::Engine
    Kite::Cooker
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM67AeroToolingAndCookerTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    KITE_COOKER_EXE="$<TARGET_FILE:KiteCooker>"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM67AeroToolingAndCookerTests)
endif()
add_custom_command(TARGET KiteM67AeroToolingAndCookerTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM67AeroToolingAndCookerTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM67AeroToolingAndCookerTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM67AeroToolingAndCookerTests
    COMMAND KiteM67AeroToolingAndCookerTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM67AeroToolingAndCookerTests PROPERTIES LABELS "m67;plugins;vehicle;aero;cpu" TIMEOUT 120)

add_executable(KiteM67FlightEcosystemAndNetTests
    src/Test_M67FlightEcosystemAndNet.cpp
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleEcosystemCoupling.cpp"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/src/VehicleNetReplication.cpp"
)
add_dependencies(KiteM67FlightEcosystemAndNetTests KiteRuntimeHost)
target_include_directories(KiteM67FlightEcosystemAndNetTests PRIVATE
    "${CMAKE_SOURCE_DIR}/Engine/PluginSDK/include"
    "${CMAKE_SOURCE_DIR}/Engine/PluginServices/include"
    "${CMAKE_SOURCE_DIR}/Plugins/Vehicle/Runtime/include"
)
target_link_libraries(KiteM67FlightEcosystemAndNetTests PRIVATE
    Kite::Engine
    Kite::PluginServices
    Kite::RuntimeHost
)
target_compile_definitions(KiteM67FlightEcosystemAndNetTests PRIVATE
    KITE_PLUGIN_SDK_FINGERPRINT="${KITE_PLUGIN_SDK_HASH}-$<CONFIG>"
    KITE_PLUGIN_TOOLCHAIN_FINGERPRINT="${KITE_PLUGIN_TOOLCHAIN_ID}-$<CONFIG>"
    KITE_PLUGIN_BUILD_CONFIGURATION="$<CONFIG>"
    KITE_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)
if(KITE_BUILD_SHARED_ENGINE)
    kite_stage_runtime_dlls(KiteM67FlightEcosystemAndNetTests)
endif()
add_custom_command(TARGET KiteM67FlightEcosystemAndNetTests POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:KiteRuntimeHost>"
        "$<TARGET_FILE_DIR:KiteM67FlightEcosystemAndNetTests>"
    VERBATIM
)
if(MSVC)
    target_compile_options(KiteM67FlightEcosystemAndNetTests PRIVATE /FS)
endif()
add_test(
    NAME KiteM67FlightEcosystemAndNetTests
    COMMAND KiteM67FlightEcosystemAndNetTests
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
set_tests_properties(KiteM67FlightEcosystemAndNetTests PROPERTIES LABELS "m67;plugins;vehicle;aero;cpu" TIMEOUT 120)
