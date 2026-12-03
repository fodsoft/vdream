// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VDREAM_RA_CLIENT_H
#define VDREAM_RA_CLIENT_H

#include <QObject>
#include <QPixmap>
#include <QString>

extern "C"
{
#include "achievements.h"
}

class QNetworkAccessManager;
class QTimer;

enum class RaGameState
{
	None,		 /* nothing runs, or the lookup is switched off */
	SignedOut,	 /* a game runs but nobody is signed in */
	Unsupported, /* RetroAchievements has no id for this console yet */
	Looking,
	Unknown, /* the site does not know the game, or the request failed */
	Loaded
};

struct RaGame
{
	RaGameState state = RaGameState::None;
	QString title;
	QString error;
	QString presence;
	QPixmap icon;
	uint32_t total			= 0;
	uint32_t unlocked		= 0;
	uint32_t pointsTotal	= 0;
	uint32_t pointsUnlocked = 0;
};

/* The Qt side of RetroAchievements: performs the HTTP requests the core asks
 * for, keeps the session alive and turns the core's events into signals. */
class RaClient : public QObject
{
	Q_OBJECT

  public:
	static RaClient& Instance();

	void Start();
	void Login(const QString& user, const QString& password);
	void Logout();
	bool LoggedIn() const;

	QString SavedUser() const;

	/* The running game: looked up as it starts (if Settings allows) and kept up
	 * to date while achievements unlock. */
	void LoadGame(Console console, const QString& path);
	void UnloadGame();
	/* Look the running game up again, after a setting changed */
	void RelookGame();
	const RaGame& Game() const;

  signals:
	void GameChanged();
	void LoginFinished(bool ok, const QString& error);
	void LoggedOut();
	void EventRaised(const AchievementEvent& event);

  private:
	RaClient();

	static void ServerCallThunk(uint32_t id, const char* url, const char* post, const char* contentType, void* user);
	static void ResultThunk(bool ok, const char* error, void* user);
	static void GameThunk(bool ok, const char* error, void* user);

	void Send(uint32_t id, const QString& url, const QByteArray& post, const QByteArray& contentType);
	void Tick();
	void SaveSession();
	void BeginLookup(uint64_t generation, const QString& hash);
	void OnGameResult(uint64_t generation, bool ok, const QString& error);
	void RefreshGame();
	void FetchIcon(const QString& url, uint64_t generation);

	QNetworkAccessManager* m_network = nullptr;
	QTimer* m_timer					 = nullptr;
	bool m_started					 = false;
	RaGame m_game;
	Console m_console		= CONSOLE_NONE;
	QString m_path;
	uint64_t m_generation	= 0;
	int m_presenceTicks		= 0;
};

#endif
