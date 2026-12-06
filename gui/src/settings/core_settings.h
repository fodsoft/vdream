// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_CORE_SETTINGS_H
#define VDREAM_CORE_SETTINGS_H

#include <QString>

/*
 * vdcore.ini: everything that belongs to the emulation core (graphics, audio,
 * speed, BIOS, controls, hotkeys). The file is the one the standalone vdcore
 * reads, and the same Config_* store backs the embedded core, so editing it
 * here or by hand has the same effect everywhere. Everything about the
 * frontend itself lives in vdream.ini (see SettingsManager).
 */
namespace CoreSettings
{
QString IniPath();
void Load(); /* reads the file once; later calls do nothing */
bool Save();

QString GetString(const QString& section, const QString& key, const QString& fallback);
int GetInt(const QString& section, const QString& key, int fallback);
bool GetBool(const QString& section, const QString& key, bool fallback);

void SetString(const QString& section, const QString& key, const QString& value);
void SetInt(const QString& section, const QString& key, int value);
void SetBool(const QString& section, const QString& key, bool value);
} // namespace CoreSettings

#endif
