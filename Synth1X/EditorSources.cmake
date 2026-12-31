set(synth1x_editor_sources
    editor/Synth1XEditor.cpp
    editor/EditorKeyboardFocus.cpp
    editor/EditorWindowBounds.cpp
    editor/EditorBackgroundImage.cpp
    editor/EditorStyle.cpp
    editor/EditorPaletteShell.cpp
    editor/EditorPaletteWindow.cpp
    editor/Synth1XPaletteEditor.cpp
    editor/EditorControls.cpp
    editor/SectionPreviews.cpp
    editor/Synth1XLibraryEditor.cpp)

if(APPLE)
    list(APPEND synth1x_editor_sources editor/LibraryDownloadApple.mm)
    set_source_files_properties(editor/LibraryDownloadApple.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
elseif(WIN32)
    list(APPEND synth1x_editor_sources editor/LibraryDownloadWindows.cpp)
    set(synth1x_download_library winhttp)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SYNTH1X_CURL REQUIRED IMPORTED_TARGET libcurl>=7.84)
    list(APPEND synth1x_editor_sources editor/LibraryDownloadLinux.cpp)
    set(synth1x_download_library PkgConfig::SYNTH1X_CURL)
endif()
