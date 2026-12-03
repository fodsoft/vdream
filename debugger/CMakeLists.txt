# SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
# SPDX-License-Identifier: GPL-3.0+

# ---------------------------------------------------------------------------
# The debugger: a module over the core's machines, shared by the terminal
# launcher (vdcore -debug) and the Qt frontend. It is compiled once as
# objects and added to each consumer, so it always works on the same copy of
# the core as the program that embeds it (a static one in vdcore, the shared
# library in the Qt frontend).
# ---------------------------------------------------------------------------

add_library(vdebugger_objs OBJECT debugger.c terminal.c)
target_include_directories(vdebugger_objs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vdebugger_objs PUBLIC vdream_objs)
if (UNIX AND NOT ANDROID)
	find_package(Threads REQUIRED)
	target_link_libraries(vdebugger_objs PUBLIC Threads::Threads)
endif()
