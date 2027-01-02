# Adapted from iPlug2OOS/TemplateProject at 9b214c1121a0da1e8db14b86a565c942a3bfea7e.
project(Synth1X VERSION ${SYNTH1X_NUMERIC_VERSION} LANGUAGES C CXX)
include_directories("${SYNTH1X_VERSION_DIR}")
if(NOT WIN32 AND NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Synth1X iPlug2 targets require Windows, macOS or Linux. Use Synth1XCore for portable validation.")
endif()
set(IPLUG2_DIR "" CACHE PATH "Path to the pinned iPlug2 SDK checkout")
if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
    message(FATAL_ERROR "Initialize the SDK with: git submodule update --init modules/iPlug2, or set IPLUG2_DIR to an external checkout; see docs/desktop-build.md")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   NOT EXISTS "${IPLUG2_DIR}/IGraphics/Platforms/IGraphicsLinux.cpp")
    message(FATAL_ERROR "Linux requires the pinned iPlug2 fork; see dependencies.lock.json and docs/desktop-build.md")
endif()

# The macOS standalone is the AUv3 container built in its dedicated Xcode tree.
set(SYNTH1X_IPLUG2_FORMATS "VST3;CLAP" CACHE STRING "Native formats (APP for Windows/Linux, AUV3 for Apple)")
set(synth1x_iplug_formats ${SYNTH1X_IPLUG2_FORMATS})
if(APPLE AND NOT IOS AND SYNTH1X_BUILD_NATIVE_SMOKE AND CMAKE_GENERATOR STREQUAL "Ninja"
   AND "AU" IN_LIST synth1x_iplug_formats AND "APP" IN_LIST synth1x_iplug_formats
   AND "VST3" IN_LIST synth1x_iplug_formats AND "CLAP" IN_LIST synth1x_iplug_formats)
    # The complete desktop build requests AU and APP together. They share
    # one Xcode build, staged and tested by NativeMacApp after Ninja finishes.
    list(REMOVE_ITEM synth1x_iplug_formats AU APP)
    set(synth1x_check_mac_app ON PARENT_SCOPE)
endif()
if(APPLE AND ("APP" IN_LIST synth1x_iplug_formats OR "AU" IN_LIST synth1x_iplug_formats))
    message(FATAL_ERROR "Use the macos preset for VST3/CLAP and macos-app for the standalone app with AUv3")
endif()
if(NOT synth1x_iplug_formats)
    message(FATAL_ERROR "Select at least one iPlug2 format")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/EditorSources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/about/AboutAssets.cmake")
set_property(SOURCE editor/Synth1XEditor.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/about")
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set_source_files_properties(editor/EditorKeyboardFocus.cpp PROPERTIES LANGUAGE OBJCXX)
    set_source_files_properties(editor/EditorWindowBounds.cpp PROPERTIES LANGUAGE OBJCXX)
    set_source_files_properties(editor/EditorPaletteShell.cpp PROPERTIES LANGUAGE OBJCXX)
endif()
include(${CMAKE_CURRENT_LIST_DIR}/EditorFonts.cmake)
# Build artifacts stay in the build tree unless explicitly enabled by the user.
option(IPLUG_DEPLOY_PLUGINS "Deploy iPlug2 plugins to system directories" OFF)
set(IPLUG2_CXX_STANDARD 20 CACHE STRING "C++ standard shared with Synth1XCore")
# Synth1X uses IGraphics, not the SDK's optional IWebViewControl extra. The
# pinned SDK otherwise configures WIL/WebView2 downloads on every Windows build,
# even when that extra is not linked. Satisfy its target guard without enabling
# the unused feature or altering the pinned SDK checkout.
if(NOT TARGET iPlug2::Extras::IWebViewControl)
    add_library(iPlug2::Extras::IWebViewControl INTERFACE IMPORTED)
endif()
include("${IPLUG2_DIR}/iPlug2.cmake")
find_package(iPlug2 REQUIRED)
if(NOT IGRAPHICS_BACKEND STREQUAL "SKIA")
    # Only the NanoVG validator needs the SDK's pinned stb_image header.
    set_source_files_properties(editor/EditorBackgroundImage.cpp PROPERTIES
        INCLUDE_DIRECTORIES "${IPLUG2_DIR}/Dependencies/IGraphics/NanoVG/src")
endif()
if(TARGET iPlug2_Extras_IWebViewControl_obj)
    set_target_properties(iPlug2_Extras_IWebViewControl_obj PROPERTIES EXCLUDE_FROM_ALL TRUE)
endif()
foreach(format IN LISTS synth1x_iplug_formats)
    if(format STREQUAL "VST3" AND NOT IPLUG2_VST3_SUPPORTED)
        message(FATAL_ERROR "The VST3 SDK is required for the selected format")
    elseif(format STREQUAL "CLAP" AND NOT IPLUG2_CLAP_SUPPORTED)
        message(FATAL_ERROR "The CLAP SDKs are required for the selected format")
    endif()
endforeach()

if("AUV3" IN_LIST synth1x_iplug_formats OR IOS)
    if(NOT XCODE OR NOT synth1x_iplug_formats STREQUAL "AUV3")
        message(FATAL_ERROR "Use a dedicated Xcode tree with SYNTH1X_IPLUG2_FORMATS=AUV3")
    endif()
    include(AppleAUv3.cmake)
    return()
endif()

iplug_add_plugin(Synth1X
    SOURCES Synth1X.cpp ${synth1x_editor_sources} Synth1X.h config.h
    FORMATS ${synth1x_iplug_formats}
    UI IGRAPHICS
    DEFINES _USE_MATH_DEFINES
    LINK Synth1XCore Synth1XEditorFonts ${synth1x_download_library}
)

if(TARGET Synth1X-vst3)
    target_sources(Synth1X-vst3 PRIVATE Synth1XVst3.cpp)
    target_compile_definitions(Synth1X-vst3 PRIVATE VST3_NUM_MIDI_IN_CHANS=16 VST3_NUM_CC_CHANS=16)
endif()

# Native formats share the Synth1X binary name. MSVC derives both the import
# library and .exp sidecar from it, so parallel links need separate directories.
if(WIN32)
    foreach(target Synth1X-vst3 Synth1X-clap Synth1X-app)
        if(TARGET ${target})
            set_target_properties(${target} PROPERTIES
                PREFIX ""
                ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/link/${target}/$<CONFIG>")
        endif()
    endforeach()
endif()

# Keep Xcode's per-configuration bundle paths aligned with the SDK resource
# hooks and the candidate packager, which both consume build/out directly.
if(APPLE)
    foreach(target Synth1X-vst3 Synth1X-clap)
        if(TARGET ${target})
            foreach(configuration DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
                set_target_properties(${target} PROPERTIES
                    LIBRARY_OUTPUT_DIRECTORY_${configuration} "${CMAKE_BINARY_DIR}/out"
                    RUNTIME_OUTPUT_DIRECTORY_${configuration} "${CMAKE_BINARY_DIR}/out")
            endforeach()
        endif()
    endforeach()
endif()

if(APPLE)
    foreach(pair "vst3|VST3" "clap|CLAP")
        string(REPLACE "|" ";" fields "${pair}")
        list(GET fields 0 suffix)
        list(GET fields 1 format)
        if(TARGET Synth1X-${suffix})
            set_target_properties(Synth1X-${suffix} PROPERTIES MACOSX_BUNDLE_INFO_PLIST
                "${SYNTH1X_VERSION_DIR}/Synth1X-${format}-Info.plist")
        endif()
    endforeach()
endif()
