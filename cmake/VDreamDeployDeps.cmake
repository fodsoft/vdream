# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Copies the shared libraries the executables need next to them.
string(REPLACE "|" ";" _exes "${EXECUTABLES}")
string(REPLACE "|" ";" _libs "${LIBRARIES}")
string(REPLACE "|" ";" _dirs "${SEARCH_DIRS}")

file(GLOB_RECURSE _candidates "${BIN_DIR}/*.dll" "${BIN_DIR}/*.so" "${BIN_DIR}/*.so.*")
foreach (_file ${_candidates})
	get_filename_component(_dir "${_file}" DIRECTORY)
	if (_dir STREQUAL BIN_DIR)
		list(APPEND _libs "${_file}")
	else()
		list(APPEND _modules "${_file}")
	endif()
endforeach()
list(REMOVE_DUPLICATES _libs)

set(_args EXECUTABLES ${_exes})
if (_libs)
	list(APPEND _args LIBRARIES ${_libs})
endif()
if (_modules)
	list(APPEND _args MODULES ${_modules})
endif()
if (_dirs)
	list(APPEND _args DIRECTORIES ${_dirs})
endif()

if (TARGET_WINDOWS)
	list(APPEND _args PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
		POST_EXCLUDE_REGEXES ".*[/\\\\][Ss]ystem32[/\\\\].*" ".*[/\\\\][Ww]indows[/\\\\].*" ".*[/\\\\]SysWOW64[/\\\\].*")
endif()

file(GET_RUNTIME_DEPENDENCIES ${_args}
	RESOLVED_DEPENDENCIES_VAR _resolved
	UNRESOLVED_DEPENDENCIES_VAR _unresolved
	CONFLICTING_DEPENDENCIES_PREFIX _conflict)

set(_bundle_regex "^lib(Qt6|icu|SDL3|cubeb|double-conversion|b2|md4c|pcre2-16|archive|chdr)")
foreach (_dep ${_resolved})
	get_filename_component(_name "${_dep}" NAME)
	get_filename_component(_dir "${_dep}" DIRECTORY)
	if (_dir STREQUAL BIN_DIR)
		continue()
	endif()
	if (NOT TARGET_WINDOWS AND NOT _name MATCHES "${_bundle_regex}")
		continue()
	endif()
	file(REAL_PATH "${_dep}" _real)
	execute_process(COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_real}" "${BIN_DIR}/${_name}")
endforeach()

foreach (_dep ${_unresolved})
	if (TARGET_WINDOWS OR _dep MATCHES "${_bundle_regex}")
		message(WARNING "Not found, not copied: ${_dep}")
	endif()
endforeach()
