// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_GAME_SHORTCUT_H
#define VDREAM_GAME_SHORTCUT_H

#include "core.h"
#include <QString>

class QWidget;

/*
 * Shortcuts that start one game: a .lnk on Windows, a .desktop file on Linux
 * and a pinned home-screen shortcut on Android. A shortcut starts either the
 * full emulator (vdream) or the standalone core (vdcore) with the same
 * command line, and carries the icon of the game's console.
 */
namespace GameShortcut
{
enum class Target
{
	VDream,
	VDCore
};

struct Request
{
	QString title;
	QString gamePath;
	Console console = CONSOLE_NONE;
	Target target	= Target::VDream;
};

/* False when the platform cannot start that target from a shortcut. */
bool TargetAvailable(Target target, QString* reason);
/* The picture of the console: assets/img/vsmile.png, vsmilebaby.png or vflash.png. */
QString IconPath(Console console);
/* The arguments both executables understand, e.g. -vflash "D:/Games/Game.cue". */
QStringList Arguments(const Request& request);

/* On success `where` says where it went (a path, or a note for Android). */
bool Create(const Request& request, QString* where, QString* error);

/* Asks which executable to use, then creates the shortcut and reports the result. */
void Run(QWidget* parent, const QString& title, const QString& gamePath, Console console);
} // namespace GameShortcut

#endif
