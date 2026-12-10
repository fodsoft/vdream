// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "platform/dialogs.h"
#include "app_paths.h"
#include "core_bridge.h"
#include "embedded_game_widget.h"
#include "settings/game_settings.h"
#include "settings/settings_manager.h"

extern "C"
{
#include "core.h"
#include "validate.h"
}

#include <QProcess>
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QHBoxLayout>
#include <QCoreApplication>
#include <QMessageBox>
#include <QFileInfo>
#include <QDir>

namespace
{
void WarnUnknownGame(const QString& path, QWidget* parent)
{
	Dialogs::Warning(parent, QObject::tr("Game not recognized"),
						 QObject::tr("\"%1\" is not in the list of known games.\n\nIt will run anyway, but it may be a "
									 "bad dump, a modified game or a game for another console, and it may not work "
									 "correctly.")
							 .arg(QFileInfo(path).fileName()));
}

bool IsKnownGame(Console console, const QString& path)
{
	const QByteArray file = QDir::toNativeSeparators(path).toUtf8();
	char sha1[41];

	Validate_SetDataDir(AppPaths::DataDir().toUtf8().constData());
	if (console != CONSOLE_NONE)
		return Validate_Game(console, file.constData(), sha1) != VALIDATE_UNKNOWN;
	for (int c = CONSOLE_VSMILE; c < CONSOLE_COUNT; c++)
		if (Validate_Game((Console)c, file.constData(), sha1) != VALIDATE_UNKNOWN)
			return true;
	return false;
}
} // namespace

CoreBridge::CoreBridge(QObject* parent) : QObject(parent)
{
}

CoreBridge::~CoreBridge()
{
	Stop();
}

bool CoreBridge::IsRunning() const
{
	return ((m_externalProcess && m_externalProcess->state() != QProcess::NotRunning) ||
			(m_embeddedWidget && m_embeddedWidget->isVisible()));
}

void CoreBridge::ApplySettings()
{
	if (m_embeddedWidget && m_embeddedWidget->isVisible())
		m_embeddedWidget->ApplySettings();
}

bool CoreBridge::IsEmbeddedGame() const
{
	return m_embeddedWidget && m_embeddedWidget->ActiveConsole() != CONSOLE_NONE;
}

bool CoreBridge::IsPaused() const
{
	return IsEmbeddedGame() && m_embeddedWidget->IsPaused();
}

void CoreBridge::SetPaused(bool paused)
{
	if (IsEmbeddedGame())
		m_embeddedWidget->SetPaused(paused);
}

void CoreBridge::ResetGame()
{
	if (IsEmbeddedGame())
		m_embeddedWidget->ResetGame();
}

void CoreBridge::LaunchGame(Console console, const QString& path, QWidget* parentWindow, bool homebrew,
							bool warnUnknown)
{
	Stop();

	LaunchMode mode = SettingsManager::Instance().CoreLaunchMode();
	if (mode == LaunchMode::ExternalProcess)
	{
		LaunchExternalProcess(console, path, parentWindow, homebrew, warnUnknown);
	}
	else
	{
		LaunchEmbedded(console, path, parentWindow, homebrew, warnUnknown);
	}
}

void CoreBridge::LaunchGameEmbedded(Console console, const QString& path, QWidget* parentWindow, bool homebrew)
{
	Stop();
	LaunchEmbedded(console, path, parentWindow, homebrew);
}

void CoreBridge::LaunchExternalProcess(Console console, const QString& path, QWidget* parentWindow, bool homebrew,
									   bool warnUnknown)
{
	QString exeName =
#ifdef Q_OS_WIN
		"vdcore.exe";
#else
		"vdcore";
#endif
	QString exePath = QCoreApplication::applicationDirPath() + "/" + exeName;
	if (!QFile::exists(exePath))
	{
		Dialogs::Warning(parentWindow, QObject::tr("vdcore Not Found"),
							 QObject::tr("Expected the standalone core executable at:\n%1").arg(exePath));
		return;
	}

	if (warnUnknown && !homebrew && !IsKnownGame(console, path))
	{
		WarnUnknownGame(path, parentWindow);
		homebrew = true;
	}

	/* vdcore reads BIOS paths and every other option from vdcore.ini itself. */
	QStringList args;
	if (homebrew)
		args << "-homebrew";
	if (console != CONSOLE_NONE)
		args << QString::fromUtf8(Console_Flag(console));
	args << path;

	m_externalProcess = new QProcess(this);
	m_externalProcess->setProcessChannelMode(QProcess::MergedChannels);
	m_externalProcess->start(exePath, args);
	emit GameStarted(console, path);

	// Small floating "Running <rom> [Stop]" status widget -- the core
	// owns its own real window in this mode, this is just a way to get
	// back control of it from the library without alt-tabbing.
	m_externalStatusWidget = new QWidget(parentWindow, Qt::Tool | Qt::WindowStaysOnTopHint);
	m_externalStatusWidget->setObjectName("ExternalRunStatus");
	m_externalStatusWidget->setWindowTitle(QObject::tr("V.Dream"));
	m_externalStatusWidget->setAttribute(Qt::WA_DeleteOnClose);

	QLabel* label =
		new QLabel(QObject::tr("Running \"%1\"...").arg(QFileInfo(path).fileName()), m_externalStatusWidget);
	QPushButton* stopButton = new QPushButton(QObject::tr("Stop"), m_externalStatusWidget);
	QObject::connect(stopButton, &QPushButton::clicked, this, &CoreBridge::Stop);

	QHBoxLayout* layout = new QHBoxLayout(m_externalStatusWidget);
	layout->addWidget(label);
	layout->addWidget(stopButton);
	m_externalStatusWidget->show();

	QObject::connect(m_externalProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
					 [this, parentWindow](int exitCode, QProcess::ExitStatus status)
					 {
						 /* vdcore never opens a dialog of its own; its last words are shown here. */
						 if (exitCode != 0 && exitCode != 3 && status == QProcess::NormalExit && m_externalProcess)
						 {
							 const QStringList lines =
								 QString::fromUtf8(m_externalProcess->readAll()).trimmed().split('\n');

							 Dialogs::Warning(parentWindow, QObject::tr("The game could not be started"),
												  lines.mid(qMax(0, lines.size() - 8)).join('\n'));
						 }
						 if (m_externalStatusWidget)
						 {
							 m_externalStatusWidget->close();
							 m_externalStatusWidget = nullptr;
						 }
						 emit GameStopped();
					 });
}

void CoreBridge::EnsureEmbeddedWidget(QWidget* parentWindow)
{
	if (m_embeddedWidget)
		return;
	m_embeddedWidget = new EmbeddedGameWidget(parentWindow);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::StopRequested, this, &CoreBridge::Stop);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::SettingsRequested, this, &CoreBridge::SettingsRequested);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::DebuggerRequested, this, &CoreBridge::DebuggerRequested);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::GamePropertiesRequested, this,
					 &CoreBridge::GamePropertiesRequested);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::StatusChanged, this, &CoreBridge::StatusChanged);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::FreeCamChanged, this, &CoreBridge::FreeCamChanged);
	QObject::connect(m_embeddedWidget, &EmbeddedGameWidget::ConsoleChanged, this,
					 [this](Console c) { emit GameStarted(c, m_lastPath); });
}

/* A game or the BIOS could not be started: say why, and when the BIOS is the
 * problem offer to open the BIOS settings right away. */
void CoreBridge::ShowStartError(CoreStatus status, const QString& what, QWidget* parentWindow, Console console,
								const QString& path, bool bootBios)
{
	const bool noBios = status == CORE_ERR_NO_BIOS;
	QMessageBox box(noBios ? QMessageBox::Critical : QMessageBox::Warning,
					noBios ? QObject::tr("BIOS missing") : QObject::tr("Cannot open the game"),
					QString::fromUtf8(Core_StatusText(status)), QMessageBox::Ok, parentWindow);
	QPushButton* anyway		= nullptr;
	QPushButton* openBios	= nullptr;

	box.setInformativeText(what);
	if (status == CORE_ERR_UNKNOWN_GAME)
		anyway = box.addButton(QObject::tr("Run anyway (homebrew)"), QMessageBox::ActionRole);
	if (noBios)
		openBios = box.addButton(QObject::tr("Open BIOS settings"), QMessageBox::ActionRole);
	Dialogs::Exec(&box);
	if (anyway && box.clickedButton() == anyway)
		LaunchEmbedded(console, path, parentWindow, true);
	else if (openBios && box.clickedButton() == openBios)
		emit SettingsRequested();
	Q_UNUSED(bootBios)
}

void CoreBridge::LaunchEmbedded(Console console, const QString& path, QWidget* parentWindow, bool homebrew,
								bool warnUnknown)
{
	EnsureEmbeddedWidget(parentWindow);
	m_lastPath = path;

	/* the core reads this game's own options on top of vdcore.ini from here on */
	GameSettings::Activate(path);
	const CoreStatus status = m_embeddedWidget->StartGame(console, path, homebrew);

	if (status == CORE_ERR_UNKNOWN_GAME && warnUnknown)
	{
		WarnUnknownGame(path, parentWindow);
		LaunchEmbedded(console, path, parentWindow, true);
		return;
	}
	if (status != CORE_OK)
	{
		ShowStartError(status, QFileInfo(path).fileName(), parentWindow, console, path, false);
		return;
	}
	emit GameStarted(m_embeddedWidget->ActiveConsole(), path);
	emit EmbeddedSurfaceReady(m_embeddedWidget);
	m_embeddedWidget->show();
	m_embeddedWidget->setFocus();
}

void CoreBridge::LaunchBootBios(QWidget* parentWindow, const QString& image)
{
	Stop();
	if (SettingsManager::Instance().CoreLaunchMode() == LaunchMode::ExternalProcess)
	{
		const QString exe = QCoreApplication::applicationDirPath() +
#ifdef Q_OS_WIN
							"/vdcore.exe";
#else
							"/vdcore";
#endif
		if (!QFile::exists(exe))
		{
			Dialogs::Warning(parentWindow, QObject::tr("vdcore Not Found"),
								 QObject::tr("Expected the standalone core executable at:\n%1").arg(exe));
			return;
		}
		m_externalProcess = new QProcess(this);
		m_externalProcess->setProcessChannelMode(QProcess::MergedChannels);
		m_externalProcess->start(exe, image.isEmpty() ? QStringList{"-bootbios"}
														: QStringList{"-bootbios", "-bios", image});
		emit GameStarted(CONSOLE_VFLASH, image.isEmpty() ? QObject::tr("BIOS menu") : QObject::tr("V.Flash Test ROM"));
		QObject::connect(m_externalProcess, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
						 [this](int, QProcess::ExitStatus) { emit GameStopped(); });
		return;
	}
	EnsureEmbeddedWidget(parentWindow);
	m_lastPath = image.isEmpty() ? QObject::tr("BIOS menu") : QObject::tr("V.Flash Test ROM");
	GameSettings::Deactivate();

	const CoreStatus status = m_embeddedWidget->StartBootBios(image);

	if (status != CORE_OK)
	{
		ShowStartError(status, m_lastPath, parentWindow, CONSOLE_VFLASH, QString(), true);
		return;
	}
	emit GameStarted(CONSOLE_VFLASH, m_lastPath);
	emit EmbeddedSurfaceReady(m_embeddedWidget);
	m_embeddedWidget->show();
	m_embeddedWidget->setFocus();
}

void CoreBridge::SetFreeCam(bool on)
{
	if (m_embeddedWidget && m_embeddedWidget->isVisible() && m_embeddedWidget->FreeCamOn() != on)
		m_embeddedWidget->SetFreeCam(on);
}

void CoreBridge::Stop()
{
	if (m_externalProcess)
	{
		if (m_externalProcess->state() != QProcess::NotRunning)
		{
			m_externalProcess->terminate();
			if (!m_externalProcess->waitForFinished(2000))
			{
				m_externalProcess->kill();
			}
		}
		m_externalProcess->deleteLater();
		m_externalProcess = nullptr;
	}
	if (m_externalStatusWidget)
	{
		m_externalStatusWidget->close();
		m_externalStatusWidget = nullptr;
	}
	if (m_embeddedWidget && m_embeddedWidget->isVisible())
	{
		m_embeddedWidget->StopGame();
		GameSettings::Deactivate();
		m_embeddedWidget->hide();
		emit GameStopped();
	}
}
