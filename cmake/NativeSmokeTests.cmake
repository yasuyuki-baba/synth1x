if(NOT SYNTH1X_BUILD_IPLUG2)
    message(FATAL_ERROR "Native audio smoke tests require SYNTH1X_BUILD_IPLUG2=ON")
endif()
if(APPLE AND TARGET Synth1X-au)
    enable_language(OBJC OBJCXX)
    add_executable(Synth1XAuEditorSmoke tests/native/AuEditorSmoke.mm)
    target_compile_features(Synth1XAuEditorSmoke PRIVATE cxx_std_20)
    target_link_libraries(Synth1XAuEditorSmoke PRIVATE "-framework Cocoa" "-framework AudioUnit" "-framework AudioToolbox")
    add_dependencies(Synth1XAuEditorSmoke Synth1X-au)
    add_test(NAME NativeEditorSmoke-au COMMAND Synth1XAuEditorSmoke "$<TARGET_BUNDLE_DIR:Synth1X-au>")
    set_tests_properties(NativeEditorSmoke-au PROPERTIES LABELS "native;gui" TIMEOUT 60)
endif()
add_executable(Synth1XAudioSmoke tests/native/AudioSmoke.cpp)
if(APPLE)
    enable_language(OBJC OBJCXX)
    add_executable(Synth1XEditorAlignmentSmoke tests/native/EditorAlignmentSmoke.mm
        projects/Synth1X/editor/EditorWindowBounds.cpp)
    set_source_files_properties(projects/Synth1X/editor/EditorWindowBounds.cpp PROPERTIES LANGUAGE OBJCXX)
    target_compile_features(Synth1XEditorAlignmentSmoke PRIVATE cxx_std_20)
    target_include_directories(Synth1XEditorAlignmentSmoke PRIVATE projects/Synth1X)
    target_link_libraries(Synth1XEditorAlignmentSmoke PRIVATE "-framework Cocoa")
    add_test(NAME NativeEditorAlignment COMMAND Synth1XEditorAlignmentSmoke)
    set_tests_properties(NativeEditorAlignment PROPERTIES LABELS "native;gui" TIMEOUT 30)
endif()
target_compile_features(Synth1XAudioSmoke PRIVATE cxx_std_20)
target_compile_definitions(Synth1XAudioSmoke PRIVATE $<$<CONFIG:Debug>:DEVELOPMENT=1> $<$<NOT:$<CONFIG:Debug>>:RELEASE=1>)
target_include_directories(Synth1XAudioSmoke PRIVATE
    "${IPLUG2_DIR}/Dependencies/IPlug/VST3_SDK"
    "${IPLUG2_DIR}/Dependencies/IPlug/CLAP_SDK/include")
target_link_libraries(Synth1XAudioSmoke PRIVATE Synth1XCore ${CMAKE_DL_LIBS})
if(APPLE)
    target_link_libraries(Synth1XAudioSmoke PRIVATE "-framework AudioToolbox" "-framework CoreFoundation")
endif()
foreach(format vst3 clap au)
    if(TARGET Synth1X-${format})
        if(format STREQUAL "vst3")
            set(vst3_sdk "${IPLUG2_DIR}/Dependencies/IPlug/VST3_SDK")
            target_sources(Synth1XAudioSmoke PRIVATE tests/native/Vst3Host.cpp
                "${vst3_sdk}/public.sdk/source/vst/vstpresetfile.cpp"
                "${vst3_sdk}/base/source/fbuffer.cpp"
                "${vst3_sdk}/base/source/fstring.cpp"
                "${vst3_sdk}/base/source/baseiids.cpp"
                "${vst3_sdk}/base/source/fdebug.cpp"
                "${vst3_sdk}/base/source/fobject.cpp"
                "${vst3_sdk}/base/source/updatehandler.cpp"
                "${vst3_sdk}/base/thread/source/flock.cpp"
                "${vst3_sdk}/pluginterfaces/base/funknown.cpp"
                "${vst3_sdk}/pluginterfaces/base/coreiids.cpp")
            if(WIN32)
                target_link_libraries(Synth1XAudioSmoke PRIVATE ole32)
            endif()
        elseif(format STREQUAL "clap")
            target_sources(Synth1XAudioSmoke PRIVATE tests/native/ClapHost.cpp)
        else()
            target_sources(Synth1XAudioSmoke PRIVATE tests/native/AuHost.cpp)
        endif()
        string(TOUPPER ${format} upper_format)
        target_compile_definitions(Synth1XAudioSmoke PRIVATE SYNTH1X_SMOKE_${upper_format}=1)
        set(synth1x_has_smoke_format TRUE)
        add_dependencies(Synth1XAudioSmoke Synth1X-${format})
        add_test(NAME NativeAudioSmoke-${format} COMMAND Synth1XAudioSmoke
            ${format} "$<TARGET_FILE:Synth1X-${format}>" "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/patches")
        set_tests_properties(NativeAudioSmoke-${format} PROPERTIES LABELS "native;smoke" TIMEOUT 60)
        if(NOT format STREQUAL "clap")
            add_dependencies(Synth1XAudioSmoke Synth1XPresetPrototype)
            add_test(NAME NativePresetSmoke-${format} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/preset_smoke.py"
                "$<TARGET_FILE:Synth1XPresetPrototype>" "$<TARGET_FILE:Synth1XAudioSmoke>"
                ${format} "$<TARGET_FILE:Synth1X-${format}>" "${CMAKE_CURRENT_SOURCE_DIR}/tests/native/patches/0-tone.sy1")
            set_tests_properties(NativePresetSmoke-${format} PROPERTIES LABELS "native;smoke" TIMEOUT 60)
        endif()
    endif()
endforeach()
if(NOT synth1x_has_smoke_format)
    message(FATAL_ERROR "Native audio smoke tests require at least one plugin format (VST3, CLAP or AU)")
endif()
