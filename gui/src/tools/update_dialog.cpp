// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "update_dialog.h"

#ifdef VDREAM_HAVE_UPDATER
#	include <QApplication>
#	include <QCoreApplication>
#	include <QDesktopServices>
#	include <QHBoxLayout>
#	include <QLabel>
#	include <QLocale>
#	include <QMessageBox>
#	include <QProgressBar>
#	include <QPushButton>
#	include <QTextBrowser>
#	include <QUrl>
#	include <QVBoxLayout>

namespace
{
QString Size(qint64 bytes)
{
	return (QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat));
}

QString Duration(qint64 seconds)
{
	if (seconds < 60)
		return (QCoreApplication::translate("UpdateDialog", "%1 seconds").arg(seconds));
	return (QCoreApplication::translate("UpdateDialog", "%1m").arg((seconds + 59) / 60));
}
} // namespace

UpdateDialog::UpdateDialog(QWidget* parent, bool silent) : QDialog(parent), m_updater(this), m_silent(silent)
{
	setWindowTitle(tr("Check for Updates"));
	setMinimumWidth(520);
	resize(560, 420);

	m_icon = new QLabel(this);
	m_icon->setFixedSize(64, 64);
	m_icon->setPixmap(QApplication::windowIcon().pixmap(64, 64));
	m_title = new QLabel(tr("Checking for updates..."), this);
	m_title->setStyleSheet("font-size:15pt;font-weight:600;");
	m_title->setWordWrap(true);
	m_detail = new QLabel(this);
	m_detail->setWordWrap(true);
	m_detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_versions = new QLabel(this);
	m_versions->setObjectName("UpdateVersions");
	m_versions->hide();

	QVBoxLayout* texts = new QVBoxLayout();
	texts->setSpacing(4);
	texts->addWidget(m_title);
	texts->addWidget(m_versions);
	texts->addWidget(m_detail);
	texts->addStretch(1);

	QHBoxLayout* header = new QHBoxLayout();
	header->setSpacing(16);
	header->addWidget(m_icon, 0, Qt::AlignTop);
	header->addLayout(texts, 1);

	m_notes = new QTextBrowser(this);
	m_notes->setOpenExternalLinks(true);
	m_notes->hide();

	m_progress = new QWidget(this);
	m_bar = new QProgressBar(m_progress);
	m_bar->setTextVisible(false);
	m_bar->setFixedHeight(14);
	m_bar->setRange(0, 1000);
	m_speed = new QLabel(m_progress);
	QVBoxLayout* progressLayout = new QVBoxLayout(m_progress);
	progressLayout->setContentsMargins(0, 0, 0, 0);
	progressLayout->setSpacing(6);
	progressLayout->addWidget(m_bar);
	progressLayout->addWidget(m_speed);
	m_progress->hide();

	m_install = new QPushButton(tr("Download and install"), this);
	m_install->setDefault(true);
	m_install->hide();
	m_page = new QPushButton(tr("View release page"), this);
	m_page->hide();
	QPushButton* close = new QPushButton(tr("Close"), this);

	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->addWidget(m_page);
	buttons->addStretch(1);
	buttons->addWidget(m_install);
	buttons->addWidget(close);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(24, 24, 24, 20);
	layout->setSpacing(16);
	layout->addLayout(header);
	layout->addWidget(m_notes, 1);
	layout->addWidget(m_progress);
	layout->addLayout(buttons);

	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(m_install, &QPushButton::clicked, this, &UpdateDialog::InstallClicked);
	connect(m_page, &QPushButton::clicked, this, [this]() { QDesktopServices::openUrl(QUrl(m_info.releasePage)); });
	connect(&m_updater, &Updater::CheckFinished, this, &UpdateDialog::OnChecked);
	connect(&m_updater, &Updater::DownloadFinished, this, &UpdateDialog::OnDownloaded);
	connect(&m_updater, &Updater::Progress, this, &UpdateDialog::ShowProgress);
}

void UpdateDialog::SetState(const QString& title, const QString& detail)
{
	m_title->setText(title);
	m_detail->setText(detail);
	m_detail->setVisible(!detail.isEmpty());
}

void UpdateDialog::ShowProgress(qint64 got, qint64 total)
{
	if (total <= 0)
	{
		m_bar->setRange(0, 0);
		m_speed->setText(Size(got));
		return;
	}
	m_bar->setRange(0, 1000);
	m_bar->setValue(static_cast<int>(got * 1000 / total));

	const qint64 elapsed = qMax<qint64>(1, m_clock.elapsed());
	const qint64 perSecond = got * 1000 / elapsed;
	QString line = tr("%1 of %2").arg(Size(got), Size(total));

	if (perSecond > 0 && elapsed > 1000)
		line += QString::fromUtf8("  ·  %1/s  ·  %2").arg(Size(perSecond), Duration((total - got) / perSecond));
	m_speed->setText(line);
}

void UpdateDialog::Start()
{
	if (!m_silent)
		show();
	m_updater.Check();
}

void UpdateDialog::OnChecked(const UpdateInfo& info)
{
	m_info = info;
	if (!info.ok)
	{
		if (!m_silent)
			SetState(tr("Could not check for updates."), info.error);
		return;
	}
	if (!info.updateAvailable)
	{
		if (!m_silent)
			SetState(tr("V.Dream is up to date (version %1).").arg(info.current), QString());
		return;
	}
	SetState(tr("Version %1 is available. You have %2.").arg(info.latest, info.current), QString());
	m_versions->setText(QString::fromUtf8("%1  →  %2").arg(info.current, info.latest));
	m_versions->show();
	if (!info.releaseNotes.isEmpty())
	{
		m_notes->setMarkdown(info.releaseNotes);
		m_notes->show();
	}
	m_page->show();
	m_install->setVisible(info.assetUrl.isValid());
	if (!info.assetUrl.isValid())
		m_detail->setText(tr("The release has no package for this system: use the release page.")), m_detail->show();
	if (m_silent)
		show();
}

void UpdateDialog::InstallClicked()
{
	m_install->setEnabled(false);
	m_page->setEnabled(false);
	m_bar->setRange(0, 0);
	m_speed->clear();
	m_progress->show();
	m_clock.start();
	SetState(tr("Downloading %1...").arg(m_info.assetName), QString());
	m_updater.Download(m_info);
}

void UpdateDialog::OnDownloaded(bool ok, const QString& fileOrError)
{
	m_page->setEnabled(true);
	if (!ok)
	{
		m_progress->hide();
		SetState(tr("The download failed: %1").arg(fileOrError), QString());
		m_install->setEnabled(true);
		return;
	}
	m_bar->setRange(0, 1000);
	m_bar->setValue(1000);
	if (!Updater::LaunchInstaller(fileOrError, true))
	{
		Dialogs::Warning(this, tr("Update"),
							 tr("The package was downloaded to:\n%1\n\nbut vdupdater was not found next to the program, "
								"so it cannot be installed automatically.")
								 .arg(fileOrError));
		m_install->setEnabled(true);
		return;
	}
	SetState(tr("Installing: V.Dream will close and reopen."), QString());
	emit QuitForUpdate();
}
#endif
