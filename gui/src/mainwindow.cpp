// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "app_paths.h"
#include "mainwindow.h"
#include "launch_options.h"
#include "library/system_selector_bar.h"
#include "library/library_view.h"
#include "tools/log_hwinfo_panel.h"
#include "tools/about_dialog.h"
#include "tools/licenses_dialog.h"
#include "tools/ra_dialog.h"
#include "tools/ra_client.h"
#include "tools/disc_fs_dialog.h"
#include "tools/integrity_check.h"
#include "tools/update_dialog.h"
#include "debugger_window.h"
#include "emulation/core_bridge.h"
#include "settings/game_settings.h"
#include "settings/game_settings_dialog.h"
#include "settings/settings_dialog.h"
#include "settings/settings_manager.h"
#include "settings.h"
#include "theme/theme_manager.h"
#include "platform/file_picker.h"
#include "platform/mobile.h"
#include <QPainter>
#include <QRegion>
#include "platform/android_storage.h"
#include <QSettings>
#include <QPushButton>
#include <QActionGroup>
#include <QApplication>

#include <QCloseEvent>
#include <QFileInfo>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QStackedWidget>
#include <QDockWidget>
#include <QDateTime>
#include <QFileOpenEvent>
#include <QMessageBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QFile>
#include <QDesktopServices>
#include <QDir>
#include <QProgressDialog>
#include <QUrl>
#include <QVBoxLayout>
#include <QCoreApplication>
#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QRadioButton>
#include <QTimer>
#include <QProcess>
#include <QDialog>
#include <QLabel>
#include <QStatusBar>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QMimeData>
#include <QShortcut>
#include <QToolButton>
#include <QSignalBlocker>
#ifdef VDREAM_MOBILE_UI
#	include <QtCore/QOperatingSystemVersion>
#endif

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent)
{
	setWindowTitle(tr("V.Dream"));
#ifndef VDREAM_MOBILE_UI
	resize(1100, 760);
#endif
	setAcceptDrops(true);

	m_coreBridge = new CoreBridge(this);

	BuildMenuBar();
	BuildCentralWidget();
	BuildLogPanel();
	BuildStatusBar();

	m_debuggerWindow = new DebuggerWindow(this);
	m_debuggerWindow->hide();

	connect(m_coreBridge, &CoreBridge::GameStarted, this, &MainWindow::OnGameStarted);
	connect(m_coreBridge, &CoreBridge::GameStopped, this, &MainWindow::OnGameStopped);
	connect(m_coreBridge, &CoreBridge::SettingsRequested, this, &MainWindow::OnOpenSettings);
	connect(m_coreBridge, &CoreBridge::DebuggerRequested, this, &MainWindow::OnOpenDebugger);
	connect(m_coreBridge, &CoreBridge::GamePropertiesRequested, this,
			[this](Console console, const QString& path) { OnGamePropertiesRequested(path, console); });
	connect(m_coreBridge, &CoreBridge::StatusChanged, this, &MainWindow::OnStatusChanged);
	connect(m_coreBridge, &CoreBridge::FreeCamChanged, this,
			[this](bool on)
			{
				QSignalBlocker block(m_freeCamAction);
				m_freeCamAction->setChecked(on);
			});
	connect(m_coreBridge, &CoreBridge::EmbeddedSurfaceReady, this, &MainWindow::OnEmbeddedSurface);
#ifndef VDREAM_MOBILE_UI /* the window of the phone is the screen */
	restoreGeometry(SettingsManager::Instance().WindowGeometry());
#endif
#ifdef VDREAM_HAVE_UPDATER
	if (SettingsManager::Instance().CheckUpdatesOnStartup())
		QTimer::singleShot(3000, this, [this]() { OnCheckForUpdates(true); });
#endif
}

MainWindow::~MainWindow() = default;

void MainWindow::BuildMenuBar()
{
#ifdef VDREAM_MOBILE_UI
	/* the three dots of Android's title bar would list these menus, a level at a time: the top bar replaces them */
	menuBar()->setNativeMenuBar(false);
#endif
	/* Ctrl+O is "Open ROM..." while the library is what is on screen; during a game it is left to the game */
	m_openShortcut = new QShortcut(QKeySequence(QKeySequence::Open), this);
	connect(m_openShortcut, &QShortcut::activated, this, &MainWindow::OnOpenFile);

	QMenu* systemMenu = menuBar()->addMenu(tr("&System"));
	systemMenu->addAction(tr("Open ROM...") + QStringLiteral("\t") + QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText), this, &MainWindow::OnOpenFile);
	systemMenu->addAction(tr("Run homebrew..."), this, &MainWindow::OnRunHomebrew);
	systemMenu->addAction(tr("Boot V.Flash (V.Smile Pro) BIOS"), this, [this]() { m_coreBridge->LaunchBootBios(this); });
	systemMenu->addAction(tr("Rescan ROMs"), this, &MainWindow::RescanAll);
#ifndef VDREAM_MOBILE_UI /* a phone has no file manager window to open, no installed files to check, no Exit */
	systemMenu->addSeparator();
	systemMenu->addAction(tr("Open emulator folder"), this,
						  []() { QDesktopServices::openUrl(QUrl::fromLocalFile(AppPaths::DataDir())); });
	QMenu* romFoldersMenu = systemMenu->addMenu(tr("Open ROM folders"));
	romFoldersMenu->addAction(tr("V.Smile"), this, [this]() { OnOpenRomFolder(CONSOLE_VSMILE); });
	romFoldersMenu->addAction(tr("V.Smile Baby"), this, [this]() { OnOpenRomFolder(CONSOLE_VSMILEBABY); });
	romFoldersMenu->addAction(tr("V.Flash"), this, [this]() { OnOpenRomFolder(CONSOLE_VFLASH); });
	systemMenu->addAction(tr("Check integrity..."), this, &MainWindow::OnCheckIntegrity);
	systemMenu->addSeparator();
	systemMenu->addAction(tr("Exit"), this, &QWidget::close);
#endif

	QMenu* emulationMenu = menuBar()->addMenu(tr("&Emulation"));
	m_pauseAction		 = emulationMenu->addAction(tr("&Pause"), this,
													[this]() { m_coreBridge->SetPaused(!m_coreBridge->IsPaused()); });
	m_resetAction		 = emulationMenu->addAction(tr("&Reset"), this, [this]() { m_coreBridge->ResetGame(); });
	m_stopAction		 = emulationMenu->addAction(tr("&Stop"), this, [this]() { m_coreBridge->Stop(); });
	UpdateEmulationActions();

	QMenu* toolsMenu   = menuBar()->addMenu(tr("&Tools"));
#ifndef VDREAM_MOBILE_UI /* the test ROMs and the debugger are desktop tools */
	QMenu* testRomMenu = toolsMenu->addMenu(tr("Test ROMs"));
	testRomMenu->addAction(tr("V.Smile Test ROM"), this, [this]() { OnLaunchTestRom(CONSOLE_VSMILE); });
	testRomMenu->addAction(tr("V.Smile Baby Test ROM"), this, [this]() { OnLaunchTestRom(CONSOLE_VSMILEBABY); });
	testRomMenu->addAction(tr("V.Flash Test ROM"), this, [this]() { OnLaunchTestRom(CONSOLE_VFLASH); });
	toolsMenu->addAction(tr("Debugger..."), this, &MainWindow::OnOpenDebugger);
#endif
	m_freeCamAction = toolsMenu->addAction(tr("Free camera"));
	m_freeCamAction->setCheckable(true);
	m_freeCamAction->setEnabled(false);
	m_freeCamAction->setToolTip(tr("V.Flash: a free 3D camera. V.Smile and V.Smile Baby: free X/Y movement. Hotkeys in "
								   "Settings > Hotkeys."));
	connect(m_freeCamAction, &QAction::toggled, this, [this](bool on) { m_coreBridge->SetFreeCam(on); });
	toolsMenu->addAction(tr("Disc File System..."), this, &MainWindow::OnDiscFileSystem);

	BuildViewMenu();

	menuBar()->addAction(tr("&Settings"), this, &MainWindow::OnOpenSettings);

	QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
	helpMenu->addAction(tr("RetroAchievements..."), this,
						[this]()
						{
							RaDialog dialog(this);
							Dialogs::Exec(&dialog);
						});
	helpMenu->addSeparator();
	QMenu* licensesMenu = helpMenu->addMenu(tr("Licenses"));
	licensesMenu->addAction(tr("V.Dream License"), this,
							[this]()
							{
								LicensesDialog dialog(LicensesDialog::VDream, this);
								Dialogs::Exec(&dialog);
							});
	licensesMenu->addAction(tr("Open-source licenses"), this,
							[this]()
							{
								LicensesDialog dialog(LicensesDialog::OpenSource, this);
								Dialogs::Exec(&dialog);
							});
	helpMenu->addSeparator();
	helpMenu->addAction(tr("About V.Dream..."), this, &MainWindow::OnAbout);
	helpMenu->addAction(tr("About Qt..."), this, []() { QApplication::aboutQt(); });

	RaClient::Instance().Start();
	connect(&RaClient::Instance(), &RaClient::EventRaised, this,
			[this](const AchievementEvent& event)
			{
				if (!SettingsManager::Instance().AchievementNotices())
					return;
				if (event.kind == ACHIEVEMENT_EVENT_UNLOCK)
					statusBar()->showMessage(tr("Achievement unlocked: %1 (%2 points)").arg(QString::fromUtf8(event.title)).arg(event.points), 10000);
				else if (event.kind == ACHIEVEMENT_EVENT_SERVER_ERROR)
					statusBar()->showMessage(tr("RetroAchievements: %1").arg(QString::fromUtf8(event.description)), 8000);
			});
	connect(&RaClient::Instance(), &RaClient::GameChanged, this,
			[this]()
			{
				const RaGame& game = RaClient::Instance().Game();

				if (!SettingsManager::Instance().AchievementNotices() || !m_coreBridge->IsRunning())
					return;
				if (game.state == RaGameState::Loaded && !m_raAnnounced)
				{
					m_raAnnounced = true;
					statusBar()->showMessage(game.total ? tr("RetroAchievements: %1 - %2 of %3 achievements").arg(game.title).arg(game.unlocked).arg(game.total)
														: tr("RetroAchievements: %1 has no achievements yet").arg(game.title),
											 10000);
				}
				else if (game.state == RaGameState::Looking)
					m_raAnnounced = false;
			});
	helpMenu->addAction(tr("GitHub repository"), this,
						[]() { QDesktopServices::openUrl(QUrl("https://github.com/fodsoft/vdream")); });
	helpMenu->addAction(tr("Compatibility"), this,
						[]() { QDesktopServices::openUrl(QUrl("https://fodsoft.com/vdream/compatibility")); });
#ifdef VDREAM_HAVE_UPDATER
	toolsMenu->addSeparator();
	toolsMenu->addAction(tr("Check for Updates..."), this, [this]() { OnCheckForUpdates(false); });
#endif

	// Android builds hide the whole Tools > Log panel entry: a dockable
	// bottom log/hardware-info strip makes sense on a desktop window, not
	// on a phone screen, and querying some of that hardware/OS detail is
	// desktop-oriented to begin with (see LogHwInfoPanel).
#ifdef VDREAM_MOBILE_UI
	m_toggleLogPanelAction->setVisible(false);
	menuBar()->hide();
	StartAndroid();
#endif
	qApp->installEventFilter(this);
}

#ifdef VDREAM_MOBILE_UI
/* The first run explains why V.Dream wants to see the files (once), and coming back from that screen rescans. */
void MainWindow::StartAndroid()
{
	connect(qApp, &QGuiApplication::applicationStateChanged, this,
			[this](Qt::ApplicationState state)
			{
				static bool had = AndroidStorage::HasAllFilesAccess();

				if (state != Qt::ApplicationActive)
					return;
				const bool has = AndroidStorage::HasAllFilesAccess();

				if (has && !had)
					RescanAll();
				had = has;

				/* a file handed over while the app was running (the intent is looked at when it is in front again) */
				OpenExternal(AndroidStorage::TakeIntentFile());
			});
	QTimer::singleShot(700, this,
					   [this]()
					   {
						   QSettings store;

						   Mobile::SystemBars();
						   OpenExternal(AndroidStorage::TakeIntentFile());
						   if (AndroidStorage::HasAllFilesAccess() || store.value("AskedForFiles", false).toBool())
							   return;
						   store.setValue("AskedForFiles", true);

						   QMessageBox box(QMessageBox::Question, tr("Your games"),
										   tr("To find the games on your phone, your SD card or a USB drive, V.Dream needs access "
											  "to your files. It only reads the folders you choose and keeps its own saves."),
										   QMessageBox::NoButton, this);
						   QPushButton* allow = box.addButton(tr("Allow access"), QMessageBox::AcceptRole);

						   box.addButton(tr("Not now"), QMessageBox::RejectRole);
						   Dialogs::Exec(&box);
						   if (box.clickedButton() == allow)
							   AndroidStorage::RequestAllFilesAccess();
					   });
}
#endif

/* The choices are the same ones the library toolbar and Settings offer; each
 * writes the setting and every library tab follows. */
void MainWindow::BuildViewMenu()
{
	SettingsManager& settings = SettingsManager::Instance();
	QMenu* viewMenu			  = menuBar()->addMenu(tr("&View"));

	m_toggleLogPanelAction = viewMenu->addAction(tr("Log && System Info Panel"));
	m_toggleLogPanelAction->setCheckable(true);
	connect(m_toggleLogPanelAction, &QAction::toggled, this, &MainWindow::OnToggleLogPanel);
	viewMenu->addSeparator();

	QMenu* themeMenu		 = viewMenu->addMenu(tr("Theme"));
	QActionGroup* themeGroup = new QActionGroup(themeMenu);
	const struct
	{
		const char* label;
		const char* mode;
	} themes[] = {{QT_TR_NOOP("System"), "system"}, {QT_TR_NOOP("Light"), "light"}, {QT_TR_NOOP("Dark"), "dark"}};

	for (const auto& theme : themes)
	{
		QAction* action	   = themeMenu->addAction(tr(theme.label));
		const QString mode = QString::fromLatin1(theme.mode);

		action->setCheckable(true);
		action->setChecked(settings.ThemeMode() == mode);
		themeGroup->addAction(action);
		connect(action, &QAction::triggered, this,
				[mode]()
				{
					SettingsManager::Instance().SetThemeMode(mode);
					ThemeManager::SetMode(mode);
				});
	}

	QMenu* coversMenu		= viewMenu->addMenu(tr("Library"));
	QActionGroup* modeGroup = new QActionGroup(coversMenu);
	const struct
	{
		const char* label;
		const char* mode;
	} modes[] = {{QT_TR_NOOP("List"), "list"}, {QT_TR_NOOP("Covers"), "covers"}};

	for (const auto& entry : modes)
	{
		QAction* action	   = coversMenu->addAction(tr(entry.label));
		const QString mode = QString::fromLatin1(entry.mode);

		action->setCheckable(true);
		action->setChecked(settings.LibraryViewMode() == mode);
		modeGroup->addAction(action);
		connect(action, &QAction::triggered, this,
				[this, mode]()
				{
					SettingsManager::Instance().SetLibraryViewMode(mode);
					OnLookChanged();
				});
	}
	coversMenu->addSeparator();

	QActionGroup* shapeGroup = new QActionGroup(coversMenu);
	const struct
	{
		const char* label;
		const char* shape;
	} shapes[] = {{QT_TR_NOOP("Vertical covers"), "vertical"}, {QT_TR_NOOP("Square covers"), "square"}};

	for (const auto& entry : shapes)
	{
		QAction* action		= coversMenu->addAction(tr(entry.label));
		const QString shape = QString::fromLatin1(entry.shape);

		action->setCheckable(true);
		action->setChecked(settings.CoverShape() == shape);
		shapeGroup->addAction(action);
		connect(action, &QAction::triggered, this,
				[this, shape]()
				{
					SettingsManager::Instance().SetCoverShape(shape);
					OnLookChanged();
				});
	}
	coversMenu->addSeparator();

	const struct
	{
		const char* label;
		int size;
	} sizes[] = {
		{QT_TR_NOOP("Small covers"), 120}, {QT_TR_NOOP("Medium covers"), 200}, {QT_TR_NOOP("Large covers"), 300}};

	for (const auto& entry : sizes)
	{
		const int size = entry.size;

		coversMenu->addAction(tr(entry.label), this,
							  [this, size]()
							  {
								  SettingsManager::Instance().SetCoverSize(size);
								  OnLookChanged();
							  });
	}
}

void MainWindow::BuildCentralWidget()
{
	m_selectorBar = new SystemSelectorBar(this);
	connect(m_selectorBar, &SystemSelectorBar::SelectionChanged, this, &MainWindow::OnLibrarySelectionChanged);

	m_libraryStack = new QStackedWidget(this);
	m_generalView  = new LibraryView(CONSOLE_NONE, this);
	m_vsmileView   = new LibraryView(CONSOLE_VSMILE, this);
	m_babyView	   = new LibraryView(CONSOLE_VSMILEBABY, this);
	m_vflashView   = new LibraryView(CONSOLE_VFLASH, this);

	for (LibraryView* view : {m_generalView, m_vsmileView, m_babyView, m_vflashView})
	{
		connect(view, &LibraryView::GameLaunchRequested, this, &MainWindow::OnGameLaunchRequested);
		connect(view, &LibraryView::GamePropertiesRequested, this, &MainWindow::OnGamePropertiesRequested);
		connect(view, &LibraryView::RecursiveToggled, this, &MainWindow::OnRecursiveToggled);
		connect(view, &LibraryView::RomFolderChanged, this, &MainWindow::RescanAll);
		connect(view, &LibraryView::LookChanged, this, &MainWindow::OnLookChanged);
		connect(view, &LibraryView::TitlesChanged, this, &MainWindow::OnTitlesChanged);
		m_libraryStack->addWidget(view);
	}
	m_libraryStack->setCurrentWidget(m_generalView);

	QWidget* central	= new QWidget(this);
	QVBoxLayout* layout = new QVBoxLayout(central);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
#ifdef VDREAM_MOBILE_UI
	/* app bar on top, the library, the navigation between the consoles at the bottom */
	BuildMobileBar(central, layout);
	layout->addWidget(m_libraryStack, 1);
	layout->addWidget(m_selectorBar);
#else
	layout->addWidget(m_selectorBar);
	layout->addWidget(m_libraryStack, 1);
#endif

	/* The library and the running game take turns in the same space. */
	m_pages = new QStackedWidget(this);
	m_pages->addWidget(central);
	setCentralWidget(m_pages);
}

#ifdef VDREAM_MOBILE_UI
/* The app bar of the phone: the name, "add games", Settings and the overflow menu. It replaces the menu bar,
 * whose menus nested three levels deep. */
void MainWindow::BuildMobileBar(QWidget* parent, QVBoxLayout* layout)
{
	QWidget* bar = new QWidget(parent);

	bar->setObjectName("MobileTopBar");
	bar->setAttribute(Qt::WA_StyledBackground, true);

	QLabel* title = new QLabel(tr("V.Dream"), bar);

	title->setObjectName("MobileTitle");

	auto makeButton = [bar](Mobile::Glyph glyph, const QString& tip)
	{
		QToolButton* button = new QToolButton(bar);

		button->setIcon(Mobile::HeaderIcon(glyph, 26));
		button->setIconSize(QSize(26, 26));
		button->setToolTip(tip);
		button->setAccessibleName(tip);
		button->setMinimumSize(48, 48);
		return (button);
	};
	QToolButton* addButton		= makeButton(Mobile::Glyph::Add, tr("Add games"));
	QToolButton* settingsButton = makeButton(Mobile::Glyph::Settings, tr("Settings"));
	QToolButton* moreButton		= makeButton(Mobile::Glyph::More, tr("More"));

	QHBoxLayout* row = new QHBoxLayout(bar);
	row->setContentsMargins(16, 4, 6, 4);
	row->setSpacing(0);
	row->addWidget(title, 1);
	row->addWidget(addButton);
	row->addWidget(settingsButton);
	row->addWidget(moreButton);
	layout->addWidget(bar);

	connect(settingsButton, &QToolButton::clicked, this, &MainWindow::OnOpenSettings);
	connect(addButton, &QToolButton::clicked, this,
			[this]()
			{
				auto folder = [this](const QString& text, Console console, LibraryView* view)
				{
					return (Mobile::SheetItem{Mobile::Icon(Mobile::Glyph::Folder, 24), text,
											  [console, view]() { view->AddFolderFor(console); }});
				};

				Mobile::Sheet(this, tr("Add games"),
							  {folder(tr("V.Smile games folder"), CONSOLE_VSMILE, m_vsmileView),
							   folder(tr("V.Smile Baby games folder"), CONSOLE_VSMILEBABY, m_babyView),
							   folder(tr("V.Flash games folder"), CONSOLE_VFLASH, m_vflashView),
							   {Mobile::Icon(Mobile::Glyph::File, 24), tr("Open a game file"), [this]() { OnOpenFile(); }, true,
								true}});
			});
	connect(moreButton, &QToolButton::clicked, this,
			[this]()
			{
				const bool covers = SettingsManager::Instance().LibraryViewMode() == "covers";

				Mobile::Sheet(
					this, tr("More"),
					{{Mobile::Icon(Mobile::Glyph::Refresh, 24), tr("Rescan games"), [this]() { RescanAll(); }},
					 {Mobile::Icon(covers ? Mobile::Glyph::List : Mobile::Glyph::Grid, 24),
					  covers ? tr("Show as a list") : tr("Show covers"),
					  [this, covers]()
					  {
						  SettingsManager::Instance().SetLibraryViewMode(covers ? "list" : "covers");
						  OnLookChanged();
					  }},
					 {QIcon(), tr("Run homebrew"), [this]() { OnRunHomebrew(); }, true, true},
					 {QIcon(), tr("Boot V.Flash (V.Smile Pro) BIOS"), [this]() { m_coreBridge->LaunchBootBios(this); }},
					 {QIcon(), tr("Disc File System"), [this]() { OnDiscFileSystem(); }},
					 {QIcon(), tr("Debugger"), [this]() { OnOpenDebugger(); }},
					 {QIcon(), tr("RetroAchievements"),
					  [this]()
					  {
						  RaDialog dialog(this);
						  Dialogs::Exec(&dialog);
					  }},
					 {QIcon(), tr("Open-source licenses"),
					  [this]()
					  {
						  LicensesDialog dialog(LicensesDialog::OpenSource, this);
						  Dialogs::Exec(&dialog);
					  },
					  true, true},
					 {QIcon(), tr("Compatibility"),
					  []() { QDesktopServices::openUrl(QUrl("https://fodsoft.com/vdream/compatibility")); }},
					 {QIcon(), tr("About V.Dream"), [this]() { OnAbout(); }}});
			});
}
#endif

/* Shown while a game runs in this window: graphics API, picture size with its multiplier, and the FPS. */
void MainWindow::BuildStatusBar()
{
	QStatusBar* bar = statusBar();

	m_statusState	   = new QLabel(bar);
	m_statusApi		   = new QLabel(bar);
	m_statusResolution = new QLabel(bar);
	m_statusFps		   = new QLabel(bar);
	m_statusApi->setMinimumWidth(110);
	m_statusResolution->setMinimumWidth(130);
	m_statusFps->setMinimumWidth(80);
	m_statusApi->setAlignment(Qt::AlignCenter);
	m_statusResolution->setAlignment(Qt::AlignCenter);
	m_statusFps->setAlignment(Qt::AlignCenter);
	m_statusApi->setToolTip(tr("Graphics API"));
	m_statusResolution->setToolTip(tr("Game resolution (internal resolution multiplier)"));
	m_statusFps->setToolTip(tr("Frames per second"));
	bar->addWidget(m_statusState, 1);
	bar->addPermanentWidget(m_statusApi);
	bar->addPermanentWidget(m_statusResolution);
	bar->addPermanentWidget(m_statusFps);
	bar->hide();
}

void MainWindow::OnStatusChanged(const QString& api, const QString& resolution, double fps, const QString& detail,
								 bool paused)
{
	m_statusState->setText(paused ? tr("Paused") : detail);
	m_pauseAction->setText(paused ? tr("&Resume") : tr("&Pause"));
	m_statusApi->setText(api);
	m_statusResolution->setText(resolution);
	m_statusFps->setText(paused ? tr("-- FPS") : tr("%1 FPS").arg(fps, 0, 'f', 1));
}

void MainWindow::UpdateEmulationActions()
{
	const bool embedded = m_coreBridge->IsEmbeddedGame();

	if (m_openShortcut)
		m_openShortcut->setEnabled(!embedded && !m_coreBridge->IsRunning());
	m_pauseAction->setEnabled(embedded);
	m_resetAction->setEnabled(embedded);
	/* the game starts before its window is shown, so "running" alone is still false at this point */
	m_stopAction->setEnabled(m_coreBridge->IsRunning() || embedded);
	m_pauseAction->setText(m_coreBridge->IsPaused() ? tr("&Resume") : tr("&Pause"));
}

void MainWindow::OnGamePropertiesRequested(const QString& path, Console console)
{
	GameSettingsDialog dialog(path, console == CONSOLE_NONE ? CONSOLE_VSMILE : console, this);
	const bool running = m_coreBridge->IsRunning() && path == m_runningPath;

	connect(&dialog, &GameSettingsDialog::Saved, this,
			[this, running, path]()
			{
				if (!running)
					return;
				GameSettings::Activate(path);
				m_coreBridge->ApplySettings();
			});
	Dialogs::Exec(&dialog);
}

void MainWindow::BuildLogPanel()
{
	QDockWidget* dock = new QDockWidget(tr("Log && System Info"), this);
	dock->setObjectName("LogDock");
	m_logPanel = new LogHwInfoPanel(dock);
	dock->setWidget(m_logPanel);
	dock->setAllowedAreas(Qt::BottomDockWidgetArea);
	addDockWidget(Qt::BottomDockWidgetArea, dock);
	dock->setVisible(SettingsManager::Instance().LogPanelVisible());
	connect(dock, &QDockWidget::visibilityChanged, m_toggleLogPanelAction, &QAction::setChecked);
}

void MainWindow::OnLibrarySelectionChanged(Console console)
{
	switch (console)
	{
		case CONSOLE_VSMILE:
			m_libraryStack->setCurrentWidget(m_vsmileView);
			break;
		case CONSOLE_VSMILEBABY:
			m_libraryStack->setCurrentWidget(m_babyView);
			break;
		case CONSOLE_VFLASH:
			m_libraryStack->setCurrentWidget(m_vflashView);
			break;
		default:
			m_libraryStack->setCurrentWidget(m_generalView);
			break;
	}
}

void MainWindow::OnGameLaunchRequested(const QString& filePath, Console console)
{
	/* a game of a folder that Android only lists (content://) is copied to the program's folder first */
	const QString path = AndroidStorage::IsContent(filePath) ? FilePicker::Resolve(this, filePath) : filePath;

	if (path.isEmpty())
		return;
	m_coreBridge->LaunchGame(console, path, this);
}

void MainWindow::LaunchFromOptions(const LaunchOptions& options)
{
	if (options.bootBios)
		m_coreBridge->LaunchBootBios(this);
	else if (!options.romPath.isEmpty())
		m_coreBridge->LaunchGameEmbedded(options.console, QFileInfo(options.romPath).absoluteFilePath(), this,
										 options.homebrew);
}

void MainWindow::OnOpenSettings()
{
	SettingsDialog dialog(this);
	const QString language = SettingsManager::Instance().Language();

#ifdef VDREAM_MOBILE_UI
	connect(&dialog, &SettingsDialog::DeadZoneChanged, this, &MainWindow::PreviewDeadZone);
#endif
	/* OK and Apply both: a game that is running picks the changes up now */
	connect(&dialog, &SettingsDialog::SettingsApplied, this, [this]() { m_coreBridge->ApplySettings(); });
	if (Dialogs::Exec(&dialog) == QDialog::Accepted)
		RescanAll();
#ifdef VDREAM_MOBILE_UI
	ApplyDeadZone(); /* what was saved, which drops a preview that was cancelled */
#endif
	/* Apply may have saved a new language even if the dialog was then cancelled, so it is compared here */
	if (SettingsManager::Instance().Language() != language)
		RestartApplication();
}

/* The translators are installed once at start-up, so a new language needs a new process. The settings are
 * already on disk; the closing of this window stops the core and saves the window geometry as usual. */
void MainWindow::RestartApplication()
{
#ifdef VDREAM_MOBILE_UI
	return;
#else
	/* inside an AppImage the running file is in a temporary mount that disappears with this process */
	const QString appImage = qEnvironmentVariable("APPIMAGE");
	const QString program  = appImage.isEmpty() ? QCoreApplication::applicationFilePath() : appImage;

	if (QProcess::startDetached(program, QCoreApplication::arguments().mid(1)))
		QTimer::singleShot(0, this, &QWidget::close);
	else
		Dialogs::Information(this, tr("Language"),
								 tr("The language will change the next time V.Dream starts."));
#endif
}

void MainWindow::OnOpenDebugger()
{
	/* on the phone the debugger is a page of this window, with a back arrow, like the settings */
	Dialogs::ShowPage(this, m_debuggerWindow, tr("Debugger"));
}

void MainWindow::OnToggleLogPanel(bool visible)
{
	SettingsManager::Instance().SetLogPanelVisible(visible);
	if (QDockWidget* dock = findChild<QDockWidget*>("LogDock"))
	{
		dock->setVisible(visible);
	}
}

void MainWindow::OnLaunchTestRom(Console console)
{
	/* Generated by any build with tests enabled: `make testvsmile` and `make testvflash` run them. */
	const bool flash   = console == CONSOLE_VFLASH;
	const QString name = flash ? "/tests/roms/vflash_testrom.bin" : "/tests/roms/vsmile_testrom.bin";
	const QString path = QCoreApplication::applicationDirPath() + name;

	if (!QFile::exists(path))
	{
		const QString tool = flash ? "make testvflash" : "make testvsmile";

		Dialogs::Warning(this, tr("Test ROM Missing"),
							 tr("Expected the test ROM at:\n%1\n\nBuild it with '%2'.").arg(path, tool));
		return;
	}
	if (flash)
		m_coreBridge->LaunchBootBios(this, path);
	else
		m_coreBridge->LaunchGame(console, path, this, true);
}

/* Always asks which console the file is for: .bin belongs to two families, and a
 * tab being selected says what the person is browsing, not what this file is. */
bool MainWindow::AskConsole(const QString& path, bool homebrew, Console* out)
{
	/* With console prediction on, the core works out what the file is (and retries it
	 * on the other consoles if it gets stuck); the tab being browsed is only a hint. */
	if (ConsoleSettings_AutoDetect())
	{
		*out = m_selectorBar->CurrentSelection();
		return true;
	}
	QDialog dialog(this);
	QRadioButton* smile = new QRadioButton(tr("V.Smile"), &dialog);
	QRadioButton* baby	= new QRadioButton(tr("V.Smile Baby"), &dialog);
	QRadioButton* flash = new QRadioButton(tr("V.Flash (V.Smile Pro)"), &dialog);
	const QString lower = path.toLower();
	const Console tab	= m_selectorBar->CurrentSelection();

	dialog.setWindowTitle(homebrew ? tr("Run Homebrew") : tr("Which console?"));

	/* A disc image can only be V.Flash; for a .bin the tab being browsed is the best guess. */
	const bool disc = lower.endsWith(".iso") || lower.endsWith(".cue") || lower.endsWith(".chd") || lower.endsWith(".img");

	if (disc || (tab == CONSOLE_VFLASH))
		flash->setChecked(true);
	else if (tab == CONSOLE_VSMILEBABY)
		baby->setChecked(true);
	else
		smile->setChecked(true);

	QVBoxLayout* layout = new QVBoxLayout(&dialog);
	layout->addWidget(new QLabel(tr("Run <b>%1</b> as:").arg(QFileInfo(path).fileName().toHtmlEscaped()), &dialog));
	layout->addWidget(smile);
	layout->addWidget(baby);
	layout->addWidget(flash);
	if (homebrew)
		layout->addWidget(new QLabel(tr("The known-games check is skipped."), &dialog));

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);

	if (Dialogs::Exec(&dialog) != QDialog::Accepted)
		return false;
	*out = flash->isChecked() ? CONSOLE_VFLASH : baby->isChecked() ? CONSOLE_VSMILEBABY : CONSOLE_VSMILE;
	return true;
}

static QString GameFilter()
{
	return QObject::tr("Games and archives (*.bin *.rom *.vsm *.cue *.iso *.img *.chd *.zip *.7z *.rar *.tar *.gz "
					   "*.bz2 *.xz *.zst);;All files (*)");
}

void MainWindow::OnOpenFile()
{
	OpenRomPath(FilePicker::File(this, tr("Open ROM"), QString(), GameFilter()));
}

void MainWindow::OpenExternal(const QString& location)
{
	if (location.isEmpty())
		return;

	/* the system may announce the same file twice (the intent and the open event) */
	const qint64 now = QDateTime::currentMSecsSinceEpoch();

	if (location == m_externalLast && now - m_externalAt < 3000)
		return;
	m_externalLast = location;
	m_externalAt   = now;

	if (!LibraryIdle())
	{
		Dialogs::Information(this, tr("Open ROM"), tr("Stop the game that is running first, then open the file again."));
		return;
	}
	OpenRomPath(FilePicker::Resolve(this, location));
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::FileOpen)
	{
		const QUrl url = static_cast<QFileOpenEvent*>(event)->url();
		const QString location = url.isLocalFile() ? url.toLocalFile() : url.toString();

		/* after the event is over: the dialogs that follow must not run inside it */
		QTimer::singleShot(0, this, [this, location]() { OpenExternal(location); });
		return (true);
	}
	return (QMainWindow::eventFilter(watched, event));
}

void MainWindow::OpenRomPath(const QString& path)
{
	Console console;

	if (path.isEmpty() || !AskConsole(path, false, &console))
		return;
	m_coreBridge->LaunchGame(console, path, this, false, true);
}

bool MainWindow::LibraryIdle() const
{
	return (m_pages->currentIndex() == 0 && !m_coreBridge->IsRunning() && !m_coreBridge->IsEmbeddedGame() &&
			!QApplication::activeModalWidget());
}

#ifdef VDREAM_MOBILE_UI
namespace
{
/* The black bands along the edges of the window. Behind everything they are the dead zone itself; over everything
 * (with a dashed line on the inner edge) they show the zone being set, before it is saved. */
class DeadZoneBands : public QWidget
{
  public:
	DeadZoneBands(QWidget* parent, bool outline) : QWidget(parent), m_outline(outline)
	{
		setAttribute(Qt::WA_TransparentForMouseEvents, true);
		hide();
	}

	void Show(const QMargins& margins)
	{
		m_margins = margins;
		setGeometry(parentWidget()->rect());
		show();
		if (m_outline)
			raise();
		else
			lower();
		update();
	}

  protected:
	void paintEvent(QPaintEvent*) override
	{
		QPainter painter(this);
		const QRect inner = rect().marginsRemoved(m_margins);
		QRegion bands(rect());

		bands -= inner;
		painter.setClipRegion(bands);
		painter.fillRect(rect(), Qt::black);
		if (!m_outline)
			return;
		painter.setClipping(false);
		painter.setPen(QPen(Mobile::Palette().accent, 2, Qt::DashLine));
		painter.setBrush(Qt::NoBrush);
		painter.drawRect(inner.adjusted(1, 1, -1, -1));
	}

  private:
	QMargins m_margins;
	bool m_outline;
};
} // namespace

void MainWindow::ApplyDeadZone(bool keepPreview)
{
	if (!m_deadBackdrop)
	{
		/* the black behind the window: nothing else paints in the bands once the content has been pulled in */
		m_deadBackdrop = new DeadZoneBands(this, false);
		m_deadBands	   = new DeadZoneBands(this, true);
	}

	const DeadZone::Values values = DeadZone::Load();
	const QMargins margins		  = DeadZone::Margins(values, size());

	if (contentsMargins() != margins)
		setContentsMargins(margins);
	if (values.enabled)
		static_cast<DeadZoneBands*>(m_deadBackdrop)->Show(margins);
	else
		m_deadBackdrop->hide();
	if (!keepPreview)
		m_deadBands->hide();
}

void MainWindow::PreviewDeadZone(const DeadZone::Values& values)
{
	if (!m_deadBands)
		ApplyDeadZone();
	if (!values.enabled)
	{
		m_deadBands->hide();
		return;
	}
	static_cast<DeadZoneBands*>(m_deadBands)->Show(DeadZone::Margins(values, size()));
}
#endif

/* A game file dropped on the library opens like "Open ROM..." would: it asks which console, then runs. */
void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
	if (LibraryIdle() && event->mimeData()->hasUrls())
		for (const QUrl& url : event->mimeData()->urls())
			if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
			{
				event->acceptProposedAction();
				return;
			}
	QMainWindow::dragEnterEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
	QMainWindow::resizeEvent(event);
#ifdef VDREAM_MOBILE_UI
	ApplyDeadZone(true);
#endif
	if (m_selectorBar)
		m_selectorBar->SetCompact(width() > height());
}

void MainWindow::dropEvent(QDropEvent* event)
{
	if (LibraryIdle() && event->mimeData()->hasUrls())
		for (const QUrl& url : event->mimeData()->urls())
			if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
			{
				const QString path = url.toLocalFile();

				event->acceptProposedAction();
				/* after the drop is over: the question about the console must not run inside the drag */
				QTimer::singleShot(0, this, [this, path]() { OpenRomPath(path); });
				return;
			}
	QMainWindow::dropEvent(event);
}

void MainWindow::OnRunHomebrew()
{
	const QString path = FilePicker::File(this, tr("Run Homebrew"), QString(), GameFilter());
	Console console;

	if (path.isEmpty() || !AskConsole(path, true, &console))
		return;
	m_coreBridge->LaunchGame(console, path, this, true);
}

void MainWindow::OnOpenRomFolder(Console console)
{
	const QString folder = SettingsManager::Instance().RomFolder(console);

	QDir().mkpath(folder);
	QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

void MainWindow::OnCheckIntegrity()
{
	QProgressDialog progress(tr("Checking the emulator files..."), tr("Cancel"), 0, 100, this);

	progress.setWindowTitle(tr("Check integrity"));
	progress.setWindowModality(Qt::WindowModal);
	progress.setMinimumDuration(400);

	const Dialogs::Presenter presenter(&progress);
	const IntegrityResult result = IntegrityCheck::Run(
		[&progress](int done, int total)
		{
			progress.setMaximum(total > 0 ? total : 1);
			progress.setValue(done);
			QCoreApplication::processEvents();
			return !progress.wasCanceled();
		});

	progress.close();
	if (result.cancelled)
		return;
	if (!result.manifestFound)
	{
		Dialogs::Warning(this, tr("Check integrity"),
							 tr("The integrity manifest (%1) was not found, so there is nothing to compare with. It is "
								"created when V.Dream is built.")
								 .arg(QFileInfo(IntegrityCheck::ManifestPath()).fileName()));
		return;
	}
	if (result.modified.isEmpty() && result.missing.isEmpty())
	{
		Dialogs::Information(this, tr("Check integrity"),
								 tr("All %1 files are intact. V.Dream is in good shape.").arg(result.checked));
		return;
	}

	QStringList lines;

	for (const QString& name : result.modified)
		lines << tr("Modified: %1").arg(name);
	for (const QString& name : result.missing)
		lines << tr("Missing: %1").arg(name);

	QMessageBox box(QMessageBox::Warning, tr("Check integrity"),
					tr("%1 modified and %2 missing out of the files V.Dream was built with. The emulator may not work "
					   "correctly; rebuilding or reinstalling it fixes this.")
						.arg(result.modified.size())
						.arg(result.missing.size()),
					QMessageBox::Ok, this);

	box.setDetailedText(lines.join('\n'));
	Dialogs::Exec(&box);
}

void MainWindow::OnDiscFileSystem()
{
	DiscFsDialog dialog(this);

	Dialogs::Exec(&dialog);
}

void MainWindow::OnCheckForUpdates(bool silent)
{
#ifdef VDREAM_HAVE_UPDATER
	auto* dialog = new UpdateDialog(this, silent);

	dialog->setAttribute(Qt::WA_DeleteOnClose);
	connect(dialog, &UpdateDialog::QuitForUpdate, this, &QWidget::close);
	dialog->Start();
#else
	Q_UNUSED(silent)
#endif
}

void MainWindow::OnLookChanged()
{
	for (LibraryView* view : {m_generalView, m_vsmileView, m_babyView, m_vflashView})
		view->ApplyLookFromSettings();
}

void MainWindow::OnTitlesChanged()
{
	for (LibraryView* view : {m_generalView, m_vsmileView, m_babyView, m_vflashView})
		view->ReloadTitles();
}

void MainWindow::RescanAll()
{
	for (LibraryView* view : {m_generalView, m_vsmileView, m_babyView, m_vflashView})
		view->RescanLibrary();
}

void MainWindow::OnRecursiveToggled(bool recursive)
{
	SettingsManager::Instance().SetRecursiveScan(recursive);
	for (LibraryView* view : {m_generalView, m_vsmileView, m_babyView, m_vflashView})
		view->SetRecursiveChecked(recursive);
	RescanAll();
}

void MainWindow::OnGameStarted(Console console, const QString& path)
{
	m_runningPath = path;
	RaClient::Instance().LoadGame(console, path);
	m_freeCamAction->setEnabled(m_coreBridge->IsEmbeddedGame());
	UpdateEmulationActions();
	setWindowTitle(
		QString("V.Dream[%1]: %2").arg(QString::fromUtf8(Console_Name(console)), QFileInfo(path).fileName()));
}

void MainWindow::OnGameStopped()
{
	{
		QSignalBlocker block(m_freeCamAction);
		m_freeCamAction->setChecked(false);
	}
	m_freeCamAction->setEnabled(false);
	m_runningPath.clear();
	m_raAnnounced = false;
	RaClient::Instance().UnloadGame();
	statusBar()->hide();
	setWindowTitle(tr("V.Dream"));
	m_pages->setCurrentIndex(0);
	UpdateEmulationActions();
#ifdef VDREAM_MOBILE_UI
	/* the system bars come back with the library */
	showMaximized();
	Mobile::SystemBars();
#endif
}

void MainWindow::OnEmbeddedSurface(QWidget* surface)
{
	if (m_pages->indexOf(surface) < 0)
		m_pages->addWidget(surface);
	m_pages->setCurrentWidget(surface);
#ifdef VDREAM_MOBILE_UI
	/* the game takes the whole screen, over the system bars too */
	showFullScreen();
#else
	statusBar()->show();
#endif
}

void MainWindow::closeEvent(QCloseEvent* event)
{
#ifndef VDREAM_MOBILE_UI
	SettingsManager::Instance().SetWindowGeometry(saveGeometry());
#endif
	SettingsManager::Instance().Sync();
	m_coreBridge->Stop();
	QMainWindow::closeEvent(event);
}

void MainWindow::OnAbout()
{
	AboutDialog dialog(this);

	Dialogs::Exec(&dialog);
}
