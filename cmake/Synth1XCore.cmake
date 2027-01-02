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
    DEPENDS tools/embed_core_resources.py
        Synth1X/resources/init.sy1 Synth1X/resources/parameter_names.json
    VERBATIM)
# The table generator runs on the build host, including during cross builds.
set(stack_generator_dir ${CMAKE_CURRENT_SOURCE_DIR}/tools/stack_tables)
if(IOS)
    # Xcode exports the iOS SDK even for build-time tools. Compile the table
    # generator for the Mac performing the build, never for the device.
    set(stack_generator ${CMAKE_CURRENT_BINARY_DIR}/StackTableGeneratorHost)
    add_custom_command(OUTPUT ${stack_generator}
        COMMAND /usr/bin/xcrun --sdk macosx clang++ -target ${CMAKE_HOST_SYSTEM_PROCESSOR}-apple-macos13.0 -std=c++20 -O2
            -I${CMAKE_CURRENT_SOURCE_DIR}/Synth1X/core/dsp
            ${stack_generator_dir}/generate.cpp -o ${stack_generator}
        DEPENDS tools/stack_tables/generate.cpp Synth1X/core/dsp/OscillatorTables.h
            Synth1X/core/dsp/StackTableData.h VERBATIM)
    set(stack_generator_dep ${stack_generator})
elseif(CMAKE_CROSSCOMPILING OR (APPLE AND CMAKE_OSX_ARCHITECTURES AND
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
target_include_directories(Synth1XResources PRIVATE Synth1X/core/dsp)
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
if(XCODE AND SYNTH1X_BUILD_IPLUG2 AND SYNTH1X_IPLUG2_FORMATS STREQUAL "AUV3")
    include(cmake/AppleAUv3Archives.cmake)
else()
    include(cmake/Synth1XArchives.cmake)
endif()
set(synth1x_core_sources
    Synth1X/core/SynthEngine.cpp Synth1X/core/VoiceDispatcher.cpp Synth1X/core/dsp/WaveTableBank.cpp
    Synth1X/core/SynthVoice.cpp Synth1X/core/SynthVoicePairedFilter.cpp
    Synth1X/core/dsp/OscillatorAudioRenderer.cpp
    Synth1X/core/dsp/FilterControlRenderer.cpp
    Synth1X/core/dsp/FilterModulation.cpp
    Synth1X/core/dsp/OversampledFilter.cpp
    Synth1X/core/VoiceCorePool.cpp Synth1X/core/dsp/OutputPipeline.cpp Synth1X/core/dsp/SharedModulationRuntime.cpp
    Synth1X/core/render/RenderPolicy.cpp Synth1X/core/patch/PatchLoader.cpp Synth1X/core/patch/PatchMapper.cpp Synth1X/core/patch/Synth1PatchMapper.cpp
    Synth1X/core/patch/PatchFormat.cpp
    Synth1X/core/editor/EditorValueDisplay.cpp Synth1X/core/editor/EffectsPreview.cpp Synth1X/core/editor/WavePreview.cpp
    Synth1X/core/editor/ModulationPreview.cpp
    Synth1X/core/host/ProcessorBridge.cpp Synth1X/core/host/ProcessorState.cpp Synth1X/core/host/PatchLibrary.cpp
    Synth1X/core/host/EditorPaletteStore.cpp Synth1X/core/host/PatchComparison.cpp Synth1X/core/host/PatchTagInference.cpp Synth1X/core/host/PatchCatalog.cpp Synth1X/core/host/PresetFiles.cpp
    Synth1X/core/host/LibraryFiles.cpp Synth1X/core/host/LibraryCapacity.cpp Synth1X/core/host/LibraryUrl.cpp Synth1X/core/host/LibraryUrlCache.cpp Synth1X/core/host/UserSettings.cpp
    Synth1X/core/host/PresetSession.cpp)
function(synth1x_add_core target)
    add_library(${target} STATIC ${ARGN} ${synth1x_core_sources})
    target_include_directories(${target} PUBLIC Synth1X/core Synth1X/core/host)
    target_link_libraries(${target} PUBLIC Synth1PatchCore PRIVATE Synth1XResources Synth1XZip Synth1XXml Synth1XArchives)
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
endfunction()
if(APPLE AND SYNTH1X_BUILD_IPLUG2)
    # Apple builds add native storage helpers to the core target.
    enable_language(OBJCXX)
endif()
synth1x_add_core(Synth1XCore)
if(APPLE AND NOT IOS AND SYNTH1X_BUILD_IPLUG2)
    target_sources(Synth1XCore PRIVATE Synth1X/apple/MacFileStaging.mm)
    set_target_properties(Synth1XCore PROPERTIES OBJCXX_STANDARD 20)
    target_compile_definitions(Synth1XCore PRIVATE SYNTH1X_MACOS_FILE_PICKER=1)
    target_link_libraries(Synth1XCore PRIVATE "-framework Foundation")
endif()
