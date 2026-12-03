# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# Vulkan back end of the V.Flash renderer (core/vflash/gpu_vk.c).
#
# The core never links against Vulkan: gpu_vk.c opens the loader (vulkan-1.dll,
# libvulkan.so.1) when the renderer is chosen. Building it needs two things:
# the Vulkan headers and a GLSL compiler (glslangValidator or glslc, both in
# the Vulkan SDK) that turns the shaders in core/vflash/shaders into SPIR-V.
# When either is missing the back end is left out and the renderer list simply
# does not offer Vulkan; nothing else changes.
#
# Sets VDREAM_VULKAN, VDREAM_VULKAN_INCLUDE (header folders) and
# VDREAM_VULKAN_SPV_TARGET (the target that generates gpu_vk_spv.h).
# ---------------------------------------------------------------------------
set(VDREAM_VULKAN OFF)
set(VDREAM_VULKAN_INCLUDE "")
set(VDREAM_VULKAN_SPV_TARGET "")

function(vdream_setup_vulkan shaderDir outDir)
	if (EMSCRIPTEN OR APPLE)
		message(STATUS "Vulkan back end: off (not available on this platform)")
		return()
	endif()

	set(_hints "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/Bin32")
	find_program(VDREAM_GLSL_COMPILER NAMES glslangValidator glslc HINTS ${_hints})
	if (NOT VDREAM_GLSL_COMPILER)
		message(STATUS "Vulkan back end: off (glslangValidator or glslc not found; install the Vulkan SDK to enable it)")
		return()
	endif()

	find_path(VDREAM_VULKAN_HEADERS vulkan/vulkan.h HINTS "$ENV{VULKAN_SDK}/include" "$ENV{VULKAN_SDK}/Include")
	set(_inc "${VDREAM_VULKAN_HEADERS}")
	if (NOT _inc)
		if (NOT VDREAM_FETCH_DEPS)
			message(STATUS "Vulkan back end: off (vulkan/vulkan.h not found and VDREAM_FETCH_DEPS is off)")
			return()
		endif()
		include(FetchContent)
		FetchContent_Declare(vd_vulkan_headers
			GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
			GIT_TAG        v1.3.296
			GIT_SHALLOW    ON)
		FetchContent_MakeAvailable(vd_vulkan_headers)
		set(_inc "${vd_vulkan_headers_SOURCE_DIR}/include")
	endif()

	get_filename_component(_tool "${VDREAM_GLSL_COMPILER}" NAME_WE)
	set(_stages rect.vert rect.frag tri.vert tri.frag sprite.frag)
	set(_names "")
	set(_spvs "")
	foreach (_s IN LISTS _stages)
		string(REPLACE "." "_" _n "${_s}")
		set(_src "${shaderDir}/vk_${_s}")
		set(_spv "${outDir}/${_n}.spv")
		if (_tool STREQUAL "glslc")
			set(_cmd "${VDREAM_GLSL_COMPILER}" --target-env=vulkan1.0 -I "${shaderDir}" -o "${_spv}" "${_src}")
		else()
			set(_cmd "${VDREAM_GLSL_COMPILER}" -V --target-env vulkan1.0 "-I${shaderDir}" -o "${_spv}" "${_src}")
		endif()
		add_custom_command(OUTPUT "${_spv}"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${outDir}"
			COMMAND ${_cmd}
			DEPENDS "${_src}" "${shaderDir}/vk_ubo.glsl" "${shaderDir}/vk_frag.glsl"
			COMMENT "Compiling ${_s} to SPIR-V"
			VERBATIM)
		list(APPEND _names "${_n}")
		list(APPEND _spvs "${_spv}")
	endforeach()

	string(REPLACE ";" "," _namesArg "${_names}")
	set(_header "${outDir}/gpu_vk_spv.h")
	add_custom_command(OUTPUT "${_header}"
		COMMAND ${CMAKE_COMMAND} "-DDIR=${outDir}" "-DNAMES=${_namesArg}" "-DOUT=${_header}"
			-P "${CMAKE_SOURCE_DIR}/cmake/VDreamEmbedSpv.cmake"
		DEPENDS ${_spvs} "${CMAKE_SOURCE_DIR}/cmake/VDreamEmbedSpv.cmake"
		COMMENT "Embedding the Vulkan shaders"
		VERBATIM)
	add_custom_target(vdream_vulkan_spv DEPENDS "${_header}")

	message(STATUS "Vulkan back end: on (${VDREAM_GLSL_COMPILER})")
	set(VDREAM_VULKAN ON PARENT_SCOPE)
	set(VDREAM_VULKAN_INCLUDE "${_inc};${outDir}" PARENT_SCOPE)
	set(VDREAM_VULKAN_SPV_TARGET vdream_vulkan_spv PARENT_SCOPE)
endfunction()
