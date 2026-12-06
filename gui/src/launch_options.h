// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LAUNCH_OPTIONS_H
#define VDREAM_LAUNCH_OPTIONS_H

#include "core.h"
#include <QString>
#include <QStringList>

/*
 * The command line of vdcore, accepted by the full emulator too:
 *   vdream -vsmile game.bin -bios bios.bin
 * so a game shortcut can start either executable with the same arguments.
 */
struct LaunchOptions
{
	Console console = CONSOLE_NONE;
	QString romPath;
	bool homebrew	= false;
	bool bootBios	= false;
	bool fullscreen = false;
	bool help		= false;
	QString bios;
	QString card;
	QString backend;
	QString filter;
	int resolution = 0;
	int speed	   = 0;

	bool HasGame() const;
	/* Puts the overrides into the in-memory core settings; they are not saved
	 * unless the person saves the settings afterwards. */
	void ApplyToCoreSettings() const;

	/* Returns false and fills `error` when an option is unknown or lacks its value. */
	static bool Parse(const QStringList& args, LaunchOptions* out, QString* error);
	static QString Usage();
};

#endif
