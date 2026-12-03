// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_GAME_SETTINGS_H
#define VDREAM_GAME_SETTINGS_H

#include <QDateTime>
#include <QMap>
#include <QString>

/*
 * Per-game settings: a small INI per game in gamesettings/ next to the
 * program, holding only the options that differ from vdcore.ini. The core
 * reads it as an overlay (Config_SetOverlay), so a game that has one never
 * touches the global values. Keys are "Section/Key", e.g. "Graphics.VFlash/Resolution".
 */
namespace GameSettings
{
QString Id(const QString& romPath);
QString OverlayPath(const QString& romPath);
bool HasOverrides(const QString& romPath);
QMap<QString, QString> Load(const QString& romPath);
/* An empty map deletes the file. */
bool Save(const QString& romPath, const QMap<QString, QString>& values);
/* Makes the core read this game's overrides (none when it has no file). */
void Activate(const QString& romPath);
void Deactivate();
} // namespace GameSettings

/* Play time, kept in playtime.ini next to the program. */
namespace GameStats
{
qint64 PlayedSeconds(const QString& romPath);
QDateTime LastPlayed(const QString& romPath);
void AddSession(const QString& romPath, qint64 seconds);
/* "3h 12m", "45m", "Less than a minute" */
QString FormatDuration(qint64 seconds);
} // namespace GameStats

#endif
