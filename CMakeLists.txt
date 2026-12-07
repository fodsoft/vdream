# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

cmake_minimum_required(VERSION 3.20)
project(VDream VERSION 2.0.0 LANGUAGES C)
set(VDREAM_VERSION "${PROJECT_VERSION}") # shown in About, compared by the updater

# An in-source build scatters thousands of generated files through the repo.
if (CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
	message(FATAL_ERROR "Do not build in the source folder. Use: cmake -S . -B build")
endif()

option(VDREAM_BUILD_SHARED_CORE "Build libvdream as a shared library (used by the Qt frontend)" ON)
option(VDREAM_BUILD_STANDALONE  "Build the SDL3 launcher (vdcore)" ON)
option(VDREAM_BUILD_GUI         "Build the Qt frontend" ON)
option(VDREAM_BUILD_TESTS       "Build the smoke tests and the V.Smile test cartridge" ON)
option(VDREAM_FETCH_DEPS        "Download SDL3 when it is not installed" ON)
option(VDREAM_BUILD_WASM        "WebAssembly build of the core module only (use emcmake, see make wasm)" OFF)

# WebAssembly: just the core. No launcher, Qt app, debugger, updater, tests or
# downloads; the module is vdreamcore.js + vdreamcore.wasm in <build>/bin.
if (VDREAM_BUILD_WASM)
	if (NOT EMSCRIPTEN)
		message(FATAL_ERROR "VDREAM_BUILD_WASM needs Emscripten: emcmake cmake -S . -B build/wasm -DVDREAM_BUILD_WASM=ON")
	endif()
	set(VDREAM_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)
	set(VDREAM_BUILD_GUI        OFF CACHE BOOL "" FORCE)
	set(VDREAM_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
	set(VDREAM_BUILD_SHARED_CORE OFF CACHE BOOL "" FORCE)
	set(VDREAM_BUILD_UPDATER    OFF CACHE BOOL "" FORCE)
	set(VDREAM_FETCH_DEPS       OFF CACHE BOOL "" FORCE)
endif()

# The launcher needs a window system and the Qt app needs a desktop; on
# Android only the core library is built here and a Java/Qt host loads it.
if (ANDROID)
	set(VDREAM_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)
endif()

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Every executable and DLL lands in <build>/bin, whatever the generator, so
# the result is never buried under per-configuration subfolders.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
foreach (config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
	set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config} ${CMAKE_BINARY_DIR}/bin)
	set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${config} ${CMAKE_BINARY_DIR}/bin)
	set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${config} ${CMAKE_BINARY_DIR}/lib)
endforeach()
if (UNIX)
	set(CMAKE_BUILD_RPATH $ORIGIN)
	set(CMAKE_INSTALL_RPATH $ORIGIN)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (MSVC)
	add_compile_options(/utf-8 /W3)
	add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
elseif (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
	add_compile_options(-Wall)
	# Release builds are compiled for speed; the emulation loop is the program.
	set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
	set(CMAKE_C_FLAGS_RELWITHDEBINFO "-O2 -g -DNDEBUG")
endif()

if (NOT DEFINED VDREAM_BUILD_UPDATER OR NOT VDREAM_BUILD_WASM)
	option(VDREAM_BUILD_UPDATER "Build the updater module (vdupdater)" ON)
endif()

if (VDREAM_BUILD_GUI OR VDREAM_BUILD_UPDATER)
	enable_language(CXX)
	set(CMAKE_CXX_STANDARD 20)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

# Windows resources: the executables' icons (assets/desktop/icon) and version info.
string(REPLACE "." "," VDREAM_VERSION_RC "${VDREAM_VERSION},0")
set(VDREAM_ICON_DESKTOP "${CMAKE_SOURCE_DIR}/assets/desktop/icon/vdream.ico")
set(VDREAM_ICON_CORE    "${CMAKE_SOURCE_DIR}/assets/desktop/icon/vdream_core.ico")
set(VDREAM_ICON_UPDATER "${CMAKE_SOURCE_DIR}/assets/desktop/icon/vdupdater.ico")
if (WIN32)
	enable_language(RC)
endif()

include(cmake/VDreamDeps.cmake)
add_subdirectory(core)
if (NOT VDREAM_BUILD_WASM)
	add_subdirectory(debugger)
endif()

if (VDREAM_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()

# The updater is a module like the core, the debugger and the GUI: it builds on its own.
if (VDREAM_BUILD_UPDATER)
	add_subdirectory(updater)
endif()

# After the SDL block above: the Qt frontend links SDL3 too, for gamepads.
if (VDREAM_BUILD_GUI)
	add_subdirectory(gui)
endif()

include(cmake/VDreamPackage.cmake)
