cmake_minimum_required(VERSION 3.16)

project(file-probe VERSION 2.0.0 LANGUAGES CXX)

# This file lives in compiler/, sources are one level up.
get_filename_component(FP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

option(FILE_PROBE_NO_FFMPEG "Build without FFmpeg (no audio/video details)" OFF)
option(FILE_PROBE_BUILD_TESTS "Build unit tests" ON)
option(FILE_PROBE_SANITIZE "Build with AddressSanitizer + UBSan" OFF)
option(FILE_PROBE_STATIC "Link a fully static binary (needs static FFmpeg libraries, e.g. musl/Alpine)" OFF)
# Release workflows set this from the git tag (e.g. v2.1.0 -> 2.1.0).
set(FILE_PROBE_VERSION "${PROJECT_VERSION}" CACHE STRING "Version embedded in the binary and packages")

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
target_compile_definitions(file_probe_core PUBLIC FILE_PROBE_VERSION="${FILE_PROBE_VERSION}")
file_probe_warnings(file_probe_core)

if(FILE_PROBE_NO_FFMPEG)
    target_compile_definitions(file_probe_core PUBLIC FILE_PROBE_NO_FFMPEG)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil)
    if(FILE_PROBE_STATIC)
        # Static FFmpeg needs its private dependencies too (pkg-config --static).
        target_include_directories(file_probe_core PUBLIC ${FFMPEG_STATIC_INCLUDE_DIRS})
        target_link_libraries(file_probe_core PUBLIC ${FFMPEG_STATIC_LDFLAGS})
    else()
        target_link_libraries(file_probe_core PUBLIC PkgConfig::FFMPEG)
    endif()
endif()

# ---------------------------------------------------------------- executable
add_executable(file-probe "${FP_ROOT}/src/main.cpp")
target_link_libraries(file-probe PRIVATE file_probe_core)
if(FILE_PROBE_STATIC)
    target_link_options(file-probe PRIVATE -static)
endif()
file_probe_warnings(file-probe)

install(TARGETS file-probe RUNTIME DESTINATION bin)
install(FILES "${FP_ROOT}/README.MD" "${FP_ROOT}/LICENSE" DESTINATION share/doc/file-probe)

# ---------------------------------------------------------------- tests
if(FILE_PROBE_BUILD_TESTS)
    enable_testing()
    file(GLOB FP_TEST_SOURCES CONFIGURE_DEPENDS "${FP_ROOT}/tests/*.cpp")
    add_executable(file-probe-tests ${FP_TEST_SOURCES})
    target_link_libraries(file-probe-tests PRIVATE file_probe_core)
    target_include_directories(file-probe-tests PRIVATE "${FP_ROOT}/tests")
    # End-to-end tests run the real binary.
    target_compile_definitions(file-probe-tests PRIVATE FILE_PROBE_BINARY="$<TARGET_FILE:file-probe>")
    add_dependencies(file-probe-tests file-probe)
    file_probe_warnings(file-probe-tests)
    if(FILE_PROBE_STATIC)
        target_link_options(file-probe-tests PRIVATE -static)
    endif()
    add_test(NAME unit-tests COMMAND file-probe-tests)
    add_test(NAME smoke-version COMMAND file-probe --version)
    add_test(NAME smoke-readme COMMAND file-probe -e "${FP_ROOT}/README.MD")
endif()

# ---------------------------------------------------------------- packaging (cpack -G DEB / RPM)
set(CPACK_PACKAGE_NAME "file-probe")
set(CPACK_PACKAGE_VERSION "${FILE_PROBE_VERSION}")
set(CPACK_PACKAGE_VENDOR "Lukáš Bečvář")
set(CPACK_PACKAGE_CONTACT "Lukáš Bečvář")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Show detailed information about files and directories")
set(CPACK_PACKAGE_DESCRIPTION "Command-line utility that inspects files and directories: content-based type detection, \
filesystem metadata, checksums, text statistics, image EXIF, audio/video streams, archives, PDF and ELF details.")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/lukasbecvar/file-probe")
set(CPACK_RESOURCE_FILE_LICENSE "${FP_ROOT}/LICENSE")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_STRIP_FILES ON)
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)  # dependencies (libavformat...) detected from the binary

set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_RPM_PACKAGE_GROUP "Applications/System")
set(CPACK_RPM_PACKAGE_URL "https://github.com/lukasbecvar/file-probe")
set(CPACK_RPM_PACKAGE_AUTOREQ ON)        # dependencies detected by rpmbuild
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/doc)

include(CPack)
