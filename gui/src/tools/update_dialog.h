// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_UPDATE_DIALOG_H
#define VDREAM_UPDATE_DIALOG_H

#include <QDialog>

#ifdef VDREAM_HAVE_UPDATER
#	include "updater.h"

#	include <QElapsedTimer>

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;
class QWidget;

/* Help > Check for Updates, and the optional check when the window opens.
 * Talks to the updater module; with `silent` it stays hidden unless there is
 * something to report. */
class UpdateDialog : public QDialog
{
	Q_OBJECT

  public:
	explicit UpdateDialog(QWidget* parent, bool silent);

	/* Starts the check; in silent mode the dialog appears only if a newer version exists. */
	void Start();

  signals:
	void QuitForUpdate(); /* the installer is waiting for the program to exit */

  private slots:
	void OnChecked(const UpdateInfo& info);
	void OnDownloaded(bool ok, const QString& fileOrError);
	void InstallClicked();

  private:
	void ShowProgress(qint64 got, qint64 total);
	void SetState(const QString& title, const QString& detail);

	Updater m_updater;
	UpdateInfo m_info;
	bool m_silent;
	QElapsedTimer m_clock;
	QLabel* m_icon;
	QLabel* m_title;
	QLabel* m_detail;
	QLabel* m_versions;
	QLabel* m_speed;
	QTextBrowser* m_notes;
	QWidget* m_progress;
	QProgressBar* m_bar;
	QPushButton* m_install;
	QPushButton* m_page;
};
#endif

#endif
