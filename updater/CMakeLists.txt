# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# The updater module: one library (used by the Qt interface) and a stand-alone
# program, `vdupdater`, built from the same code. Needs Qt Core and Network;
# without them the module is skipped and the rest still builds.
# ---------------------------------------------------------------------------
find_package(Qt6 QUIET COMPONENTS Core Network)

if (NOT Qt6_FOUND OR NOT TARGET Qt6::Network)
	message(WARNING "Qt6 Network not found: the updater module is not built.")
	return()
endif()

qt_standard_project_setup()

add_library(vdupdater_lib STATIC updater.cpp)
target_include_directories(vdupdater_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/common)
target_compile_definitions(vdupdater_lib PUBLIC VDREAM_VERSION="${VDREAM_VERSION}")
target_link_libraries(vdupdater_lib PUBLIC Qt6::Core Qt6::Network)
if (VDREAM_ARCHIVE_INCLUDE)
	target_include_directories(vdupdater_lib PRIVATE ${VDREAM_ARCHIVE_INCLUDE})
endif()
# libarchive unpacks the downloaded package (the same library the core reads game archives with).
if ("VDREAM_HAVE_ARCHIVE" IN_LIST VDREAM_DEP_DEFS)
	# LIBARCHIVE_STATIC: without it the header declares the functions dllimport and the link of a static
	# libarchive fails on Windows (unresolved __imp_archive_*)
	target_compile_definitions(vdupdater_lib PRIVATE VDREAM_HAVE_ARCHIVE LIBARCHIVE_STATIC)
	foreach (lib ${VDREAM_DEP_LIBS})
		if (lib MATCHES "archive|LibArchive")
			target_link_libraries(vdupdater_lib PUBLIC ${lib})
		endif()
	endforeach()
endif()

if (NOT ANDROID)
	if (WIN32)
		set(VDREAM_RC_NAME vdupdater.exe)
		file(READ ${CMAKE_SOURCE_DIR}/gui/resources/vdream.rc.in _rc)
		string(REPLACE "vdream.exe" "vdupdater.exe" _rc "${_rc}")
		string(REPLACE "@VDREAM_ICON_DESKTOP@" "@VDREAM_ICON_UPDATER@" _rc "${_rc}")
		string(REPLACE "V.Dream - VTech V.Smile family emulator" "V.Dream updater" _rc "${_rc}")
		file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/vdupdater.rc.in "${_rc}")
		configure_file(${CMAKE_CURRENT_BINARY_DIR}/vdupdater.rc.in ${CMAKE_CURRENT_BINARY_DIR}/vdupdater.rc @ONLY)
		set(VDUPDATER_RC ${CMAKE_CURRENT_BINARY_DIR}/vdupdater.rc)
	endif()
	# With Qt Widgets the program opens a window with a progress bar; without it, it stays a console tool.
	find_package(Qt6 QUIET COMPONENTS Widgets)
	if (TARGET Qt6::Widgets)
		qt_add_executable(vdupdater WIN32 main.cpp updater_window.cpp ${VDUPDATER_RC})
		target_link_libraries(vdupdater PRIVATE Qt6::Widgets)
		target_compile_definitions(vdupdater PRIVATE VDUPDATER_WIDGETS)
	else()
		qt_add_executable(vdupdater main.cpp ${VDUPDATER_RC})
	endif()
	target_link_libraries(vdupdater PRIVATE vdupdater_lib)
	set_target_properties(vdupdater PROPERTIES OUTPUT_NAME "vdupdater")
	set_target_properties(vdupdater PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()
