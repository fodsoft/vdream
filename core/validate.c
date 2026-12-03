// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "validate.h"
#include "hash.h"
#include "known_games.h"
#include "log.h"
#include "media.h"
#include "platform.h"
#include "vflash/cdrom.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void Validate_SetDataDir(const char* dir)
{
	(void)dir;
}

static const KnownGame* FindCrc(const KnownSet* set, uint32_t crc)
{
	int lo = 0, hi = set->count - 1;

	while (lo <= hi)
	{
		int mid = lo + (hi - lo) / 2;

		if (set->games[mid].crc == crc)
		{
			while (mid > 0 && set->games[mid - 1].crc == crc)
				mid--;
			return &set->games[mid];
		}
		if (set->games[mid].crc < crc)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

static const KnownGame* FindSha1(const KnownSet* set, const uint8_t sha1[20])
{
	int lo = 0, hi = set->count - 1;

	while (lo <= hi)
	{
		int				 mid = lo + (hi - lo) / 2;
		const KnownGame* g	 = &set->games[set->by_sha1[mid]];
		int				 cmp = memcmp(g->sha1, sha1, 20);

		if (cmp == 0)
			return g;
		if (cmp < 0)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

static int HexDigit(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static bool ParseSha1(const char* hex, uint8_t out[20])
{
	for (int i = 0; i < 20; i++)
	{
		int hi = HexDigit(hex[i * 2]);
		int lo = hi < 0 ? -1 : HexDigit(hex[i * 2 + 1]);

		if (lo < 0)
			return false;
		out[i] = (uint8_t)(hi << 4 | lo);
	}
	return hex[40] == 0;
}

static const KnownGame* Find(Console console, const char* sha1Hex, bool haveCrc, uint32_t crc)
{
	const KnownSet* set;

	if (console <= CONSOLE_NONE || console >= CONSOLE_COUNT)
		return NULL;
	set = &g_known[console];
	if (sha1Hex)
	{
		uint8_t raw[20];

		return ParseSha1(sha1Hex, raw) ? FindSha1(set, raw) : NULL;
	}
	return haveCrc ? FindCrc(set, crc) : NULL;
}

int Validate_ListSize(Console console)
{
	return console > CONSOLE_NONE && console < CONSOLE_COUNT ? g_known[console].count : 0;
}

bool Validate_IsKnown(Console console, const char* sha1Hex, bool haveCrc, uint32_t crc)
{
	return Find(console, sha1Hex, haveCrc, crc) != NULL;
}

const char* Validate_GameName(Console console, const char* sha1Hex, bool haveCrc, uint32_t crc)
{
	const KnownGame* g = Find(console, sha1Hex, haveCrc, crc);

	return g ? g->name : NULL;
}

/* ---- on-disk cache: hashing a 650 MB disc takes seconds ---- */

static void CachePath(char* out, size_t n)
{
	const char* t = getenv("TMPDIR");
	if (!t)
		t = getenv("TEMP");
	if (!t)
		t = getenv("TMP");
	snprintf(out, n, "%s/vdream_hashcache.txt", t && *t ? t : "/tmp");
}

static bool CacheLookup(const char* path, long long size, long long mtime, char* sha1, uint32_t* crc)
{
	char  file[600], line[1400];
	FILE* f;
	bool  found = false;

	CachePath(file, sizeof file);
	f = fopen(file, "r");
	if (!f)
		return false;
	while (fgets(line, sizeof line, f))
	{
		long long s, m;
		char	  h[64];
		unsigned  c;
		int		  off = 0;
		if (sscanf(line, "%lld|%lld|%40[0-9a-f]|%x|%n", &s, &m, h, &c, &off) >= 4 && off)
		{
			char* p = line + off;
			p[strcspn(p, "\r\n")] = 0;
			if (s == size && m == mtime && !strcmp(p, path))
			{
				memcpy(sha1, h, 41);
				*crc  = c;
				found = true;
			}
		}
	}
	fclose(f);
	return found;
}

static void CacheStore(const char* path, long long size, long long mtime, const char* sha1, uint32_t crc)
{
	char  file[600];
	FILE* f;

	CachePath(file, sizeof file);
	f = fopen(file, "a");
	if (!f)
		return;
	fprintf(f, "%lld|%lld|%s|%x|%s\n", size, mtime, sha1, crc, path);
	fclose(f);
}

static bool HashGame(Console console, const char* path, char* sha1, uint32_t* crc)
{
	if (console == CONSOLE_VFLASH)
	{
		CDROM* cd = Cdrom_Create();
		bool ok	  = cd && Cdrom_Open(cd, path) && Cdrom_HashDataTrack(cd, sha1, crc);

		Cdrom_Destroy(cd);
		return ok;
	}
	uint64_t n;

	return Hash_File(path, sha1, crc, &n);
}

static ValidateResult CheckGame(Console console, const char* path, char* sha1Out, bool crcOnly)
{
	char	 sha1[41] = "";
	uint32_t crc	  = 0;
	struct stat st;
	long long size = 0, mtime = 0;
	bool	 have = false;

	if (crcOnly)
	{
		if (Validate_ListSize(console) == 0) /* nothing can match: skip hashing the disc */
			return VALIDATE_UNKNOWN;
	}
	else if (Validate_ListSize(console) == 0)
		return VALIDATE_NO_LIST;
	if (stat(path, &st) == 0)
	{
		size  = (long long)st.st_size;
		mtime = (long long)st.st_mtime;
		have  = CacheLookup(path, size, mtime, sha1, &crc);
	}
	if (!have)
	{
		char inner[1024];
		const char* target = path;
		bool archive	   = Media_IsArchive(path);
		bool ok;

		if (archive)
		{
			if (Media_Resolve(console, path, inner, sizeof(inner)) != MEDIA_OK)
				return VALIDATE_UNREADABLE;
			target = inner;
		}
		ok = HashGame(console, target, sha1, &crc);
		if (archive)
			Media_Cleanup();
		if (!ok)
			return VALIDATE_UNREADABLE;
		if (size)
			CacheStore(path, size, mtime, sha1, crc);
	}
	if (sha1Out)
		memcpy(sha1Out, sha1, 41);
	if (crcOnly)
		return Validate_IsKnown(console, NULL, true, crc) ? VALIDATE_OK : VALIDATE_UNKNOWN;
	return Validate_IsKnown(console, sha1, true, crc) ? VALIDATE_OK : VALIDATE_UNKNOWN;
}

ValidateResult Validate_Game(Console console, const char* path, char* sha1Out)
{
	return CheckGame(console, path, sha1Out, false);
}

ValidateResult Validate_GameCrc(Console console, const char* path)
{
	return CheckGame(console, path, NULL, true);
}
