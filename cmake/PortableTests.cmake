include(FetchContent)
FetchContent_Declare(googletest GIT_REPOSITORY https://github.com/google/googletest.git GIT_TAG v1.15.2)
if(MSVC)
    # Match the parent runtime: portable MSVC builds default to /MD; the native
    # SDK selects /MT. Avoid mixing the two in the test executable.
    if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY OR CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    else()
        set(gtest_force_shared_crt OFF CACHE BOOL "" FORCE)
    endif()
endif()
FetchContent_MakeAvailable(googletest)
add_executable(Synth1XPatchTests
    tests/RenderPolicyTest.cpp
    tests/StateRepresentationTest.cpp
    tests/BankBoundaryTest.cpp
    tests/HistoryQueueBehaviorTest.cpp
    tests/PatchImportWorkspaceTest.cpp
    tests/PlaybackBehaviorTest.cpp
    tests/ModulationBehaviorTest.cpp
    tests/LfoPhasePrecisionTest.cpp
    tests/OversamplingTest.cpp
    tests/OscillatorReadTest.cpp
    tests/PwmPrecisionTest.cpp
    tests/FmPhaseCorrectionTest.cpp
    tests/EditorKeyboardTest.cpp
    tests/EditorInteractionTest.cpp
    tests/EffectsPreviewTest.cpp
    tests/ModulationPreviewTest.cpp
    tests/PreviewHandleTest.cpp
    tests/VoicePreviewTest.cpp
    tests/WavePreviewTest.cpp
    tests/DspBasicsTest.cpp
    tests/BoundedPrecisionTest.cpp
    tests/ContinuousLevelTest.cpp
    tests/OutputPipelinePathTest.cpp
    tests/EffectsBehaviorTest.cpp
    tests/GeneratedInputTest.cpp
    tests/LoadingBehaviorTest.cpp
    tests/PatchFormatTest.cpp
    tests/PerformanceBehaviorTest.cpp
    tests/ChorusPathTest.cpp
    tests/DelayPathTest.cpp
    tests/EffectLifecycleTest.cpp
    tests/ProcessorBridgeTest.cpp
    tests/ProcessorContractsTest.cpp
    tests/ProcessorStateTest.cpp
    tests/HostLifecycleTest.cpp
    tests/PatchCatalogTest.cpp
    tests/PatchComparisonTest.cpp
    tests/PresetFilesTest.cpp
    tests/PatchLibraryTest.cpp
    tests/LibraryUrlTest.cpp
    tests/ArchiveBankTest.cpp
    tests/EditorPaletteTest.cpp
    tests/EditorLayoutTest.cpp
    tests/ArpeggiatorBehaviorTest.cpp
    tests/FilterEnvelopePrecisionTest.cpp
    tests/FilterPathTest.cpp
    tests/FilterBehaviorTest.cpp
    tests/OutputTonePrecisionTest.cpp
    tests/EqualizerBehaviorTest.cpp
)
target_link_libraries(Synth1XPatchTests PRIVATE Synth1XInspection Synth1XZip Synth1XXml Synth1XResources GTest::gtest_main)
target_include_directories(Synth1XPatchTests PRIVATE Synth1X/core tests)
add_test(NAME PatchCompatibilityTests COMMAND Synth1XPatchTests)
set_tests_properties(PatchCompatibilityTests PROPERTIES LABELS "portable;cpp")

target_compile_definitions(Synth1XPatchTests PRIVATE SYNTH1X_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME NamingLint
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/lint_naming.py)
add_test(NAME NamingLintTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_lint_naming.py -v)
set_tests_properties(NamingLint NamingLintTests PROPERTIES LABELS "portable;python;lint" TIMEOUT 60)
if(synth1x_header_audit_supported)
    add_test(NAME HeaderBoundaryAudit
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/audit_dsp_headers.py
            --build-dir ${CMAKE_BINARY_DIR} --compiler ${CMAKE_CXX_COMPILER})
    set_tests_properties(HeaderBoundaryAudit PROPERTIES LABELS "portable;cpp;lint" TIMEOUT 120)
endif()
add_test(
    NAME GainRegressionTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_gain_regression.py -v
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)
set_tests_properties(GainRegressionTests PROPERTIES
    ENVIRONMENT "SYNTH1X_PROBE_BIN=$<TARGET_FILE:Synth1XProbe>"
    TIMEOUT 120
)
add_test(NAME WaveComparisonTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_compare_waves.py -v)
set_tests_properties(WaveComparisonTests PROPERTIES
    ENVIRONMENT "SYNTH1X_COMPARE_BIN=$<TARGET_FILE:CompareWaves>;SYNTH1X_PROBE_BIN=$<TARGET_FILE:Synth1XProbe>"
    TIMEOUT 60)


add_test(NAME MeasurementToolsTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_measurement_common.py -v)
set_tests_properties(MeasurementToolsTests PROPERTIES TIMEOUT 60)

add_test(NAME BuildToolsTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_build_tools.py -v)
set_tests_properties(BuildToolsTests PROPERTIES LABELS "portable;python" TIMEOUT 60)

add_test(NAME AUv3ReleaseTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_auv3_release.py -v)
set_tests_properties(AUv3ReleaseTests PROPERTIES LABELS "portable;python" TIMEOUT 60)

# Stable aggregate names preserve existing ctest -R invocations.
set_tests_properties(GainRegressionTests WaveComparisonTests MeasurementToolsTests
    PROPERTIES LABELS "portable;python")
set_tests_properties(PatchCompatibilityTests PROPERTIES LABELS "portable;cpp")

# Heap interception is isolated so it cannot affect the ordinary test executable.
add_executable(Synth1XRealtimeTests tests/RealtimeBehaviorTest.cpp tests/support/HeapActivity.cpp)
target_include_directories(Synth1XRealtimeTests PRIVATE tests)
target_link_libraries(Synth1XRealtimeTests PRIVATE Synth1XCore GTest::gtest_main)
add_test(NAME RealtimeBehaviorTests COMMAND Synth1XRealtimeTests)
set_tests_properties(RealtimeBehaviorTests PROPERTIES LABELS "portable;cpp;realtime" TIMEOUT 120)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_definitions(Synth1XRealtimeTests PRIVATE SYNTH1X_TEST_WRAP_C_HEAP=1)
    target_link_options(Synth1XRealtimeTests PRIVATE
        -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free)
endif()

set_target_properties(Synth1XPatchTests Synth1XRealtimeTests PROPERTIES CXX_EXTENSIONS OFF)

add_test(NAME RenderDiagnosticsTests
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_render_diagnostics.py $<TARGET_FILE:Synth1XProbe>)
set_tests_properties(RenderDiagnosticsTests PROPERTIES LABELS "portable;python" TIMEOUT 30)

add_test(NAME BuildVersionTests
    COMMAND ${CMAKE_COMMAND} -E env "CMAKE_COMMAND=${CMAKE_COMMAND}"
        ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_build_version.py -v)
set_tests_properties(BuildVersionTests PROPERTIES LABELS "portable;python" TIMEOUT 60)

add_test(NAME TagReportTests COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_tag_reports.py -v)
set_tests_properties(TagReportTests PROPERTIES LABELS "portable;python" TIMEOUT 60)
if(SYNTH1X_BUILD_TOOLS)
    set_tests_properties(TagReportTests PROPERTIES ENVIRONMENT "SYNTH1X_TAG_PROBE_BIN=$<TARGET_FILE:Synth1XTagProbe>")
endif()
