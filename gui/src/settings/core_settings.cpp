// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "core_settings.h"
#include "app_paths.h"
#include <QCoreApplication>
#include <QDir>

extern "C"
{
#include "config.h"
}

namespace
{
bool s_loaded = false;
}

QString CoreSettings::IniPath()
{
	return (QDir::cleanPath(AppPaths::DataDir() + "/vdcore.ini"));
}

void CoreSettings::Load()
{
	if (s_loaded)
		return;
	s_loaded = true;
	Config_Load(IniPath().toUtf8().constData());
}

bool CoreSettings::Save()
{
	Load();
	return (Config_Save());
}

QString CoreSettings::GetString(const QString& section, const QString& key, const QString& fallback)
{
	Load();
	return (QString::fromUtf8(
		Config_GetStringGlobal(section.toUtf8().constData(), key.toUtf8().constData(), fallback.toUtf8().constData())));
}

int CoreSettings::GetInt(const QString& section, const QString& key, int fallback)
{
	Load();
	return (Config_GetIntGlobal(section.toUtf8().constData(), key.toUtf8().constData(), fallback));
}

bool CoreSettings::GetBool(const QString& section, const QString& key, bool fallback)
{
	Load();
	return (Config_GetBoolGlobal(section.toUtf8().constData(), key.toUtf8().constData(), fallback));
}

void CoreSettings::SetString(const QString& section, const QString& key, const QString& value)
{
	Load();
	Config_SetString(section.toUtf8().constData(), key.toUtf8().constData(), value.toUtf8().constData());
}

void CoreSettings::SetInt(const QString& section, const QString& key, int value)
{
	Load();
	Config_SetInt(section.toUtf8().constData(), key.toUtf8().constData(), value);
}

void CoreSettings::SetBool(const QString& section, const QString& key, bool value)
{
	Load();
	Config_SetBool(section.toUtf8().constData(), key.toUtf8().constData(), value);
}
