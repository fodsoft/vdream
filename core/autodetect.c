// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Picks the console for a game and recovers when the first guess was wrong. */
#include "core.h"
#include "log.h"
#include "media.h"
#include "validate.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#	define strcasecmp _stricmp
#else
#	include <strings.h>
#endif

#define ROM_MAX_BYTES (8u * 1024 * 1024) /* BUS_SIZE words */
#define STARTUP_FRAMES 600				 /* ten seconds: a wrong console halts sooner */

static struct
{
	bool useReal;
} s_bios[CONSOLE_COUNT];
static char s_biosPath[CONSOLE_COUNT][1024];
static CorePreOpenHook s_hook;
static void* s_hookUser;
static char s_gamePath[1024];
static Console s_order[CONSOLE_COUNT];
static int s_orderCount, s_orderPos;
static bool s_fallbackOn;
static uint32_t s_tried;
static bool s_watching;

void Core_SetBiosConfig(Console console, const char* path, bool useRealBios)
{
	if (console <= CONSOLE_NONE || console >= CONSOLE_COUNT)
		return;
	snprintf(s_biosPath[console], sizeof(s_biosPath[console]), "%s", path ? path : "");
	s_bios[console].useReal = useRealBios;
}

void Core_SetPreOpenHook(CorePreOpenHook hook, void* user)
{
	s_hook		= hook;
	s_hookUser	= user;
}

static const char* Ext(const char* path)
{
	const char* dot = strrchr(path, '.');
	const char* sl	= strrchr(path, '/');
	const char* bs	= strrchr(path, '\\');

	if (bs && (!sl || bs > sl))
		sl = bs;
	return (dot && (!sl || dot > sl)) ? dot : "";
}

static long long FileSize(const char* path)
{
	struct stat st;

	return (stat(path, &st) == 0 ? (long long)st.st_size : -1);
}

/* "CD001" in the primary volume descriptor, for 2048-byte and raw 2352-byte
 * sectors (the first at sector 16, plus 16 bytes of sync and header). */
static bool HasIsoSignature(const char* path)
{
	static const long offsets[] = {16 * 2048 + 1, 16 * 2352 + 16 + 1, 16 * 2352 + 24 + 1};
	FILE* f						= fopen(path, "rb");
	bool found					= false;

	if (!f)
		return (false);
	for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]) && !found; i++)
	{
		char sig[5];

		if (fseek(f, offsets[i], SEEK_SET) == 0 && fread(sig, 1, 5, f) == 5)
			found = memcmp(sig, "CD001", 5) == 0;
	}
	fclose(f);
	return (found);
}

int Core_PredictConsoles(const char* path, Console hint, bool detect, Console out[CONSOLE_COUNT - 1])
{
	static const Console all[3] = {CONSOLE_VSMILE, CONSOLE_VSMILEBABY, CONSOLE_VFLASH};
	int score[3]				= {0, 0, 0};
	const char* ext;
	long long size;
	char resolved[1024];
	bool archive;
	int n = 0;

	if (!detect || !path || !*path)
	{
		if (hint != CONSOLE_NONE)
			out[n++] = hint;
		return (n);
	}
	ext		= Ext(path);
	archive = Media_IsArchive(path);
	snprintf(resolved, sizeof(resolved), "%s", path);

	if (!archive)
	{
		size = FileSize(path);
		if (!strcasecmp(ext, ".cue") || !strcasecmp(ext, ".iso") || !strcasecmp(ext, ".chd") ||
			!strcasecmp(ext, ".img"))
			score[0] = score[1] = -100000;
		else if (!strcasecmp(ext, ".rom") || !strcasecmp(ext, ".vsm"))
			score[2] = -100000;
		else if (size > (long long)ROM_MAX_BYTES)
			score[0] = score[1] = -100000;
		if (score[2] > -100000 && !strcasecmp(ext, ".bin") && HasIsoSignature(path))
			score[2] += 50;
		if (size >= 0 && size <= (long long)ROM_MAX_BYTES && score[2] > -100000 && score[0] > -100000 &&
			!HasIsoSignature(path))
			score[0] += 10, score[1] += 10;
		/* A known hash is the only certain answer. */
		for (int i = 0; i < 3; i++)
		{
			if (score[i] <= -100000 || Validate_ListSize(all[i]) == 0)
				continue;
			if (Validate_Game(all[i], resolved, NULL) == VALIDATE_OK)
				score[i] += 1000;
		}
	}
	else
	{
		/* Inside an archive: whichever console finds something it can use
		 * there, preferring one whose list knows it. */
		for (int i = 0; i < 3; i++)
		{
			char tmp[1024];

			if (Media_Resolve(all[i], path, tmp, sizeof(tmp)) != MEDIA_OK)
			{
				score[i] = -100000;
				continue;
			}
			if (Validate_ListSize(all[i]) && Validate_Game(all[i], tmp, NULL) == VALIDATE_OK)
				score[i] += 1000;
			Media_Cleanup();
		}
	}
	/* The person's choice wins ties; V.Smile before Baby before Flash after that. */
	for (int i = 0; i < 3; i++)
	{
		if (all[i] == hint && score[i] > -100000)
			score[i] += 1;
	}
	for (int pass = 0; pass < 3; pass++)
	{
		int best = -1;

		for (int i = 0; i < 3; i++)
		{
			bool taken = false;

			for (int k = 0; k < n; k++)
				taken = taken || out[k] == all[i];
			if (!taken && score[i] > -100000 && (best < 0 || score[i] > score[best]))
				best = i;
		}
		if (best >= 0)
			out[n++] = all[best];
	}
	/* Nothing fits at all (odd extension): still try what was asked for. */
	if (n == 0 && hint != CONSOLE_NONE)
		out[n++] = hint;
	return (n);
}

static void StartConsole(Console console)
{
	if (Core_GetConsole() != console || Core_IsRomLoaded())
		Core_Init(console);
	if (s_hook)
		s_hook(console, s_hookUser);
}

static CoreStatus TryOpen(Console console, const char* path)
{
	const char* bios = s_biosPath[console][0] ? s_biosPath[console] : NULL;
	bool useReal	 = s_bios[console].useReal || console == CONSOLE_VFLASH;
	CoreStatus status;

	s_tried |= 1u << console;
	StartConsole(console);
	status = Core_GetConsole() == console ? Core_OpenGame(path, bios, useReal) : CORE_ERR_NO_CONSOLE;
	return (status);
}

CoreStatus Core_OpenGameAuto(Console requested, const char* path, bool detect, bool fallback, Console* used)
{
	CoreStatus first = CORE_ERR_NO_CONSOLE, result = CORE_ERR_NO_CONSOLE;
	bool sawNoBios = false;
	Console order[CONSOLE_COUNT];
	int n;

	snprintf(s_gamePath, sizeof(s_gamePath), "%s", path ? path : "");
	s_tried		 = 0;
	s_watching	 = false;
	s_fallbackOn = fallback;
	n			 = Core_PredictConsoles(path, requested, detect, order);
	if (n > 0 && requested != CONSOLE_NONE && order[0] != requested)
		Log_Info("Core", "%s looks like a %s game, not %s", path, Console_Name(order[0]), Console_Name(requested));
	if (fallback && n > 0)
	{
		/* After the guesses, the plain order V.Smile -> Baby -> Flash. */
		static const Console plain[3] = {CONSOLE_VSMILE, CONSOLE_VSMILEBABY, CONSOLE_VFLASH};

		for (int i = 0; i < 3; i++)
		{
			bool have = false;

			for (int k = 0; k < n; k++)
				have = have || order[k] == plain[i];
			if (!have)
				order[n++] = plain[i];
		}
	}
	if (n == 0)
	{
		if (used)
			*used = CONSOLE_NONE;
		return (CORE_ERR_NO_CONSOLE);
	}
	memcpy(s_order, order, sizeof(order));
	s_orderCount = n;
	for (int i = 0; i < n; i++)
	{
		result = TryOpen(order[i], path);
		if (used)
			*used = order[i];
		if (i == 0)
			first = result;
		if (result == CORE_OK)
		{
			s_orderPos = i;
			s_watching = fallback;
			if (i > 0)
				Log_Info("Core", "Opened as %s after %d failed attempt(s)", Console_Name(order[i]), i);
			return (CORE_OK);
		}
		if (result == CORE_ERR_NO_BIOS)
		{
			/* The game itself was accepted; only the BIOS is missing. */
			sawNoBios = true;
			if (used)
				*used = order[i];
			break;
		}
		if (result == CORE_ERR_FILE || result == CORE_ERR_ARCHIVE || result == CORE_ERR_UNSUPPORTED)
			break; /* another console cannot fix these */
		if (!fallback)
			break;
		Log_Info("Core", "%s did not accept the game (%s), trying the next console", Console_Name(order[i]),
				 Core_StatusText(result));
	}
	if (sawNoBios)
		return (CORE_ERR_NO_BIOS);
	if (used)
		*used = order[0];
	/* Leave the first guess initialised, so the host shows its error. */
	if (Core_GetConsole() != order[0])
		StartConsole(order[0]);
	return (first);
}

bool Core_InStartupWindow(void)
{
	return (s_watching && Core_FramesSinceLoad() < STARTUP_FRAMES);
}

uint32_t Core_TriedConsoles(void)
{
	return (s_tried);
}

bool Core_FallbackIfStuck(CoreStatus* status, Console* used)
{
	if (!s_watching)
		return (false);
	if (Core_FramesSinceLoad() >= STARTUP_FRAMES)
	{
		s_watching = false;
		return (false);
	}
	if (!Core_GetFault())
		return (false);
	for (int i = s_orderPos + 1; i < s_orderCount; i++)
	{
		CoreStatus st;

		Log_Info("Core", "%s stopped right after starting, trying %s", Console_Name(s_order[s_orderPos]),
				 Console_Name(s_order[i]));
		st = TryOpen(s_order[i], s_gamePath);
		if (used)
			*used = s_order[i];
		if (st == CORE_OK)
		{
			s_orderPos = i;
			if (status)
				*status = CORE_OK;
			return (true);
		}
		/* No BIOS (or any other refusal) says nothing about this being the right
		 * console, so it is skipped rather than reported. */
	}
	s_watching = false; /* nothing else to try: the host reports the fault */
	/* Put the first guess back so the fault the host reports is its own. */
	TryOpen(s_order[s_orderPos], s_gamePath);
	if (used)
		*used = s_order[s_orderPos];
	return (false);
}
