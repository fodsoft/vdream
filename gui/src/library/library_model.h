// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LIBRARY_MODEL_H
#define VDREAM_LIBRARY_MODEL_H

#include <QAbstractListModel>
#include <QString>
#include <QVector>
#include <atomic>
#include <memory>

extern "C"
{
#include "core.h"
}

struct GameEntry
{
	QString title;	  /* what the library shows: the file name without extension, unless renamed */
	QString fileTitle; /* the file name without extension */
	QString fileName; /* with extension, as the window title shows it */
	QString filePath;
	Console console	 = CONSOLE_NONE;
	qint64 sizeBytes = 0;
};

/*
 * One model serves every tab: constructed with a console it lists that
 * console's ROM folders, with CONSOLE_NONE it merges the three into the "All
 * Games" list. Folders are independent per console.
 *
 * Looking at the folders happens on a worker thread: telling a listed game from
 * any other file means hashing it, and a disc image takes seconds. The window
 * keeps answering, a new scan cancels the one still running, and each file is
 * hashed once per session whatever the answer was (the files that are not listed
 * are simply left out, not tried again).
 */
class LibraryModel : public QAbstractListModel
{
	Q_OBJECT

  public:
	enum Role
	{
		ConsoleRole = Qt::UserRole,
		PathRole,
		SizeRole,
		FileNameRole
	};

	explicit LibraryModel(Console console, QObject* parent = nullptr);

	int rowCount(const QModelIndex& parent = QModelIndex()) const override;
	QVariant data(const QModelIndex& index, int role) const override;

	const GameEntry& EntryAt(int row) const;
	QString FolderSummary() const; /* where it is looking, for the empty-list hint */

	bool Scanning() const { return m_scanning; }
	int ScanDone() const { return m_done; }
	int ScanTotal() const { return m_total; }

  public slots:
	void Rescan();
	void ReloadTitles(); /* a game was renamed: show the names again, in order */

  signals:
	void ScanStateChanged(); /* started, moved on or finished */

  private:
	void Finish(quint64 generation, const QVector<GameEntry>& found, const QVector<GameEntry>& archives);
	void NextArchive(quint64 generation);
	void Progress(quint64 generation, int done, int total);
	void Insert(GameEntry entry);
	static void ApplyTitle(GameEntry& entry);

	Console m_console;
	QVector<GameEntry> m_entries;
	QVector<GameEntry> m_archives; /* still to be checked here: archives are unpacked on the UI thread */
	std::shared_ptr<std::atomic_bool> m_cancel;
	quint64 m_generation = 0;
	bool m_scanning		 = false;
	bool m_onlyKnown	 = true;
	int m_done			 = 0;
	int m_total			 = 0;
};

#endif
