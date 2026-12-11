// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "settings_manager.h"
#include "app_paths.h"
#include "platform/android_storage.h"
#include <QCryptographicHash>
#include <QDir>
#include <QCoreApplication>
#include <QDir>

static QString IniPath()
{
	return (QDir::cleanPath(AppPaths::DataDir() + "/vdream.ini"));
}

static QString ConsoleKey(Console console)
{
	return (QString::fromUtf8(Console_Key(console)));
}

SettingsManager::SettingsManager() : m_settings(IniPath(), QSettings::IniFormat)
{
}

SettingsManager& SettingsManager::Instance()
{
	static SettingsManager instance;
	return (instance);
}

QStringList SettingsManager::RomFolders(Console console) const
{
	const QString key	   = ConsoleKey(console);
	const QString fallback = AppPaths::DataDir() + "/roms/" + key.toLower();
	QStringList folders	   = m_settings.value("Paths/RomFolders." + key).toStringList();

	folders.removeAll(QString());
	if (folders.isEmpty())
		folders << m_settings.value("Paths/RomFolder." + key, fallback).toString();
	/* A folder picked with the system's file chooser is saved as a content:// address: it is read as the path
	 * of the same folder when the program can see that path, and through Android when it cannot. */
	for (QString& folder : folders)
		folder = AndroidStorage::Usable(folder);
	return (folders);
}

void SettingsManager::SetRomFolders(Console console, const QStringList& folders)
{
	QStringList clean;

	for (const QString& folder : folders)
		if (!folder.trimmed().isEmpty() && !clean.contains(folder.trimmed()))
			clean << folder.trimmed();
	m_settings.setValue("Paths/RomFolders." + ConsoleKey(console), clean);
}

QString SettingsManager::RomFolder(Console console) const
{
	return (RomFolders(console).first());
}

bool SettingsManager::RecursiveScan() const
{
	return (m_settings.value("Library/RecursiveScan", false).toBool());
}

void SettingsManager::SetRecursiveScan(bool recursive)
{
	m_settings.setValue("Library/RecursiveScan", recursive);
}

QString SettingsManager::LibraryViewMode() const
{
	return (m_settings.value("Library/ViewMode", "list").toString() == "covers" ? "covers" : "list");
}

void SettingsManager::SetLibraryViewMode(const QString& mode)
{
	m_settings.setValue("Library/ViewMode", mode == "covers" ? "covers" : "list");
}

QString SettingsManager::CoverShape() const
{
	return (m_settings.value("Library/CoverShape", "vertical").toString() == "square" ? "square" : "vertical");
}

void SettingsManager::SetCoverShape(const QString& shape)
{
	m_settings.setValue("Library/CoverShape", shape == "square" ? "square" : "vertical");
}

int SettingsManager::CoverSize() const
{
	return (qBound(80, m_settings.value("Library/CoverSize", 160).toInt(), 400));
}

void SettingsManager::SetCoverSize(int pixels)
{
	m_settings.setValue("Library/CoverSize", qBound(80, pixels, 400));
}

int SettingsManager::CoverRadius() const
{
	return (qBound(0, m_settings.value("Library/CoverRadius", 12).toInt(), 60));
}

void SettingsManager::SetCoverRadius(int pixels)
{
	m_settings.setValue("Library/CoverRadius", qBound(0, pixels, 60));
}

QString SettingsManager::ThemeMode() const
{
	const QString mode = m_settings.value("Frontend/Theme", "system").toString().toLower();

	return (mode == "light" || mode == "dark" ? mode : QString("system"));
}

void SettingsManager::SetThemeMode(const QString& mode)
{
	m_settings.setValue("Frontend/Theme", mode == "light" || mode == "dark" ? mode : QString("system"));
}

bool SettingsManager::ShowBinNextToCue() const
{
	return (m_settings.value("Library/ShowBinNextToCue", false).toBool());
}

void SettingsManager::SetShowBinNextToCue(bool show)
{
	m_settings.setValue("Library/ShowBinNextToCue", show);
}

bool SettingsManager::ShowAllGames() const
{
	return (m_settings.value("Library/ShowAllGames", false).toBool());
}

void SettingsManager::SetShowAllGames(bool show)
{
	m_settings.setValue("Library/ShowAllGames", show);
}

static QString TitleKey(const QString& path)
{
	const QByteArray hash = QCryptographicHash::hash(QDir::cleanPath(path).toUtf8(), QCryptographicHash::Sha1);

	return ("LibraryTitles/" + QString::fromLatin1(hash.toHex().left(16)));
}

QString SettingsManager::GameTitle(const QString& path) const
{
	return (m_settings.value(TitleKey(path)).toString());
}

void SettingsManager::SetGameTitle(const QString& path, const QString& title)
{
	if (title.trimmed().isEmpty())
		m_settings.remove(TitleKey(path));
	else
		m_settings.setValue(TitleKey(path), title.trimmed());
}

QString SettingsManager::Language() const
{
	return (m_settings.value("Interface/Language", "auto").toString());
}

void SettingsManager::SetLanguage(const QString& language)
{
	m_settings.setValue("Interface/Language", language);
}

QString SettingsManager::DeviceOrientation() const
{
	return (m_settings.value("Mobile/DeviceOrientation", "auto").toString());
}

void SettingsManager::SetDeviceOrientation(const QString& mode)
{
	m_settings.setValue("Mobile/DeviceOrientation", mode);
}

QString SettingsManager::PortraitFlip() const
{
	return (m_settings.value("Mobile/PortraitFlip", "sensor").toString());
}

void SettingsManager::SetPortraitFlip(const QString& flip)
{
	m_settings.setValue("Mobile/PortraitFlip", flip);
}

QString SettingsManager::LandscapeFlip() const
{
	return (m_settings.value("Mobile/LandscapeFlip", "sensor").toString());
}

void SettingsManager::SetLandscapeFlip(const QString& flip)
{
	m_settings.setValue("Mobile/LandscapeFlip", flip);
}

bool SettingsManager::CheckUpdatesOnStartup() const
{
	return (m_settings.value("Updates/CheckOnStartup", false).toBool());
}

void SettingsManager::SetCheckUpdatesOnStartup(bool enabled)
{
	m_settings.setValue("Updates/CheckOnStartup", enabled);
}

LaunchMode SettingsManager::CoreLaunchMode() const
{
#ifdef Q_OS_ANDROID
	return (LaunchMode::EmbeddedInMainWindow); /* there is no vdcore to start as a process */
#endif
	return (m_settings.value("Frontend/LaunchMode", "embedded").toString() == "external"
				? LaunchMode::ExternalProcess
				: LaunchMode::EmbeddedInMainWindow);
}

void SettingsManager::SetCoreLaunchMode(LaunchMode mode)
{
	m_settings.setValue("Frontend/LaunchMode", mode == LaunchMode::ExternalProcess ? "external" : "embedded");
}

bool SettingsManager::LogPanelVisible() const
{
	return (m_settings.value("Frontend/LogPanelVisible", false).toBool());
}

void SettingsManager::SetLogPanelVisible(bool visible)
{
	m_settings.setValue("Frontend/LogPanelVisible", visible);
}

bool SettingsManager::HardcoreAchievements() const
{
	return (m_settings.value("Achievements/Hardcore", false).toBool());
}

void SettingsManager::SetHardcoreAchievements(bool enabled)
{
	m_settings.setValue("Achievements/Hardcore", enabled);
}

bool SettingsManager::AchievementNotices() const
{
	return (m_settings.value("Achievements/Notices", true).toBool());
}

void SettingsManager::SetAchievementNotices(bool enabled)
{
	m_settings.setValue("Achievements/Notices", enabled);
}

bool SettingsManager::AchievementsAutoLoad() const
{
	return (m_settings.value("Achievements/AutoLoad", true).toBool());
}

void SettingsManager::SetAchievementsAutoLoad(bool enabled)
{
	m_settings.setValue("Achievements/AutoLoad", enabled);
}

QByteArray SettingsManager::WindowGeometry() const
{
	return (m_settings.value("Frontend/WindowGeometry").toByteArray());
}

void SettingsManager::SetWindowGeometry(const QByteArray& geometry)
{
	m_settings.setValue("Frontend/WindowGeometry", geometry);
}

QVariant SettingsManager::Value(const QString& key, const QVariant& fallback) const
{
	return (m_settings.value(key, fallback));
}

void SettingsManager::SetValue(const QString& key, const QVariant& value)
{
	m_settings.setValue(key, value);
}

void SettingsManager::Remove(const QString& group)
{
	m_settings.remove(group);
}

void SettingsManager::WriteMissingDefaults()
{
	for (Console console : {CONSOLE_VSMILE, CONSOLE_VSMILEBABY, CONSOLE_VFLASH})
		SetRomFolders(console, RomFolders(console));
	SetRecursiveScan(RecursiveScan());
	SetLibraryViewMode(LibraryViewMode());
	SetCoverShape(CoverShape());
	SetCoverSize(CoverSize());
	SetCoverRadius(CoverRadius());
	SetThemeMode(ThemeMode());
	SetShowBinNextToCue(ShowBinNextToCue());
	SetShowAllGames(ShowAllGames());
	SetLanguage(Language());
	SetDeviceOrientation(DeviceOrientation());
	SetPortraitFlip(PortraitFlip());
	SetLandscapeFlip(LandscapeFlip());
	SetCheckUpdatesOnStartup(CheckUpdatesOnStartup());
	SetCoreLaunchMode(CoreLaunchMode());
	SetLogPanelVisible(LogPanelVisible());
	SetHardcoreAchievements(HardcoreAchievements());
	SetAchievementNotices(AchievementNotices());
	SetAchievementsAutoLoad(AchievementsAutoLoad());
	SetValue("Touch/Visibility", Value("Touch/Visibility", "auto"));
	SetValue("Touch/GlobalOpacity", Value("Touch/GlobalOpacity", 0.7));
	Sync();
}

void SettingsManager::Sync()
{
	m_settings.sync();
}
