# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# Run at build time by the vdream_package target; see VDreamPackage.cmake.
string(REPLACE "|" ";" _exes "${EXECUTABLES}")
string(REPLACE "|" ";" _libs "${LIBRARIES}")

set(_plugin_dirs platforms styles imageformats iconengines generic tls networkinformation multimedia
	platforminputcontexts xcbglintegrations wayland-decoration-client wayland-graphics-integration-client
	wayland-shell-integration)

if (TARGET_WINDOWS AND WINDEPLOYQT)
	list(GET _exes 0 _gui)
	execute_process(COMMAND "${WINDEPLOYQT}" --no-translations --dir "${BIN_DIR}" "${_gui}"
		RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
	if (NOT _result EQUAL 0)
		message(WARNING "windeployqt failed, the Qt files were not copied:\n${_log}")
	endif()

	# Qt only looks for plugins inside category folders (platforms/, styles/...), so they cannot sit beside the
	# DLLs. They go under one plugins/ folder, which qt.conf points at, leaving the root with the executables
	# and the libraries. The SVG icon engine is unused (the icons are PNG/ICO) and is dropped.
	file(REMOVE_RECURSE "${BIN_DIR}/iconengines")
	file(MAKE_DIRECTORY "${BIN_DIR}/plugins")
	foreach (_plugin ${_plugin_dirs})
		if (IS_DIRECTORY "${BIN_DIR}/${_plugin}")
			file(REMOVE_RECURSE "${BIN_DIR}/plugins/${_plugin}")
			file(RENAME "${BIN_DIR}/${_plugin}" "${BIN_DIR}/plugins/${_plugin}")
		endif()
	endforeach()
	file(WRITE "${BIN_DIR}/qt.conf" "[Paths]\nPlugins = plugins\n")

	# What windeployqt copies and V.Dream never loads (about half of the package):
	#  - opengl32sw.dll (a software OpenGL, 20 MB), the Direct3D / DXC shader compilers: the interface is
	#    Qt Widgets on the raster engine and the emulated GPUs bring their own OpenGL / Vulkan / D3D code;
	#  - the PDF and SVG image plugins and the two Qt modules they drag in: the pictures are PNG, JPEG, GIF, ICO;
	#  - FFmpeg (five DLLs and a plugin, some 30 MB) when Qt's own Windows media backend is deployed too:
	#    Qt Multimedia is only used to play the emulator's audio, which both backends do the same way
	#    (main.cpp selects the Windows one). Without that backend FFmpeg stays.
	file(REMOVE "${BIN_DIR}/opengl32sw.dll" "${BIN_DIR}/D3Dcompiler_47.dll" "${BIN_DIR}/dxcompiler.dll"
		"${BIN_DIR}/dxil.dll" "${BIN_DIR}/Qt6Pdf.dll" "${BIN_DIR}/Qt6Svg.dll"
		"${BIN_DIR}/plugins/imageformats/qpdf.dll" "${BIN_DIR}/plugins/imageformats/qsvg.dll")
	if (EXISTS "${BIN_DIR}/plugins/multimedia/windowsmediaplugin.dll")
		file(GLOB _ffmpeg "${BIN_DIR}/avcodec-*.dll" "${BIN_DIR}/avformat-*.dll" "${BIN_DIR}/avutil-*.dll"
			"${BIN_DIR}/swresample-*.dll" "${BIN_DIR}/swscale-*.dll")
		file(REMOVE ${_ffmpeg} "${BIN_DIR}/plugins/multimedia/ffmpegmediaplugin.dll")
	endif()
elseif (QT_PLUGIN_DIR)
	foreach (_plugin ${_plugin_dirs})
		if (EXISTS "${QT_PLUGIN_DIR}/${_plugin}")
			file(COPY "${QT_PLUGIN_DIR}/${_plugin}" DESTINATION "${BIN_DIR}")
		endif()
	endforeach()
endif()

# A build folder is a portable copy: its settings, roms and saves stay beside the program. The Windows
# installer leaves this file out, so an installed copy keeps them in %APPDATA%\VDream instead.
file(WRITE "${BIN_DIR}/portable.txt"
	"This file makes this copy of V.Dream portable: settings, roms, bios and saves stay in this folder.\n"
	"Delete it to keep them in %APPDATA%\\VDream (Windows) or ~/.local/share/VDream instead.\n")
file(MAKE_DIRECTORY "${BIN_DIR}/roms" "${BIN_DIR}/bios")

execute_process(COMMAND ${CMAKE_COMMAND}
	"-DBIN_DIR=${BIN_DIR}"
	"-DEXECUTABLES=${EXECUTABLES}"
	"-DLIBRARIES=${LIBRARIES}"
	"-DSEARCH_DIRS=${SEARCH_DIRS}"
	"-DTARGET_WINDOWS=${TARGET_WINDOWS}"
	-P "${SCRIPT_DIR}/VDreamDeployDeps.cmake"
	RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
if (NOT _result EQUAL 0)
	message(WARNING "The runtime libraries could not be collected, so the build may need its libraries on the PATH:\n${_log}")
endif()

execute_process(COMMAND ${CMAKE_COMMAND}
	"-DBIN_DIR=${BIN_DIR}"
	-P "${SCRIPT_DIR}/VDreamManifest.cmake"
	RESULT_VARIABLE _result OUTPUT_VARIABLE _log ERROR_VARIABLE _log)
if (NOT _result EQUAL 0)
	message(WARNING "The integrity manifest could not be written:\n${_log}")
endif()
