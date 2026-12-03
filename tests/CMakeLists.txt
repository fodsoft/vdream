# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

if (CMAKE_CROSSCOMPILING)
	find_program(VDREAM_HOST_CC NAMES cc gcc clang)
	set(_vd_cc ${VDREAM_HOST_CC})
	set(_vd_msvc OFF)
	set(_vd_host_exe "")
else()
	set(_vd_cc ${CMAKE_C_COMPILER})
	set(_vd_msvc ${MSVC})
	set(_vd_host_exe ${CMAKE_EXECUTABLE_SUFFIX})
endif()

if (NOT _vd_cc)
	message(WARNING "No host C compiler found: the V.Smile test cartridge is not generated.")
	return()
endif()

set(VSMILE_TESTROM ${CMAKE_BINARY_DIR}/tests/roms/vsmile_testrom.bin)
add_custom_command(
	OUTPUT ${VSMILE_TESTROM}
	COMMAND ${CMAKE_COMMAND}
		-DCC=${_vd_cc}
		-DMSVC_CC=${_vd_msvc}
		-DHOST_EXE=${_vd_host_exe}
		-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/vsmile_testrom.c
		-DINPUTS=${CMAKE_SOURCE_DIR}/assets/img/vritxy.bmp
		-DOUT=${VSMILE_TESTROM}
		-DWORK=${CMAKE_CURRENT_BINARY_DIR}/scratch
		-P ${CMAKE_SOURCE_DIR}/cmake/VDreamTestRom.cmake
	DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vsmile_testrom.c ${CMAKE_SOURCE_DIR}/assets/img/vritxy.bmp
		${CMAKE_SOURCE_DIR}/cmake/VDreamTestRom.cmake
	COMMENT "Generating the V.Smile test cartridge"
	VERBATIM)
add_custom_target(vsmile_testrom_bin ALL DEPENDS ${VSMILE_TESTROM})

# The V.Flash test ROM: a boot image, not a disc. Its model data (vflash_model.h) is made from
# assets/models/vritxy.glb by tools/glb_to_vflash.py and kept in the tree, so no Python is needed here.
set(VFLASH_TESTROM ${CMAKE_BINARY_DIR}/tests/roms/vflash_testrom.bin)
add_custom_command(
	OUTPUT ${VFLASH_TESTROM}
	COMMAND ${CMAKE_COMMAND}
		-DCC=${_vd_cc}
		-DMSVC_CC=${_vd_msvc}
		-DHOST_EXE=${_vd_host_exe}
		-DSRC=${CMAKE_CURRENT_SOURCE_DIR}/vflash_testrom.c
		-DINPUTS=
		-DOUT=${VFLASH_TESTROM}
		-DWORK=${CMAKE_CURRENT_BINARY_DIR}/scratch
		-P ${CMAKE_SOURCE_DIR}/cmake/VDreamTestRom.cmake
	DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/vflash_testrom.c ${CMAKE_CURRENT_SOURCE_DIR}/vflash_model.h
		${CMAKE_SOURCE_DIR}/cmake/VDreamTestRom.cmake
	COMMENT "Generating the V.Flash test ROM"
	VERBATIM)
add_custom_target(vflash_testrom_bin ALL DEPENDS ${VFLASH_TESTROM})
