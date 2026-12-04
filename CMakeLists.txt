cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_GENERATOR MATCHES "^Visual Studio ")
    message(FATAL_ERROR "Requires a Visual Studio generator. Use vs2022-x86 or vs2026-x86.")
endif()

project(SAVi VERSION 0.1.0 LANGUAGES C CXX)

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

add_library(savi MODULE src/plugin.cpp src/logger.cpp src/client.cpp src/text.cpp src/renderer.cpp src/savi.def)
savi_target_settings(savi)
target_link_libraries(savi PRIVATE SAVi::samp minhook d3d9 dwrite d2d1 windowscodecs ole32 bcrypt shell32)
set_target_properties(savi PROPERTIES OUTPUT_NAME "SAVi" PREFIX "" SUFFIX ".asi")

install(TARGETS savi LIBRARY DESTINATION scripts RUNTIME DESTINATION scripts)
install(FILES SAVi.ini DESTINATION scripts)
install(FILES README.md THIRD_PARTY_NOTICES.md AGENTS.md DESTINATION .)
install(DIRECTORY .agents/ DESTINATION .agents FILES_MATCHING PATTERN "*.md")

option(SAVI_BUILD_TESTS "Build focused text, D3D9, logger and bootstrap fixtures" OFF)
if(SAVI_BUILD_TESTS)
    enable_testing()
    add_executable(savi_fixtures tests/fixtures.cpp src/logger.cpp src/client.cpp src/text.cpp src/renderer.cpp)
    savi_target_settings(savi_fixtures)
    target_compile_definitions(savi_fixtures PRIVATE SAVI_FIXTURE_BUILD)
    target_include_directories(savi_fixtures PRIVATE src)
    target_link_libraries(savi_fixtures PRIVATE SAVi::samp minhook d3d9 dwrite d2d1 windowscodecs ole32 bcrypt shell32)
    target_link_options(savi_fixtures PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:savi_samp>")
    get_target_property(samp_api_files savi_samp SOURCES)
    set(samp_header_checks)
    foreach(samp_api_file IN LISTS samp_api_files)
        if(samp_api_file MATCHES "\\.h$")
            get_filename_component(samp_header_name "${samp_api_file}" NAME)
            set(samp_header_check "${CMAKE_CURRENT_BINARY_DIR}/samp_header_checks/${samp_header_name}.cpp")
            file(GENERATE OUTPUT "${samp_header_check}" CONTENT "#include \"samp/${samp_header_name}\"\n")
            list(APPEND samp_header_checks "${samp_header_check}")
        endif()
    endforeach()
    add_library(savi_samp_header_checks OBJECT ${samp_header_checks})
    savi_target_settings(savi_samp_header_checks)
    target_link_libraries(savi_samp_header_checks PRIVATE SAVi::samp)
    add_test(NAME text_and_raster COMMAND savi_fixtures text)
    add_test(NAME isolated_device COMMAND savi_fixtures device)
    add_test(NAME isolated_logger COMMAND savi_fixtures logger)
    add_test(NAME module_diagnostics COMMAND savi_fixtures diagnostics)
    add_test(NAME isolated_bootstrap COMMAND savi_fixtures bootstrap "$<TARGET_FILE:savi>")
    add_test(NAME samp_api COMMAND savi_fixtures samp)
    set_tests_properties(isolated_logger module_diagnostics isolated_bootstrap PROPERTIES RESOURCE_LOCK savi_log_file)
endif()
