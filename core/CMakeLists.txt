# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# Emulation core. It has no windowing, audio-device or image-library
# dependency: frames and samples are handed to whoever embeds it. Only the
# launcher at the bottom (vdcore) needs SDL3.
# ---------------------------------------------------------------------------
set(VDREAM_CORE_SOURCES
	core.c
	config.c
	settings.c
	autodetect.c
	threads.c
	bindings.c
	filter.c
	scaler.c
	trace.c
	state.c
	rewind.c
	log.c
	video.c
	sound.c
	cpuinfo.c
	achievements.c
	hash.c
	validate.c
	known_games.c
	media.c
	discfs.c
	resources.c
	cheats.c

	jit/common.c
	jit/emit_x86.c
	jit/emit_a64.c
	jit/emit_none.c

	vsmile/alarm.c
	vsmile/baby.c
	vsmile/bus.c
	vsmile/controller.c
	vsmile/cpu.c
	vsmile/dma.c
	vsmile/gpio.c
	vsmile/jit.c
	vsmile/misc.c
	vsmile/ppu.c
	vsmile/unsp_disasm.c
	vsmile/spu.c
	vsmile/timers.c
	vsmile/uart.c
	vsmile/vsmile.c

	vflash/arm9.c
	vflash/audio.c
	vflash/cdda_dma.c
	vflash/cdrom.c
	vflash/cdsp.c
	vflash/cp15.c
	vflash/disasm.c
	vflash/ge.c
	vflash/hw.c
	vflash/dynarec.c
	vflash/gpu_ge.c
	vflash/gpu_gl.c
	vflash/gpu_vk.c
	vflash/gpu_d3d11.c
	vflash/gpu_d3d12.c
	vflash/jit.c
	vflash/machine.c
	vflash/midi.c
	vflash/vflash.c
	vflash/zevio_dsp.c
	vflash/zsp400.c
	vflash/zsp400_jit.c
)

# RetroAchievements client (3rdparty/rcheevos, MIT). Lua is left out.
set(VDREAM_RCHEEVOS_DIR ${CMAKE_SOURCE_DIR}/3rdparty/rcheevos)
file(GLOB VDREAM_RCHEEVOS_SOURCES CONFIGURE_DEPENDS
	${VDREAM_RCHEEVOS_DIR}/src/api/*.c
	${VDREAM_RCHEEVOS_DIR}/src/client/*.c
	${VDREAM_RCHEEVOS_DIR}/src/hash/*.c
	${VDREAM_RCHEEVOS_DIR}/src/runtime/*.c
	${VDREAM_RCHEEVOS_DIR}/src/util/*.c)

# Compiled once, then linked into the static and shared flavours.
add_library(vdream_objs OBJECT ${VDREAM_CORE_SOURCES} ${VDREAM_RCHEEVOS_SOURCES})
target_include_directories(vdream_objs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(vdream_objs PRIVATE ${VDREAM_RCHEEVOS_DIR}/include)
target_compile_definitions(vdream_objs PRIVATE RC_STATIC RC_DISABLE_LUA)
# Vulkan back end of the V.Flash renderer; left out when the headers or the shader compiler are missing.
include(${CMAKE_SOURCE_DIR}/cmake/VDreamVulkan.cmake)
vdream_setup_vulkan(${CMAKE_CURRENT_SOURCE_DIR}/vflash/shaders ${CMAKE_CURRENT_BINARY_DIR}/spv)
if (VDREAM_VULKAN)
	target_compile_definitions(vdream_objs PRIVATE VDREAM_VULKAN=1)
	target_include_directories(vdream_objs PRIVATE ${VDREAM_VULKAN_INCLUDE})
	add_dependencies(vdream_objs ${VDREAM_VULKAN_SPV_TARGET})
endif()
if (UNIX AND NOT EMSCRIPTEN)
	find_package(Threads REQUIRED)
	target_link_libraries(vdream_objs PUBLIC m Threads::Threads ${CMAKE_DL_LIBS})
elseif (UNIX)
	target_link_libraries(vdream_objs PUBLIC m)
endif()
# libarchive / libchdr (cmake/VDreamDeps.cmake); either may be absent.
target_compile_definitions(vdream_objs PUBLIC ${VDREAM_DEP_DEFS})
if (VDREAM_DEP_LIBS)
	target_link_libraries(vdream_objs PUBLIC ${VDREAM_DEP_LIBS})
endif()
if (VDREAM_ARCHIVE_INCLUDE)
	target_include_directories(vdream_objs PUBLIC ${VDREAM_ARCHIVE_INCLUDE})
endif()
if (VDREAM_CHD_INCLUDE)
	target_include_directories(vdream_objs PUBLIC ${VDREAM_CHD_INCLUDE})
endif()

add_library(vdreamcore_static STATIC $<TARGET_OBJECTS:vdream_objs>)
target_link_libraries(vdreamcore_static PUBLIC vdream_objs)

if (VDREAM_BUILD_SHARED_CORE)
	add_library(vdreamcore SHARED $<TARGET_OBJECTS:vdream_objs>)
	target_link_libraries(vdreamcore PUBLIC vdream_objs)
	# Without this a Windows DLL exports nothing and the frontend cannot link.
	set_target_properties(vdreamcore PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
	# The file is libvdream.dll / libvdream.so; the debug database keeps its own name so it does not
	# collide with the frontend's vdream.pdb.
	set_target_properties(vdreamcore PROPERTIES OUTPUT_NAME vdream PDB_NAME vdreamcore)
	install(TARGETS vdreamcore RUNTIME DESTINATION . LIBRARY DESTINATION .)
endif()

if (VDREAM_BUILD_STANDALONE)
	find_package(SDL3 CONFIG QUIET)
	if (NOT SDL3_FOUND)
		if (NOT VDREAM_FETCH_DEPS)
			message(FATAL_ERROR "SDL3 not found. Install it or enable VDREAM_FETCH_DEPS.")
		endif()
		include(FetchContent)
		set(SDL_SHARED OFF CACHE BOOL "" FORCE)
		set(SDL_STATIC ON  CACHE BOOL "" FORCE)
		set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
		set(SDL_TESTS OFF CACHE BOOL "" FORCE)
		set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
		set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
		FetchContent_Declare(SDL3
			GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
			GIT_TAG        release-3.2.30
			GIT_SHALLOW    ON)
		FetchContent_MakeAvailable(SDL3)
	endif()

	add_executable(vdcore main.c input.c render.c $<TARGET_OBJECTS:vdebugger_objs>)
	target_link_libraries(vdcore PRIVATE vdreamcore_static vdebugger_objs SDL3::SDL3)
	if (WIN32)
		configure_file(vdcore.rc ${CMAKE_CURRENT_BINARY_DIR}/vdcore.rc @ONLY)
		target_sources(vdcore PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/vdcore.rc)
	endif()
	install(TARGETS vdcore RUNTIME DESTINATION .)
endif()

# The pixel loops of the scaler are the one place where -O3 (vectorization) pays off.
if (CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
	set_source_files_properties(scaler.c filter.c PROPERTIES COMPILE_OPTIONS "-O3")
endif()

# ---------------------------------------------------------------------------
# WebAssembly module (VDREAM_BUILD_WASM): the core behind the flat functions of
# wasm/wasm_api.c. The JITs are off by themselves (no x86/ARM host), the
# thread pool runs serially, and the game file goes through the virtual file
# system (FS.writeFile) before vd_open.
# ---------------------------------------------------------------------------
if (VDREAM_BUILD_WASM)
	add_executable(vdreamcore_wasm wasm/wasm_api.c)
	target_link_libraries(vdreamcore_wasm PRIVATE vdreamcore_static)
	set_target_properties(vdreamcore_wasm PROPERTIES
		OUTPUT_NAME "vdreamcore"
		SUFFIX ".js")
	target_link_options(vdreamcore_wasm PRIVATE
		-sMODULARIZE=1
		-sEXPORT_NAME=VDreamCore
		-sALLOW_MEMORY_GROWTH=1
		-sINITIAL_MEMORY=134217728
		-sSTACK_SIZE=1048576
		-sFILESYSTEM=1
		-sNO_EXIT_RUNTIME=1
		-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,FS,HEAPU8,HEAP32,HEAPU32
		-sEXPORTED_FUNCTIONS=_malloc,_free,_main)
	target_link_libraries(vdreamcore_wasm PRIVATE -O2)
endif()
