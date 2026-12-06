// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_CHEATS_VIEW_H
#define VDREAM_CHEATS_VIEW_H

#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;

/* Search and freeze values in the running game's RAM, like Cheat Engine: a first scan, then narrow it
 * with "changed", "unchanged", "increased"... after the game moves the value; the addresses left go into
 * the cheat table, where each one can be set or held at a value every frame. Works on every console;
 * the logic lives in core/cheats.c. */
class CheatsView : public QWidget
{
	Q_OBJECT

  public:
	explicit CheatsView(QWidget* parent = nullptr);

	/* Called by the debugger's timer while the tab shows: live values, and the controls that follow
	 * whether a search is under way. */
	void Refresh();

  private slots:
	void OnScan();
	void OnNewScan();
	void OnCompareChanged();
	void OnAddHits();
	void OnAddManual();
	void OnRemove();
	void OnSave();
	void OnLoad();
	void OnTableChanged(QTableWidgetItem* item);

  private:
	void FillCompare();
	void FillHits();
	void RebuildTable();
	bool ParseValue(const QString& text, int type, double* out) const;
	QString FormatValue(double value, int type) const;

	QComboBox* m_type		   = nullptr;
	QComboBox* m_compare	   = nullptr;
	QLineEdit* m_value		   = nullptr;
	QLineEdit* m_value2		   = nullptr;
	QCheckBox* m_hex		   = nullptr;
	QLabel* m_status		   = nullptr;
	QTableWidget* m_hitsTable  = nullptr;
	QTableWidget* m_cheatTable = nullptr;
	QPushButton* m_scanButton  = nullptr;

	QVector<unsigned> m_hitAddresses;
	bool m_scanning = false;
	bool m_updating = false;
	bool m_filled	= false;
};

#endif
