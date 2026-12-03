# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Writes <BIN_DIR>/vdream.sha256 in the format of `sha256sum -c`: the files that
# must stay as they were built. What the user edits or generates is left out.
file(GLOB_RECURSE _files RELATIVE "${BIN_DIR}" "${BIN_DIR}/*")
list(SORT _files)

set(_skip_dirs "^(roms|states|saves|screenshots|covers|logs|utils|tests|memcards|cache)/")
set(_skip_ext "\\.(ini|log|json|cfg|txt|sav|state|srm|sha256|pdb|ilk|exp|lib|a|tmp)$")

set(_lines "")
foreach (_file ${_files})
	if (_file MATCHES "${_skip_dirs}" OR _file MATCHES "${_skip_ext}")
		continue()
	endif()
	file(SHA256 "${BIN_DIR}/${_file}" _hash)
	string(APPEND _lines "${_hash}  ${_file}\n")
endforeach()

file(WRITE "${BIN_DIR}/vdream.sha256" "${_lines}")
