cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_GENERATOR MATCHES "^Visual Studio ")
    message(FATAL_ERROR "Requires a Visual Studio generator. Use vs2022-x86 or vs2026-x86.")
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SAVI_VERSION)
string(STRIP "${SAVI_VERSION}" SAVI_VERSION)
if(NOT SAVI_VERSION MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
    message(FATAL_ERROR "VERSION must contain major.minor.patch, with no prefix, suffix or leading zeroes.")
endif()
project(SAVi VERSION "${SAVI_VERSION}" LANGUAGES C CXX RC)

foreach(component MAJOR MINOR PATCH)
    if(PROJECT_VERSION_${component} GREATER 65535)
        message(FATAL_ERROR "Each VERSION component must be at most 65535 for Windows file-version metadata.")
    endif()
endforeach()
configure_file(VERSION generated/VERSION COPYONLY)
configure_file(src/version.hpp.in generated/version.hpp @ONLY)
configure_file(src/version.rc.in generated/version.rc @ONLY)

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    message(FATAL_ERROR "Requires Windows and Microsoft cl.exe.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Requires x86. Use the vs2022-x86 or vs2026-x86 preset (Win32).")
endif()

include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
#if !defined(_MSC_VER) || !defined(_M_IX86)
#error Requires Microsoft cl.exe targeting x86.
#endif
int main() { return 0; }
" SAVI_REQUIRED_COMPILER)
if(NOT SAVI_REQUIRED_COMPILER)
    message(FATAL_ERROR "Requires Microsoft cl.exe targeting x86 (_M_IX86).")
endif()

function(savi_target_settings target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /EHsc /permissive- /Zc:__cplusplus)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    set_target_properties(${target} PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        CXX_EXTENSIONS OFF)
endfunction()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/lib/minhook/CMakeLists.txt")
    message(FATAL_ERROR "Initialize MinHook with: git submodule update --init --recursive")
endif()
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
add_subdirectory(lib/minhook EXCLUDE_FROM_ALL)
set_target_properties(minhook PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_subdirectory(src/samp)
savi_target_settings(savi_samp)

set(SAVI_SOURCES
    src/runtime.cpp src/config.cpp src/logger.cpp
    src/common/scope_exit.hpp src/common/types.hpp

    src/client/client.cpp src/client/chat.cpp src/client/input.cpp
    src/client/dialog.cpp src/client/drawing.cpp

    src/unicode/text.cpp src/unicode/style.cpp
    src/unicode/renderer.cpp src/unicode/win32_text.cpp src/unicode/labels.cpp
    src/unicode/chat/feature.cpp src/unicode/chat/history.cpp
    src/unicode/input/feature.cpp src/unicode/input/buffer.cpp
    src/unicode/dialog/feature.cpp src/unicode/dialog/model.cpp)

add_library(savi MODULE src/plugin.cpp ${SAVI_SOURCES} src/savi.def
    "${CMAKE_CURRENT_BINARY_DIR}/generated/version.rc")
savi_target_settings(savi)
target_include_directories(savi PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(savi PRIVATE SAVi::samp minhook d3d9 dwrite d2d1 windowscodecs ole32 bcrypt shell32 imm32)
set_target_properties(savi PROPERTIES OUTPUT_NAME "SAVi" PREFIX "" SUFFIX ".asi")

install(TARGETS savi LIBRARY DESTINATION scripts RUNTIME DESTINATION scripts)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/VERSION" LICENSE README.md DESTINATION .)
install(FILES lib/minhook/LICENSE.txt DESTINATION licenses RENAME MinHook.txt)

option(SAVI_BUILD_TESTS "Build maintainer-local fixtures (requires tests/)" OFF)
if(SAVI_BUILD_TESTS)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
        message(FATAL_ERROR "SAVI_BUILD_TESTS requires the maintainer-local tests/ directory. Use OFF for public builds.")
    endif()
    enable_testing()
    add_subdirectory(tests)
endif()
