// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "hash.h"
#include <stdio.h>
#include <string.h>

#define ROL(v, n) (((v) << (n)) | ((v) >> (32 - (n))))

static void Sha1_Block(Sha1* ctx, const uint8_t* p)
{
	uint32_t w[80], a, b, c, d, e, t;
	int		 i;

	for (i = 0; i < 16; i++)
		w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
	for (; i < 80; i++)
		w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	a = ctx->state[0];
	b = ctx->state[1];
	c = ctx->state[2];
	d = ctx->state[3];
	e = ctx->state[4];
	for (i = 0; i < 80; i++)
	{
		uint32_t f, k;
		if (i < 20)
			f = (b & c) | (~b & d), k = 0x5A827999;
		else if (i < 40)
			f = b ^ c ^ d, k = 0x6ED9EBA1;
		else if (i < 60)
			f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
		else
			f = b ^ c ^ d, k = 0xCA62C1D6;
		t = ROL(a, 5) + f + e + k + w[i];
		e = d;
		d = c;
		c = ROL(b, 30);
		b = a;
		a = t;
	}
	ctx->state[0] += a;
	ctx->state[1] += b;
	ctx->state[2] += c;
	ctx->state[3] += d;
	ctx->state[4] += e;
}

void Sha1_Init(Sha1* ctx)
{
	ctx->state[0] = 0x67452301;
	ctx->state[1] = 0xEFCDAB89;
	ctx->state[2] = 0x98BADCFE;
	ctx->state[3] = 0x10325476;
	ctx->state[4] = 0xC3D2E1F0;
	ctx->length	  = 0;
	ctx->used	  = 0;
}

void Sha1_Update(Sha1* ctx, const void* data, size_t size)
{
	const uint8_t* p = data;

	ctx->length += size;
	if (ctx->used)
	{
		size_t take = 64 - ctx->used;
		if (take > size)
			take = size;
		memcpy(ctx->block + ctx->used, p, take);
		ctx->used += (uint32_t)take;
		p += take;
		size -= take;
		if (ctx->used < 64)
			return;
		Sha1_Block(ctx, ctx->block);
		ctx->used = 0;
	}
	for (; size >= 64; size -= 64, p += 64)
		Sha1_Block(ctx, p);
	if (size)
	{
		memcpy(ctx->block, p, size);
		ctx->used = (uint32_t)size;
	}
}

void Sha1_Final(Sha1* ctx, uint8_t out[20])
{
	uint64_t bits = ctx->length * 8;
	uint8_t	 pad  = 0x80, zero = 0, len[8];
	int		 i;

	Sha1_Update(ctx, &pad, 1);
	while (ctx->used != 56)
		Sha1_Update(ctx, &zero, 1);
	for (i = 0; i < 8; i++)
		len[i] = (uint8_t)(bits >> (56 - 8 * i));
	Sha1_Update(ctx, len, 8);
	for (i = 0; i < 5; i++)
	{
		out[i * 4]	   = (uint8_t)(ctx->state[i] >> 24);
		out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
		out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
		out[i * 4 + 3] = (uint8_t)ctx->state[i];
	}
}

static uint32_t s_crcTable[256];
static bool		s_crcReady;

uint32_t Crc32_Update(uint32_t crc, const void* data, size_t size)
{
	const uint8_t* p = data;

	if (!s_crcReady)
	{
		for (uint32_t i = 0; i < 256; i++)
		{
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			s_crcTable[i] = c;
		}
		s_crcReady = true;
	}
	crc = ~crc;
	while (size--)
		crc = s_crcTable[(crc ^ *p++) & 0xff] ^ (crc >> 8);
	return ~crc;
}

void Hash_ToHex(const uint8_t* bytes, size_t count, char* out)
{
	static const char digits[] = "0123456789abcdef";
	for (size_t i = 0; i < count; i++)
	{
		out[i * 2]	   = digits[bytes[i] >> 4];
		out[i * 2 + 1] = digits[bytes[i] & 15];
	}
	out[count * 2] = 0;
}

static HashBusyHook s_busy;
static void*		s_busyUser;

void Hash_SetBusyHook(HashBusyHook hook, void* user)
{
	s_busy		= hook;
	s_busyUser	= user;
}

void Hash_Busy(void)
{
	if (s_busy)
		s_busy(s_busyUser);
}

bool Hash_File(const char* path, char sha1Hex[41], uint32_t* crc, uint64_t* size)
{
	FILE*	 f = fopen(path, "rb");
	Sha1	 ctx;
	uint8_t	 digest[20];
	uint32_t c = 0;
	uint64_t n = 0;
	size_t	 got;
	static uint8_t buf[1 << 16];

	if (!f)
		return false;
	Sha1_Init(&ctx);
	while ((got = fread(buf, 1, sizeof buf, f)) > 0)
	{
		if (!(n & 0xFFFFF))
			Hash_Busy();
		Sha1_Update(&ctx, buf, got);
		c = Crc32_Update(c, buf, got);
		n += got;
	}
	fclose(f);
	Sha1_Final(&ctx, digest);
	Hash_ToHex(digest, 20, sha1Hex);
	if (crc)
		*crc = c;
	if (size)
		*size = n;
	return true;
}
