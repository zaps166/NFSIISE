cmake_minimum_required(VERSION 3.16)

project(nfs2se VERSION 2.0.4 LANGUAGES CXX)

if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NFS_BUILD_TESTS "Build tests" OFF)
option(NFS_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(NFS_LTO "Enable link-time optimization in optimized builds" ON)

set(NFS_LTO_FLAG "")
if(NFS_LTO)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(NFS_LTO_FLAG "-flto=auto")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(NFS_LTO_FLAG "-flto")
    endif()
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

find_package(SDL3 3.4 CONFIG REQUIRED)

set(NFS_TOMLPLUSPLUS_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/toml++/include")
if(NOT EXISTS "${NFS_TOMLPLUSPLUS_INCLUDE}/toml++/toml.hpp")
    message(FATAL_ERROR "toml++ submodule is missing")
endif()

function(nfs_common_target target)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -fwrapv)
    endif()

    if(NFS_SANITIZE)
        target_compile_options(${target} PRIVATE
            -fsanitize=address,undefined
            -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE
            -fsanitize=address,undefined)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
        target_compile_definitions(${target} PRIVATE
            NOMINMAX
            WIN32_LEAN_AND_MEAN
            SDL_MAIN_HANDLED
            _WIN32_WINNT=0x0A00)
    else()
        target_compile_definitions(${target} PRIVATE
            _FILE_OFFSET_BITS=64)
    endif()

    if(NFS_LTO AND NOT NFS_LTO_FLAG STREQUAL "")
        foreach(config Release RelWithDebInfo MinSizeRel)
            target_compile_options(${target} PRIVATE $<$<CONFIG:${config}>:${NFS_LTO_FLAG}>)
            target_link_options(${target} PRIVATE $<$<CONFIG:${config}>:${NFS_LTO_FLAG}>)
        endforeach()
    endif()
endfunction()

function(nfs_strict_warnings target)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
            -Wshadow
            -Wnon-virtual-dtor
            -Wold-style-cast)
    endif()
endfunction()

# Wrapper, platform and game reimplementation sources.
set(NFS_WRAPPER_SOURCES
    platform/file.cpp
    platform/gl_api.cpp
    platform/gl_context.cpp
    platform/mapping.cpp
    platform/window.cpp
    abi/handle.cpp
    app/config.cpp
    app/wrapper.cpp
    game/audio.cpp
    game/cockpit.cpp
    game/hud.cpp
    game/texture.cpp
    game/timer.cpp
    game/widescreen.cpp
    game/track_records.cpp
    glide/gl_backend.cpp
    glide/glide.cpp
    win32/crt.cpp
    win32/dinput.cpp
    win32/error.cpp
    win32/file.cpp
    win32/path.cpp
    win32/sync.cpp
    win32/system.cpp
    win32/user32.cpp
    win32/winmm.cpp
    win32/wsock32.cpp)

# Headers are listed in the target only to show them in IDE project trees.
set(NFS_WRAPPER_HEADERS
    platform/file.hpp
    platform/gl_api.hpp
    platform/gl_context.hpp
    platform/mapping.hpp
    platform/window.hpp
    abi/guest.hpp
    abi/handle.hpp
    abi/win32.hpp
    app/config.hpp
    app/wrapper.hpp
    game/audio.hpp
    game/cockpit.hpp
    game/hud.hpp
    game/texture.hpp
    game/timer.hpp
    game/widescreen.hpp
    glide/gl_backend.hpp
    glide/glide.hpp
    glide/glide_types.hpp
    win32/crt.hpp
    win32/dinput.hpp
    win32/error.hpp
    win32/file.hpp
    win32/path.hpp
    win32/sync.hpp
    win32/system.hpp
    win32/user32.hpp
    win32/winmm.hpp
    win32/wsock32.hpp)

add_library(nfs_wrapper STATIC
    ${NFS_WRAPPER_SOURCES}
    ${NFS_WRAPPER_HEADERS})
target_include_directories(nfs_wrapper SYSTEM PRIVATE "${NFS_TOMLPLUSPLUS_INCLUDE}")
target_link_libraries(nfs_wrapper PUBLIC SDL3::SDL3)
if(WIN32)
    target_link_libraries(nfs_wrapper PUBLIC ws2_32 winmm)
endif()
if(APPLE)
    find_library(CORE_FOUNDATION_FRAMEWORK CoreFoundation)
    if(NOT CORE_FOUNDATION_FRAMEWORK)
        message(FATAL_ERROR "CoreFoundation framework not found")
    endif()
    target_link_libraries(nfs_wrapper PUBLIC ${CORE_FOUNDATION_FRAMEWORK})
endif()
nfs_common_target(nfs_wrapper)
nfs_strict_warnings(nfs_wrapper)
target_compile_definitions(nfs_wrapper PRIVATE NFS2SE_VERSION="${PROJECT_VERSION}")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(ANDROID)
    # Each ABI has its own build tree; avoid parallel writes to the source tree.
    set(NFS_GAME_CPP "${CMAKE_CURRENT_BINARY_DIR}/NFS2SE.cpp")
else()
    set(NFS_GAME_CPP "${CMAKE_CURRENT_SOURCE_DIR}/game/NFS2SE.cpp")
endif()
add_custom_command(
    OUTPUT "${NFS_GAME_CPP}"
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/nfs_asm_to_cpp.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/asm/NFS2SE.asm"
        "${NFS_GAME_CPP}"
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/asm/NFS2SE.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/nfs_asm_to_cpp.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/code1.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/code2.cpp"
    VERBATIM)

if(ANDROID)
    add_library(${PROJECT_NAME} SHARED
        app/main.cpp
        "${NFS_GAME_CPP}")
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "main")
else()
    add_executable(${PROJECT_NAME}
        app/main.cpp
        "${NFS_GAME_CPP}")
endif()
if(WIN32)
    target_sources(${PROJECT_NAME} PRIVATE resources/windows/nfs2se.rc)
endif()
if(WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Release")
    set_target_properties(${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE nfs_wrapper)
nfs_common_target(${PROJECT_NAME})
if(APPLE)
    target_compile_definitions(${PROJECT_NAME} PRIVATE SWAP_WINDOW_AND_GL_THREAD)
endif()

if(NFS_BUILD_TESTS)
    enable_testing()

    add_executable(nfs2se_platform_test
        tests/platform_test.cpp)
    target_link_libraries(nfs2se_platform_test PRIVATE nfs_wrapper)
    nfs_common_target(nfs2se_platform_test)
    nfs_strict_warnings(nfs2se_platform_test)

    set(NFS_GOOGLETEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/googletest")
    if(NOT EXISTS "${NFS_GOOGLETEST_DIR}/googletest/CMakeLists.txt")
        message(FATAL_ERROR "GoogleTest submodule is missing")
    endif()

    set(BUILD_GMOCK OFF CACHE BOOL "Build googlemock" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "Install GoogleTest" FORCE)
    add_subdirectory("${NFS_GOOGLETEST_DIR}" "${CMAKE_BINARY_DIR}/third_party/googletest" EXCLUDE_FROM_ALL)

    include(GoogleTest)

    add_executable(nfs2se_core_test
        tests/core_test.cpp)
    target_link_libraries(nfs2se_core_test PRIVATE nfs_wrapper GTest::gtest)
    nfs_common_target(nfs2se_core_test)
    nfs_strict_warnings(nfs2se_core_test)
    gtest_discover_tests(nfs2se_core_test)
endif()
