# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# V.Dream Qt frontend. Requires VDREAM_BUILD_SHARED_CORE=ON (set by default
# in the top-level CMakeLists.txt) since this target links vdreamcore as a
# genuine separate shared library rather than compiling the emulation
# engine into the GUI binary -- see gui/src/emulation/embedded_game_widget.h
# for why that separation matters for the debugger to see live state.
# ---------------------------------------------------------------------------

if (NOT VDREAM_BUILD_SHARED_CORE)
	message(FATAL_ERROR "The Qt frontend requires -DVDREAM_BUILD_SHARED_CORE=ON")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia Network)
# lrelease turns the .ts files into the translations; without it the program builds in English only.
find_package(Qt6 QUIET OPTIONAL_COMPONENTS LinguistTools)
qt_standard_project_setup()
if (ANDROID)
	# QT_ANDROID_EXTRA_LIBS below holds a generator expression, which Qt only evaluates with this policy
	qt_policy(SET QTP0002 NEW)
endif()

set(VDREAM_GUI_SOURCES
	src/main.cpp
	src/mainwindow.cpp
	src/theme/theme_manager.cpp
	src/theme/blue_style.cpp
	src/library/library_model.cpp
	src/library/library_view.cpp
	src/library/system_selector_bar.cpp
	src/settings/settings_manager.cpp
	src/platform/device_orientation.cpp
	src/platform/android_storage.cpp
	src/platform/mobile.cpp
	src/platform/dialogs.cpp
	src/platform/dead_zone.cpp
	src/platform/file_picker.cpp
	src/settings/language.cpp
	src/settings/settings_dialog.cpp
	src/settings/controller_view.cpp
	src/settings/core_settings.cpp
	src/settings/game_settings.cpp
	src/settings/game_settings_dialog.cpp
	src/library/library_delegate.cpp
	src/library/cover_store.cpp
	src/library/cover_delegate.cpp
	src/input/key_names.cpp
	src/input/input_mapper.cpp
	src/input/gamepad_poller.cpp
	src/tools/log_hwinfo_panel.cpp
	src/tools/disc_fs_dialog.cpp
	src/tools/about_dialog.cpp
	src/tools/licenses_dialog.cpp
	src/tools/ra_client.cpp
	src/tools/ra_dialog.cpp
	src/tools/ra_panel.cpp
	src/tools/update_dialog.cpp
	src/tools/integrity_check.cpp
	src/tools/game_shortcut.cpp
	src/launch_options.cpp
	${CMAKE_SOURCE_DIR}/debugger/window/debugger_window.cpp
	${CMAKE_SOURCE_DIR}/debugger/window/model_view.cpp
	${CMAKE_SOURCE_DIR}/debugger/window/cheats_view.cpp
	src/emulation/core_bridge.cpp
	src/emulation/embedded_game_widget.cpp
	src/input/touch_controls.cpp
)

qt_add_executable(vdream ${VDREAM_GUI_SOURCES} $<TARGET_OBJECTS:vdebugger_objs>)

if (WIN32)
	configure_file(resources/vdream.rc.in ${CMAKE_CURRENT_BINARY_DIR}/vdream.rc @ONLY)
	target_sources(vdream PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/vdream.rc)
endif()

# The phone interface (one window, pages and sheets instead of dialogs). It is always the interface on Android; on a
# desktop it can be switched on to try it with a mouse: cmake -DVDREAM_MOBILE_PREVIEW=ON, run with
# QT_QPA_PLATFORM=offscreen to render it without a screen.
option(VDREAM_MOBILE_PREVIEW "Build the phone interface on a desktop (for development)" OFF)
if (ANDROID OR VDREAM_MOBILE_PREVIEW)
	target_compile_definitions(vdream PRIVATE VDREAM_MOBILE_UI)
endif()
target_include_directories(vdream PRIVATE src ${CMAKE_SOURCE_DIR}/debugger/window ${CMAKE_SOURCE_DIR}/common)
target_compile_definitions(vdream PRIVATE VDREAM_VERSION="${VDREAM_VERSION}")
target_link_libraries(vdream PRIVATE Qt6::Widgets Qt6::Multimedia Qt6::Network vdreamcore vdebugger_objs)
if (TARGET vdupdater_lib)
	target_link_libraries(vdream PRIVATE vdupdater_lib)
	target_compile_definitions(vdream PRIVATE VDREAM_HAVE_UPDATER)
endif()
if (WIN32)
    target_link_libraries(vdream PRIVATE dwmapi ole32 shell32 uuid)
endif()

if (TARGET Qt6::lrelease)
	qt_add_translations(vdream
		TS_FILES translations/vdream_es_ES.ts translations/vdream_fr_FR.ts
		RESOURCE_PREFIX /i18n)
else()
	message(WARNING "Qt6 LinguistTools not found: the Spanish and French translations are not built "
		"(MSYS2: pacman -S mingw-w64-ucrt-x86_64-qt6-tools).")
endif()

# Licence texts shown in Help > Licenses, compiled in so they ship inside the executable.
qt_add_resources(vdream licenses
	PREFIX "/licenses"
	BASE ${CMAKE_CURRENT_SOURCE_DIR}/resources/licenses
	FILES
		resources/licenses/vdream.txt
		resources/licenses/qt.txt
		resources/licenses/sdl.txt
		resources/licenses/cubeb.txt
		resources/licenses/speex.txt
		resources/licenses/zlib.txt
		resources/licenses/xz.txt
		resources/licenses/libarchive.txt
		resources/licenses/libchdr.txt
		resources/licenses/rcheevos.txt)

# The style sheets are compiled in too: the program looks for the files beside itself first, and Android (which
# has no such folder) only finds these.
qt_add_resources(vdream themes
	PREFIX "/theme"
	BASE ${CMAKE_CURRENT_SOURCE_DIR}/src/theme
	FILES
		src/theme/theme_light.qss
		src/theme/theme_dark.qss
		src/theme/theme_mobile.qss)

# Android has no folder next to the program for assets/ (icons, controller pictures): they go inside the app.
if (ANDROID)
	file(GLOB_RECURSE _vd_assets RELATIVE ${CMAKE_SOURCE_DIR}/assets ${CMAKE_SOURCE_DIR}/assets/*)
	set(_vd_asset_files "")
	foreach (_f ${_vd_assets})
		list(APPEND _vd_asset_files ${CMAKE_SOURCE_DIR}/assets/${_f})
	endforeach()
	qt_add_resources(vdream assets
		PREFIX "/assets"
		BASE ${CMAKE_SOURCE_DIR}/assets
		FILES ${_vd_asset_files})
endif()

# Placeholder touch art, compiled in so it also exists on Android. The controls are drawn in code
# now, so the files are optional: a tree without them still configures.
set(_vd_touch_dir ${CMAKE_SOURCE_DIR}/assets/mobile/touch)
set(_vd_touch_art "")
foreach (_name dpad btn_red btn_yellow btn_blue btn_green btn_orange btn_gray pill menu)
	if (EXISTS ${_vd_touch_dir}/${_name}.png)
		list(APPEND _vd_touch_art ${_vd_touch_dir}/${_name}.png)
	endif()
endforeach()
# The white glyphs drawn on the touch buttons (Help, Exit, ABC, Menu and the cloud).
set(_vd_touch_icons "")
foreach (_name cloud_button menu_button help_button exit_button abc_button)
	list(APPEND _vd_touch_icons ${_vd_touch_dir}/${_name}.png)
endforeach()
qt_add_resources(vdream touch_icons
	PREFIX "/touch"
	BASE ${_vd_touch_dir}
	FILES ${_vd_touch_icons})
if (_vd_touch_art)
	qt_add_resources(vdream touch_art
		PREFIX "/touch"
		BASE ${_vd_touch_dir}
		FILES ${_vd_touch_art})
endif()

# Gamepads in the embedded core come from SDL3 (no window, no audio), which
# is available whenever the standalone launcher is built.
# Cubeb audio backend (Settings > Audio). Uses an installed cubeb when there is one, otherwise
# fetches it. Turn it off with -DVDREAM_GUI_CUBEB=OFF; the GUI then simply does not offer it.
option(VDREAM_GUI_CUBEB "Offer the Cubeb audio backend" ON)
if (VDREAM_GUI_CUBEB)
	find_package(cubeb CONFIG QUIET)
	if (NOT cubeb_FOUND AND NOT TARGET cubeb)
		include(FetchContent)
		set(_vd_shared ${BUILD_SHARED_LIBS})
		set(BUILD_SHARED_LIBS OFF)
		set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
		set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
		set(BUNDLE_SPEEX ON CACHE BOOL "" FORCE)
		# SOURCE_SUBDIR points at a folder without a CMakeLists.txt, so that FetchContent only downloads cubeb
		# and it is added below with EXCLUDE_FROM_ALL.
		FetchContent_Declare(cubeb GIT_REPOSITORY https://github.com/mozilla/cubeb.git GIT_TAG dcd7cddafa4b95776cf5d117549ad58e17f23764
			SOURCE_SUBDIR vdream-download-only)
		FetchContent_MakeAvailable(cubeb)
		# cubeb installs its headers from ${CMAKE_SOURCE_DIR}/include, which is only right when cubeb is the
		# top-level project: inside this one `cmake --install` (the Flatpak build) fails on it. It is linked
		# statically, so there is nothing of it to install: a directory added with EXCLUDE_FROM_ALL is left
		# out of the install step, and its targets are still built when something links them.
		add_subdirectory(${cubeb_SOURCE_DIR} ${cubeb_BINARY_DIR} EXCLUDE_FROM_ALL)
		set(BUILD_SHARED_LIBS ${_vd_shared})
	endif()
	if (TARGET cubeb::cubeb)
		target_link_libraries(vdream PRIVATE cubeb::cubeb)
		target_compile_definitions(vdream PRIVATE VDREAM_GUI_CUBEB)
	elseif (TARGET cubeb)
		target_link_libraries(vdream PRIVATE cubeb)
		target_compile_definitions(vdream PRIVATE VDREAM_GUI_CUBEB)
	endif()
endif()

if (TARGET SDL3::SDL3)
	target_compile_definitions(vdream PRIVATE VDREAM_GUI_GAMEPAD)
	target_link_libraries(vdream PRIVATE SDL3::SDL3)
endif()

set_target_properties(vdream PROPERTIES
	WIN32_EXECUTABLE ON   # no console window on Windows
	OUTPUT_NAME "vdream"
)

# Runtime assets go next to the binary so it runs straight from the build
# directory. The standalone launcher is built into the same folder, which is
# what makes the "external process" mode work without any setup.
set(VDREAM_GUI_POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:vdream>/theme
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		${CMAKE_CURRENT_SOURCE_DIR}/src/theme/theme_light.qss
		$<TARGET_FILE_DIR:vdream>/theme/theme_light.qss
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		${CMAKE_CURRENT_SOURCE_DIR}/src/theme/theme_dark.qss
		$<TARGET_FILE_DIR:vdream>/theme/theme_dark.qss
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		${CMAKE_SOURCE_DIR}/assets
		$<TARGET_FILE_DIR:vdream>/assets
)
# Default ROM folders the library scans. Git does not track empty folders,
# so they are created here. The generated test ROMs (Tools >
# Test ROMs) are copied next to the program when tests are built.
foreach (system vsmile vsmilebaby vflash)
	list(APPEND VDREAM_GUI_POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory
		$<TARGET_FILE_DIR:vdream>/roms/${system})
endforeach()
if (TARGET vsmile_testrom_bin)
	list(APPEND VDREAM_GUI_POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:vdream>/tests/roms
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/tests/roms/vsmile_testrom.bin
			$<TARGET_FILE_DIR:vdream>/tests/roms/vsmile_testrom.bin)
endif()
if (TARGET vflash_testrom_bin)
	list(APPEND VDREAM_GUI_POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:vdream>/tests/roms
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/tests/roms/vflash_testrom.bin
			$<TARGET_FILE_DIR:vdream>/tests/roms/vflash_testrom.bin)
endif()
add_custom_command(TARGET vdream POST_BUILD ${VDREAM_GUI_POST_BUILD})
foreach (rom vsmile_testrom_bin vflash_testrom_bin)
	if (TARGET ${rom})
		add_dependencies(vdream ${rom})
	endif()
endforeach()

if (TARGET vdcore)
	add_dependencies(vdream vdcore)
endif()

# Android packaging (touch input via VirtualGamepadWidget, log/hwinfo
# panel compiled out -- see mainwindow.cpp's Q_OS_ANDROID guard).
if (ANDROID)
	# Target 34 on purpose: from 35 on, Android forces every window under the system bars, and the app draws its
	# own top bar (gui/src/platform/mobile.cpp) and sets the bar colours itself.
	# versionCode grows with the version: 2.1.3 -> 20103
	math(EXPR VDREAM_ANDROID_VERSION_CODE "${VDream_VERSION_MAJOR} * 10000 + ${VDream_VERSION_MINOR} * 100 + ${VDream_VERSION_PATCH}")
	set_target_properties(vdream PROPERTIES
		QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/android
		QT_ANDROID_PACKAGE_NAME com.fodsoft.vdream
		QT_ANDROID_APP_NAME V.Dream
		QT_ANDROID_VERSION_CODE ${VDREAM_ANDROID_VERSION_CODE}
		QT_ANDROID_VERSION_NAME ${VDREAM_VERSION}
		QT_ANDROID_MIN_SDK_VERSION 28
		QT_ANDROID_TARGET_SDK_VERSION 34
		QT_ANDROID_EXTRA_LIBS $<TARGET_FILE:vdreamcore>
	)
endif()

# `cmake --install build --prefix dist` gathers a folder that runs anywhere:
# the app, the launcher it spawns, the core library and the assets. Android packages through its own
# apk/aab targets (the app there is a module library, which install() would also want a destination for).
if (NOT ANDROID)
	install(TARGETS vdream RUNTIME DESTINATION .)
	if (TARGET vsmile_testrom_bin)
		install(FILES ${CMAKE_BINARY_DIR}/tests/roms/vsmile_testrom.bin DESTINATION tests/roms)
	endif()
	if (TARGET vflash_testrom_bin)
		install(FILES ${CMAKE_BINARY_DIR}/tests/roms/vflash_testrom.bin DESTINATION tests/roms)
	endif()
	install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets DESTINATION .)
	install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/src/theme/theme_light.qss
				  ${CMAKE_CURRENT_SOURCE_DIR}/src/theme/theme_dark.qss DESTINATION theme)
endif()