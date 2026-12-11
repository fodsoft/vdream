// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_EMBEDDED_GAME_WIDGET_H
#define VDREAM_EMBEDDED_GAME_WIDGET_H

#include "input/input_mapper.h"
#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QPoint>
#include <QString>
#include <QTimer>
#include <QVector>
#include <QRect>
#include <QWidget>
#include <functional>

extern "C"
{
#include "core.h"
#include "scaler.h"
#include "settings.h"
}

class QTimer;
struct SDL_AudioStream;
struct cubeb_stream;
class QAudioSink;
class QMediaDevices;
class QIODevice;
class TouchControls;

/*
 * Drives the core from inside the Qt window. The GUI links libvdream
 * directly (not through dlopen) on purpose: the debugger and the settings
 * must look at the very same running core instance that is on screen.
 *
 * It offers what the standalone launcher offers, driven by the same
 * vdcore.ini: remappable controls (keyboard, mouse, gamepad, touch), hotkeys,
 * save states with game verification, rewind, speed control, screenshots, and
 * the output resolution with every filter (FXAA, xBRZ...) through the shared
 * scaler. Esc, or the Android back button, opens the quick menu.
 */
class EmbeddedGameWidget : public QWidget
{
	Q_OBJECT

  public:
	explicit EmbeddedGameWidget(QWidget* parent = nullptr);
	~EmbeddedGameWidget() override;

	/* Returns CORE_OK or why the game could not be opened (ready-to-show text
	 * from Core_StatusText). `homebrew` skips the known-games check. */
	CoreStatus StartGame(Console console, const QString& path, bool homebrew = false);
	/* V.Flash on its boot ROM with an empty drive: the BIOS shows its menu. */
	CoreStatus StartBootBios(const QString& image = QString());
	/* The console actually running (the file may have turned out to be another one). */
	Console ActiveConsole() const
	{
		return (m_console);
	}
	/* Free camera (Tools > Free camera). */
	void SetFreeCam(bool on);
	bool FreeCamOn() const;
	bool IsPaused() const;
	void SetPaused(bool paused);
	void ResetGame();
	/* Re-reads vdcore.ini and applies every option that can change while the
	 * game runs (graphics, sound, speed, input, rewind...). */
	void ApplySettings();
	void StopGame();

	bool IsQuickMenuOpen() const
	{
		return (m_quickMenuOpen);
	}

  signals:
	void StopRequested();
	void SettingsRequested();
	void DebuggerRequested();
	void GamePropertiesRequested(Console console, const QString& path);
	void FreeCamChanged(bool on);
	void ConsoleChanged(Console console);
	/* For the main window's status bar. `detail` is empty unless Show FPS is on. */
	void StatusChanged(const QString& api, const QString& resolution, double fps, const QString& detail, bool paused);

  protected:
	void paintEvent(QPaintEvent* event) override;
	void keyPressEvent(QKeyEvent* event) override;
	void keyReleaseEvent(QKeyEvent* event) override;
	void focusOutEvent(QFocusEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;

  private slots:
	void OnTick();

  private:
	/* One row of the pause menu. `action(+1)` is a click or Enter, `action(-1)` a right
	 * click or the left arrow (only meaningful for rows that cycle through values). */
	struct MenuItem
	{
		QString label;
		QString value; /* shown at the right of the row */
		std::function<void(int)> action;
		bool cycles = false;
		QRect rect;
	};

	CoreStatus Finish(CoreStatus status, Console console);
	void LoadConsoleSettings(Console console, bool atStart);
	static void PreOpenThunk(Console console, void* user);
	void OpenAudioSink();
	void CloseAudio();
	bool OpenSdlAudio();
	bool OpenCubebAudio();
	void CheckAudio();
	void FreeCamPoll(quint64 held);
	void RunFrames(uint32_t frames);
	void PumpAudio(bool play);
	void HandleHotkey(Hotkey key);
	void ApplyRewind();
	void SetQuickMenu(bool open);
	void BuildMenu();
	void SaveSlot();
	void LoadSlot();
	void Screenshot();
	void Message(const QString& text);
	void ChangeResolution(int delta);
	void ReportFault(const QString& fault);
	void StartTouchEditing();
	QString StatePath(int slot) const;
	void DrawGame(class QPainter& painter);
	void DrawQuickMenu(class QPainter& painter);
	void LayoutMenu();
	void ScrollMenu(int offset);
	void ShowFocusedRow();
	void RefreshMenuCover();
	void AddMenuItem(const QString& label, const QString& value, std::function<void(int)> action, bool cycles = false);
	void BuildMainPage();
	bool GrabFrame();
	void FlushPlaytime();
	void EmitStatus(bool force);
	int MenuItemAt(const QPoint& pos) const;
	void MenuActivate(int index, int direction);
	void MenuMove(int delta);
	void DrawOverlay(class QPainter& painter);
	QRect PictureRect() const;

	QTimer* m_timer			 = nullptr;
	QAudioSink* m_audioSink	 = nullptr;
	QIODevice* m_audioDevice = nullptr;
	QByteArray m_pendingAudio;
	QMediaDevices* m_mediaDevices = nullptr;
	QString m_audioDeviceName;	  /* "" = automatic */
	QString m_audioInUseId;		  /* id of the device the sink was opened on */
	QElapsedTimer m_audioCheck;
	bool m_bootBios		 = false;
	bool m_inStartup	 = false; /* the fallback window of the auto-open is running */
	QPoint m_lastMouse;
	bool m_looking		 = false;

	QImage m_native; /* the machine's frame, as last produced */
	QImage m_shown;	 /* what is drawn: m_native or the scaler's output (not owned) */
	bool m_needsScale = true;
	Scaler* m_scaler  = nullptr;

	Console m_console = CONSOLE_NONE;
	QString m_romPath;
	bool m_quickMenuOpen = false;
	bool m_editingTouch	 = false;
	InputMapper m_input;
	QVector<MenuItem> m_menu;
	int m_menuFocus = 0;
	int m_menuScroll	   = 0;
	/* a finger on the menu: a drag scrolls the list, a tap that did not move picks the row it is on */
	QPoint m_menuPress;
	int m_menuPressRow		= -1;
	int m_menuPressScroll	= 0;
	bool m_menuDragging		= false;
	double m_menuVelocity	= 0.0; /* pixels per second, for the glide after a fling */
	QElapsedTimer m_menuMoveClock;
	QTimer* m_menuGlide = nullptr;
	bool m_menuCoverIsIcon = false;
	QRect m_menuHeader, m_menuList, m_menuFooter;
	QPixmap m_menuCover; /* cover art or the console's picture, already scaled */
	QElapsedTimer m_idlePaint;
	bool m_messageShown = false;
	SDL_AudioStream* m_sdlStream = nullptr;
	cubeb_stream* m_cubebStream	 = nullptr;
	AudioBackend m_audioBackend	 = AUDIO_SOFTWARE;

	QElapsedTimer m_clock;
	qint64 m_lastNs		   = 0;
	double m_credit		   = 0.0; /* nanoseconds of emulated time owed */
	double m_framePeriodNs = 16666666.0;
	int m_speed = 100, m_fastSpeed = 300, m_slowSpeed = 50;
	int m_slot			  = 0;
	ScreenFilter m_filter = FILTER_LINEAR;
	int m_resolution	  = 1;
	bool m_integerScale = false, m_showFps = false;
	AspectMode m_aspect		   = ASPECT_4_3;
	AspectMode m_aspectPortrait = ASPECT_4_3;
	ConsoleSettings m_cfg{};
	bool m_pauseOnFocusLoss = false, m_pausedByFocus = false;
	bool m_faultShown					= false;
	bool m_stretchVideo				= false;
	QString m_statesDir, m_shotsDir, m_message;
	qint64 m_messageUntilMs = 0;
	bool m_fastToggle		= false;
	qint64 m_sessionNs		= 0;  /* time the game has really run, pauses left out */
	qint64 m_flushedSecs	= 0;  /* part of it already added to the play time file */
	QElapsedTimer m_statusClock;
	QElapsedTimer m_fpsClock;
	int m_fpsFrames = 0;
	double m_fps	= 0;
	double m_coreMs = 0, m_paintMs = 0; /* smoothed, for the FPS overlay */

	TouchControls* m_touch = nullptr;
};

#endif
