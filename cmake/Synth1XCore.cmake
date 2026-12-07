find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(Synth1XNamingLint
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/lint_naming.py
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    VERBATIM)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"
   AND NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"
   AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    set(synth1x_header_audit_supported ON)
    add_custom_target(Synth1XHeaderAudit
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/audit_dsp_headers.py
            --build-dir ${CMAKE_BINARY_DIR} --compiler ${CMAKE_CXX_COMPILER}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        VERBATIM)
endif()
set(core_generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated/core)
add_custom_command(OUTPUT ${core_generated_dir}/CoreResources.cpp ${core_generated_dir}/CoreResources.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_core_resources.py
        ${CMAKE_CURRENT_SOURCE_DIR} ${core_generated_dir}
    DEPENDS tools/embed_core_resources.py resources/init.sy1 resources/parameter_names.json
    VERBATIM)
# The table generator runs on the build host, including during cross builds.
set(stack_generator_dir ${CMAKE_CURRENT_SOURCE_DIR}/tools/stack_tables)
if(CMAKE_CROSSCOMPILING OR (APPLE AND CMAKE_OSX_ARCHITECTURES AND
        NOT CMAKE_OSX_ARCHITECTURES STREQUAL CMAKE_HOST_SYSTEM_PROCESSOR))
    include(ExternalProject)
    set(host_dir ${CMAKE_CURRENT_BINARY_DIR}/host-tools)
    set(stack_generator ${host_dir}/bin/StackTableGenerator)
    if(CMAKE_HOST_WIN32)
        set(stack_generator ${host_dir}/bin/StackTableGenerator.exe)
    endif()
    ExternalProject_Add(StackTableHostBuild SOURCE_DIR ${stack_generator_dir}
        BINARY_DIR ${host_dir}
        CONFIGURE_COMMAND ${CMAKE_COMMAND} -S <SOURCE_DIR> -B <BINARY_DIR>
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=${host_dir}/bin
        BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --config Release
        BUILD_ALWAYS ON BUILD_BYPRODUCTS ${stack_generator} INSTALL_COMMAND "")
    set(stack_generator_dep StackTableHostBuild ${stack_generator})
else()
    add_subdirectory(tools/stack_tables)
    set(stack_generator $<TARGET_FILE:StackTableGenerator>)
    set(stack_generator_dep StackTableGenerator)
endif()
add_custom_command(OUTPUT ${core_generated_dir}/StackTableData.cpp
    COMMAND ${CMAKE_COMMAND} -E make_directory ${core_generated_dir}
    COMMAND ${stack_generator} ${core_generated_dir}/StackTableData.cpp
    DEPENDS ${stack_generator_dep}
    VERBATIM)
add_library(Synth1XResources STATIC ${core_generated_dir}/CoreResources.cpp ${core_generated_dir}/StackTableData.cpp)
target_include_directories(Synth1XResources PRIVATE projects/Synth1X/src/dsp)
target_include_directories(Synth1XResources PUBLIC ${core_generated_dir})
target_compile_features(Synth1XResources PRIVATE cxx_std_20)
set_target_properties(Synth1XResources PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
add_library(Synth1XZip STATIC third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c)
target_include_directories(Synth1XZip PUBLIC third_party/miniz)
set_target_properties(Synth1XZip PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_library(Synth1XXml STATIC third_party/tinyxml2/tinyxml2.cpp)
target_include_directories(Synth1XXml PUBLIC third_party/tinyxml2)
target_compile_features(Synth1XXml PUBLIC cxx_std_11)
set_target_properties(Synth1XXml PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
include(cmake/Synth1PatchCore.cmake)
include(cmake/Synth1XArchives.cmake)
set(synth1x_core_sources
    projects/Synth1X/src/SynthEngine.cpp projects/Synth1X/src/VoiceDispatcher.cpp
    projects/Synth1X/src/SynthVoice.cpp projects/Synth1X/src/SynthVoicePairedFilter.cpp
    projects/Synth1X/src/VoiceCorePool.cpp projects/Synth1X/src/SynthDiagnostics.cpp projects/Synth1X/src/dsp/OutputPipeline.cpp projects/Synth1X/src/dsp/SharedModulationRuntime.cpp
    projects/Synth1X/src/render/RenderPolicy.cpp projects/Synth1X/src/patch/PatchLoader.cpp projects/Synth1X/src/patch/PatchMapper.cpp projects/Synth1X/src/patch/Synth1PatchMapper.cpp
    projects/Synth1X/src/patch/PatchFormat.cpp
    projects/Synth1X/src/host/ProcessorBridge.cpp projects/Synth1X/src/host/ProcessorState.cpp projects/Synth1X/src/host/PatchLibrary.cpp
    projects/Synth1X/src/host/EditorPaletteStore.cpp projects/Synth1X/src/host/PatchComparison.cpp projects/Synth1X/src/host/PatchTagInference.cpp projects/Synth1X/src/host/PatchCatalog.cpp projects/Synth1X/src/host/PresetFiles.cpp
    projects/Synth1X/src/host/LibraryFiles.cpp projects/Synth1X/src/host/UserSettings.cpp
    projects/Synth1X/src/host/PresetSession.cpp)
function(synth1x_add_core target)
    add_library(${target} STATIC ${ARGN} ${synth1x_core_sources})
    target_include_directories(${target} PUBLIC projects/Synth1X/src projects/Synth1X/src/host)
    target_link_libraries(${target} PUBLIC Synth1PatchCore PRIVATE Synth1XResources Synth1XZip Synth1XXml Synth1XArchives)
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
endfunction()
synth1x_add_core(Synth1XCore)
