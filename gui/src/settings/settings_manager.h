// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_SETTINGS_MANAGER_H
#define VDREAM_SETTINGS_MANAGER_H

#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

extern "C"
{
#include "core.h"
}

enum class LaunchMode
{
	EmbeddedInMainWindow,
	ExternalProcess
};

/*
 * vdream.ini, next to the executable: what concerns the frontend (where the
 * ROMs are, how the library looks, how games are launched). Anything the
 * emulation core cares about goes to vdcore.ini instead (see CoreSettings).
 */
class SettingsManager
{
  public:
	static SettingsManager& Instance();

	/* A console can have several ROM folders; the first one is where new files go. */
	QStringList RomFolders(Console console) const;
	void SetRomFolders(Console console, const QStringList& folders);
	QString RomFolder(Console console) const;

	/* Look inside subfolders of the ROM folders too. */
	bool RecursiveScan() const;
	void SetRecursiveScan(bool recursive);

	/* Library look: "list" or "covers", "vertical" or "square", the cover width
	 * in pixels the grid aims for, and the corner radius of the boxes. */
	QString LibraryViewMode() const;
	void SetLibraryViewMode(const QString& mode);
	QString CoverShape() const;
	void SetCoverShape(const QString& shape);
	int CoverSize() const;
	void SetCoverSize(int pixels);
	int CoverRadius() const;
	void SetCoverRadius(int pixels);

	/* "system", "light" or "dark". */
	QString ThemeMode() const;
	void SetThemeMode(const QString& mode);

	/* V.Flash library: a .bin that has a .cue with the same name is the same disc;
	 * only the .cue is listed unless this is on. */
	bool ShowBinNextToCue() const;
	void SetShowBinNextToCue(bool show);

	/* List every game found in the folders, whatever its hash. Off by default:
	 * only games known from No-Intro / Redump are shown. */
	bool ShowAllGames() const;
	void SetShowAllGames(bool show);

	/* The name the library shows for a game, when the user changed it; empty when not. The file on
	 * disk keeps its name. Setting an empty name goes back to the file's. */
	QString GameTitle(const QString& path) const;
	void SetGameTitle(const QString& path, const QString& title);

	/* "auto" follows the system; otherwise a locale name such as "es_ES". */
	QString Language() const;
	void SetLanguage(const QString& language);

	/* Phones and tablets. The mode is "auto", "portrait" or "landscape"; each side
	 * also says whether it follows the sensor ("sensor"), is fixed ("normal") or is
	 * turned the other way up ("reverse"). */
	QString DeviceOrientation() const;
	void SetDeviceOrientation(const QString& mode);
	QString PortraitFlip() const;
	void SetPortraitFlip(const QString& flip);
	QString LandscapeFlip() const;
	void SetLandscapeFlip(const QString& flip);

	/* Look for a newer version when the window opens. */
	bool CheckUpdatesOnStartup() const;
	void SetCheckUpdatesOnStartup(bool enabled);

	LaunchMode CoreLaunchMode() const;
	void SetCoreLaunchMode(LaunchMode mode);

	bool LogPanelVisible() const;
	void SetLogPanelVisible(bool visible);

	bool HardcoreAchievements() const;
	void SetHardcoreAchievements(bool enabled);
	/* A pop-up in the status bar when an achievement unlocks or a server problem comes up */
	bool AchievementNotices() const;
	void SetAchievementNotices(bool enabled);
	/* Look the game up on RetroAchievements as it starts */
	bool AchievementsAutoLoad() const;
	void SetAchievementsAutoLoad(bool enabled);

	/* Free-form values for frontend features that keep their own keys (touch layout). */
	QVariant Value(const QString& key, const QVariant& fallback) const;
	void SetValue(const QString& key, const QVariant& value);
	void Remove(const QString& group);

	QByteArray WindowGeometry() const;
	void SetWindowGeometry(const QByteArray& geometry);

	/* Writes every option with its default if the file does not have it yet,
	 * so vdream.ini is complete from the first run (like vdcore.ini). */
	void WriteMissingDefaults();

	void Sync();

  private:
	SettingsManager();
	mutable QSettings m_settings;
};

#endif
