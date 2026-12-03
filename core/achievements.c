// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef _WIN32
#	define _POSIX_C_SOURCE 200809L
#endif
#include "achievements.h"
#include "rc_api_request.h"
#include "rc_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#	define WIN32_LEAN_AND_MEAN
#	include <windows.h>
typedef CRITICAL_SECTION Lock;
#	define LOCK_INIT(l) InitializeCriticalSection(l)
#	define LOCK_DESTROY(l) DeleteCriticalSection(l)
#	define LOCK_ACQUIRE(l) EnterCriticalSection(l)
#	define LOCK_RELEASE(l) LeaveCriticalSection(l)
#else
#	include <pthread.h>
typedef pthread_mutex_t Lock;
#	define LOCK_INIT(l) lock_init_recursive(l)
#	define LOCK_DESTROY(l) pthread_mutex_destroy(l)
#	define LOCK_ACQUIRE(l) pthread_mutex_lock(l)
#	define LOCK_RELEASE(l) pthread_mutex_unlock(l)

static void lock_init_recursive(Lock* l)
{
	pthread_mutexattr_t attr;

	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(l, &attr);
	pthread_mutexattr_destroy(&attr);
}
#endif

#define MAX_PENDING 64
#define MAX_EVENTS	64

typedef struct
{
	uint32_t id;
	rc_client_server_callback_t callback;
	void* callbackData;
} Pending;

typedef struct
{
	AchievementsResultFn done;
	void* user;
} ResultCall;

static Lock s_lock;
static bool s_lockReady;
static rc_client_t* s_client;
static AchievementsServerCall s_serverCall;
static void* s_serverUser;
static AchievementsMemoryRead s_memRead;
static void* s_memUser;
static Pending s_pending[MAX_PENDING];
static uint32_t s_nextRequest = 1;
static AchievementEvent s_events[MAX_EVENTS];
static int s_eventHead;
static int s_eventCount;
static bool s_gameLoaded;
static bool s_hardcore = true;

/* RetroAchievements has no console id for any V.Dream system. Fill the id in
 * here when it gets one; a zero keeps the console out of the achievement flow. */
static const uint32_t s_rcConsole[CONSOLE_COUNT] = { 0 };

static void Copy(char* dst, size_t size, const char* src)
{
	snprintf(dst, size, "%s", src ? src : "");
}

static void Push(const AchievementEvent* ev)
{
	int slot;

	if (s_eventCount == MAX_EVENTS)
	{
		s_eventHead = (s_eventHead + 1) % MAX_EVENTS;
		s_eventCount--;
	}
	slot = (s_eventHead + s_eventCount) % MAX_EVENTS;
	s_events[slot] = *ev;
	s_eventCount++;
}

static void PushSimple(AchievementEventKind kind, const char* title, const char* text)
{
	AchievementEvent ev;

	memset(&ev, 0, sizeof ev);
	ev.kind = kind;
	Copy(ev.title, sizeof ev.title, title);
	Copy(ev.description, sizeof ev.description, text);
	Push(&ev);
}

static uint32_t ReadMemory(uint32_t address, uint8_t* buffer, uint32_t count, rc_client_t* client)
{
	(void)client;
	return s_memRead ? s_memRead(address, buffer, count, s_memUser) : 0;
}

static void ServerCall(const rc_api_request_t* request, rc_client_server_callback_t callback, void* callbackData, rc_client_t* client)
{
	uint32_t id = 0;

	(void)client;
	if (s_serverCall)
		for (int i = 0; i < MAX_PENDING && !id; i++)
			if (!s_pending[i].id)
			{
				id = s_nextRequest++;
				if (!id)
					id = s_nextRequest++;
				s_pending[i].id			  = id;
				s_pending[i].callback	  = callback;
				s_pending[i].callbackData = callbackData;
			}
	if (id)
	{
		s_serverCall(id, request->url, request->post_data, request->content_type, s_serverUser);
		return;
	}
	{
		rc_api_server_response_t failed;

		memset(&failed, 0, sizeof failed);
		failed.http_status_code = RC_API_SERVER_RESPONSE_CLIENT_ERROR;
		failed.body				= "No network";
		failed.body_length		= 10;
		callback(&failed, callbackData);
	}
}

static void Event(const rc_client_event_t* event, rc_client_t* client)
{
	AchievementEvent ev;

	(void)client;
	memset(&ev, 0, sizeof ev);
	switch (event->type)
	{
		case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
			ev.kind	  = ACHIEVEMENT_EVENT_UNLOCK;
			ev.points = event->achievement->points;
			Copy(ev.title, sizeof ev.title, event->achievement->title);
			Copy(ev.description, sizeof ev.description, event->achievement->description);
			Copy(ev.badgeUrl, sizeof ev.badgeUrl, event->achievement->badge_url);
			Push(&ev);
			break;
		case RC_CLIENT_EVENT_GAME_COMPLETED:
		{
			const rc_client_game_t* game = rc_client_get_game_info(s_client);

			PushSimple(ACHIEVEMENT_EVENT_GAME_COMPLETED, game ? game->title : "", "");
			break;
		}
		case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
			PushSimple(ACHIEVEMENT_EVENT_LEADERBOARD_SUBMITTED, event->leaderboard->title, event->leaderboard->description);
			break;
		case RC_CLIENT_EVENT_SERVER_ERROR:
			PushSimple(ACHIEVEMENT_EVENT_SERVER_ERROR, event->server_error->api, event->server_error->error_message);
			break;
		case RC_CLIENT_EVENT_DISCONNECTED:
			PushSimple(ACHIEVEMENT_EVENT_DISCONNECTED, "", "");
			break;
		case RC_CLIENT_EVENT_RECONNECTED:
			PushSimple(ACHIEVEMENT_EVENT_RECONNECTED, "", "");
			break;
		case RC_CLIENT_EVENT_RESET:
			PushSimple(ACHIEVEMENT_EVENT_RESET, "", "");
			break;
		default:
			break;
	}
}

bool Achievements_IsAvailable(void)
{
	return true;
}

bool Achievements_IsSupported(Console console)
{
	return console > CONSOLE_NONE && console < CONSOLE_COUNT && s_rcConsole[console] != 0;
}

void Achievements_SetServerCall(AchievementsServerCall call, void* user)
{
	s_serverCall = call;
	s_serverUser = user;
}

void Achievements_SetMemoryRead(AchievementsMemoryRead read, void* user)
{
	s_memRead = read;
	s_memUser = user;
}

bool Achievements_Init(void)
{
	if (!s_lockReady)
	{
		LOCK_INIT(&s_lock);
		s_lockReady = true;
	}
	LOCK_ACQUIRE(&s_lock);
	if (!s_client)
	{
		s_client = rc_client_create(ReadMemory, ServerCall);
		if (s_client)
		{
			rc_client_set_event_handler(s_client, Event);
			rc_client_set_hardcore_enabled(s_client, s_hardcore);
		}
	}
	LOCK_RELEASE(&s_lock);
	return s_client != NULL;
}

void Achievements_Shutdown(void)
{
	if (!s_lockReady)
		return;
	LOCK_ACQUIRE(&s_lock);
	if (s_client)
		rc_client_destroy(s_client);
	s_client	 = NULL;
	s_gameLoaded = false;
	s_eventCount = 0;
	memset(s_pending, 0, sizeof s_pending);
	LOCK_RELEASE(&s_lock);
}

void Achievements_Complete(uint32_t requestId, int httpStatus, const char* body, size_t bodyLength)
{
	Pending pending;
	bool	found = false;

	if (!s_lockReady)
		return;
	LOCK_ACQUIRE(&s_lock);
	for (int i = 0; i < MAX_PENDING && !found; i++)
		if (s_pending[i].id == requestId)
		{
			pending		  = s_pending[i];
			s_pending[i].id = 0;
			found		  = true;
		}
	if (found && s_client)
	{
		rc_api_server_response_t response;

		response.body			= body;
		response.body_length	= bodyLength;
		response.http_status_code = httpStatus;
		pending.callback(&response, pending.callbackData);
	}
	LOCK_RELEASE(&s_lock);
}

static void ResultTrampoline(int result, const char* error, rc_client_t* client, void* userdata)
{
	ResultCall* call = userdata;

	(void)client;
	if (call->done)
		call->done(result == RC_OK, result == RC_OK ? NULL : (error ? error : "Unknown error"), call->user);
	free(call);
}

static ResultCall* MakeCall(AchievementsResultFn done, void* user)
{
	ResultCall* call = malloc(sizeof *call);

	if (call)
	{
		call->done = done;
		call->user = user;
	}
	return call;
}

static void Fail(AchievementsResultFn done, void* user, const char* why)
{
	if (done)
		done(false, why, user);
}

void Achievements_Login(const char* user, const char* password, AchievementsResultFn done, void* userData)
{
	ResultCall* call;

	if (!Achievements_Init())
		return Fail(done, userData, "RetroAchievements could not start");
	call = MakeCall(done, userData);
	if (!call)
		return Fail(done, userData, "Out of memory");
	LOCK_ACQUIRE(&s_lock);
	rc_client_begin_login_with_password(s_client, user, password, ResultTrampoline, call);
	LOCK_RELEASE(&s_lock);
}

void Achievements_LoginWithToken(const char* user, const char* token, AchievementsResultFn done, void* userData)
{
	ResultCall* call;

	if (!Achievements_Init())
		return Fail(done, userData, "RetroAchievements could not start");
	call = MakeCall(done, userData);
	if (!call)
		return Fail(done, userData, "Out of memory");
	LOCK_ACQUIRE(&s_lock);
	rc_client_begin_login_with_token(s_client, user, token, ResultTrampoline, call);
	LOCK_RELEASE(&s_lock);
}

void Achievements_Logout(void)
{
	if (!s_client)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_logout(s_client);
	s_gameLoaded = false;
	LOCK_RELEASE(&s_lock);
}

bool Achievements_GetUser(AchievementsUser* out)
{
	const rc_client_user_t* user;
	bool					ok = false;

	if (!s_client)
		return false;
	LOCK_ACQUIRE(&s_lock);
	user = rc_client_get_user_info(s_client);
	if (user)
	{
		Copy(out->name, sizeof out->name, user->display_name);
		Copy(out->token, sizeof out->token, user->token);
		out->score		   = user->score;
		out->softcoreScore = user->score_casual;
		ok				   = true;
	}
	LOCK_RELEASE(&s_lock);
	return ok;
}

static void LoadTrampoline(int result, const char* error, rc_client_t* client, void* userdata)
{
	s_gameLoaded = result == RC_OK;
	ResultTrampoline(result, error, client, userdata);
}

void Achievements_LoadGame(Console console, const char* hash, AchievementsResultFn done, void* userData)
{
	ResultCall* call;

	if (!Achievements_IsSupported(console))
		return Fail(done, userData, "RetroAchievements does not support this console");
	if (!Achievements_Init())
		return Fail(done, userData, "RetroAchievements could not start");
	call = MakeCall(done, userData);
	if (!call)
		return Fail(done, userData, "Out of memory");
	LOCK_ACQUIRE(&s_lock);
	rc_client_begin_load_game(s_client, hash, LoadTrampoline, call);
	LOCK_RELEASE(&s_lock);
}

void Achievements_UnloadGame(void)
{
	if (!s_client)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_unload_game(s_client);
	s_gameLoaded = false;
	LOCK_RELEASE(&s_lock);
}

bool Achievements_GameLoaded(void)
{
	return s_gameLoaded;
}

void Achievements_DoFrame(void)
{
	if (!s_client || !s_gameLoaded)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_do_frame(s_client);
	LOCK_RELEASE(&s_lock);
}

void Achievements_Idle(void)
{
	if (!s_client)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_idle(s_client);
	LOCK_RELEASE(&s_lock);
}

void Achievements_Reset(void)
{
	if (!s_client || !s_gameLoaded)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_reset(s_client);
	LOCK_RELEASE(&s_lock);
}

void Achievements_SetHardcore(bool enabled)
{
	s_hardcore = enabled;
	if (!s_client)
		return;
	LOCK_ACQUIRE(&s_lock);
	rc_client_set_hardcore_enabled(s_client, enabled);
	LOCK_RELEASE(&s_lock);
}

bool Achievements_GetHardcore(void)
{
	return s_hardcore;
}

bool Achievements_PollEvent(AchievementEvent* out)
{
	bool got = false;

	if (!s_lockReady)
		return false;
	LOCK_ACQUIRE(&s_lock);
	if (s_eventCount)
	{
		*out		 = s_events[s_eventHead];
		s_eventHead	 = (s_eventHead + 1) % MAX_EVENTS;
		s_eventCount--;
		got = true;
	}
	LOCK_RELEASE(&s_lock);
	return got;
}

bool Achievements_GetSummary(AchievementsSummary* out)
{
	const rc_client_game_t* game;
	rc_client_user_game_summary_t summary;

	if (!s_client || !s_gameLoaded)
		return false;
	LOCK_ACQUIRE(&s_lock);
	game = rc_client_get_game_info(s_client);
	rc_client_get_user_game_summary(s_client, &summary);
	out->gameId			= game ? game->id : 0;
	out->total			= summary.num_promoted_achievements;
	out->unlocked		= summary.num_unlocked_achievements;
	out->pointsTotal	= summary.points_available;
	out->pointsUnlocked = summary.points_unlocked;
	Copy(out->title, sizeof out->title, game ? game->title : "");
	Copy(out->badgeUrl, sizeof out->badgeUrl, game ? game->badge_url : "");
	LOCK_RELEASE(&s_lock);
	return true;
}

int Achievements_GetList(AchievementInfo* out, int max)
{
	rc_client_achievement_list_t* list;
	int n = 0;

	if (!s_client || !s_gameLoaded)
		return 0;
	LOCK_ACQUIRE(&s_lock);
	list = rc_client_create_achievement_list(s_client, RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
	for (uint32_t b = 0; list && b < list->num_buckets; b++)
		for (uint32_t a = 0; a < list->buckets[b].num_achievements && n < max; a++)
		{
			const rc_client_achievement_t* src = list->buckets[b].achievements[a];

			out[n].id		= src->id;
			out[n].points	= src->points;
			out[n].unlocked = src->unlocked != 0;
			Copy(out[n].title, sizeof out[n].title, src->title);
			Copy(out[n].description, sizeof out[n].description, src->description);
			Copy(out[n].badgeUrl, sizeof out[n].badgeUrl, src->unlocked ? src->badge_url : src->badge_locked_url);
			n++;
		}
	if (list)
		rc_client_destroy_achievement_list(list);
	LOCK_RELEASE(&s_lock);
	return n;
}

bool Achievements_GetRichPresence(char* out, size_t size)
{
	size_t len = 0;

	if (!s_client || !s_gameLoaded || !size)
		return false;
	LOCK_ACQUIRE(&s_lock);
	len = rc_client_get_rich_presence_message(s_client, out, size);
	LOCK_RELEASE(&s_lock);
	return len != 0;
}
