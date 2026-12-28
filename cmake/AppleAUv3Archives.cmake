# libarchive and xz perform hundreds of small configure-time compiler
# checks. Run them with Make on the same Apple SDK to avoid launching
# xcodebuild for each check. Keep the actual app and extension in Xcode.
include(ExternalProject)
set(archive_build "${CMAKE_CURRENT_BINARY_DIR}/archive-build")
set(archive_lib "${archive_build}/third_party/libarchive/libarchive/libarchive.a")
set(xz_lib "${archive_build}/third_party/xz/liblzma.a")
ExternalProject_Add(AppleArchiveBuild
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    BINARY_DIR "${archive_build}"
    CMAKE_GENERATOR "Unix Makefiles"
    CMAKE_ARGS -DSYNTH1X_BUILD_IPLUG2=OFF -DSYNTH1X_BUILD_TESTS=OFF
        -DSYNTH1X_BUILD_TOOLS=OFF -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}
        -DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}
        -DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}
        -DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}
        -DPython3_EXECUTABLE=${Python3_EXECUTABLE}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target archive_static --parallel 4
    BUILD_ALWAYS ON BUILD_BYPRODUCTS "${archive_lib}" "${xz_lib}" INSTALL_COMMAND "")
add_library(Synth1XArchives INTERFACE)
add_dependencies(Synth1XArchives AppleArchiveBuild)
target_include_directories(Synth1XArchives INTERFACE third_party/libarchive/libarchive)
target_compile_definitions(Synth1XArchives INTERFACE LIBARCHIVE_STATIC)
target_link_libraries(Synth1XArchives INTERFACE "${archive_lib}" "${xz_lib}" iconv)
