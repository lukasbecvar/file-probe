cmake_minimum_required(VERSION 3.16)

project(file-probe VERSION 2.0.0 LANGUAGES CXX)

# This file lives in compiler/, sources are one level up.
get_filename_component(FP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

option(FILE_PROBE_NO_FFMPEG "Build without FFmpeg (no audio/video details)" OFF)
option(FILE_PROBE_BUILD_TESTS "Build unit tests" ON)
option(FILE_PROBE_SANITIZE "Build with AddressSanitizer + UBSan" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(FILE_PROBE_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

function(file_probe_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
endfunction()

# ---------------------------------------------------------------- core library
file(GLOB FP_SOURCES CONFIGURE_DEPENDS "${FP_ROOT}/src/*.cpp")
list(REMOVE_ITEM FP_SOURCES "${FP_ROOT}/src/main.cpp")

add_library(file_probe_core STATIC ${FP_SOURCES})
target_include_directories(file_probe_core PUBLIC "${FP_ROOT}/include")
target_compile_definitions(file_probe_core PUBLIC FILE_PROBE_VERSION="${PROJECT_VERSION}")
file_probe_warnings(file_probe_core)

if(FILE_PROBE_NO_FFMPEG)
    target_compile_definitions(file_probe_core PUBLIC FILE_PROBE_NO_FFMPEG)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil)
    target_link_libraries(file_probe_core PUBLIC PkgConfig::FFMPEG)
endif()

# ---------------------------------------------------------------- executable
add_executable(file-probe "${FP_ROOT}/src/main.cpp")
target_link_libraries(file-probe PRIVATE file_probe_core)
file_probe_warnings(file-probe)

install(TARGETS file-probe RUNTIME DESTINATION bin)

# ---------------------------------------------------------------- tests
if(FILE_PROBE_BUILD_TESTS)
    enable_testing()
    add_executable(file-probe-tests "${FP_ROOT}/tests/test_main.cpp")
    target_link_libraries(file-probe-tests PRIVATE file_probe_core)
    file_probe_warnings(file-probe-tests)
    add_test(NAME unit-tests COMMAND file-probe-tests)
    add_test(NAME smoke-version COMMAND file-probe --version)
    add_test(NAME smoke-readme COMMAND file-probe -e "${FP_ROOT}/README.MD")
endif()
