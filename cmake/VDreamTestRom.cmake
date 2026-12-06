# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Run with: cmake -DCC=<compiler> -DSRC=<generator.c> -DINPUTS=<files the generator reads> -DOUT=<rom> -DWORK=<scratch dir> -P
# Compiles the generator, runs it and deletes it: no program is left in the build tree.
get_filename_component(_out_dir "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}" "${WORK}")

get_filename_component(_name "${SRC}" NAME_WE)
set(_tool "${WORK}/${_name}_gen${HOST_EXE}")
if (MSVC_CC)
	set(_args /nologo /O2 "/Fe:${_tool}" "/Fo:${WORK}/" "${SRC}")
else()
	set(_args -O2 -o "${_tool}" "${SRC}" -lm)
endif()

execute_process(COMMAND "${CC}" ${_args} RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
if (NOT _result EQUAL 0)
	message(WARNING "Could not compile the test ROM generator, ${OUT} is not made:\n${_log}")
	return()
endif()

execute_process(COMMAND "${_tool}" ${INPUTS} "${OUT}" RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
file(REMOVE "${_tool}")
if (NOT _result EQUAL 0)
	# The ROMs are only for trying the emulator: a build that cannot make them is still a good build.
	message(WARNING "The test ROM generator failed (${_result}), ${OUT} is not made:\n${_log}")
endif()
