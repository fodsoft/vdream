// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_UPDATER_WINDOW_H
#define VDREAM_UPDATER_WINDOW_H

#include "updater.h"
#include <QElapsedTimer>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

/* The window of vdupdater: asks for the newest version, shows what is new, downloads the
 * package with a progress bar and installs it. With a package and a process id (the way V.Dream
 * starts it) it skips the questions: it waits for that process to exit and then installs. */
class UpdaterWindow : public QWidget
{
	Q_OBJECT

  public:
	struct Job
	{
		QString package; /* when set, only install it */
		qint64 pid = 0;	 /* wait for this process to exit first */
		QString restart; /* program to start afterwards */
	};

	explicit UpdaterWindow(const Job& job, QWidget* parent = nullptr);

	void Start();

  private:
	void OnChecked(const UpdateInfo& info);
	void InstallClicked();
	void OnDownloaded(bool ok, const QString& fileOrError);
	void Apply(const QString& package);
	void Show(const QString& title, const QString& detail);
	void ShowProgress(qint64 got, qint64 total);
	void Finish(bool ok, const QString& title, const QString& detail);

	Updater m_updater;
	UpdateInfo m_info;
	Job m_job;
	QElapsedTimer m_clock;
	QLabel* m_icon;
	QLabel* m_title;
	QLabel* m_versions;
	QLabel* m_detail;
	QTextBrowser* m_notes;
	QProgressBar* m_bar;
	QLabel* m_speed;
	QPushButton* m_install;
	QPushButton* m_close;
	QPushButton* m_page;
};

#endif
