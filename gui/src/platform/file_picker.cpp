// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "dialogs.h"
#include "file_picker.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>
#ifdef Q_OS_ANDROID
#	include "android_storage.h"
#	include <QApplication>
#	include <QMessageBox>
#	include <QProgressDialog>
#	include <QPushButton>
#endif

namespace FilePicker
{
#ifdef Q_OS_ANDROID
namespace
{
/* Without "All files access" the folder is chosen but cannot be read: say why, and offer the switch. */
void AskForAccess(QWidget* parent)
{
	if (AndroidStorage::HasAllFilesAccess())
		return;

	QMessageBox box(QMessageBox::Question, QObject::tr("Your games"),
					QObject::tr("To read the games in that folder V.Dream needs access to your files."),
					QMessageBox::NoButton, parent);
	QPushButton* allow = box.addButton(QObject::tr("Allow access"), QMessageBox::AcceptRole);

	box.addButton(QObject::tr("Not now"), QMessageBox::RejectRole);
	Dialogs::Exec(&box);
	if (box.clickedButton() == allow)
		AndroidStorage::RequestAllFilesAccess();
}
} // namespace
#endif

QString Folder(QWidget* parent, const QString& title, const QString& start)
{
#ifdef Q_OS_ANDROID
	/* the system's own folder picker; it answers with a content:// address that names the folder */
	Q_UNUSED(start);
	const QString picked = QFileDialog::getExistingDirectory(parent, title, QString());

	if (picked.isEmpty())
		return (QString());

	const QString path = AndroidStorage::ToPath(picked);

	if (path.startsWith(QLatin1String("content://")))
	{
		Dialogs::Warning(parent, title,
							 QObject::tr("That place is not on the phone's storage, an SD card or a USB drive, so the "
										 "games in it cannot be read. Choose a folder from one of them."));
		return (QString());
	}
	AskForAccess(parent);
	return (path);
#else
	return (QFileDialog::getExistingDirectory(parent, title, start));
#endif
}

QString File(QWidget* parent, const QString& title, const QString& start, const QString& filter)
{
#ifdef Q_OS_ANDROID
	/* The system's document picker. It filters by MIME type, which hides .bin and .chd files, so it is asked
	 * to show everything. */
	Q_UNUSED(start);
	Q_UNUSED(filter);
	const QString picked = QFileDialog::getOpenFileName(parent, title, QString(), QString());

	if (picked.isEmpty())
		return (QString());

	return (Resolve(parent, picked));
#else
	return (QFileDialog::getOpenFileName(parent, title, start, filter));
#endif
}

QString Resolve(QWidget* parent, const QString& location)
{
#ifdef Q_OS_ANDROID
	QProgressDialog* progress		= nullptr;
	Dialogs::Presenter* presenter	= nullptr;
	const QString path		  = AndroidStorage::ToLocalFile(location,
															[&progress, &presenter, parent](int percent)
															{
																if (!progress)
																{
																	progress = new QProgressDialog(
																		QObject::tr("Getting the file..."),
																		QObject::tr("Cancel"), 0, 100, parent);
																	progress->setWindowModality(Qt::WindowModal);
																	progress->setMinimumDuration(400);
																	presenter = new Dialogs::Presenter(progress);
																}
																progress->setValue(percent);
																QApplication::processEvents();
																return (!progress->wasCanceled());
															});

	delete presenter;
	delete progress;
	if (path.isEmpty())
		Dialogs::Warning(parent, QObject::tr("Open ROM"), QObject::tr("That file could not be read."));
	return (path);
#else
	Q_UNUSED(parent);
	const QUrl url(location);

	return (url.isLocalFile() ? url.toLocalFile() : location);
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
