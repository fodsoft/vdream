// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_APP_PATHS_H
#define VDREAM_APP_PATHS_H

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QString>

/* Where the program's files are, and where the user's go. The Windows installer puts the program in
 * Program Files, which a normal user cannot write to, so everything the program creates (settings, roms,
 * bios, saves, covers, screenshots...) lives in a data folder:
 *
 *   - a portable copy (it holds a file named portable.txt) keeps it beside the program;
 *   - on Windows an installed copy uses %APPDATA%\VDream;
 *   - elsewhere it is beside the program when that can be written to, and in the user's data folder
 *     (~/.local/share/VDream) when it cannot, as in an AppImage.
 *
 * core/core.c (Core_ResolveDataDir) implements the same rule for the stand-alone vdcore, so both
 * programs share one folder and one vdcore.ini. Header only, so any target can include it. */
namespace AppPaths
{
/* The executables, libraries, assets/ and theme/: read only once installed. */
inline QString InstallDir()
{
	return (QCoreApplication::applicationDirPath());
}

/* assets/ (pictures, icons, touch art): a folder beside the program, except on Android, where the package has
 * no folders and the same files are compiled into the app (gui/CMakeLists.txt, the ":/assets" resources). */
inline QString AssetDir()
{
#ifdef Q_OS_ANDROID
	return (QStringLiteral(":/assets"));
#else
	return (QCoreApplication::applicationDirPath() + QStringLiteral("/assets"));
#endif
}

inline bool IsPortable()
{
	return (QFile::exists(InstallDir() + QStringLiteral("/portable.txt")));
}

/* The user's folder, without a trailing slash; made on first use. */
inline QString DataDir()
{
	static const QString dir = []()
	{
		QString path = InstallDir();

		if (!IsPortable())
		{
#ifdef Q_OS_WIN
			const QString appData = qEnvironmentVariable("APPDATA");

			if (!appData.isEmpty())
				path = QDir::cleanPath(appData + QStringLiteral("/VDream"));
#else
			QFile probe(path + QStringLiteral("/.vdream_write_test"));

			if (probe.open(QIODevice::WriteOnly))
				probe.remove();
			else
				path = QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
									   QStringLiteral("/VDream"));
#endif
		}
		QDir().mkpath(path);
		return (path);
	}();

	return (dir);
}

/* The folders a person puts files in, made empty when missing. */
inline void EnsureFolders()
{
	const QString data = DataDir();

	QDir().mkpath(data + QStringLiteral("/roms"));
	QDir().mkpath(data + QStringLiteral("/bios"));
	QDir().mkpath(data + QStringLiteral("/saves"));
}
} // namespace AppPaths

#endif
