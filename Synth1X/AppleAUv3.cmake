# Use the SDK's standard AU and IGraphics sources. Link them directly into
# the extension so Xcode can embed it without a separate shared framework.
enable_language(OBJC Swift)
set(SYNTH1X_APP_ID "io.github.yasuyuki-baba.Synth1X" CACHE STRING "Apple app bundle identifier")
set(SYNTH1X_APP_BUILD "1" CACHE STRING "App Store build number")
if(IOS)
    set(SYNTH1X_AUV3_SUBTYPE S1X3)
    set(au_sdk iPlug2::AUv3iOS)
    set_source_files_properties("${IPLUG2_DIR}/IGraphics/Platforms/IGraphicsIOS_view.mm"
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
else()
    set(SYNTH1X_AUV3_SUBTYPE Sy1X)
    set(au_sdk iPlug2::AUv3)
endif()
get_target_property(au_sources ${au_sdk} INTERFACE_SOURCES)
set_source_files_properties(${au_sources} PROPERTIES COMPILE_FLAGS "-fobjc-arc")
list(REMOVE_ITEM synth1x_editor_sources editor/EditorPaletteShell.cpp editor/EditorPaletteWindow.cpp)
add_executable(Synth1XUnit MACOSX_BUNDLE apple/ViewController.mm Synth1X.cpp ${synth1x_editor_sources})
iplug_add_target(Synth1XUnit PRIVATE
    INCLUDE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/resources
    DEFINE _USE_MATH_DEFINES SYNTH1X_AUV3_BUILD=1 OBJC_PREFIX=vSynth1X
    LINK ${au_sdk} ${IGRAPHICS_LIB} Synth1XCore Synth1XEditorFonts)
iplug_apply_objc_prefix_header(Synth1XUnit)
target_link_options(Synth1XUnit PRIVATE "-Wl,-e,_NSExtensionMain")
set_target_properties(Synth1XUnit PROPERTIES
    CXX_STANDARD 20
    XCODE_PRODUCT_TYPE com.apple.product-type.app-extension
    XCODE_EXPLICIT_FILE_TYPE wrapper.app-extension
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${SYNTH1X_APP_ID}.AUv3"
    XCODE_ATTRIBUTE_WRAPPER_EXTENSION appex
    XCODE_ATTRIBUTE_SKIP_INSTALL YES
    XCODE_ATTRIBUTE_APPLICATION_EXTENSION_API_ONLY YES
    BUNDLE_EXTENSION appex
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/apple/Synth1XUnit.plist.in")

add_executable(Synth1X MACOSX_BUNDLE apple/App.swift apple/Assets.xcassets)
set_source_files_properties(apple/Assets.xcassets PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
set(SYNTH1X_SIMULATOR_DOCUMENTS "")
if(IOS AND IPLUG2_IOS_PLATFORM STREQUAL "SIMULATOR")
    target_sources(Synth1X PRIVATE ../tests/native/AUv3Simulator.swift)
    # Give the disposable test app a local Files location separate from the
    # App Group. Device builds must keep their Documents directory private.
    set(SYNTH1X_SIMULATOR_DOCUMENTS [=[
    <key>UIFileSharingEnabled</key><true/>
    <key>LSSupportsOpeningDocumentsInPlace</key><true/>]=])
endif()
target_compile_options(Synth1X PRIVATE -parse-as-library)
target_link_libraries(Synth1X PRIVATE "-framework AVFoundation" "-framework CoreAudioKit")
set_target_properties(Synth1X PROPERTIES
    XCODE_GENERATE_SCHEME TRUE
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    XCODE_ATTRIBUTE_SWIFT_VERSION 5.0
    XCODE_ATTRIBUTE_INSTALL_PATH /Applications
    XCODE_ATTRIBUTE_SKIP_INSTALL NO
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${SYNTH1X_APP_ID}"
    XCODE_EMBED_APP_EXTENSIONS Synth1XUnit
    XCODE_EMBED_APP_EXTENSIONS_CODE_SIGN_ON_COPY YES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/apple/Synth1X.plist.in")
add_dependencies(Synth1X Synth1XUnit)
if(NOT IOS)
    target_sources(Synth1X PRIVATE apple/MacMidi.swift apple/MacSession.swift)
    target_link_libraries(Synth1X PRIVATE "-framework CoreMIDI")
    target_sources(Synth1XUnit PRIVATE apple/MacLibraryAccess.mm)
    set_source_files_properties(apple/MacLibraryAccess.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    # Desktop updates compare the same numeric release as VST3 and CLAP.
    # Store uploads keep their independently assigned build number.
    if(NOT SYNTH1X_STORE_TEAM)
        set(SYNTH1X_APP_BUILD "${SYNTH1X_NUMERIC_VERSION}")
        if(NOT DEFINED CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY)
            set_target_properties(Synth1X Synth1XUnit PROPERTIES XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-")
        endif()
    endif()
    set_target_properties(Synth1X PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_BINARY_DIR}/Release"
        XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_SOURCE_DIR}/apple/Sandbox.entitlements")
    set_target_properties(Synth1XUnit PROPERTIES XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS
        "${CMAKE_CURRENT_SOURCE_DIR}/apple/Synth1XUnit.entitlements")
endif()
if(SYNTH1X_STORE_TEAM)
    # Keep profile selection target-specific. The two bundle IDs cannot share a profile.
    set_target_properties(Synth1X Synth1XUnit PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Manual
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Distribution"
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${SYNTH1X_STORE_TEAM}"
        XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME YES)
    set_target_properties(Synth1X PROPERTIES
        XCODE_ATTRIBUTE_PROVISIONING_PROFILE_SPECIFIER "${SYNTH1X_APP_PROFILE}")
    set_target_properties(Synth1XUnit PROPERTIES
        XCODE_ATTRIBUTE_PROVISIONING_PROFILE_SPECIFIER "${SYNTH1X_UNIT_PROFILE}")
endif()
if(IOS)
    target_sources(Synth1XUnit PRIVATE editor/MobileEditor.mm editor/MobileDocuments.mm)
    set_source_files_properties(editor/MobileEditor.mm editor/MobileDocuments.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    set(SYNTH1X_APP_GROUP "group.${SYNTH1X_APP_ID}")
    # Only the container hosts the AUv3. Keep this entitlement out of the extension.
    set(SYNTH1X_HOST_AUDIO_ENTITLEMENT "")
    if(NOT IPLUG2_IOS_PLATFORM STREQUAL "SIMULATOR")
        set(SYNTH1X_HOST_AUDIO_ENTITLEMENT "<key>inter-app-audio</key><true/>")
    endif()
    configure_file(apple/AppGroup.entitlements.in AppGroup.entitlements @ONLY)
    configure_file(apple/AppHost.entitlements.in AppHost.entitlements @ONLY)
    target_sources(Synth1XCore PRIVATE apple/MobileSettings.mm)
    set_target_properties(Synth1XCore PROPERTIES OBJCXX_STANDARD 20)
    target_compile_definitions(Synth1XCore PRIVATE SYNTH1X_IOS_APP_GROUP="${SYNTH1X_APP_GROUP}")
    target_link_libraries(Synth1XCore PRIVATE "-framework Foundation")
    set_target_properties(Synth1X Synth1XUnit PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_BINARY_DIR}/AppGroup.entitlements"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
    set_target_properties(Synth1X PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_BINARY_DIR}/AppHost.entitlements")
endif()

# Only the licenses for code and fonts linked into this build.
function(apple_notice path name)
    set(notice "${CMAKE_CURRENT_BINARY_DIR}/notices/${name}")
    configure_file("${path}" "${notice}" COPYONLY)
    set_source_files_properties("${notice}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/notices)
    target_sources(Synth1X PRIVATE "${notice}")
endfunction()
apple_notice(../LICENSE LICENSE.txt)
apple_notice(resources/IPLUG2-LICENSE.txt iPlug2-LICENSE.txt)
apple_notice(resources/fonts/LICENSE.txt fonts-LICENSE.txt)
apple_notice(../third_party/miniz/LICENSE miniz-LICENSE.txt)
apple_notice(../third_party/libarchive/COPYING libarchive-COPYING.txt)
apple_notice(../third_party/libarchive/NOTICES libarchive-NOTICES.txt)
apple_notice(../third_party/xz/COPYING xz-COPYING.txt)
apple_notice(../third_party/xz/COPYING.0BSD xz-COPYING.0BSD.txt)
apple_notice(../third_party/tinyxml2/LICENSE tinyxml2-LICENSE.txt)
apple_notice("${IPLUG2_DIR}/Dependencies/IGraphics/NanoVG/LICENSE.txt" NanoVG-LICENSE.txt)
apple_notice("${IPLUG2_DIR}/Dependencies/IGraphics/NanoSVG/LICENSE.txt" NanoSVG-LICENSE.txt)
apple_notice("${IPLUG2_DIR}/Dependencies/IGraphics/MetalNanoVG/LICENSE" MetalNanoVG-LICENSE.txt)
if(NOT IOS)
    apple_notice(resources/RED-SWEATER-LICENSE.txt Red-Sweater-LICENSE.txt)
endif()
