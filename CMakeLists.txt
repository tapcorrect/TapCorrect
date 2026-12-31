cmake_minimum_required(VERSION 3.24)
# The oldest macOS supported; no other system reads this.
set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "")
project(PredictiveInput LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "PredictiveInput targets x64 only.")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS OFF)

foreach(outputConfig "" "_DEBUG" "_RELEASE" "_RELWITHDEBINFO" "_MINSIZEREL")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${outputConfig} ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY${outputConfig} ${CMAKE_BINARY_DIR}/bin)
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY${outputConfig} ${CMAKE_BINARY_DIR}/lib)
endforeach()

add_compile_definitions(
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    add_compile_options(/W4 /permissive-)
else()
    # GCC and Clang (the engine and its tests on Linux and the Mac). No fused
    # multiply-add: MSVC never fuses on its own, and a fused one rounds
    # differently, which can tip a score that sits on a threshold.
    # (Not for the Swift code of the Mac app.)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-Wall;-Wextra;-ffp-contract=off>")
endif()

# The diagnostics build (common/diagnostics.h): the tray's "Diagnostics"
# menu and the text service's local record of corrections, for
# development machines. Off in the regular build, where the code is compiled
# in as a no-op; the installer, the package and the update manifest of the
# diagnostics build are named apart ("-diagnostics"): scripts\package.ps1
# -Diagnostics.
option(PI_DIAGNOSTICS "Build with the local diagnostics file and its menu" OFF)
if(PI_DIAGNOSTICS)
    add_compile_definitions(PI_DIAGNOSTICS=1)
endif()

# Typed text in the Debug build's log (common/logging.h): off by default,
# since that log goes to OutputDebugString in every app the text service
# runs in. On for diagnosing only (build.ps1 -LogText).
option(PI_LOG_TEXT "Log typed text in Debug builds" OFF)
if(PI_LOG_TEXT)
    add_compile_definitions(PI_LOG_TEXT=1)
endif()

add_subdirectory(src/prediction)
add_subdirectory(src/typing)
add_subdirectory(src/ui)
# The front ends: on Windows the text service, the tray and the TSF tools;
# on the Mac the input method; elsewhere the IBus engine (built when IBus'
# development files are there).
if(WIN32)
    add_subdirectory(src/tip)
    add_subdirectory(src/loader)
    add_subdirectory(src/tray)
    add_subdirectory(src/test_app)
elseif(APPLE)
    add_subdirectory(src/mac)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/linux/CMakeLists.txt")
    add_subdirectory(src/linux)
endif()

# Resource files (dictionaries, ...) live next to the binaries that load
# them at runtime, resolved relative to each module's own path rather than
# the process's working directory (which a TIP loaded into an arbitrary
# host app can't control).
add_custom_target(CopyResources ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/resources/dictionaries
        ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dictionaries
)

add_subdirectory(tests)

# predictor_bench reads the dictionaries from bin\dictionaries too: without
# this, "build.ps1 -Target predictor_bench" silently checked the previous
# copy of a just-edited word list.
if(WIN32)
    add_dependencies(predictor_bench CopyResources)
endif()
