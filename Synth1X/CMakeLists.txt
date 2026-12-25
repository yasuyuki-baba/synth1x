# Adapted from iPlug2OOS/TemplateProject at 9b214c1121a0da1e8db14b86a565c942a3bfea7e.
project(Synth1X VERSION ${SYNTH1X_NUMERIC_VERSION} LANGUAGES C CXX)
include_directories("${SYNTH1X_VERSION_DIR}")
if(NOT WIN32 AND NOT APPLE AND NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Emscripten)$")
    message(FATAL_ERROR "Synth1X iPlug2 targets require Windows, macOS, Linux or Emscripten. Use Synth1XCore for portable validation.")
endif()
set(IPLUG2_DIR "" CACHE PATH "Path to the pinned iPlug2 SDK checkout")
if(NOT EXISTS "${IPLUG2_DIR}/iPlug2.cmake")
    message(FATAL_ERROR "Initialize the SDK with: git submodule update --init modules/iPlug2, or set IPLUG2_DIR to an external checkout; see docs/desktop-build.md")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   NOT EXISTS "${IPLUG2_DIR}/IGraphics/Platforms/IGraphicsLinux.cpp")
    message(FATAL_ERROR "Linux requires the pinned iPlug2 fork; see dependencies.lock.json and docs/desktop-build.md")
endif()

# APP is selected explicitly; the default formats are the platform plugins.
set(synth1x_iplug_default_formats VST3 CLAP)
if(EMSCRIPTEN)
    set(synth1x_iplug_default_formats WASM_DSP WASM_UI)
endif()
if(APPLE)
    list(APPEND synth1x_iplug_default_formats AU)
endif()
set(SYNTH1X_IPLUG2_FORMATS "${synth1x_iplug_default_formats}" CACHE STRING "iPlug2 formats (APP for standalone UI validation)")
set(synth1x_iplug_formats ${SYNTH1X_IPLUG2_FORMATS})
if(APPLE AND "APP" IN_LIST synth1x_iplug_formats)
    # The SDK includes the SWELL resources and compiles the XIB into the bundle.
    # A missing XIB otherwise produces an app that cannot initialize its menu.
    foreach(resource Synth1X-macOS-Info.plist.in Synth1X-macOS-MainMenu.xib main.rc_mac_dlg main.rc_mac_menu)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/${resource}")
            message(FATAL_ERROR "The macOS standalone requires resources/${resource}")
        endif()
    endforeach()
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
endif()
if(NOT synth1x_iplug_formats)
    message(FATAL_ERROR "Select at least one iPlug2 format")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/EditorSources.cmake")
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

if(APPLE AND "AU" IN_LIST synth1x_iplug_formats)
    # Keep the SDK checkout intact while owning the AU view lifetime boundary.
    include("${IPLUG2_DIR}/Scripts/cmake/AUv2.cmake")
    get_target_property(synth1x_au_sources iPlug2::AUv2 INTERFACE_SOURCES)
    list(REMOVE_ITEM synth1x_au_sources "${IPLUG2_DIR}/IPlug/AUv2/IPlugAU_view_factory.mm")
    set_property(TARGET iPlug2::AUv2 PROPERTY INTERFACE_SOURCES "${synth1x_au_sources}")
endif()

set(synth1x_plugin_sources Synth1X.cpp Synth1X.h config.h)
if(NOT EMSCRIPTEN)
    list(APPEND synth1x_plugin_sources ${synth1x_editor_sources})
endif()
iplug_add_plugin(Synth1X
    SOURCES ${synth1x_plugin_sources}
    FORMATS ${synth1x_iplug_formats}
    UI IGRAPHICS
    DEFINES _USE_MATH_DEFINES
    LINK Synth1XCore Synth1XEditorFonts
)
if(TARGET Synth1X-wasm-dsp)
    # Rendering a restored legacy patch can exceed Emscripten's default stack.
    target_link_options(Synth1X-wasm-dsp PRIVATE "-sSTACK_SIZE=1048576")
endif()
if(TARGET Synth1X-wasm-ui)
    set(synth1x_web_editor_sources ${synth1x_editor_sources})
    list(REMOVE_ITEM synth1x_web_editor_sources editor/EditorPaletteShell.cpp
        editor/EditorPaletteWindow.cpp)
    target_sources(Synth1X-wasm-ui PRIVATE ${synth1x_web_editor_sources} web/WebBank.cpp)
    add_custom_target(Synth1X-web-audio-labels ALL
        COMMAND ${CMAKE_COMMAND} "-DWEB_DIR=${CMAKE_BINARY_DIR}/out/Synth1X"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/web/LabelAudioButton.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/web/bank.js"
            "${CMAKE_BINARY_DIR}/out/Synth1X/scripts/Synth1X-bank.js"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/web/bank.css"
            "${CMAKE_BINARY_DIR}/out/Synth1X/styles/Synth1X-bank.css"
        VERBATIM)
    add_dependencies(Synth1X-web-audio-labels Synth1X-wasm-ui-dist)
    if(TARGET Synth1X-wasm-dist)
        add_dependencies(Synth1X-wasm-dist Synth1X-web-audio-labels)
    endif()
endif()

if(TARGET Synth1X-au)
    target_sources(Synth1X-au PRIVATE editor/EditorAuViewFactory.mm)
endif()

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
    foreach(target Synth1X-vst3 Synth1X-clap Synth1X-au Synth1X-app)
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
    foreach(pair "vst3|VST3" "clap|CLAP" "au|AU" "app|macOS")
        string(REPLACE "|" ";" fields "${pair}")
        list(GET fields 0 suffix)
        list(GET fields 1 format)
        if(TARGET Synth1X-${suffix})
            set_target_properties(Synth1X-${suffix} PROPERTIES MACOSX_BUNDLE_INFO_PLIST
                "${SYNTH1X_VERSION_DIR}/Synth1X-${format}-Info.plist")
        endif()
    endforeach()
endif()
