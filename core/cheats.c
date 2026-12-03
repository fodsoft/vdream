// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "cheats.h"
#include "core.h"
#include "platform.h"
#include "vflash/vflash.h"
#include "vsmile/vsmile.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VFLASH_RAM_BASE 0x10000000u

/* The work RAM of both machines is read as bytes in the host's order, which is little endian everywhere
 * the program runs (x86, ARM, WebAssembly); the V.Smile's 16-bit words then read low byte first, as the
 * debugger's memory view shows them. */

typedef struct Region
{
	const uint8_t* data;
	uint32_t size;
	uint32_t base;
} Region;

static struct
{
	bool active;
	CheatType type;
	uint8_t* prev;	 /* the RAM as of the last scan */
	uint8_t* before; /* and as of the scan before, which is what the hits list as "previous" */
	uint32_t* bits; /* one bit per aligned slot: still a candidate */
	uint32_t slots, count, size, base;
} s_scan;

static CheatEntry s_table[CHEAT_TABLE_MAX];
static int s_tableCount;

static const char* const s_typeNames[CHEAT_TYPE_COUNT] = {"u8", "i8", "u16", "i16", "u32", "i32", "f32"};

const char* Cheat_TypeName(CheatType type)
{
	return (type < CHEAT_TYPE_COUNT ? s_typeNames[type] : "?");
}

uint32_t Cheat_TypeSize(CheatType type)
{
	switch (type)
	{
		case CHEAT_U8:
		case CHEAT_I8:
			return (1);
		case CHEAT_U16:
		case CHEAT_I16:
			return (2);
		default:
			return (4);
	}
}

static bool GetRegion(Region* r)
{
	const Console console = Core_GetConsole();

	if (console == CONSOLE_VFLASH)
	{
		r->data = VFlash_DebugRam(&r->size);
		r->base = VFLASH_RAM_BASE;
		return (r->data != NULL && r->size);
	}
	if (console == CONSOLE_VSMILE || console == CONSOLE_VSMILEBABY)
	{
		uint32_t words = 0;

		r->data = (const uint8_t*)Bus_RamPtr(&words);
		r->size = words * 2;
		r->base = 0;
		return (r->data != NULL && r->size);
	}
	return (false);
}

bool Cheat_Available(void)
{
	Region r;

	return (GetRegion(&r));
}

static double Decode(const uint8_t* p, CheatType type)
{
	switch (type)
	{
		case CHEAT_U8:
			return (p[0]);
		case CHEAT_I8:
			return ((int8_t)p[0]);
		case CHEAT_U16:
		{
			uint16_t v;

			memcpy(&v, p, 2);
			return (v);
		}
		case CHEAT_I16:
		{
			int16_t v;

			memcpy(&v, p, 2);
			return (v);
		}
		case CHEAT_U32:
		{
			uint32_t v;

			memcpy(&v, p, 4);
			return (v);
		}
		case CHEAT_I32:
		{
			int32_t v;

			memcpy(&v, p, 4);
			return (v);
		}
		default:
		{
			float v;

			memcpy(&v, p, 4);
			return (v);
		}
	}
}

/* The value as the bytes memory holds it; false when it does not fit the type. */
static bool Encode(double value, CheatType type, uint8_t* out)
{
	if (isnan(value))
		return (false);
	switch (type)
	{
		case CHEAT_U8:
			out[0] = (uint8_t)(int64_t)llround(value);
			return (true);
		case CHEAT_I8:
			out[0] = (uint8_t)(int8_t)(int64_t)llround(value);
			return (true);
		case CHEAT_U16:
		case CHEAT_I16:
		{
			const uint16_t v = (uint16_t)(int64_t)llround(value);

			memcpy(out, &v, 2);
			return (true);
		}
		case CHEAT_U32:
		case CHEAT_I32:
		{
			const uint32_t v = (uint32_t)(int64_t)llround(value);

			memcpy(out, &v, 4);
			return (true);
		}
		default:
		{
			const float v = (float)value;

			memcpy(out, &v, 4);
			return (true);
		}
	}
}

static bool Same(double x, double y, CheatType type)
{
	if (type == CHEAT_F32)
		return (fabs(x - y) <= 1e-4 * (fabs(y) > 1.0 ? fabs(y) : 1.0));
	return (x == y);
}

static bool Test(CheatCompare compare, double now, double before, double a, double b, CheatType type)
{
	switch (compare)
	{
		case CHEAT_EQUAL:
			return (Same(now, a, type));
		case CHEAT_NOT_EQUAL:
			return (!Same(now, a, type));
		case CHEAT_GREATER:
			return (now > a);
		case CHEAT_LESS:
			return (now < a);
		case CHEAT_BETWEEN:
			return (a <= b ? now >= a && now <= b : now >= b && now <= a);
		case CHEAT_UNKNOWN:
			return (true);
		case CHEAT_CHANGED:
			return (!Same(now, before, type));
		case CHEAT_UNCHANGED:
			return (Same(now, before, type));
		case CHEAT_INCREASED:
			return (now > before && !Same(now, before, type));
		case CHEAT_DECREASED:
			return (now < before && !Same(now, before, type));
		case CHEAT_INCREASED_BY:
			return (Same(now - before, a, type));
		case CHEAT_DECREASED_BY:
			return (Same(before - now, a, type));
	}
	return (false);
}

void Cheat_ScanReset(void)
{
	free(s_scan.prev);
	free(s_scan.before);
	free(s_scan.bits);
	memset(&s_scan, 0, sizeof(s_scan));
}

bool Cheat_Scanning(void)
{
	return (s_scan.active);
}

CheatType Cheat_ScanType(void)
{
	return (s_scan.type);
}

uint32_t Cheat_ScanCount(void)
{
	return (s_scan.active ? s_scan.count : 0);
}

static uint32_t CountBits(const uint32_t* bits, uint32_t words)
{
	uint32_t n = 0;

	for (uint32_t i = 0; i < words; i++)
		n += (uint32_t)PopCount(bits[i]);
	return (n);
}

bool Cheat_Scan(CheatType type, CheatCompare compare, double a, double b, uint32_t* count)
{
	Region r;
	bool first = !s_scan.active;

	if (count)
		*count = 0;
	if (!GetRegion(&r) || type >= CHEAT_TYPE_COUNT)
		return (false);
	if (!s_scan.active)
	{
		/* the first scan can only compare with a typed value, or keep everything */
		const uint32_t stride = Cheat_TypeSize(type);
		const uint32_t slots  = (r.size - (stride - 1)) / stride;
		const uint32_t words  = (slots + 31) / 32;

		if (compare >= CHEAT_CHANGED)
			return (false);
		s_scan.prev	  = (uint8_t*)malloc(r.size);
		s_scan.before = (uint8_t*)malloc(r.size);
		s_scan.bits	  = (uint32_t*)calloc(words, sizeof(uint32_t));
		if (!s_scan.prev || !s_scan.before || !s_scan.bits)
		{
			Cheat_ScanReset();
			return (false);
		}
		s_scan.type	  = type;
		s_scan.slots  = slots;
		s_scan.size	  = r.size;
		s_scan.base	  = r.base;
		s_scan.active = true;
		for (uint32_t i = 0; i < slots; i++)
		{
			const double now = Decode(r.data + i * stride, type);

			if (Test(compare, now, now, a, b, type))
				s_scan.bits[i >> 5] |= 1u << (i & 31);
		}
	}
	else
	{
		const uint32_t stride = Cheat_TypeSize(s_scan.type);
		const uint32_t words  = (s_scan.slots + 31) / 32;

		if (r.size != s_scan.size || r.base != s_scan.base)
		{
			Cheat_ScanReset(); /* another game's memory */
			return (false);
		}
		for (uint32_t w = 0; w < words; w++)
		{
			uint32_t bits = s_scan.bits[w];

			while (bits)
			{
				const uint32_t bit = (uint32_t)CountTrailingZeros(bits);
				const uint32_t i   = w * 32 + bit;
				const double now   = Decode(r.data + i * stride, s_scan.type);
				const double was   = Decode(s_scan.prev + i * stride, s_scan.type);

				bits &= bits - 1;
				if (!Test(compare, now, was, a, b, s_scan.type))
					s_scan.bits[w] &= ~(1u << bit);
			}
		}
	}
	memcpy(s_scan.before, first ? r.data : s_scan.prev, r.size);
	memcpy(s_scan.prev, r.data, r.size);
	s_scan.count = CountBits(s_scan.bits, (s_scan.slots + 31) / 32);
	if (count)
		*count = s_scan.count;
	return (true);
}

uint32_t Cheat_Hits(uint32_t skip, CheatHit* out, uint32_t max)
{
	Region r;
	uint32_t n = 0, seen = 0;

	if (!s_scan.active || !out || !GetRegion(&r) || r.size != s_scan.size)
		return (0);
	const uint32_t stride = Cheat_TypeSize(s_scan.type);

	for (uint32_t w = 0; w < (s_scan.slots + 31) / 32 && n < max; w++)
	{
		uint32_t bits = s_scan.bits[w];

		while (bits && n < max)
		{
			const uint32_t bit = (uint32_t)CountTrailingZeros(bits);
			const uint32_t i   = w * 32 + bit;

			bits &= bits - 1;
			if (seen++ < skip)
				continue;
			out[n].address	= r.base + i * stride;
			out[n].value	= Decode(r.data + i * stride, s_scan.type);
			out[n].previous = Decode(s_scan.before + i * stride, s_scan.type);
			n++;
		}
	}
	return (n);
}

bool Cheat_Read(uint32_t address, CheatType type, double* value)
{
	Region r;
	const uint32_t size = Cheat_TypeSize(type);

	if (!GetRegion(&r) || type >= CHEAT_TYPE_COUNT || address < r.base || address - r.base > r.size - size ||
		r.size < size)
		return (false);
	*value = Decode(r.data + (address - r.base), type);
	return (true);
}

bool Cheat_Write(uint32_t address, CheatType type, double value)
{
	Region r;
	uint8_t bytes[4];
	const uint32_t size = Cheat_TypeSize(type);

	if (!GetRegion(&r) || type >= CHEAT_TYPE_COUNT || address < r.base || r.size < size ||
		address - r.base > r.size - size || !Encode(value, type, bytes))
		return (false);
	const uint32_t offset = address - r.base;

	if (!memcmp(r.data + offset, bytes, size))
		return (true); /* already holds it: leave the machine alone */
	if (Core_GetConsole() == CONSOLE_VFLASH)
		VFlash_DebugRamPoke(offset, bytes, size);
	else
		for (uint32_t i = 0; i < size; i++)
		{
			const uint32_t at	= offset + i;
			const uint16_t word = Bus_Load(at >> 1);

			Bus_Store(at >> 1, (at & 1) ? (uint16_t)((word & 0x00ff) | (bytes[i] << 8))
										: (uint16_t)((word & 0xff00) | bytes[i]));
		}
	return (true);
}

int Cheat_Add(uint32_t address, CheatType type, double value, bool frozen, const char* name)
{
	CheatEntry* e;

	if (s_tableCount >= CHEAT_TABLE_MAX || type >= CHEAT_TYPE_COUNT)
		return (-1);
	e = &s_table[s_tableCount];
	memset(e, 0, sizeof(*e));
	e->address = address;
	e->type	   = type;
	e->value   = value;
	e->frozen  = frozen;
	if (name)
		snprintf(e->name, sizeof(e->name), "%s", name);
	return (s_tableCount++);
}

void Cheat_Remove(int index)
{
	if (index < 0 || index >= s_tableCount)
		return;
	memmove(&s_table[index], &s_table[index + 1], (size_t)(s_tableCount - index - 1) * sizeof(CheatEntry));
	s_tableCount--;
}

int Cheat_TableCount(void)
{
	return (s_tableCount);
}

bool Cheat_Entry(int index, CheatEntry* out)
{
	if (index < 0 || index >= s_tableCount || !out)
		return (false);
	*out = s_table[index];
	return (true);
}

void Cheat_SetFrozen(int index, bool frozen)
{
	if (index >= 0 && index < s_tableCount)
		s_table[index].frozen = frozen;
}

void Cheat_SetValue(int index, double value)
{
	if (index < 0 || index >= s_tableCount)
		return;
	s_table[index].value = value;
	Cheat_Write(s_table[index].address, s_table[index].type, value);
}

void Cheat_SetName(int index, const char* name)
{
	if (index >= 0 && index < s_tableCount)
		snprintf(s_table[index].name, sizeof(s_table[index].name), "%s", name ? name : "");
}

void Cheat_Apply(void)
{
	for (int i = 0; i < s_tableCount; i++)
		if (s_table[i].frozen)
			Cheat_Write(s_table[i].address, s_table[i].type, s_table[i].value);
}

void Cheat_Clear(void)
{
	Cheat_ScanReset();
	s_tableCount = 0;
}

bool Cheat_SaveTable(const char* path)
{
	FILE* f = fopen(path, "wb");

	if (!f)
		return (false);
	fprintf(f, "# V.Dream cheat table: address type frozen value name\n");
	for (int i = 0; i < s_tableCount; i++)
	{
		const CheatEntry* e = &s_table[i];

		fprintf(f, "%08X %s %d %.9g %s\n", (unsigned)e->address, Cheat_TypeName(e->type), e->frozen ? 1 : 0, e->value,
				e->name);
	}
	return (fclose(f) == 0);
}

int Cheat_LoadTable(const char* path)
{
	FILE* f = fopen(path, "rb");
	char line[160];
	int loaded = 0;

	if (!f)
		return (-1);
	while (fgets(line, sizeof(line), f))
	{
		unsigned address;
		char type[8];
		int frozen, used = 0;
		double value;

		if (line[0] == '#' || sscanf(line, "%x %7s %d %lf %n", &address, type, &frozen, &value, &used) < 4)
			continue;
		for (int t = 0; t < CHEAT_TYPE_COUNT; t++)
		{
			if (strcmp(type, s_typeNames[t]))
				continue;
			char* name = line + used;

			name[strcspn(name, "\r\n")] = 0;
			if (Cheat_Add(address, (CheatType)t, value, frozen != 0, used ? name : "") >= 0)
				loaded++;
			break;
		}
	}
	fclose(f);
	return (loaded);
}
