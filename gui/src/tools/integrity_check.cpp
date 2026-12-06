// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "integrity_check.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPair>
#include <QVector>

namespace
{
const char* kManifestName = "vdream.sha256";

QByteArray HashFile(const QString& path, bool* ok)
{
	QFile file(path);
	QCryptographicHash hash(QCryptographicHash::Sha256);

	*ok = file.open(QIODevice::ReadOnly) && hash.addData(&file);
	return hash.result().toHex();
}
} // namespace

QString IntegrityCheck::ManifestPath()
{
	return QCoreApplication::applicationDirPath() + "/" + kManifestName;
}

IntegrityResult IntegrityCheck::Run(const std::function<bool(int, int)>& progress)
{
	IntegrityResult result;
	QFile manifest(ManifestPath());
	QVector<QPair<QByteArray, QString>> entries;
	const QDir base(QCoreApplication::applicationDirPath());

	if (!manifest.open(QIODevice::ReadOnly | QIODevice::Text))
		return result;
	result.manifestFound = true;

	while (!manifest.atEnd())
	{
		const QByteArray line = manifest.readLine().trimmed();
		const int split		  = line.indexOf(' ');

		if (line.isEmpty() || line.startsWith('#') || split != 64)
			continue;
		QString name = QString::fromUtf8(line.mid(split + 1)).trimmed();

		if (name.startsWith('*'))
			name.remove(0, 1);
		if (name.isEmpty() || QDir::isAbsolutePath(name) || name.split('/').contains(".."))
			continue;
		entries.append({line.left(split).toLower(), name});
	}

	for (int i = 0; i < entries.size(); i++)
	{
		const QString path = base.filePath(entries[i].second);
		bool ok			   = false;

		if (progress && !progress(i, (int)entries.size()))
		{
			result.cancelled = true;
			return result;
		}
		if (!QFileInfo::exists(path))
		{
			result.missing << entries[i].second;
			continue;
		}
		if (HashFile(path, &ok) != entries[i].first || !ok)
			result.modified << entries[i].second;
		result.checked++;
	}
	if (progress)
		progress((int)entries.size(), (int)entries.size());
	return result;
}
