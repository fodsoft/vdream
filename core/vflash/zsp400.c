// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "zsp400.h"
#include "zsp400_jit.h"
#include <string.h>

enum
{
	F_Z	 = 8,
	F_GT = 16,
	F_GE = 32,
	F_C	 = 64,
	F_SV = 256,
	F_V	 = 1024
};
static int Sx(unsigned n, unsigned bits)
{
	return (int)(n & ((1u << bits) - 1)) - ((n & (1u << (bits - 1))) ? (1 << bits) : 0);
}
void Zsp400_Reset(ZSP400* s)
{
	memset(s->r, 0, sizeof s->r);
	memset(s->c, 0, sizeof s->c);
	s->pc			= 0xf800;
	s->flags		= 0;
	s->fault		= 0;
	s->instructions = 0;
	memset(s->shadow, 0, sizeof s->shadow);
	memset(s->timer_reload, 0, sizeof s->timer_reload);
	memset(s->timer_div, 0, sizeof s->timer_div);
}
static inline void flags(ZSP400* s, int32_t v, uint32_t result, int carry)
{
	s->flags = (s->flags & ~(F_Z | F_GT | F_GE | F_C)) | (result == 0 ? F_Z : 0) | (v >= 0 ? F_GE : 0) |
			   (v > 0 ? F_GT : 0) | (carry ? F_C : 0);
}
static inline uint16_t Arithmetic(ZSP400* s, uint16_t a, uint16_t b, int sub, int compare)
{
	uint32_t raw	= sub ? (uint32_t)a + (uint16_t)~b + 1 : (uint32_t)a + b;
	int32_t exact	= sub ? (int32_t)(int16_t)a - (int16_t)b : (int32_t)(int16_t)a + (int16_t)b;
	int overflow	= exact > 32767 || exact < -32768;
	uint16_t result = (uint16_t)raw;
	if (!compare && (s->c[0] & 16) && overflow)
		result = exact < 0 ? 0x8000 : 0x7fff;
	flags(s, compare ? exact : (int16_t)result, result, raw > 65535);
	s->flags = (s->flags & ~F_V) | (overflow ? (F_V | F_SV) : 0);
	return result;
}
static uint64_t g_timer_reads;
/* Bumped whenever program memory may have changed, so translations made from it
 * are thrown away. */
uint64_t g_zsp_code_gen;
static int g_recompiler = 1;

void Zsp400_CodeChanged(void)
{
	++g_zsp_code_gen;
}
void Zsp400_SetRecompiler(int enable)
{
	g_recompiler = enable != 0;
}

static uint16_t control(ZSP400* s, unsigned n)
{
	g_timer_reads += n == 23 || n == 24;
	return n == 16 ? s->pc : n == 8 ? s->flags : s->c[n];
}
static uint32_t Pair(ZSP400* s, unsigned x)
{
	return s->r[x] | ((uint32_t)s->r[x + 1] << 16);
}
static void PutPair(ZSP400* s, unsigned x, uint32_t v)
{
	s->r[x]		= v;
	s->r[x + 1] = v >> 16;
}
static unsigned Normalize(uint32_t v, unsigned bits)
{
	uint32_t mask = bits == 32 ? UINT32_MAX : 0xffff;
	v &= mask;
	if (!v)
		return 0;
	if (v == mask)
		return bits - 1;
	if (v & (1u << (bits - 1)))
		v = (~v) & mask;
	unsigned leading = 0;
	while (v >>= 1)
		++leading;
	return bits - 2 - leading;
}
static int64_t Product16(ZSP400* s, uint16_t a, uint16_t b)
{
	int64_t p = (int32_t)(int16_t)a * (int16_t)b;
	return s->c[0] & 4 ? (p == 0x40000000 ? 0x7fffffff : p * 2) : p;
}
static uint32_t Arithmetic32(ZSP400* s, uint32_t a, uint32_t b, int sub, int compare, int carry_in)
{
	uint64_t raw = sub ? (uint64_t)a + (uint32_t)~b + carry_in : (uint64_t)a + b + carry_in;
	int64_t exact =
		sub ? (int64_t)(int32_t)a - (int32_t)b - (1 - carry_in) : (int64_t)(int32_t)a + (int32_t)b + carry_in;
	int overflow	= exact > INT32_MAX || exact < INT32_MIN;
	uint32_t result = (uint32_t)raw;
	if (!compare && (s->c[0] & 16) && overflow)
		result = exact < 0 ? 0x80000000u : 0x7fffffff;
	int cmp = exact > 0 ? 1 : exact < 0 ? -1 : 0;
	flags(s, compare ? cmp : (int32_t)result, result, raw > UINT32_MAX);
	s->flags = (s->flags & ~F_V) | (overflow ? (F_V | F_SV) : 0);
	return result;
}
static uint32_t Shift32(ZSP400* s, uint32_t a, unsigned n, unsigned op)
{
	uint32_t v;
	int carry = 0, overflow = 0;
	n &= 31;
	if (op == 2 || op == 4)
	{
		v	  = a << n;
		carry = n ? (a >> (32 - n)) & 1 : 0;
		if (op == 4)
		{
			int64_t exact = (int64_t)(int32_t)a * (INT64_C(1) << n);
			overflow	  = exact > INT32_MAX || exact < INT32_MIN;
			if ((s->c[0] & 16) && overflow)
				v = exact < 0 ? 0x80000000u : 0x7fffffff;
		}
	}
	else
	{
		carry = n ? (a >> (n - 1)) & 1 : 0;
		v	  = op == 5 ? (uint32_t)((int32_t)a >> n) : a >> n;
		if (op == 5 && (s->c[0] & 2) && carry)
			++v;
	}
	flags(s, (int32_t)v, v, carry);
	s->flags = (s->flags & ~F_V) | (overflow ? (F_V | F_SV) : 0);
	return v;
}
static inline uint16_t Shift16(ZSP400* s, uint16_t a, unsigned n, unsigned op)
{
	uint32_t v;
	int carry = 0, overflow = 0;
	n &= 15;
	if (op == 2 || op == 4)
	{
		v	  = (uint32_t)a << n;
		carry = n ? (a >> (16 - n)) & 1 : 0;
		if (op == 4)
		{
			int32_t exact = (int32_t)(int16_t)a * (1 << n);
			overflow	  = exact > 32767 || exact < -32768;
			if ((s->c[0] & 16) && overflow)
				v = exact < 0 ? 0x8000 : 0x7fff;
		}
	}
	else
	{
		carry = n ? (a >> (n - 1)) & 1 : 0;
		v	  = op == 5 ? (uint16_t)((int16_t)a >> n) : a >> n;
		if (op == 5 && (s->c[0] & 2) && carry)
			v = (uint16_t)(v + 1);
	}
	flags(s, (int16_t)v, (uint16_t)v, carry);
	s->flags = (s->flags & ~F_V) | (overflow ? (F_V | F_SV) : 0);
	return v;
}
static void SetControl(ZSP400* s, unsigned n, uint16_t v, uint16_t* next)
{
	if (n == 15 && ((s->c[n] ^ v) & 0x1000))
		for (unsigned i = 0; i < 8; i++)
		{
			uint16_t t	 = s->r[i + 2];
			s->r[i + 2]	 = s->shadow[i];
			s->shadow[i] = t;
		}
	if (n == 8)
		s->flags = v;
	if (n == 23 || n == 24)
	{
		if (s->c[n] && !v)
			s->c[9] |= 1u << (n - 18);
		s->timer_reload[n - 23] = v;
		s->timer_div[n - 23]	= 0;
	}
	s->c[n] = v;
	if (n == 16)
		*next = v;
}
void Zsp400_RequestIrq(ZSP400* s, unsigned line)
{
	if (line < 14)
		s->c[9] |= 1u << line;
}
static inline void Tick(ZSP400* s)
{
	/* Timer i only does anything with its enable bit (128 of its byte of c[1]) set. */
	if (s->c[1] & 0x8080)
	{
		for (unsigned i = 0; i < 2; i++)
		{
			unsigned t = (s->c[1] >> (8 * i)) & 255;
			if ((t & 128) && s->c[23 + i] && ++s->timer_div[i] >= (t & 63) + 1)
			{
				s->timer_div[i] = 0;
				if (--s->c[23 + i] == 0)
				{
					s->c[9] |= 1u << (5 + i);
					if (t & 64)
						s->c[23 + i] = s->timer_reload[i];
				}
			}
		}
	}
	s->flags = (s->flags & ~4u) | (s->c[9] ? 4 : 0);
	if (!(s->c[2] & 0x8000))
		return;
	unsigned pending = s->c[9] & s->c[2] & 0x3fff, best = 14, priority = 0;
	if (!pending)
		return;
	for (unsigned i = 0; i < 14; i++)
		if (pending & (1u << i))
		{
			unsigned p = i < 8 ? (s->c[4] >> (2 * i)) & 3 : (s->c[3] >> (2 * (i - 8))) & 3;
			if (p >= (s->c[3] >> 14) && (best == 14 || p >= priority))
			{
				best	 = i;
				priority = p;
			}
		}
	if (best == 14)
		return;
	s->c[18] = s->pc; /* between instructions: PC is already the next instruction */
	s->c[2]	 = (s->c[2] & 0x3fff) | ((s->c[2] & 0x8000) >> 1);
	s->c[3]	 = (s->c[3] & 0x0fff) | ((s->c[3] & 0xc000) >> 2) | (priority << 14);
	s->c[9] &= ~(1u << best);
	s->pc = ((s->c[15] & 128) ? 0 : 0xf800) + 0x80 - 8 * best;
	s->c[15] &= ~0x6000;
}
/* Program SRAM is reachable at words 0..0x3fff unless the mode register maps it
 * away, data SRAM at 0..0x9fff unless bit 0 does: the same rules the host's
 * read/write callbacks apply. With the SRAM arrays at hand the common accesses
 * skip the callback; everything else (and everything when no arrays are
 * given) still goes through it. */
static inline int ProgFast(const ZSP400* s, const uint8_t* pm, uint16_t a)
{
	uint16_t mode = s->c[15];
	return pm && a < 0x4000 && (!(mode & 2) || (mode & 0x400));
}
static inline int DataFast(const ZSP400* s, const uint8_t* dm, uint16_t a)
{
	return dm && a < 0xa000 && !(s->c[15] & 1);
}
static inline uint16_t Load(ZSP400* s, const uint8_t* pm, const uint8_t* dm, uint16_t a, int program)
{
	if (program ? ProgFast(s, pm, a) : DataFast(s, dm, a))
	{
		const uint8_t* p = (program ? pm : dm) + 2u * a;
		return (uint16_t)(p[0] | p[1] << 8);
	}
	return s->read(s->ctx, a, program);
}
static uint64_t g_stores; /* every memory / peripheral store, for spin-loop detection */

static inline void Store(ZSP400* s, uint8_t* pm, uint8_t* dm, uint16_t a, uint16_t v, int program)
{
	++g_stores;
	g_zsp_code_gen += program;
	if (program ? ProgFast(s, pm, a) : DataFast(s, dm, a))
	{
		uint8_t* p = (program ? pm : dm) + 2u * a;
		p[0]	   = (uint8_t)v;
		p[1]	   = (uint8_t)(v >> 8);
		return;
	}
	s->write(s->ctx, a, v, program);
}

#if defined(__GNUC__)
#	define ZSP_INLINE static inline __attribute__((always_inline))
#else
#	define ZSP_INLINE static inline
#endif

/* Multiply-accumulate forms and indirect loads/stores are shared by the full and
 * fast steppers so both leave exactly the same state. They return 0 (with
 * nothing changed) for forms the caller must treat as unsupported. */
ZSP_INLINE int Mac(ZSP400* s, uint16_t w, unsigned op, unsigned x, unsigned y, uint16_t a, uint16_t b)
{
	if ((op & 7) == 6)
		return 0;
	unsigned dest = op & 8 ? 2 : 0, guard_shift = dest * 4;
	unsigned kind	= op & 7;
	int accumulate	= kind >= 4 || !(op & 2);
	int64_t product = Product16(s, a, b);
	if (kind >= 4)
	{
		if (w & 0x11)
			return 0;
		if (kind == 7)
			product = Product16(s, a, s->r[y + 1]) + Product16(s, s->r[x + 1], b);
		else if (kind == 5)
			product = Product16(s, s->r[x + 1], s->r[y + 1]) - product;
		else
			product += Product16(s, s->r[x + 1], s->r[y + 1]);
	}
	else if (op & 1)
		product = -product;
	uint32_t old	= accumulate ? Pair(s, dest) : 0;
	int64_t rounded = product + ((s->c[0] & 1) ? 0x8000 : 0);
	int64_t exact	= (int32_t)old + rounded;
	int overflow	= exact > INT32_MAX || exact < INT32_MIN;
	int64_t full	= accumulate ? ((int64_t)(int8_t)(s->c[7] >> guard_shift) * INT64_C(0x100000000) + old) : 0;
	full += rounded;
	int guard_overflow = full > INT64_C(0x7fffffffff) || full < -INT64_C(0x8000000000);
	uint32_t result	   = (uint32_t)full;
	if ((s->c[0] & 16) && overflow)
		result = exact < 0 ? 0x80000000u : 0x7fffffffu;
	if ((s->c[0] & 33) == 33)
		result &= 0xffff0000u;
	PutPair(s, dest, result);
	if (accumulate)
		s->c[7] = (s->c[7] & ~(255u << guard_shift)) | (((uint64_t)full >> 32 & 255) << guard_shift);
	uint64_t unsigned_sum = (uint64_t)old + (uint32_t)rounded;
	s->flags			  = (s->flags & ~(F_V | F_C | F_GE)) | (overflow ? (F_V | F_SV) : 0) |
			   (accumulate && unsigned_sum > UINT32_MAX ? F_C : 0) | ((int32_t)result >= 0 ? F_GE : 0);
	if (accumulate)
		s->flags = (s->flags & ~512u) | (guard_overflow ? (512 | 128) : 0);
	return 1;
}
ZSP_INLINE int MemOp(ZSP400* s, uint8_t* pm, uint8_t* dm, unsigned top, unsigned op, unsigned x, unsigned y, uint16_t a,
					 uint16_t b)
{
	uint16_t addr = b, updated = b;
	int update = 0, count = 1;
	int program = !!(s->c[15] & (top == 7 ? 32 : 16));
	if (op < 8)
	{
		/* plain base + offset, no update: the common case */
		addr = b + Sx(op, 3);
		if (top == 7)
			s->r[x] = Load(s, pm, dm, addr, program);
		else
			Store(s, pm, dm, addr, a, program);
		return 1;
	}
	if (op == 8 || op == 11)
	{
		count	= 2;
		update	= 1;
		updated = b + (op == 8 ? 2 : -2);
		if (op == 11)
			--addr;
		if (x == 15)
			return 0;
	}
	else if (op == 12 || op == 13)
	{
		if (y == 15)
			return 0;
		addr	= b + s->r[y + 1];
		updated = addr;
		update	= op == 13;
	}
	else
	{
		int inc = op == 9 ? 1 : op == 10 ? 2 : op == 14 ? -2 : -1;
		update	= 1;
		updated = b + inc;
	}
	unsigned cb_begin = 0, cb_end = 0;
	if ((op == 8 || op == 9 || op == 10) && ((y == 14 && (s->c[15] & 8)) || (y == 15 && (s->c[15] & 4))))
	{
		unsigned c = 19 + (y - 14);
		cb_begin   = s->c[c];
		cb_end	   = s->c[c + 2];
		if (cb_end < cb_begin + 2 || b < cb_begin || b >= cb_end)
			cb_end = 0;
		if (cb_end && (unsigned)b + (op == 9 ? 1 : 2) >= cb_end)
			updated = cb_begin + (unsigned)b + (op == 9 ? 1 : 2) - cb_end;
	}
	if (update && y <= 12 && (s->c[14] & (top == 7 ? 1 : 2)))
		return 0;
	uint16_t values[2] = {s->r[x], s->r[(x + 1) & 15]};
	for (int i = 0; i < count; ++i)
	{
		uint16_t at = cb_end && (unsigned)addr + i >= cb_end ? cb_begin + (unsigned)addr + i - cb_end
															 : (unsigned)addr + i;
		if (top == 7)
			values[i] = Load(s, pm, dm, at, program);
		else
			Store(s, pm, dm, at, values[i], program);
	}
	if (top == 7)
	{
		s->r[x] = values[0];
		if (count == 2)
			s->r[x + 1] = values[1];
	}
	if (update)
		s->r[y] = updated;
	return 1;
}

/* quiet: the caller knows Tick would change nothing (no running timer, no
 * pending interrupt, not halted) and keeps flags bit 2 in step itself. */
#if defined(__GNUC__)
__attribute__((noinline))
#endif
static int StepFull(ZSP400* s, uint8_t* pm, uint8_t* dm, int quiet, int* ctl)
{
	if (s->fault || (s->c[15] & 0x8000))
		return 0;
	if (!quiet)
	{
		Tick(s);
		if (s->c[15] & 0x6000)
			return 1; /* peripheral clocks still advance */
	}
	uint16_t pc = s->pc, w = Load(s, pm, dm, pc, 1), next = pc + 1;
	unsigned top = w >> 12, op = (w >> 8) & 15, x = (w >> 4) & 15, y = w & 15;
	uint16_t a = s->r[x], b = s->r[y];
	switch (top)
	{
		case 0:
			next = pc + Sx(w, 12);
			break;
		case 1:
			s->c[17] = next;
			next	 = pc + 2 * Sx(w, 12);
			break;
		case 2:
			s->r[op] = (s->r[op] & 0xff00) | (w & 255);
			break;
		case 3:
			s->r[op] = (s->r[op] & 255) | (w << 8);
			break;
		case 4:
		{
			int take;
			if (op < 10)
			{
				static const uint16_t mask[5] = {F_Z, F_GE, F_GT, F_V, F_C};

				take = ((s->flags & mask[op >> 1]) != 0) ^ (int)(op & 1);
			}
			else if (op >= 12)
			{
				static const uint8_t counter[4] = {25, 26, 5, 6};

				take = s->c[counter[op - 12]]-- != 0;
			}
			else
				goto unsupported;
			if (take)
				next = pc + (op >= 12 ? (int)(w & 255) - 256 : Sx(w, 8));
			break;
		}
		case 5:
			if (!Mac(s, w, op, x, y, a, b))
				goto unsupported;
			break;
		case 6:
		case 7:
			if (!MemOp(s, pm, dm, top, op, x, y, a, b))
				goto unsupported;
			break;
		case 8:
		{
			uint32_t v;
			switch (op)
			{
				case 0:
					s->r[x] = Arithmetic(s, a, b, 0, 0);
					break;
				case 1:
					Arithmetic(s, a, b, 1, 1);
					break;
				case 2:
				case 3:
				case 4:
				case 5:
					s->r[x] = Shift16(s, a, b, op);
					break;
				case 6:
					s->r[x] = Arithmetic(s, a, b, 1, 0);
					break;
				case 7:
					v		= Normalize(b, 16);
					s->r[x] = v;
					flags(s, v, v, 0);
					s->flags &= ~F_V;
					break;
				case 15:
					s->r[x] = Arithmetic(s, 0, b, 1, 0);
					break;
				case 12:
					v		= b == 0x8000 ? 0x7fff : (int16_t)b < 0 ? -(int16_t)b : b;
					s->r[x] = v;
					flags(s, v, v, 0);
					s->flags &= ~F_V;
					break;
				case 13:
				case 14:
				{
					int diff   = (int16_t)a - (int16_t)b;
					int select = op == 13 ? diff <= 0 : diff >= 0;
					s->r[x]	   = select ? a : b;
					flags(s, diff, (uint32_t)diff, select);
					s->flags &= ~F_V;
					break;
				}
				case 8:
				case 9:
				case 10:
				case 11:
					v		= op == 8 ? a & b : op == 9 ? a | b : op == 10 ? a ^ b : (uint16_t)~b;
					s->r[x] = v;
					flags(s, (int16_t)v, v, 0);
					s->flags &= ~F_V;
					break;
				default:
					goto unsupported;
			}
			break;
		}
		case 9:
		{
			if (x & 1)
				goto unsupported;
			if ((y & 1) && !(op >= 2 && op <= 5))
				goto unsupported;
			uint32_t aa = Pair(s, x), bb = (op >= 2 && op <= 5) ? b : Pair(s, y), v;
			switch (op)
			{
				case 0:
					PutPair(s, x, Arithmetic32(s, aa, bb, 0, 0, 0));
					break;
				case 1:
					Arithmetic32(s, aa, bb, 1, 1, 1);
					break;
				case 6:
					PutPair(s, x, Arithmetic32(s, aa, bb, 1, 0, 1));
					break;
				case 7:
					v		= Normalize(bb, 32);
					s->r[x] = v;
					flags(s, v, v, 0);
					s->flags &= ~F_V;
					break;
				case 15:
					PutPair(s, x, Arithmetic32(s, 0, bb, 1, 0, 1));
					break;
				case 12:
					v = bb == 0x80000000u ? 0x7fffffffu : (int32_t)bb < 0 ? 0u - bb : bb;
					PutPair(s, x, v);
					flags(s, (int32_t)v, v, 0);
					s->flags &= ~F_V;
					break;
				case 13:
				case 14:
				{
					int cmp	   = (int32_t)aa > (int32_t)bb ? 1 : (int32_t)aa < (int32_t)bb ? -1 : 0;
					int select = op == 13 ? cmp <= 0 : cmp >= 0;
					PutPair(s, x, select ? aa : bb);
					flags(s, cmp, (uint32_t)cmp, select);
					s->flags &= ~F_V;
					break;
				}
				case 2:
				case 3:
				case 4:
				case 5:
					PutPair(s, x, Shift32(s, aa, b, op));
					break;
				case 8:
				case 9:
				case 10:
				case 11:
					v = op == 8 ? aa & bb : op == 9 ? aa | bb : op == 10 ? aa ^ bb : ~bb;
					PutPair(s, x, v);
					flags(s, (int32_t)v, v, 0);
					s->flags &= ~F_V;
					break;
				default:
					goto unsupported;
			}
			break;
		}
		case 10:
			if (op == 0)
				s->r[x] = Arithmetic(s, a, (uint16_t)Sx(y, 4), 0, 0);
			else if (op == 1)
				Arithmetic(s, a, (uint16_t)Sx(y, 4), 1, 1);
			else if (op >= 2 && op <= 5)
				s->r[x] = Shift16(s, a, y, op);
			else if (op == 6)
				s->r[x] = Sx(y, 4);
			else if (op == 7 && y == 0)
			{
				s->c[17] = next;
				next	 = a;
			}
			else if (op >= 8)
			{
				uint16_t v = op >= 12 ? control(s, x) : a, mask = 1u << y;
				switch (op & 3)
				{
					case 0:
						v &= ~mask;
						break;
					case 1:
						v |= mask;
						break;
					case 2:
						v ^= mask;
						break;
					case 3:
						s->flags = (s->flags & ~F_Z) | ((v & mask) ? 0 : F_Z);
						break;
				}
				if ((op & 3) != 3)
				{
					if (op >= 12)
					{
						SetControl(s, x, v, &next);
						*ctl = 1;
					}
					else
					{
						s->r[x]	 = v;
						s->flags = (s->flags & ~F_Z) | (v ? 0 : F_Z);
					}
				}
			}
			else
				goto unsupported;
			break;
		case 11:
			if (op < 8 && !(x & 1))
			{
				if (op == 0)
				{
					if (y & 1)
						goto unsupported;
					PutPair(s, x, Arithmetic32(s, Pair(s, y), 0x8000, 0, 0, 0));
				}
				else if (op == 1)
					Arithmetic32(s, Pair(s, x), (uint32_t)Sx(y, 4), 1, 1, 1);
				else if (op <= 5)
					PutPair(s, x, Shift32(s, Pair(s, x), y, op));
				else
				{
					if (y & 1)
						goto unsupported;
					PutPair(s, x, Arithmetic32(s, Pair(s, x), Pair(s, y), op == 7, 0, !!(s->flags & F_C)));
				}
			}
			else if ((w & 0xfe00) == 0xb800)
				s->r[y] = control(s, (w >> 4) & 31);
			else if ((w & 0xfe00) == 0xba00)
			{
				SetControl(s, (w >> 4) & 31, b, &next);
				*ctl = 1;
			}
			else if ((w & 0xff00) == 0xbc00)
				s->r[x] = b;
			else if (w == 0xbf01)
				next = s->c[17];
			else if (w == 0xbf02)
			{
				next	= s->c[18];
				*ctl	= 1;
				s->c[2] = (s->c[2] & ~0x8000u) | ((s->c[2] & 0x4000) << 1);
				s->c[3] = (s->c[3] & ~0xc000u) | ((s->c[3] & 0x3000) << 2);
			}
			else
				goto unsupported;
			break;
		case 12:
			if (w != 0xcf00)
				goto unsupported;
			break;
		case 13:
		{
			unsigned n = (w >> 8) & 7;
			uint16_t v = op & 8 ? (s->c[n] & 255) | (w << 8) : (s->c[n] & 0xff00) | (w & 255);
			SetControl(s, n, v, &next);
			*ctl = 1;
			break;
		}
		case 14:
			if ((op == 2 || op == 3 || op == 10 || op == 11) && !(w & 0x11))
			{
				unsigned dest  = op & 8 ? 2 : 0;
				uint16_t hi	   = op & 1 ? s->r[x + 1] - s->r[y + 1] : s->r[x + 1] + s->r[y + 1];
				s->r[dest]	   = op & 1 ? a - b : a + b;
				s->r[dest + 1] = hi;
			}
			else if (op == 4 || op == 12)
			{
				int32_t product = (int32_t)(int16_t)a * (int16_t)b;
				PutPair(s, op == 4 ? 0 : 2, (uint32_t)product);
				s->flags = (s->flags & ~(F_V | F_C | F_GE)) | (product >= 0 ? F_GE : 0);
			}
			else
				goto unsupported;
			break;
		default:
			goto unsupported;
	}
	if (s->fault)
		return 0;
	s->pc = next;
	++s->instructions;
	return 1;
unsupported:
	s->fault	= 1;
	s->fault_pc = pc;
	s->fault_op = w;
	return 0;
}

int Zsp400_Step(ZSP400* s)
{
	int ctl = 0;

	return StepFull(s, NULL, NULL, 0, &ctl);
}

/* The hot instruction forms, executed inline; anything else (and anything that
 * can fault) is handed to StepFull, which starts over from the fetch. Both must
 * leave exactly the same state, which tests/zsp_diff.c checks against the
 * original interpreter. Only called when Tick has already run (or has nothing
 * to do), and not halted. */
ZSP_INLINE int StepFast(ZSP400* s, uint8_t* pm, uint8_t* dm, int pf, int* ctl)
{
	uint16_t pc = s->pc, w, next;
	unsigned top, op, x, y;

	if (s->fault)
		return 0;
	if (pf && pc < 0x4000)
		w = (uint16_t)(pm[2u * pc] | pm[2u * pc + 1] << 8);
	else
		return StepFull(s, pm, dm, 1, ctl);
	next = pc + 1;
	top	 = w >> 12;
	op	 = (w >> 8) & 15;
	x	 = (w >> 4) & 15;
	y	 = w & 15;
	switch (top)
	{
		case 0:
			next = pc + Sx(w, 12);
			break;
		case 1:
			s->c[17] = next;
			next	 = pc + 2 * Sx(w, 12);
			break;
		case 2:
			s->r[op] = (s->r[op] & 0xff00) | (w & 255);
			break;
		case 3:
			s->r[op] = (s->r[op] & 255) | (w << 8);
			break;
		case 4:
		{
			int take;
			if (op < 10)
			{
				static const uint16_t mask[5] = {F_Z, F_GE, F_GT, F_V, F_C};

				take = ((s->flags & mask[op >> 1]) != 0) ^ (int)(op & 1);
			}
			else if (op >= 12)
			{
				static const uint8_t counter[4] = {25, 26, 5, 6};

				take = s->c[counter[op - 12]]-- != 0;
			}
			else
				return StepFull(s, pm, dm, 1, ctl);
			if (take)
				next = pc + (op >= 12 ? (int)(w & 255) - 256 : Sx(w, 8));
			break;
		}
		case 6:
		case 7:
			if (op < 8)
			{
				uint16_t addr = s->r[y] + Sx(op, 3);
				int program	  = !!(s->c[15] & (top == 7 ? 32 : 16));

				if (!program && dm && addr < 0xa000 && !(s->c[15] & 1))
				{
					uint8_t* p = dm + 2u * addr;

					if (top == 7)
						s->r[x] = (uint16_t)(p[0] | p[1] << 8);
					else
					{
						++g_stores;
						p[0] = (uint8_t)s->r[x];
						p[1] = (uint8_t)(s->r[x] >> 8);
					}
					break;
				}
			}
			if (!MemOp(s, pm, dm, top, op, x, y, s->r[x], s->r[y]))
				return StepFull(s, pm, dm, 1, ctl);
			break;
		case 5:
			if (!Mac(s, w, op, x, y, s->r[x], s->r[y]))
				return StepFull(s, pm, dm, 1, ctl);
			break;
		case 8:
		{
			uint16_t a = s->r[x], b = s->r[y];

			switch (op)
			{
				case 0:
					s->r[x] = Arithmetic(s, a, b, 0, 0);
					break;
				case 1:
					Arithmetic(s, a, b, 1, 1);
					break;
				case 2:
				case 3:
				case 4:
				case 5:
					s->r[x] = Shift16(s, a, b, op);
					break;
				case 6:
					s->r[x] = Arithmetic(s, a, b, 1, 0);
					break;
				case 15:
					s->r[x] = Arithmetic(s, 0, b, 1, 0);
					break;
				case 8:
				case 9:
				case 10:
				case 11:
				{
					uint32_t v = op == 8 ? a & b : op == 9 ? a | b : op == 10 ? a ^ b : (uint16_t)~b;

					s->r[x] = v;
					flags(s, (int16_t)v, v, 0);
					s->flags &= ~F_V;
					break;
				}
				default:
					return StepFull(s, pm, dm, 1, ctl);
			}
			break;
		}
		case 10:
			if (op == 0)
				s->r[x] = Arithmetic(s, s->r[x], (uint16_t)Sx(y, 4), 0, 0);
			else if (op == 1)
				Arithmetic(s, s->r[x], (uint16_t)Sx(y, 4), 1, 1);
			else if (op >= 2 && op <= 5)
				s->r[x] = Shift16(s, s->r[x], y, op);
			else if (op == 6)
				s->r[x] = Sx(y, 4);
			else
				return StepFull(s, pm, dm, 1, ctl);
			break;
		case 14:
			if ((op == 2 || op == 3 || op == 10 || op == 11) && !(w & 0x11))
			{
				unsigned dest  = op & 8 ? 2 : 0;
				uint16_t hi	   = op & 1 ? s->r[x + 1] - s->r[y + 1] : s->r[x + 1] + s->r[y + 1];
				uint16_t lo	   = op & 1 ? s->r[x] - s->r[y] : s->r[x] + s->r[y];

				s->r[dest]	   = lo;
				s->r[dest + 1] = hi;
			}
			else
				return StepFull(s, pm, dm, 1, ctl);
			break;
		default:
			return StepFull(s, pm, dm, 1, ctl);
	}
	if (s->fault)
		return 0;
	s->pc = next;
	++s->instructions;
	return 1;
}

/* One step, for the recompiler: same state as the fast loop leaves, with the
 * program SRAM mapped (the caller checked). */
int Zsp400_ExecFast(ZSP400* s, uint8_t* pm, uint8_t* dm, int* ctl)
{
	return StepFast(s, pm, dm, 1, ctl);
}

typedef struct
{
	uint16_t r[16], c[32], pc, flags;
} SpinSnap;

static inline void SnapTake(const ZSP400* s, SpinSnap* n)
{
	memcpy(n->r, s->r, sizeof n->r);
	memcpy(n->c, s->c, sizeof n->c);
	n->pc	 = s->pc;
	n->flags = s->flags;
}

/* The counts of running timers are left out: they change while a loop spins,
 * and the skip in Zsp400_Run accounts for them. */
static inline int SnapSame(const ZSP400* s, const SpinSnap* n, const unsigned* active)
{
	if (n->pc != s->pc || n->flags != s->flags || memcmp(n->r, s->r, sizeof n->r))
		return 0;
	for (unsigned k = 0; k < 32; k++)
		if (s->c[k] != n->c[k] && !((k == 23 && active[0]) || (k == 24 && active[1])))
			return 0;
	return 1;
}

/* True when a Tick can only advance the timers: not halted, no interrupt that
 * could be taken. Everything it reads is only changed by control register
 * writes (which the step reports in *ctl) or by the host between runs. */
static int Quiet(const ZSP400* s)
{
	return !(s->c[15] & 0xe000) && !s->fault && (!(s->c[2] & 0x8000) || !(s->c[9] & s->c[2] & 0x3fff));
}

/* Marks the running timers in `active` and returns how many Ticks can pass
 * before one of them expires (UINT64_MAX when none runs). */
static uint64_t TimerWindow(const ZSP400* s, unsigned* active)
{
	uint64_t window = UINT64_MAX;

	for (unsigned i = 0; i < 2; i++)
	{
		unsigned t = (s->c[1] >> (8 * i)) & 255;
		unsigned threshold, divider;
		uint64_t ticks;

		active[i] = (t & 128) && s->c[23 + i];
		if (!active[i])
			continue;
		threshold = (t & 63) + 1;
		divider	  = s->timer_div[i];
		ticks	  = threshold > divider + 1 ? threshold - divider - 1 : 0;
		if (ticks < window)
			window = ticks;
	}
	return window;
}

/* The core went round the same loop since the snapshot (`lap` steps ago):
 * passes over as many whole laps as fit in `left`, stopping short of any
 * timer reaching zero (that raises an interrupt). Running timers advance as
 * if they had been ticked; returns whether anything was skipped. */
static int SpinSkip(ZSP400* s, const unsigned* active, uint64_t lap, uint64_t* left)
{
	uint64_t room = *left;
	uint64_t steps;

	for (unsigned i = 0; i < 2; i++)
	{
		unsigned threshold = ((s->c[1] >> (8 * i)) & 63) + 1;

		if (!active[i])
			continue;
		if (s->timer_div[i] >= threshold)
			return 0;
		if ((uint64_t)s->c[23 + i] * threshold - s->timer_div[i] - 1 < room)
			room = (uint64_t)s->c[23 + i] * threshold - s->timer_div[i] - 1;
	}
	steps = (room / lap) * lap;
	if (!steps)
		return 0;
	for (unsigned i = 0; i < 2; i++)
	{
		unsigned threshold = ((s->c[1] >> (8 * i)) & 63) + 1;
		uint64_t total;

		if (!active[i])
			continue;
		total = s->timer_div[i] + steps;
		s->timer_div[i] = (uint8_t)(total % threshold);
		s->c[23 + i] -= (uint16_t)(total / threshold);
	}
	*left -= steps;
	s->instructions += steps;
	return 1;
}

/* Same as calling Zsp400_Step up to `budget` times, stopping at the first one
 * that returns 0, but faster: SRAM accesses skip the callback, Tick is skipped
 * while it has nothing to do, and a halted core whose timers are stopped is not
 * stepped one clock at a time (nothing can change until the host acts, so the
 * rest of the budget is skipped). */
uint64_t Zsp400_Run(ZSP400* s, uint8_t* program_sram, uint8_t* data_sram, uint64_t budget)
{
	uint64_t left = budget;
	/* Spin detection: with nothing storing and nothing external changing,
	 * the same state twice means the same loop for ever. */
	SpinSnap snap;
	uint64_t since = 0, next_compare = 16, limit = 64, snap_stores = 0, snap_reads = 0;
	int have_snap = 0, spun = 0;

	while (left)
	{
		unsigned active[2] = {0, 0};
		uint64_t window	   = Quiet(s) ? TimerWindow(s, active) : 0;

		if (window)
		{
			int ctl			= 0, resync = 0;
			uint64_t stop_at = window < left ? left - window : 0;

			/* Tick would keep flags bit 2 equal to "an interrupt is pending". */
			s->flags = (s->flags & ~4u) | (s->c[9] ? 4 : 0);
			int pf = program_sram && (!(s->c[15] & 2) || (s->c[15] & 0x400));

			if (g_recompiler && pf && data_sram && Zsp400Jit_Available())
			{
				int status	   = 0;
				uint64_t steps = left - stop_at;
				uint64_t used  = Zsp400Jit_Segment(s, program_sram, data_sram, active, steps, &status);

				left -= used;
				if (status == ZJ_STATUS_FAULT)
					return budget - left;
				have_snap = 0;
				continue;
			}
			if (!have_snap)
			{
				SnapTake(s, &snap);
				snap_stores = g_stores;
				snap_reads	 = g_timer_reads;
				since		 = 0;
				next_compare = 16;
				have_snap	 = 1;
			}
			while (left > stop_at && !ctl && !resync)
			{
				--left;
				s->timer_div[0] += active[0];
				s->timer_div[1] += active[1];
				if (!StepFast(s, program_sram, data_sram, pf, &ctl))
					return budget - left;
				++since;
				if (spun)
					continue;
				if (g_stores != snap_stores || g_timer_reads != snap_reads)
				{
					SnapTake(s, &snap);
					snap_stores	 = g_stores;
					snap_reads	 = g_timer_reads;
					since		 = 0;
					next_compare = 16;
				}
				else if (s->pc == snap.pc && since >= next_compare)
				{
					if (SnapSame(s, &snap, active) && SpinSkip(s, active, since, &left))
					{
						spun   = 1;
						resync = 1;
					}
					else
						next_compare = since + 16;
				}
				if (!spun && since >= limit)
				{
					SnapTake(s, &snap);
					since		 = 0;
					next_compare = 16;
					limit		 = limit < 4096 ? limit * 2 : limit;
				}
			}
			continue;
		}
		--left;
		++since;
		{
			int ctl = 0;

			if (!StepFull(s, program_sram, data_sram, 0, &ctl))
				break;
		}
		if ((s->c[15] & 0x6000) && !s->fault)
		{
			/* Halted: the timers are the only thing left that moves. */
			if (!((s->c[1] & 0x0080) && s->c[23]) && !((s->c[1] & 0x8000) && s->c[24]))
				break; /* the Tick above already ran, and more would change nothing */
		}
	}
	return budget - left;
}
