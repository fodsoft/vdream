# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# After every build the runtime files go next to the executables (Qt, SDL, the
# compiler runtime and the plugins) so the build folder runs by double click
# with no MSYS2 / Qt environment, and a SHA-256 manifest of what must not
# change is written for System > Check integrity.
# ---------------------------------------------------------------------------
if (ANDROID OR VDREAM_BUILD_WASM OR CMAKE_CROSSCOMPILING)
	return()
endif()

set(_vd_exes "")
set(_vd_libs "")
foreach (_t vdream vdcore vdupdater)
	if (TARGET ${_t})
		list(APPEND _vd_exes $<TARGET_FILE:${_t}>)
		list(APPEND _vd_deps ${_t})
	endif()
endforeach()
if (TARGET vdreamcore)
	list(APPEND _vd_libs $<TARGET_FILE:vdreamcore>)
	list(APPEND _vd_deps vdreamcore)
endif()
if (NOT _vd_exes)
	return()
endif()

if (TARGET vdream OR TARGET vdupdater)
	find_package(Qt6 QUIET COMPONENTS Core)
endif()

set(_vd_search "")
set(_vd_plugin_dir "")
set(_vd_windeployqt "")
if (TARGET Qt6::Core)
	if (QT6_INSTALL_PREFIX)
		set(_vd_qt_prefix ${QT6_INSTALL_PREFIX})
	else()
		get_filename_component(_vd_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
	endif()
	foreach (_dir ${QT6_INSTALL_BINS} ${QT6_INSTALL_LIBS} bin lib)
		if (IS_ABSOLUTE "${_dir}")
			list(APPEND _vd_search "${_dir}")
		else()
			list(APPEND _vd_search "${_vd_qt_prefix}/${_dir}")
		endif()
	endforeach()
	foreach (_dir ${QT6_INSTALL_PLUGINS} plugins "${Qt6_DIR}/../../qt6/plugins" "${Qt6_DIR}/../../../share/qt6/plugins")
		if (NOT IS_ABSOLUTE "${_dir}")
			set(_dir "${_vd_qt_prefix}/${_dir}")
		endif()
		if (NOT _vd_plugin_dir AND EXISTS "${_dir}/platforms")
			get_filename_component(_vd_plugin_dir "${_dir}" ABSOLUTE)
		endif()
	endforeach()
	if (WIN32 AND TARGET vdream)
		find_program(VDREAM_WINDEPLOYQT NAMES windeployqt6 windeployqt-qt6 windeployqt HINTS ${_vd_search})
		set(_vd_windeployqt ${VDREAM_WINDEPLOYQT})
	endif()
endif()
list(APPEND _vd_search ${CMAKE_PREFIX_PATH})
get_filename_component(_vd_compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
list(APPEND _vd_search "${_vd_compiler_dir}")

if (WIN32)
	set(_vd_target_windows ON)
else()
	set(_vd_target_windows OFF)
endif()

string(JOIN "|" _vd_exes_arg ${_vd_exes})
string(JOIN "|" _vd_libs_arg ${_vd_libs})
string(JOIN "|" _vd_search_arg ${_vd_search})

add_custom_target(vdream_package ALL
	COMMAND ${CMAKE_COMMAND}
		"-DBIN_DIR=${CMAKE_BINARY_DIR}/bin"
		"-DEXECUTABLES=${_vd_exes_arg}"
		"-DLIBRARIES=${_vd_libs_arg}"
		"-DSEARCH_DIRS=${_vd_search_arg}"
		"-DTARGET_WINDOWS=${_vd_target_windows}"
		"-DWINDEPLOYQT=${_vd_windeployqt}"
		"-DQT_PLUGIN_DIR=${_vd_plugin_dir}"
		"-DSCRIPT_DIR=${CMAKE_SOURCE_DIR}/cmake"
		-P ${CMAKE_SOURCE_DIR}/cmake/VDreamPackageRun.cmake
	DEPENDS ${_vd_deps}
	COMMENT "Deploying the runtime files and writing the integrity manifest"
	VERBATIM)
add_dependencies(vdream_package ${_vd_deps})

if (UNIX AND NOT APPLE)
	foreach (_t vdream vdcore)
		if (TARGET ${_t})
			target_link_options(${_t} PRIVATE LINKER:--disable-new-dtags)
		endif()
	endforeach()
endif()
