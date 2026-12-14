# SPDX-License-Identifier: BSD-3-Clause
# CMake Toolchain File for Cross-Compiling Krita 6 & Dependencies for iPadOS / iOS
#
# Supported IOS_PLATFORM values:
#   OS64            - Physical iPad / iPhone devices (iphoneos, arm64) [Default]
#   SIMULATORARM64  - iPad Simulator on Apple Silicon Macs (iphonesimulator, arm64)
#   SIMULATOR64     - iPad Simulator on Intel Macs (iphonesimulator, x86_64)

cmake_minimum_required(VERSION 3.22)

if(NOT DEFINED KRITA_IOS_PLATFORM)
    if(DEFINED IOS_PLATFORM AND NOT "${IOS_PLATFORM}" STREQUAL "")
        set(KRITA_IOS_PLATFORM "${IOS_PLATFORM}")
    elseif(DEFINED ENV{IOS_PLATFORM} AND NOT "$ENV{IOS_PLATFORM}" STREQUAL "")
        set(KRITA_IOS_PLATFORM "$ENV{IOS_PLATFORM}")
    else()
        set(KRITA_IOS_PLATFORM "OS64")
    endif()
endif()
set(KRITA_IOS_PLATFORM "${KRITA_IOS_PLATFORM}" CACHE STRING "Target iOS platform (OS64, SIMULATORARM64, SIMULATOR64)")
# Unset IOS_PLATFORM so legacy 3rd-party CMake scripts (e.g. FreeType) with hardcoded 2015 checks do not conflict
unset(IOS_PLATFORM)
unset(IOS_PLATFORM CACHE)

if(KRITA_IOS_PLATFORM STREQUAL "OS64" OR KRITA_IOS_PLATFORM STREQUAL "OS")
    set(_IOS_SDK_NAME "iphoneos")
    set(_IOS_ARCH "arm64")
elseif(KRITA_IOS_PLATFORM STREQUAL "SIMULATORARM64" OR KRITA_IOS_PLATFORM STREQUAL "SIMULATOR")
    set(_IOS_SDK_NAME "iphonesimulator")
    set(_IOS_ARCH "arm64")
elseif(KRITA_IOS_PLATFORM STREQUAL "SIMULATOR64")
    set(_IOS_SDK_NAME "iphonesimulator")
    set(_IOS_ARCH "x86_64")
else()
    message(FATAL_ERROR "Unsupported KRITA_IOS_PLATFORM='${KRITA_IOS_PLATFORM}'. Expected OS64, SIMULATORARM64, or SIMULATOR64.")
endif()

set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_SYSTEM_PROCESSOR "${_IOS_ARCH}")
set(CMAKE_OSX_ARCHITECTURES "${_IOS_ARCH}" CACHE STRING "Target iOS architecture" FORCE)

if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    if(DEFINED ENV{IOS_DEPLOYMENT_TARGET} AND NOT "$ENV{IOS_DEPLOYMENT_TARGET}" STREQUAL "")
        set(_IOS_MIN_TARGET "$ENV{IOS_DEPLOYMENT_TARGET}")
    else()
        set(_IOS_MIN_TARGET "16.0")
    endif()
    set(CMAKE_OSX_DEPLOYMENT_TARGET "${_IOS_MIN_TARGET}" CACHE STRING "Minimum iPadOS/iOS version" FORCE)
endif()

# Resolve full SDK path via xcrun on macOS host
if(CMAKE_HOST_APPLE)
    execute_process(
        COMMAND xcrun --sdk ${_IOS_SDK_NAME} --show-sdk-path
        OUTPUT_VARIABLE _IOS_SDK_PATH
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _XCRUN_RES
    )
    if(NOT _XCRUN_RES EQUAL 0 OR NOT EXISTS "${_IOS_SDK_PATH}")
        message(FATAL_ERROR "Failed to locate '${_IOS_SDK_NAME}' SDK via xcrun.")
    endif()
    set(CMAKE_OSX_SYSROOT "${_IOS_SDK_PATH}" CACHE PATH "iOS SDK sysroot" FORCE)

    execute_process(
        COMMAND xcrun --sdk ${_IOS_SDK_NAME} --find clang
        OUTPUT_VARIABLE _IOS_CLANG
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    execute_process(
        COMMAND xcrun --sdk ${_IOS_SDK_NAME} --find clang++
        OUTPUT_VARIABLE _IOS_CLANGXX
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    set(CMAKE_C_COMPILER "${_IOS_CLANG}" CACHE FILEPATH "iOS C compiler")
    set(CMAKE_CXX_COMPILER "${_IOS_CLANGXX}" CACHE FILEPATH "iOS C++ compiler")

    # Resolve host ninja binary explicitly before hermetic search flags disable PATH program lookup
    if(NOT CMAKE_MAKE_PROGRAM)
        find_program(_HOST_NINJA NAMES ninja ninja-build HINTS /opt/homebrew/bin /usr/local/bin)
        if(_HOST_NINJA)
            set(CMAKE_MAKE_PROGRAM "${_HOST_NINJA}" CACHE FILEPATH "Host Ninja build tool")
        endif()
    endif()
else()
    set(CMAKE_OSX_SYSROOT "${_IOS_SDK_NAME}" CACHE STRING "iOS SDK sysroot")
endif()

# Force static libraries & PIC across all 3rd-party deps, KF6, and Krita
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static libraries on iOS" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON CACHE BOOL "Enable PIC" FORCE)
set(KF_IGNORE_PLATFORM_CHECK ON CACHE BOOL "Allow cross-compiling KDE Frameworks 6 for iOS" FORCE)

# Disable automatic Xcode code signing during CI / unsigned builds
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO" CACHE STRING "" FORCE)
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO" CACHE STRING "" FORCE)
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "" CACHE STRING "" FORCE)
set(CMAKE_MACOSX_BUNDLE YES)

# Pull prefix paths from cache or environment so hermetic root path isolation works
if(NOT DEFINED KRITA_IOS_DEPS_PREFIX AND DEFINED ENV{KRITA_IOS_DEPS_PREFIX})
    set(KRITA_IOS_DEPS_PREFIX "$ENV{KRITA_IOS_DEPS_PREFIX}" CACHE PATH "Krita iOS 3rdparty + KF6 prefix")
endif()
if(NOT DEFINED QT_IOS_PREFIX AND DEFINED ENV{QT_IOS_PREFIX})
    set(QT_IOS_PREFIX "$ENV{QT_IOS_PREFIX}" CACHE PATH "Qt6 for iOS prefix")
endif()
if(NOT DEFINED QT_HOST_PATH AND DEFINED ENV{QT_HOST_PATH})
    set(QT_HOST_PATH "$ENV{QT_HOST_PATH}" CACHE PATH "Qt6 macOS host tools prefix")
endif()

set(_IOS_ROOT_PATHS "")
if(KRITA_IOS_DEPS_PREFIX)
    list(APPEND _IOS_ROOT_PATHS "${KRITA_IOS_DEPS_PREFIX}")
endif()
if(QT_IOS_PREFIX)
    list(APPEND _IOS_ROOT_PATHS "${QT_IOS_PREFIX}")
endif()
if(CMAKE_OSX_SYSROOT)
    list(APPEND _IOS_ROOT_PATHS "${CMAKE_OSX_SYSROOT}")
endif()

set(CMAKE_FIND_ROOT_PATH ${_IOS_ROOT_PATHS} CACHE STRING "Hermetic iOS search roots" FORCE)
set(CMAKE_PREFIX_PATH "${KRITA_IOS_DEPS_PREFIX};${QT_IOS_PREFIX}" CACHE STRING "CMake prefix path" FORCE)

# Hermetically isolate headers/libs/packages from host macOS Homebrew (/opt/homebrew)
# while still allowing host build tools (moc, rcc, uic, kconfig_compiler_kf6, ninja, python, pkg-config) via PATH.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
