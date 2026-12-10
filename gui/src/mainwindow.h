// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_MAINWINDOW_H
#define VDREAM_MAINWINDOW_H

#include <QMainWindow>
#include <QString>
#include "platform/dead_zone.h"

extern "C"
{
#include "core.h"
}

class SystemSelectorBar;
class QStackedWidget;
class LibraryView;
class LogHwInfoPanel;
class DebuggerWindow;
class CoreBridge;
class QLabel;
class QVBoxLayout;
class QShortcut;
class QDragEnterEvent;
class QDropEvent;
struct LaunchOptions;

/*
 * The whole shell: menu bar + platform selector + stacked library views +
 * (while a game runs) the emulation surface. While a game runs the title
 * reads "V.Dream[<platform>]: <file>".
 */
class MainWindow : public QMainWindow
{
	Q_OBJECT

  public:
	explicit MainWindow(QWidget* parent = nullptr);
	~MainWindow() override;

	/* Starts what the command line asked for (see LaunchOptions). */
	void LaunchFromOptions(const LaunchOptions& options);

  private slots:
	void OnLibrarySelectionChanged(Console console);
	void OnGameLaunchRequested(const QString& filePath, Console console);

	void OnOpenSettings();
	void RestartApplication();
	void OnOpenDebugger();
	void OnToggleLogPanel(bool visible);
	void OnLaunchTestRom(Console console);
	void OnOpenFile();
	void OnRunHomebrew();
	void OnCheckIntegrity();
	void OnOpenRomFolder(Console console);
	void OnDiscFileSystem();
	void OnCheckForUpdates(bool silent = false);
	void OnRecursiveToggled(bool recursive);
	void OnGameStarted(Console console, const QString& path);
	void OnGameStopped();
	void OnEmbeddedSurface(QWidget* surface);
	void OnAbout();
	void OnLookChanged();
	void OnGamePropertiesRequested(const QString& path, Console console);
	void OnStatusChanged(const QString& api, const QString& resolution, double fps, const QString& detail,
						 bool paused);

  private:
	bool AskConsole(const QString& path, bool homebrew, Console* out);
	void OpenRomPath(const QString& path);
	/* What the system or another app asked to open: a file path, a file:// or a content:// address. */
	void OpenExternal(const QString& location);
	bool eventFilter(QObject* watched, QEvent* event) override;
	QString m_externalLast;
	qint64 m_externalAt = 0;
	/* The library is what is on screen and nothing is running: the moment a dropped file or Ctrl+O means "Open ROM". */
	bool LibraryIdle() const;
	void BuildMobileBar(QWidget* parent, QVBoxLayout* layout);
#ifdef VDREAM_MOBILE_UI
	void StartAndroid();
	/* The dead zone (see platform/dead_zone.h): the saved one takes effect, or `preview` is only drawn over the
	 * window while the settings are open. */
	void ApplyDeadZone(bool keepPreview = false);
	void PreviewDeadZone(const DeadZone::Values& values);
	QWidget* m_deadBackdrop = nullptr;
	QWidget* m_deadBands	= nullptr;
#endif
	void BuildMenuBar();
	void UpdateEmulationActions();
	void BuildViewMenu();
	void BuildCentralWidget();
	void BuildLogPanel();
	void BuildStatusBar();
	void RescanAll();
	void OnTitlesChanged();
	void closeEvent(QCloseEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void dragEnterEvent(QDragEnterEvent* event) override;
	void dropEvent(QDropEvent* event) override;

	QStackedWidget* m_pages			 = nullptr; /* 0 = library, then the running game */
	SystemSelectorBar* m_selectorBar = nullptr;
	QStackedWidget* m_libraryStack	 = nullptr;
	LibraryView* m_vsmileView		 = nullptr;
	LibraryView* m_babyView			 = nullptr;
	LibraryView* m_vflashView		 = nullptr;
	LibraryView* m_generalView		 = nullptr;

	LogHwInfoPanel* m_logPanel		 = nullptr;
	DebuggerWindow* m_debuggerWindow = nullptr;
	CoreBridge* m_coreBridge		 = nullptr;

	QAction* m_toggleLogPanelAction = nullptr;
	QAction* m_freeCamAction		= nullptr;
	QAction* m_pauseAction			= nullptr;
	QAction* m_resetAction			= nullptr;
	QAction* m_stopAction			= nullptr;
	QShortcut* m_openShortcut		= nullptr;

	QLabel* m_statusState	  = nullptr;
	QLabel* m_statusApi		  = nullptr;
	QLabel* m_statusResolution = nullptr;
	QLabel* m_statusFps		  = nullptr;
	QString m_runningPath;
	bool m_raAnnounced = false;
};

#endif // VDREAM_MAINWINDOW_H
