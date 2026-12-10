// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_CORE_BRIDGE_H
#define VDREAM_CORE_BRIDGE_H

#include <QObject>
#include <QString>

extern "C"
{
#include "core.h"
}

class QProcess;
class QWidget;
class EmbeddedGameWidget;
class QLabel;
class QWidget;

/*
 * The one place that knows how to actually start a game, in either of
 * the two modes Settings > General offers:
 *
 *   - External process: spawns vdcore exactly as a user would from
 *     a terminal (-vsmile/-vsmilebaby/-vflash, -bios, the rom/disc path).
 *     A small floating status widget appears ("Running <rom>.bin" with a
 *     Stop button that terminates the process) -- the core owns its own
 *     window entirely.
 *   - Embedded: loads the SAME core as a shared library (libvdream)
 *     via QLibrary and drives it directly from an EmbeddedGameWidget
 *     inside the main window; pressing Esc opens a DuckStation-style
 *     quick menu (game title, cover art placeholder, Resume/Reset/Stop
 *     and quick settings) instead of tearing down the window.
 *
 * Both paths call into the exact same vdream_api.h surface underneath,
 * so the emulation itself never differs between the two -- only how its
 * video/audio/input reach the screen.
 */
class CoreBridge : public QObject
{
	Q_OBJECT

  public:
	explicit CoreBridge(QObject* parent = nullptr);
	~CoreBridge() override;

	/* homebrew: skip the known-games check (Run Homebrew, or the user's answer
	 * to "this game is not in the list"). warnUnknown: a game that is not in
	 * the list is still run, after a notice (Open ROM). */
	void LaunchGame(Console console, const QString& path, QWidget* parentWindowForUi, bool homebrew = false,
					bool warnUnknown = false);
	/* Options changed while a game runs: the embedded core re-reads vdcore.ini
	 * at once; an external vdcore notices the file change by itself. */
	void ApplySettings();
	/* V.Flash on its boot ROM with an empty drive; the BIOS shows its menu. With an
	 * image, that file boots in the BIOS's place (the V.Flash test ROM). */
	void LaunchBootBios(QWidget* parentWindowForUi, const QString& image = QString());
	/* Always inside this window, whatever the launch mode setting says: the
	 * command line overrides only exist in this process. */
	void LaunchGameEmbedded(Console console, const QString& path, QWidget* parentWindowForUi, bool homebrew);
	void SetFreeCam(bool on);
	void Stop();
	bool IsRunning() const;
	/* Pause, resume and reset only exist for a game inside this window. */
	bool IsEmbeddedGame() const;
	bool IsPaused() const;
	void SetPaused(bool paused);
	void ResetGame();

  signals:
	void GameStarted(Console console, const QString& path);
	/* The embedded game surface; the main window decides where it goes. */
	void EmbeddedSurfaceReady(QWidget* surface);
	void GameStopped();
	/* The in-game menu asked for the settings dialog. */
	void SettingsRequested();
	void DebuggerRequested();
	/* The in-game menu asked for this game's own settings. */
	void GamePropertiesRequested(Console console, const QString& path);
	/* Graphics API, picture size and speed of the running game, for the status bar. */
	void StatusChanged(const QString& api, const QString& resolution, double fps, const QString& detail, bool paused);
	/* The free camera was switched (also from its hotkey inside the game). */
	void FreeCamChanged(bool on);

  private:
	void LaunchExternalProcess(Console console, const QString& path, QWidget* parentWindow, bool homebrew,
							   bool warnUnknown);
	void LaunchEmbedded(Console console, const QString& path, QWidget* parentWindow, bool homebrew,
						bool warnUnknown = false);
	void ShowStartError(CoreStatus status, const QString& what, QWidget* parentWindow, Console console,
						const QString& path, bool bootBios);
	void EnsureEmbeddedWidget(QWidget* parentWindow);

	QProcess* m_externalProcess			 = nullptr;
	QWidget* m_externalStatusWidget		 = nullptr;
	EmbeddedGameWidget* m_embeddedWidget = nullptr;
	QString m_lastPath;
};

#endif // VDREAM_CORE_BRIDGE_H
