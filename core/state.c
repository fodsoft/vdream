// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "state.h"
#include "achievements.h"
#include "core.h"
#include "core_internal.h"
#include "log.h"
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STATE_MAGIC "VDSTATE\x01"
#define STATE_VERSION 3u
#define STATE_TITLE 96
#define STATE_HDR_SIZE (8 + 4 + 4 + 8 + 8 + 4 + 4 + 4 + 4 + 8 + STATE_TITLE)

#define FNV_BASIS 0xcbf29ce484222325ull
#define FNV_PRIME 0x100000001b3ull

/* ---------------------------------------------------------------- hashing */

uint64_t State_HashBytes(uint64_t seed, const void* data, size_t size)
{
	const uint8_t* p = (const uint8_t*)data;
	uint64_t hash	 = seed ? seed : FNV_BASIS;

	for (size_t i = 0; i < size; i++)
		hash = (hash ^ p[i]) * FNV_PRIME;
	return (hash);
}

/* Small images are hashed whole. Disc images are too large for that, so
 * they are sampled: size, head, tail and a block every 8 MiB. */
uint64_t State_HashFile(const char* path)
{
	enum
	{
		WHOLE  = 32 << 20,
		HEAD   = 4 << 20,
		TAIL   = 1 << 20,
		STRIDE = 8 << 20,
		BLOCK  = 4096
	};
	FILE* file	  = path ? fopen(path, "rb") : NULL;
	uint64_t hash = FNV_BASIS;
	uint8_t* buf;
	long size;

	if (!file)
		return (0);
	fseek(file, 0, SEEK_END);
	size = ftell(file);
	fseek(file, 0, SEEK_SET);
	buf = (uint8_t*)malloc(HEAD);
	if (size < 0 || !buf)
	{
		free(buf);
		fclose(file);
		return (0);
	}
	hash = State_HashBytes(hash, &size, sizeof(size));
	if (size <= WHOLE)
	{
		size_t n;

		while ((n = fread(buf, 1, HEAD, file)) > 0)
			hash = State_HashBytes(hash, buf, n);
	}
	else
	{
		size_t n = fread(buf, 1, HEAD, file);

		hash = State_HashBytes(hash, buf, n);
		for (long pos = HEAD; pos < size - TAIL; pos += STRIDE)
		{
			fseek(file, pos, SEEK_SET);
			n	 = fread(buf, 1, BLOCK, file);
			hash = State_HashBytes(hash, buf, n);
		}
		fseek(file, size - TAIL, SEEK_SET);
		n	 = fread(buf, 1, TAIL, file);
		hash = State_HashBytes(hash, buf, n);
	}
	free(buf);
	fclose(file);
	return (hash);
}

uint32_t State_Crc32(const void* data, size_t size)
{
	static uint32_t table[256];
	const uint8_t* p = (const uint8_t*)data;
	uint32_t crc	 = 0xffffffffu;

	if (!table[1])
	{
		for (uint32_t i = 0; i < 256; i++)
		{
			uint32_t c = i;

			for (int k = 0; k < 8; k++)
				c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
	}
	for (size_t i = 0; i < size; i++)
		crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
	return (~crc);
}

/* ------------------------------------------------------------ compression */

static uint8_t* PutVarint(uint8_t* out, size_t value)
{
	while (value >= 0x80)
	{
		*out++ = (uint8_t)(value | 0x80);
		value >>= 7;
	}
	*out++ = (uint8_t)value;
	return (out);
}

static bool GetVarint(const uint8_t** in, const uint8_t* end, size_t* value)
{
	size_t result = 0;

	for (unsigned shift = 0; shift < 35 && *in < end; shift += 7)
	{
		uint8_t byte = *(*in)++;

		result |= (size_t)(byte & 0x7f) << shift;
		if (!(byte & 0x80))
		{
			*value = result;
			return (true);
		}
	}
	return (false);
}

size_t State_PackBound(size_t size)
{
	return (size + size / 2 + 32);
}

/* Tokens of (zero run, literal length, literal bytes). RAM images and the
 * XOR between two nearby snapshots are mostly zeros, which is all this has
 * to be good at. */
size_t State_Pack(const uint8_t* src, size_t size, uint8_t* dst)
{
	uint8_t* out = dst;
	size_t i	 = 0;

	while (i < size)
	{
		size_t zeroStart = i;
		size_t litStart;

		while (i < size && src[i] == 0)
			i++;
		litStart = i;
		while (i < size)
		{
			if (src[i] == 0)
			{
				size_t j = i;

				while (j < size && src[j] == 0 && j - i < 4)
					j++;
				if (j - i >= 4 || j == size)
					break;
				i = j;
			}
			else
				i++;
		}
		out = PutVarint(out, litStart - zeroStart);
		out = PutVarint(out, i - litStart);
		memcpy(out, src + litStart, i - litStart);
		out += i - litStart;
	}
	return ((size_t)(out - dst));
}

bool State_Unpack(const uint8_t* src, size_t srcSize, uint8_t* dst, size_t dstSize)
{
	const uint8_t* end = src + srcSize;
	size_t pos		   = 0;

	while (src < end)
	{
		size_t zeros, literal;

		if (!GetVarint(&src, end, &zeros) || !GetVarint(&src, end, &literal))
			return (false);
		if (zeros > dstSize - pos || literal > dstSize - pos - zeros || literal > (size_t)(end - src))
			return (false);
		memset(dst + pos, 0, zeros);
		pos += zeros;
		memcpy(dst + pos, src, literal);
		pos += literal;
		src += literal;
	}
	return (pos == dstSize);
}

/* --------------------------------------------------------------- capture */

static uint8_t* s_buf;
static size_t s_len;
static size_t s_cap;
static size_t s_counted;
static bool s_failed;

static void CountWrite(const void* data, size_t size)
{
	(void)data;
	s_counted += size;
}

static void BufferWrite(const void* data, size_t size)
{
	if (s_failed)
		return;
	if (s_len + size > s_cap)
	{
		size_t cap = s_cap ? s_cap : 65536;
		uint8_t* grown;

		while (cap < s_len + size)
			cap *= 2;
		grown = (uint8_t*)realloc(s_buf, cap);
		if (!grown)
		{
			s_failed = true;
			return;
		}
		s_buf = grown;
		s_cap = cap;
	}
	memcpy(s_buf + s_len, data, size);
	s_len += size;
}

static const uint8_t* s_in;
static size_t s_inLeft;

static bool BufferRead(void* data, size_t size)
{
	if (size > s_inLeft)
		return (false);
	memcpy(data, s_in, size);
	s_in += size;
	s_inLeft -= size;
	return (true);
}

static size_t MachineStateSize(void)
{
	s_counted = 0;
	Core_MachineSave(CountWrite);
	return (s_counted);
}

bool Core_CaptureSnapshot(uint8_t** data, size_t* size)
{
	if (!Core_IsRomLoaded())
		return (false);
	s_buf	 = NULL;
	s_len	 = 0;
	s_cap	 = 0;
	s_failed = false;
	Core_MachineSave(BufferWrite);
	if (s_failed)
	{
		free(s_buf);
		s_buf = NULL;
		return (false);
	}
	*data = s_buf;
	*size = s_len;
	s_buf = NULL;
	return (true);
}

bool Core_ApplySnapshot(const uint8_t* data, size_t size)
{
	bool ok;

	if (!Core_IsRomLoaded() || size != MachineStateSize())
		return (false);
	s_in	 = data;
	s_inLeft = size;
	ok		 = Core_MachineLoad(BufferRead) && s_inLeft == 0;
	Core_AfterStateLoad();
	return (ok);
}

/* ------------------------------------------------------------------ files */

static void Put32(uint8_t** p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		*(*p)++ = (uint8_t)(v >> (8 * i));
}

static void Put64(uint8_t** p, uint64_t v)
{
	for (int i = 0; i < 8; i++)
		*(*p)++ = (uint8_t)(v >> (8 * i));
}

static uint32_t Get32(const uint8_t** p)
{
	uint32_t v = 0;

	for (int i = 0; i < 4; i++)
		v |= (uint32_t) * (*p)++ << (8 * i);
	return (v);
}

static uint64_t Get64(const uint8_t** p)
{
	uint64_t v = 0;

	for (int i = 0; i < 8; i++)
		v |= (uint64_t) * (*p)++ << (8 * i);
	return (v);
}

typedef struct Header
{
	uint32_t version, console, signature, rawSize, packedSize, crc;
	uint64_t gameHash, biosHash, timestamp;
	char title[STATE_TITLE];
} Header;

static StateResult ParseHeader(FILE* file, Header* h)
{
	uint8_t raw[STATE_HDR_SIZE];
	const uint8_t* p = raw;

	if (fread(raw, 1, sizeof(raw), file) != sizeof(raw) || memcmp(raw, STATE_MAGIC, 8) != 0)
		return (STATE_ERR_FORMAT);
	p += 8;
	h->version	  = Get32(&p);
	h->console	  = Get32(&p);
	h->gameHash	  = Get64(&p);
	h->biosHash	  = Get64(&p);
	h->signature  = Get32(&p);
	h->rawSize	  = Get32(&p);
	h->packedSize = Get32(&p);
	h->crc		  = Get32(&p);
	h->timestamp  = Get64(&p);
	memcpy(h->title, p, STATE_TITLE);
	h->title[STATE_TITLE - 1] = 0;
	return (h->version == STATE_VERSION ? STATE_OK : STATE_ERR_VERSION);
}

const char* State_ResultText(StateResult result)
{
	switch (result)
	{
		case STATE_OK:
			return ("OK");
		case STATE_ERR_NO_GAME:
			return ("No game is running");
		case STATE_ERR_IO:
			return ("The state file cannot be read or written");
		case STATE_ERR_FORMAT:
			return ("Not a V.Dream state file");
		case STATE_ERR_VERSION:
			return ("The state was made by an incompatible version");
		case STATE_ERR_CONSOLE:
			return ("The state belongs to a different console");
		case STATE_ERR_GAME_MISMATCH:
			return ("The state belongs to a different game");
		case STATE_ERR_BIOS_MISMATCH:
			return ("The state was made with a different BIOS");
		case STATE_ERR_CORRUPT:
			return ("The state file is damaged");
		case STATE_ERR_MEMORY:
			return ("Out of memory");
	}
	return ("Unknown error");
}

static const char* BaseName(const char* path)
{
	const char* slash = strrchr(path, '/');
	const char* back  = strrchr(path, '\\');

	if (back > slash)
		slash = back;
	return (slash ? slash + 1 : path);
}

StateResult Core_SaveState(const char* path)
{
	uint8_t *raw = NULL, *packed;
	size_t rawSize, packedSize;
	uint8_t head[STATE_HDR_SIZE];
	uint8_t* p = head;
	char tmpPath[1100];
	FILE* file;
	bool ok;

	if (!Core_IsRomLoaded())
		return (STATE_ERR_NO_GAME);
	if (!Core_CaptureSnapshot(&raw, &rawSize))
		return (STATE_ERR_MEMORY);
	packed = (uint8_t*)malloc(State_PackBound(rawSize));
	if (!packed)
	{
		free(raw);
		return (STATE_ERR_MEMORY);
	}
	packedSize = State_Pack(raw, rawSize, packed);

	memcpy(p, STATE_MAGIC, 8);
	p += 8;
	Put32(&p, STATE_VERSION);
	Put32(&p, (uint32_t)Core_GetConsole());
	Put64(&p, Core_GetGameHash());
	Put64(&p, Core_GetBiosHash());
	Put32(&p, Core_MachineSignature());
	Put32(&p, (uint32_t)rawSize);
	Put32(&p, (uint32_t)packedSize);
	Put32(&p, State_Crc32(raw, rawSize));
	Put64(&p, (uint64_t)time(NULL));
	memset(p, 0, STATE_TITLE);
	snprintf((char*)p, STATE_TITLE, "%s", BaseName(Core_GetGamePath()));
	free(raw);

	/* Written beside the target and renamed over it, so a crash mid-write
	 * cannot destroy the previous state in that slot. */
	snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);
	file = fopen(tmpPath, "wb");
	if (!file)
	{
		free(packed);
		return (STATE_ERR_IO);
	}
	ok = fwrite(head, 1, sizeof(head), file) == sizeof(head) && fwrite(packed, 1, packedSize, file) == packedSize;
	ok = (fclose(file) == 0) && ok;
	free(packed);
	if (ok)
	{
		remove(path);
		ok = rename(tmpPath, path) == 0;
	}
	if (!ok)
		remove(tmpPath);
	return (ok ? STATE_OK : STATE_ERR_IO);
}

StateResult Core_ReadStateInfo(const char* path, StateInfo* info)
{
	FILE* file = fopen(path, "rb");
	Header h;
	StateResult result;

	if (!file)
		return (STATE_ERR_IO);
	result = ParseHeader(file, &h);
	fclose(file);
	if (result != STATE_OK)
		return (result);
	info->console	= h.console;
	info->gameHash	= h.gameHash;
	info->biosHash	= h.biosHash;
	info->timestamp = h.timestamp;
	memcpy(info->title, h.title, sizeof(info->title));
	info->title[sizeof(info->title) - 1] = 0;
	return (STATE_OK);
}

StateResult Core_LoadState(const char* path)
{
	FILE* file;
	Header h;
	StateResult result;
	uint8_t *packed = NULL, *raw = NULL;
	bool ok;

	if (!Core_IsRomLoaded())
		return (STATE_ERR_NO_GAME);
	file = fopen(path, "rb");
	if (!file)
		return (STATE_ERR_IO);
	if (Achievements_GameLoaded())
		Achievements_SetHardcore(false);
	result = ParseHeader(file, &h);
	if (result != STATE_OK)
		goto done;
	if (h.console != (uint32_t)Core_GetConsole())
		result = STATE_ERR_CONSOLE;
	else if (h.gameHash != Core_GetGameHash())
		result = STATE_ERR_GAME_MISMATCH;
	else if (h.biosHash != Core_GetBiosHash())
		result = STATE_ERR_BIOS_MISMATCH;
	else if (h.signature != Core_MachineSignature() || h.rawSize != MachineStateSize())
		result = STATE_ERR_VERSION;
	if (result != STATE_OK)
		goto done;

	packed = (uint8_t*)malloc(h.packedSize ? h.packedSize : 1);
	raw	   = (uint8_t*)malloc(h.rawSize);
	if (!packed || !raw)
	{
		result = STATE_ERR_MEMORY;
		goto done;
	}
	if (fread(packed, 1, h.packedSize, file) != h.packedSize || !State_Unpack(packed, h.packedSize, raw, h.rawSize) ||
		State_Crc32(raw, h.rawSize) != h.crc)
	{
		result = STATE_ERR_CORRUPT;
		goto done;
	}
	s_in	 = raw;
	s_inLeft = h.rawSize;
	ok		 = Core_MachineLoad(BufferRead) && s_inLeft == 0;
	Core_AfterStateLoad();
	result = ok ? STATE_OK : STATE_ERR_CORRUPT;

done:
	free(packed);
	free(raw);
	fclose(file);
	return (result);
}
