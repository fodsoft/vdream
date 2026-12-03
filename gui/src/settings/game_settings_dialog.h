// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_GAME_SETTINGS_DIALOG_H
#define VDREAM_GAME_SETTINGS_DIALOG_H

#include <QDialog>
#include <QMap>
#include <QPair>
#include <QString>
#include <QVector>

extern "C"
{
#include "core.h"
}

class QCheckBox;
class QComboBox;
class QFormLayout;
class QSlider;
class QSpinBox;
class QTabWidget;

/*
 * The properties of one game. Each option has a box: ticked, the game uses its
 * own value; unticked, it follows Settings. Only ticked options are saved, so
 * changing a global setting later still reaches every game that does not
 * override it.
 */
class GameSettingsDialog : public QDialog
{
	Q_OBJECT

  public:
	GameSettingsDialog(const QString& romPath, Console console, QWidget* parent = nullptr);

  signals:
	/* The file was written (or removed): a running game takes it up now. */
	void Saved();

  private slots:
	void OnAccept();
	void OnResetAll();

  private:
	enum Kind
	{
		KindCombo,
		KindSpin,
		KindCheck,
		KindSlider
	};

	struct Option
	{
		QString section;
		QString key;
		Kind kind		 = KindCombo;
		QCheckBox* use	 = nullptr;
		QWidget* editor	 = nullptr;
	};

	QWidget* BuildInfoTab();
	QWidget* BuildGraphicsTab();
	QWidget* BuildAudioTab();
	QWidget* BuildEmulationTab();

	QString SectionOf(const char* base) const;
	QString GlobalValue(const QString& section, const QString& key, const QString& fallback) const;
	QString OverrideOr(const QString& section, const QString& key, const QString& fallback) const;
	QComboBox* AddCombo(QFormLayout* form, const char* base, const QString& key, const QString& label,
						const QVector<QPair<QString, QString>>& items, const QString& def);
	QSpinBox* AddSpin(QFormLayout* form, const char* base, const QString& key, const QString& label, int min,
					  int max, int def, const QString& suffix = QString(), const QString& special = QString());
	QCheckBox* AddCheck(QFormLayout* form, const char* base, const QString& key, const QString& label, bool def);
	QSlider* AddSlider(QFormLayout* form, const char* base, const QString& key, const QString& label, int def);
	QCheckBox* AddUse(QFormLayout* form, const QString& label, QWidget* editor, const QString& section,
					  const QString& key, Kind kind);
	QString ValueOf(const Option& option) const;

	QString m_romPath;
	Console m_console;
	bool m_flash;
	QMap<QString, QString> m_saved;
	QVector<Option> m_options;
};

#endif
