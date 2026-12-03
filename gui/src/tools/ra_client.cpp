// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "ra_client.h"
#include "settings/settings_manager.h"
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>
#include <QTimer>

#ifndef VDREAM_VERSION
#	define VDREAM_VERSION "2.0.0"
#endif

namespace
{
/* Which lookup an answer belongs to, so one for a game that is gone is dropped */
struct LookupCall
{
	RaClient* client;
	uint64_t generation;
};

constexpr int kRetryableClientError = -2;
constexpr int kTickMs				= 250;
constexpr int kPresenceTicks		= 16;
}

RaClient::RaClient()
{
	qRegisterMetaType<AchievementEvent>("AchievementEvent");
	m_network = new QNetworkAccessManager(this);
	m_timer	  = new QTimer(this);
	connect(m_timer, &QTimer::timeout, this, &RaClient::Tick);
}

RaClient& RaClient::Instance()
{
	static RaClient instance;
	return instance;
}

void RaClient::Start()
{
	SettingsManager& settings = SettingsManager::Instance();

	if (m_started)
		return;
	m_started = true;
	Achievements_Init();
	Achievements_SetServerCall(&RaClient::ServerCallThunk, this);
	Achievements_SetHardcore(settings.HardcoreAchievements());
	m_timer->start(kTickMs);

	const QString user	= settings.Value("Achievements/User", QString()).toString();
	const QString token = settings.Value("Achievements/Token", QString()).toString();

	if (!user.isEmpty() && !token.isEmpty())
		Achievements_LoginWithToken(user.toUtf8().constData(), token.toUtf8().constData(), &RaClient::ResultThunk, this);
}

void RaClient::Login(const QString& user, const QString& password)
{
	Start();
	Achievements_Login(user.toUtf8().constData(), password.toUtf8().constData(), &RaClient::ResultThunk, this);
}

void RaClient::Logout()
{
	SettingsManager& settings = SettingsManager::Instance();

	Achievements_UnloadGame();
	Achievements_Logout();
	settings.SetValue("Achievements/Token", QString());
	emit LoggedOut();
	if (m_game.state != RaGameState::None)
		LoadGame(m_console, m_path);
}

bool RaClient::LoggedIn() const
{
	AchievementsUser user;

	return Achievements_GetUser(&user);
}

QString RaClient::SavedUser() const
{
	return SettingsManager::Instance().Value("Achievements/User", QString()).toString();
}

void RaClient::SaveSession()
{
	AchievementsUser user;

	if (!Achievements_GetUser(&user))
		return;
	SettingsManager::Instance().SetValue("Achievements/User", QString::fromUtf8(user.name));
	SettingsManager::Instance().SetValue("Achievements/Token", QString::fromUtf8(user.token));
	SettingsManager::Instance().Sync();
}

void RaClient::ResultThunk(bool ok, const char* error, void* user)
{
	RaClient* self		= static_cast<RaClient*>(user);
	const QString text	= error ? QString::fromUtf8(error) : QString();

	QMetaObject::invokeMethod(
		self,
		[self, ok, text]()
		{
			if (ok)
				self->SaveSession();
			emit self->LoginFinished(ok, text);
			if (ok && self->m_game.state == RaGameState::SignedOut)
				self->LoadGame(self->m_console, self->m_path);
		},
		Qt::QueuedConnection);
}

void RaClient::ServerCallThunk(uint32_t id, const char* url, const char* post, const char* contentType, void* user)
{
	RaClient* self		  = static_cast<RaClient*>(user);
	const QString address = QString::fromUtf8(url);
	const QByteArray body = post ? QByteArray(post) : QByteArray();
	const QByteArray type = contentType ? QByteArray(contentType) : QByteArray();

	QMetaObject::invokeMethod(self, [=]() { self->Send(id, address, body, type); }, Qt::QueuedConnection);
}

void RaClient::Send(uint32_t id, const QString& url, const QByteArray& post, const QByteArray& contentType)
{
	QNetworkRequest request{ QUrl(url) };
	QNetworkReply* reply;

	request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("V.Dream/%1").arg(QStringLiteral(VDREAM_VERSION)));
	request.setTransferTimeout(30000);
	if (post.isEmpty())
		reply = m_network->get(request);
	else
	{
		if (!contentType.isEmpty())
			request.setHeader(QNetworkRequest::ContentTypeHeader, contentType);
		reply = m_network->post(request, post);
	}
	connect(reply, &QNetworkReply::finished, this,
			[reply, id]()
			{
				const int status	  = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
				const QByteArray body = reply->readAll();
				const bool failed	  = reply->error() != QNetworkReply::NoError && status == 0;

				Achievements_Complete(id, failed ? kRetryableClientError : status, body.constData(), size_t(body.size()));
				reply->deleteLater();
			});
}

void RaClient::Tick()
{
	AchievementEvent event;
	bool changed = false;

	Achievements_Idle();
	while (Achievements_PollEvent(&event))
	{
		changed = changed || event.kind == ACHIEVEMENT_EVENT_UNLOCK;
		emit EventRaised(event);
	}
	if (m_game.state != RaGameState::Loaded)
		return;
	if (changed || ++m_presenceTicks >= kPresenceTicks)
	{
		m_presenceTicks = 0;
		RefreshGame();
	}
}

const RaGame& RaClient::Game() const
{
	return m_game;
}

void RaClient::GameThunk(bool ok, const char* error, void* user)
{
	LookupCall* call   = static_cast<LookupCall*>(user);
	RaClient* self	   = call->client;
	const uint64_t gen = call->generation;
	const QString text = error ? QString::fromUtf8(error) : QString();

	delete call;
	QMetaObject::invokeMethod(self, [self, gen, ok, text]() { self->OnGameResult(gen, ok, text); }, Qt::QueuedConnection);
}

void RaClient::UnloadGame()
{
	m_generation++;
	m_console = CONSOLE_NONE;
	m_path.clear();
	Achievements_UnloadGame();
	if (m_game.state == RaGameState::None)
		return;
	m_game = RaGame();
	emit GameChanged();
}

void RaClient::RelookGame()
{
	if (m_console != CONSOLE_NONE)
		LoadGame(m_console, m_path);
}

void RaClient::LoadGame(Console console, const QString& path)
{
	const uint64_t generation = ++m_generation;

	Start();
	Achievements_UnloadGame();
	m_console		= console;
	m_path			= path;
	m_game			= RaGame();
	m_presenceTicks = 0;
	if (!SettingsManager::Instance().AchievementsAutoLoad() || console == CONSOLE_NONE)
	{
		emit GameChanged();
		return;
	}
	if (!LoggedIn())
		m_game.state = RaGameState::SignedOut;
	else if (!Achievements_IsSupported(console))
		m_game.state = RaGameState::Unsupported;
	else
		m_game.state = RaGameState::Looking;
	emit GameChanged();
	if (m_game.state != RaGameState::Looking)
		return;

	/* A disc image can be large: hash it off the interface thread. */
	QThreadPool::globalInstance()->start(
		[this, generation, path]()
		{
			QFile file(path);
			QCryptographicHash md5(QCryptographicHash::Md5);
			QString hash;

			if (file.open(QIODevice::ReadOnly) && md5.addData(&file))
				hash = QString::fromLatin1(md5.result().toHex());
			QMetaObject::invokeMethod(this, [this, generation, hash]() { BeginLookup(generation, hash); },
									  Qt::QueuedConnection);
		});
}

void RaClient::BeginLookup(uint64_t generation, const QString& hash)
{
	if (generation != m_generation)
		return;
	if (hash.isEmpty())
	{
		OnGameResult(generation, false, tr("The game file could not be read."));
		return;
	}
	Achievements_LoadGame(m_console, hash.toLatin1().constData(), &RaClient::GameThunk, new LookupCall{ this, generation });
}

void RaClient::OnGameResult(uint64_t generation, bool ok, const QString& error)
{
	if (generation != m_generation)
		return;
	if (!ok)
	{
		m_game.state = RaGameState::Unknown;
		m_game.error = error;
		emit GameChanged();
		return;
	}
	m_game.state = RaGameState::Loaded;
	RefreshGame();
}

void RaClient::RefreshGame()
{
	AchievementsSummary summary;
	char presence[256];

	const RaGame before = m_game;

	if (!Achievements_GetSummary(&summary))
		return;
	m_game.title		  = QString::fromUtf8(summary.title);
	m_game.total		  = summary.total;
	m_game.unlocked		  = summary.unlocked;
	m_game.pointsTotal	  = summary.pointsTotal;
	m_game.pointsUnlocked = summary.pointsUnlocked;
	m_game.presence		  = Achievements_GetRichPresence(presence, sizeof presence) ? QString::fromUtf8(presence) : QString();
	if (m_game.icon.isNull() && summary.badgeUrl[0])
		FetchIcon(QString::fromUtf8(summary.badgeUrl), m_generation);
	if (before.state != m_game.state || before.title != m_game.title || before.total != m_game.total
		|| before.unlocked != m_game.unlocked || before.pointsUnlocked != m_game.pointsUnlocked
		|| before.presence != m_game.presence)
		emit GameChanged();
}

void RaClient::FetchIcon(const QString& url, uint64_t generation)
{
	QNetworkReply* reply = m_network->get(QNetworkRequest(QUrl(url)));

	connect(reply, &QNetworkReply::finished, this,
			[this, reply, generation]()
			{
				QPixmap icon;

				if (generation == m_generation && icon.loadFromData(reply->readAll()))
				{
					m_game.icon = icon;
					emit GameChanged();
				}
				reply->deleteLater();
			});
}
