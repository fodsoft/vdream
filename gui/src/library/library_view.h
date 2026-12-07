// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LIBRARY_VIEW_H
#define VDREAM_LIBRARY_VIEW_H

#include <QPoint>
#include <QWidget>

extern "C"
{
#include "core.h"
}

class LibraryModel;
class CoverDelegate;
class LibraryDelegate;
class QSortFilterProxyModel;
class QListView;
class QLineEdit;
class QCheckBox;
class QLabel;
class QModelIndex;
class QSlider;
class QToolButton;
class QStackedWidget;
class QVBoxLayout;
class QPushButton;
class QTimer;

/* One tab of the library: a toolbar (search, list / covers, cover shape, size,
 * corner radius, subfolders, refresh) over either the game list or the grid of
 * covers. With nothing to show, the middle of the tab says so and offers the
 * button that fixes it. */
class LibraryView : public QWidget
{
	Q_OBJECT

  public:
	explicit LibraryView(Console console, QWidget* parent = nullptr);

	void RescanLibrary();
	void ReloadTitles();
	/* Asks for a folder with games of this console and adds it to the ones that are scanned. */
	void AddFolderFor(Console console);

  signals:
	void GameLaunchRequested(const QString& filePath, Console console);
	void GamePropertiesRequested(const QString& filePath, Console console);
	void RecursiveToggled(bool recursive);
	void RomFolderChanged(); /* a folder was chosen from the empty-state button */
	void LookChanged();		 /* mode / shape / size / radius: every tab follows */
	void TitlesChanged();	 /* a game was renamed: every tab shows the new name */

  public slots:
	void SetRecursiveChecked(bool recursive);
	void ApplyLookFromSettings();

  protected:
	void resizeEvent(QResizeEvent* event) override;
	bool eventFilter(QObject* watched, QEvent* event) override;

  private slots:
	void OnSearchTextChanged(const QString& text);
	void OnItemActivated(const QModelIndex& index);
	void OnContextMenu(const QPoint& pos);
	void OnScanStateChanged();

  private:
	void BuildEmptyPage();
	void UpdateEmptyState();
	void UpdateLayoutForSize();

	Console m_console;
	LibraryModel* m_sourceModel;
	QSortFilterProxyModel* m_proxyModel;
	QListView* m_listView;
	LibraryDelegate* m_listDelegate;
	CoverDelegate* m_coverDelegate;
	QLineEdit* m_searchBox;
	QCheckBox* m_recursiveBox;
	QToolButton* m_listButton;
	QToolButton* m_coversButton;
	QToolButton* m_shapeButton;
	QSlider* m_sizeSlider;
	QSlider* m_radiusSlider;
	QWidget* m_coverControls;
	QLabel* m_scanLabel;

	QStackedWidget* m_pages; /* 0 = games, 1 = nothing to show */
	QLabel* m_emptyIcon;
	QLabel* m_emptyText;
	QWidget* m_emptyButtons;
	QVBoxLayout* m_emptyButtonLayout;
	bool m_coversMode = false;

	/* the phone: a press that lasts opens the game's menu instead of playing it */
	QTimer* m_pressTimer = nullptr;
	QPoint m_pressPos;
	bool m_longPressed = false;
};

#endif
