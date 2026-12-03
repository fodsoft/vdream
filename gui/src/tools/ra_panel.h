// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_RA_PANEL_H
#define VDREAM_RA_PANEL_H

#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

/* Everything RetroAchievements in one widget: sign in, the account, the options
 * and the game that runs. Settings > Achievements and Help > RetroAchievements
 * both show it. Its options apply at once. */
class RaPanel : public QWidget
{
	Q_OBJECT

  public:
	explicit RaPanel(QWidget* parent = nullptr);

  private:
	void Refresh();
	void RefreshGame();
	void OnLogin();
	void OnLoginFinished(bool ok, const QString& error);

	QStackedWidget* m_pages	   = nullptr;
	QLineEdit* m_user		   = nullptr;
	QLineEdit* m_password	   = nullptr;
	QPushButton* m_loginButton = nullptr;
	QLabel* m_status		   = nullptr;
	QLabel* m_account		   = nullptr;
	QLabel* m_support		   = nullptr;
	QLabel* m_icon			   = nullptr;
	QLabel* m_gameTitle		   = nullptr;
	QLabel* m_gameLine		   = nullptr;
	QLabel* m_presence		   = nullptr;
	QListWidget* m_list		   = nullptr;
};

#endif
