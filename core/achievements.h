// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H

#include "core.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* RetroAchievements through rcheevos' rc_client. The core has no HTTP stack:
	 * the host performs the requests (Achievements_SetServerCall) and reports the
	 * answers with Achievements_Complete. Every function may be called from any
	 * thread: they serialise on one recursive lock, and the result callbacks run
	 * on the thread that completes the request or advances the client. The server
	 * call is made under that lock, so it must only queue the request. */

	bool Achievements_IsAvailable(void);

	/* RetroAchievements has to know the console to identify its games. A console
	 * without an id there cannot earn achievements; login still works. */
	bool Achievements_IsSupported(Console console);

	typedef void (*AchievementsServerCall)(uint32_t requestId, const char* url, const char* postData, const char* contentType, void* user);
	void Achievements_SetServerCall(AchievementsServerCall call, void* user);
	void Achievements_Complete(uint32_t requestId, int httpStatus, const char* body, size_t bodyLength);

	/* Reads `count` bytes of the emulated address space for the loaded game.
	 * Returns how many bytes it could read. */
	typedef uint32_t (*AchievementsMemoryRead)(uint32_t address, uint8_t* out, uint32_t count, void* user);
	void Achievements_SetMemoryRead(AchievementsMemoryRead read, void* user);

	bool Achievements_Init(void);
	void Achievements_Shutdown(void);

	typedef void (*AchievementsResultFn)(bool ok, const char* error, void* user);
	void Achievements_Login(const char* user, const char* password, AchievementsResultFn done, void* userData);
	void Achievements_LoginWithToken(const char* user, const char* token, AchievementsResultFn done, void* userData);
	void Achievements_Logout(void);

	typedef struct
	{
		char name[64];
		char token[64];
		uint32_t score;
		uint32_t softcoreScore;
	} AchievementsUser;

	bool Achievements_GetUser(AchievementsUser* out);

	/* `hash` is the RetroAchievements hash of the game (MD5 for cartridges). */
	void Achievements_LoadGame(Console console, const char* hash, AchievementsResultFn done, void* userData);
	void Achievements_UnloadGame(void);
	bool Achievements_GameLoaded(void);

	/* Called by Core_RunFrame; Achievements_Idle keeps requests moving while no
	 * game runs (menus, paused). */
	void Achievements_DoFrame(void);
	void Achievements_Idle(void);
	void Achievements_Reset(void);

	void Achievements_SetHardcore(bool enabled);
	bool Achievements_GetHardcore(void);

	typedef enum
	{
		ACHIEVEMENT_EVENT_UNLOCK,
		ACHIEVEMENT_EVENT_GAME_COMPLETED,
		ACHIEVEMENT_EVENT_LEADERBOARD_SUBMITTED,
		ACHIEVEMENT_EVENT_SERVER_ERROR,
		ACHIEVEMENT_EVENT_DISCONNECTED,
		ACHIEVEMENT_EVENT_RECONNECTED,
		ACHIEVEMENT_EVENT_RESET
	} AchievementEventKind;

	typedef struct
	{
		AchievementEventKind kind;
		char title[128];
		char description[256];
		char badgeUrl[256];
		uint32_t points;
	} AchievementEvent;

	bool Achievements_PollEvent(AchievementEvent* out);

	typedef struct
	{
		uint32_t id;
		uint32_t points;
		bool unlocked;
		char title[128];
		char description[256];
		char badgeUrl[256];
	} AchievementInfo;

	typedef struct
	{
		uint32_t gameId;
		uint32_t total;
		uint32_t unlocked;
		uint32_t pointsTotal;
		uint32_t pointsUnlocked;
		char title[128];
		char badgeUrl[256];
	} AchievementsSummary;

	bool Achievements_GetSummary(AchievementsSummary* out);
	int Achievements_GetList(AchievementInfo* out, int max);
	bool Achievements_GetRichPresence(char* out, size_t size);

#ifdef __cplusplus
}
#endif

#endif
