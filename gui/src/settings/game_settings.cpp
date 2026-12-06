// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "game_settings.h"
#include "app_paths.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QTextStream>

extern "C"
{
#include "config.h"
}

namespace
{
QString BaseDir()
{
	return (AppPaths::DataDir() + "/");
}

QString Normalized(const QString& romPath)
{
	return (QFileInfo(romPath).absoluteFilePath());
}

QSettings& Stats()
{
	static QSettings stats(BaseDir() + "playtime.ini", QSettings::IniFormat);

	return (stats);
}
} // namespace

namespace GameSettings
{
QString OverlayPath(const QString& romPath)
{
	char out[1024];

	Config_GamePath(BaseDir().toUtf8().constData(), Normalized(romPath).toUtf8().constData(), out, sizeof(out));
	return (QString::fromUtf8(out));
}

QString Id(const QString& romPath)
{
	return (QFileInfo(OverlayPath(romPath)).completeBaseName());
}

bool HasOverrides(const QString& romPath)
{
	return (QFile::exists(OverlayPath(romPath)));
}

QMap<QString, QString> Load(const QString& romPath)
{
	QMap<QString, QString> values;
	QFile file(OverlayPath(romPath));
	QString section;

	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
		return (values);
	QTextStream in(&file);
	while (!in.atEnd())
	{
		const QString line = in.readLine().trimmed();

		if (line.isEmpty() || line.startsWith(';') || line.startsWith('#'))
			continue;
		if (line.startsWith('['))
		{
			const int end = line.indexOf(']');

			if (end > 0)
				section = line.mid(1, end - 1).trimmed();
			continue;
		}
		const int eq = line.indexOf('=');

		if (eq > 0)
			values.insert(section + "/" + line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
	}
	return (values);
}

bool Save(const QString& romPath, const QMap<QString, QString>& values)
{
	const QString path = OverlayPath(romPath);

	if (values.isEmpty())
	{
		QFile::remove(path);
		return (true);
	}
	QDir().mkpath(QFileInfo(path).absolutePath());

	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
		return (false);
	QTextStream out(&file);
	QString section;

	out << "; V.Dream per-game settings for " << QFileInfo(romPath).fileName() << "\n";
	for (auto it = values.constBegin(); it != values.constEnd(); ++it)
	{
		const int slash = it.key().indexOf('/');
		const QString s = it.key().left(slash);

		if (s != section)
		{
			out << "\n[" << s << "]\n";
			section = s;
		}
		out << it.key().mid(slash + 1) << "=" << it.value() << "\n";
	}
	out.flush();
	return (file.commit());
}

void Activate(const QString& romPath)
{
	Config_SetOverlay(OverlayPath(romPath).toUtf8().constData());
}

void Deactivate()
{
	Config_SetOverlay(nullptr);
}
} // namespace GameSettings

namespace GameStats
{
qint64 PlayedSeconds(const QString& romPath)
{
	return (Stats().value(GameSettings::Id(romPath) + "/Seconds", 0).toLongLong());
}

QDateTime LastPlayed(const QString& romPath)
{
	const qint64 stamp = Stats().value(GameSettings::Id(romPath) + "/LastPlayed", 0).toLongLong();

	return (stamp > 0 ? QDateTime::fromSecsSinceEpoch(stamp) : QDateTime());
}

void AddSession(const QString& romPath, qint64 seconds)
{
	if (seconds <= 0)
		return;
	const QString id = GameSettings::Id(romPath);
	QSettings& stats = Stats();

	stats.setValue(id + "/Name", QFileInfo(romPath).completeBaseName());
	stats.setValue(id + "/Seconds", stats.value(id + "/Seconds", 0).toLongLong() + seconds);
	stats.setValue(id + "/LastPlayed", QDateTime::currentSecsSinceEpoch());
	stats.sync();
}

QString FormatDuration(qint64 seconds)
{
	const qint64 minutes = seconds / 60;

	if (minutes < 1)
		return (QObject::tr("Less than a minute"));
	if (minutes < 60)
		return (QObject::tr("%1m").arg(minutes));
	return (QObject::tr("%1h %2m").arg(minutes / 60).arg(minutes % 60));
}
} // namespace GameStats
