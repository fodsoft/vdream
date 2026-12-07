// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "file_picker.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QRegularExpression>
#ifdef Q_OS_ANDROID
#	include "android_storage.h"
#	include "storage_browser.h"
#endif

namespace FilePicker
{
QString Folder(QWidget* parent, const QString& title, const QString& start)
{
#ifdef Q_OS_ANDROID
	StorageBrowser browser(StorageBrowser::Mode::Folder, title, AndroidStorage::ToPath(start), QStringList(), parent);

	return (browser.exec() == QDialog::Accepted ? browser.Result() : QString());
#else
	return (QFileDialog::getExistingDirectory(parent, title, start));
#endif
}

QString File(QWidget* parent, const QString& title, const QString& start, const QString& filter)
{
#ifdef Q_OS_ANDROID
	/* "Games (*.bin *.chd);;All files (*)": the patterns of the first entry */
	QStringList patterns;
	const QRegularExpressionMatch match = QRegularExpression(QStringLiteral("\\(([^)]*)\\)")).match(filter);

	if (match.hasMatch())
		patterns = match.captured(1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
	if (patterns == QStringList{QStringLiteral("*")})
		patterns.clear();

	StorageBrowser browser(StorageBrowser::Mode::File, title, AndroidStorage::ToPath(start), patterns, parent);

	return (browser.exec() == QDialog::Accepted ? browser.Result() : QString());
#else
	return (QFileDialog::getOpenFileName(parent, title, start, filter));
#endif
}

QString Save(QWidget* parent, const QString& title, const QString& suggested, const QString& filter)
{
#ifdef Q_OS_ANDROID
	Q_UNUSED(filter);
	const QString dir = Folder(parent, title);

	return (dir.isEmpty() ? QString() : dir + QLatin1Char('/') + QFileInfo(suggested).fileName());
#else
	return (QFileDialog::getSaveFileName(parent, title, suggested, filter));
#endif
}
} // namespace FilePicker
