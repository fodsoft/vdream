// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_SETTINGS_DIALOG_H
#define VDREAM_SETTINGS_DIALOG_H

#include <QDialog>
#include <functional>
#include <QHash>
#include <QString>
#include <QVector>
#include "platform/dead_zone.h"

extern "C"
{
#include "core.h"
}

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSlider;
class QSpinBox;
class QFrame;
class QListWidget;
class QPushButton;
class QVBoxLayout;
class ControllerView;
class QTabWidget;
class QDialogButtonBox;

/*
 * Edits both settings files. General (folders, launch mode, library) goes to
 * vdream.ini; everything else - graphics, audio, emulation, BIOS, controls,
 * hotkeys - goes to vdcore.ini, the file the core itself reads. Nothing is
 * written until OK or Apply, so Cancel really cancels.
 */
class SettingsDialog : public QDialog
{
	Q_OBJECT

  public:
	explicit SettingsDialog(QWidget* parent = nullptr);

	void ShowAchievementsTab();

  signals:
	/* The dead zone sliders moved: the main window shows the bands at once, before anything is saved. */
	void DeadZoneChanged(const DeadZone::Values& values);
	/* Everything was written to vdcore.ini / vdream.ini (OK or Apply): a running game takes it up now. */
	void SettingsApplied();

  private slots:
	void OnApply();
	void OnAccept();
	void OnConsoleForControlsChanged();
	void OnControllerButtonClicked(int index);
	void OnRestoreControls();
	void OnRestoreHotkeys();

  private:
#ifdef VDREAM_MOBILE_UI
	/* The back arrow of the page this dialog is shown in: climbs from a section to the list of sections first. */
	Q_INVOKABLE bool GoBack() { return (m_goBack && m_goBack()); }
	DeadZone::Values PendingDeadZone() const;
#endif
	QWidget* BuildGeneralTab();
	QWidget* BuildGraphicsTab();
	QWidget* BuildAudioTab();
	QWidget* BuildEmulationTab();
	QWidget* BuildControlsTab();
	QWidget* BuildHotkeysTab();
	QWidget* BuildTouchTab();
	QWidget* BuildAchievementsTab();

	/* Pending values: what the dialog shows, falling back to what is saved. */
	QString Value(const QString& section, const QString& key, const QString& fallback) const;
	void Put(const QString& section, const QString& key, const QString& value);
	void CommitControlsTable();
	void FillControlsTable();
	void FillHotkeysTable();
	void FilterHotkeys(const QString& text);
	void CommitHotkeysTable();
	void UpdateScaleLimit(int g);
	void FillAdapters(int g);

	QTabWidget* m_tabs = nullptr;
#ifdef VDREAM_MOBILE_UI
	void BuildMobileLayout(QVBoxLayout* layout, QDialogButtonBox* buttons);
	std::function<void(int)> m_openSection;
#endif

	QComboBox* m_launchMode				  = nullptr;
	QListWidget* m_romFolders[CONSOLE_COUNT] = {};
	QLineEdit* m_biosPath[CONSOLE_COUNT]  = {};
	QCheckBox* m_useBios[CONSOLE_COUNT]	  = {};
	QCheckBox* m_recursive				  = nullptr;

	/* One set of Graphics / Audio / Emulation widgets per console group:
	 * [0] V.Smile + V.Smile Baby, [1] V.Flash. */
	struct Group
	{
		QComboBox *backend = nullptr, *filter = nullptr, *aspect = nullptr, *aspectPortrait = nullptr, *device = nullptr, *cpuMode = nullptr,
				  *interpolation = nullptr, *smoothing = nullptr, *textureFilter = nullptr, *scale = nullptr,
				  *rasterizer = nullptr, *gpuAdapter = nullptr, *dspMode = nullptr, *audioBackend = nullptr;
		QSpinBox *speed = nullptr, *fast = nullptr, *slow = nullptr, *frameSkip = nullptr, *threads = nullptr,
				 *discSpeed = nullptr;
		int wantedScale = 1; /* what the user picked, kept while the software renderer limits the list to x1 */
		QLabel *scaleNote = nullptr, *volumeLabel = nullptr;
		QCheckBox *stretchVideo = nullptr, *fullscreen = nullptr, *integer = nullptr, *vsync = nullptr,
				  *showFps = nullptr, *muted = nullptr, *pauseOnFocus = nullptr,
				  *skipIntro = nullptr, *preloadDisc = nullptr;
		QSlider* volume = nullptr;
	};
	Group m_group[2];
	QString m_savedAdapter[2];
	QWidget* BuildGraphicsGroup(int g);
	QWidget* BuildAudioGroup(int g);
	QWidget* BuildEmulationGroup(int g);
	QString GroupValue(const char* base, int g, const QString& key, const QString& fallback) const;
	void PutGroup(const char* base, int g, const QString& key, const QString& value);
	void RefreshAudioDevices(int g);

	QComboBox* m_region		  = nullptr;
	QCheckBox* m_checkUpdates = nullptr;
	QComboBox* m_touchVisibility = nullptr;
	QSlider* m_touchOpacity		 = nullptr;
	QComboBox* m_touchDirection	 = nullptr;
	bool m_resetTouchLayouts	 = false;
#ifdef VDREAM_MOBILE_UI
	QCheckBox* m_deadZoneOn		 = nullptr;
	QSlider* m_deadZoneSide[4]	 = {}; /* left, top, right, bottom */
	std::function<bool()> m_goBack;
#endif
	QComboBox* m_theme			 = nullptr;
	QComboBox* m_language = nullptr;
	QComboBox *m_orientation = nullptr, *m_portraitFlip = nullptr, *m_landscapeFlip = nullptr;
	QCheckBox* m_showBin		 = nullptr;
	QCheckBox* m_showAll			  = nullptr;
	QCheckBox* m_autoDetect		 = nullptr;
	QCheckBox* m_autoFallback	 = nullptr;
	QSpinBox* m_rewind[CONSOLE_COUNT] = {};

public:
	/* Opens on the tab that holds the BIOS paths (used by the "BIOS missing" prompt). */
	void ShowBiosSettings();

private:
	QListWidget* m_controlsSidebar	= nullptr;
	ControllerView* m_controllerView = nullptr;
	QPushButton *m_deviceKeyboard = nullptr, *m_devicePad = nullptr;
	Console m_shownConsole		  = CONSOLE_VSMILE;

	/* The hotkeys page: one card per action, grouped. */
	struct HotkeyRow
	{
		int index = 0;
		int group = 0;
		QFrame* frame = nullptr;
		QPushButton *key = nullptr, *pad = nullptr;
		QString label, keyText, padText;
	};
	QVector<HotkeyRow> m_hotkeyRows;
	QVector<QLabel*> m_hotkeyTitles;
	QWidget* m_hotkeyHost		   = nullptr;
	QVBoxLayout* m_hotkeyLayout	   = nullptr;

	int m_achievementsTab = -1;

	QHash<QString, QString> m_pending; /* "Section/Key" -> value, for vdcore.ini */
};

#endif
