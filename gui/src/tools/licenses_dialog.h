// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_LICENSES_DIALOG_H
#define VDREAM_LICENSES_DIALOG_H

#include <QDialog>

class QListWidget;
class QTextBrowser;

/* Help > Licenses. Shows V.Dream's own licence, or the licences of the open-source
 * libraries it is built with, from the texts compiled into the executable. */
class LicensesDialog : public QDialog
{
	Q_OBJECT

  public:
	enum Kind
	{
		VDream,
		OpenSource
	};

	explicit LicensesDialog(Kind kind, QWidget* parent = nullptr);

  private:
	void ShowEntry(int row);

	QListWidget* m_list	   = nullptr;
	QTextBrowser* m_text   = nullptr;
};

#endif
