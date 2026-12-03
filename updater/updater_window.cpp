// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "updater_window.h"
#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QTextBrowser>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#	include <windows.h>
#else
#	include <signal.h>
#endif

namespace
{
const char* kStyle = R"(
	QWidget { background: #1f2026; color: #e8e9ee; font-size: 10pt; }
	QLabel#Title { font-size: 15pt; font-weight: 600; }
	QLabel#Versions { color: #5ab0ff; font-weight: 600; }
	QLabel#Detail, QLabel#Speed { color: #a9acb8; }
	QTextBrowser { background: #17181d; border: 1px solid #34363f; border-radius: 8px; padding: 6px; }
	QProgressBar { background: #34363f; border: none; border-radius: 7px; }
	QProgressBar::chunk { border-radius: 7px;
		background: qlineargradient(x1: 0, y1: 0, x2: 1, y2: 0, stop: 0 #0a84ff, stop: 1 #5ab0ff); }
	QPushButton { background: #2d2f38; border: 1px solid #40424d; border-radius: 8px; padding: 7px 18px; }
	QPushButton:hover { background: #373a45; }
	QPushButton:disabled { color: #6c6f7c; }
	QPushButton#Primary { background: #0a6edb; border-color: #0a6edb; color: white; font-weight: 600; }
	QPushButton#Primary:hover { background: #2284f0; }
)";

QString Size(qint64 bytes)
{
	return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

bool Alive(qint64 pid)
{
#ifdef Q_OS_WIN
	HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));

	if (!h)
		return false;
	const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;

	CloseHandle(h);
	return alive;
#else
	return kill(static_cast<pid_t>(pid), 0) == 0;
#endif
}
} // namespace

UpdaterWindow::UpdaterWindow(const Job& job, QWidget* parent) : QWidget(parent), m_updater(this), m_job(job)
{
	setWindowTitle(tr("V.Dream updater"));
	setStyleSheet(kStyle);
	resize(540, 400);

	m_icon = new QLabel(this);
	m_icon->setFixedSize(64, 64);
	m_icon->setPixmap(QApplication::windowIcon().pixmap(64, 64));
	m_title = new QLabel(tr("Checking for updates..."), this);
	m_title->setObjectName("Title");
	m_title->setWordWrap(true);
	m_versions = new QLabel(this);
	m_versions->setObjectName("Versions");
	m_versions->hide();
	m_detail = new QLabel(this);
	m_detail->setObjectName("Detail");
	m_detail->setWordWrap(true);
	m_detail->hide();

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

	m_bar = new QProgressBar(this);
	m_bar->setTextVisible(false);
	m_bar->setFixedHeight(14);
	m_bar->setRange(0, 0);
	m_speed = new QLabel(this);
	m_speed->setObjectName("Speed");

	m_page = new QPushButton(tr("View release page"), this);
	m_page->hide();
	m_install = new QPushButton(tr("Download and install"), this);
	m_install->setObjectName("Primary");
	m_install->hide();
	m_close = new QPushButton(tr("Close"), this);

	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->addWidget(m_page);
	buttons->addStretch(1);
	buttons->addWidget(m_install);
	buttons->addWidget(m_close);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(24, 24, 24, 20);
	layout->setSpacing(14);
	layout->addLayout(header);
	layout->addWidget(m_notes, 1);
	layout->addStretch(0);
	layout->addWidget(m_bar);
	layout->addWidget(m_speed);
	layout->addLayout(buttons);

	connect(m_close, &QPushButton::clicked, this, &QWidget::close);
	connect(m_install, &QPushButton::clicked, this, &UpdaterWindow::InstallClicked);
	connect(m_page, &QPushButton::clicked, this, [this]() { QDesktopServices::openUrl(QUrl(m_info.releasePage)); });
	connect(&m_updater, &Updater::CheckFinished, this, &UpdaterWindow::OnChecked);
	connect(&m_updater, &Updater::DownloadFinished, this, &UpdaterWindow::OnDownloaded);
	connect(&m_updater, &Updater::Progress, this, &UpdaterWindow::ShowProgress);
}

void UpdaterWindow::Show(const QString& title, const QString& detail)
{
	m_title->setText(title);
	m_detail->setText(detail);
	m_detail->setVisible(!detail.isEmpty());
}

void UpdaterWindow::Start()
{
	show();
	if (!m_job.package.isEmpty())
	{
		/* Started by V.Dream: its files are free once it has exited. */
		m_close->setEnabled(false);
		Show(tr("Waiting for V.Dream to close..."), QString());
		QTimer::singleShot(0, this,
						   [this]()
						   {
							   for (int i = 0; m_job.pid > 0 && Alive(m_job.pid) && i < 300; i++)
							   {
								   QCoreApplication::processEvents();
								   QThread::msleep(100);
							   }
							   Apply(m_job.package);
						   });
		return;
	}
	m_bar->setRange(0, 0);
	m_updater.Check();
}

void UpdaterWindow::OnChecked(const UpdateInfo& info)
{
	m_info = info;
	m_speed->clear();
	if (!info.ok)
	{
		m_bar->hide();
		Show(tr("Could not check for updates."), info.error);
		return;
	}
	if (!info.updateAvailable)
	{
		m_bar->setRange(0, 1000);
		m_bar->setValue(1000);
		m_bar->hide();
		Show(tr("V.Dream is up to date (version %1).").arg(info.current), QString());
		return;
	}
	m_bar->hide();
	Show(tr("Version %1 is available. You have %2.").arg(info.latest, info.current), QString());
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
		Show(m_title->text(), tr("The release has no package for this system: use the release page."));
}

void UpdaterWindow::InstallClicked()
{
	m_install->setEnabled(false);
	m_page->setEnabled(false);
	m_bar->setRange(0, 0);
	m_bar->show();
	m_clock.start();
	Show(tr("Downloading %1...").arg(m_info.assetName), QString());
	m_updater.Download(m_info);
}

void UpdaterWindow::ShowProgress(qint64 got, qint64 total)
{
	if (total <= 0)
	{
		m_bar->setRange(0, 0);
		m_speed->setText(Size(got));
		return;
	}
	m_bar->setRange(0, 1000);
	m_bar->setValue(static_cast<int>(got * 1000 / total));

	const qint64 elapsed	 = qMax<qint64>(1, m_clock.elapsed());
	const qint64 perSecond = got * 1000 / elapsed;
	QString line			 = tr("%1 of %2").arg(Size(got), Size(total));

	if (perSecond > 0 && elapsed > 1000)
		line += QString::fromUtf8("  ·  %1/s  ·  %2").arg(Size(perSecond), tr("%1 seconds").arg((total - got) / perSecond));
	m_speed->setText(line);
}

void UpdaterWindow::OnDownloaded(bool ok, const QString& fileOrError)
{
	if (!ok)
	{
		m_bar->hide();
		m_speed->clear();
		m_page->setEnabled(true);
		m_install->setEnabled(true);
		Show(tr("The download failed: %1").arg(fileOrError), QString());
		return;
	}
	Apply(fileOrError);
}

void UpdaterWindow::Apply(const QString& package)
{
	m_close->setEnabled(false);
	m_install->hide();
	m_page->hide();
	m_bar->show();
	m_bar->setRange(0, 1000);
	m_bar->setValue(0);
	m_speed->clear();
	Show(tr("Installing the update..."), QString());

	QString error;
	const bool ok = Updater_ApplyPackage(package, QCoreApplication::applicationDirPath(), &error,
										 [this](int percent)
										 {
											 m_bar->setValue(percent * 10);
											 QCoreApplication::processEvents();
										 });

	m_close->setEnabled(true);
	if (!ok)
	{
		Finish(false, tr("The update could not be installed."), error);
		return;
	}
	QFile::remove(package);
	m_bar->setValue(1000);
	Finish(true, tr("V.Dream is up to date."), QString());
	if (!m_job.restart.isEmpty())
		QTimer::singleShot(1200, this,
						   [this]()
						   {
							   QProcess::startDetached(m_job.restart, {});
							   close();
						   });
}

void UpdaterWindow::Finish(bool ok, const QString& title, const QString& detail)
{
	Show(title, detail);
	if (!ok)
		m_bar->hide();
	m_versions->hide();
	m_notes->hide();
}
