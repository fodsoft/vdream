// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "zsp400_jit.h"
#include "../platform.h"
#include <stddef.h>

#if !defined(HOST_X64)

int Zsp400Jit_Available(void)
{
	return 0;
}
void Zsp400Jit_Flush(void)
{
}
uint64_t Zsp400Jit_Segment(ZSP400* s, uint8_t* pm, uint8_t* dm, const unsigned* active, uint64_t steps, int* status)
{
	(void)s;
	(void)pm;
	(void)dm;
	(void)active;
	(void)steps;
	*status = ZJ_STATUS_RAN;
	return 0;
}
void Zsp400Jit_GetStats(ZjStats* out)
{
	*out = (ZjStats){0};
}

#else

#	include "../jit/emit_internal.h"
#	include <stdlib.h>
#	include <string.h>

/* Guest state lives in the ZSP400 struct, which RBX points at. Only the status
 * flags are cached (in BP); everything else is read and written in place, so a
 * helper or an exit never has anything to write back but the flags.
 *
 * Registers: RBX state, RBP flags, R12 steps left, R13 data SRAM, R14 program
 * SRAM, R15 context (block table first). RAX, RCX, RDX are scratch; nothing but
 * the SRAM pointers, the flags and the step count survives from one guest
 * instruction to the next. */

enum
{
	RAX = 0,
	RCX = 1,
	RDX = 2,
	RBX = 3,
	RSP = 4,
	RBP = 5,
	RSI = 6,
	RDI = 7,
	R12 = 12,
	R13 = 13,
	R14 = 14,
	R15 = 15
};

enum
{
	CC_O	= 0,
	CC_B	= 2,
	CC_AE	= 3,
	CC_E	= 4,
	CC_NE	= 5,
	CC_S	= 8,
	CC_L	= 12
};

enum
{
	ZJ_TABLE = 0x4000,
	ZJ_TAB_N = 0x8c6, /* x86 flags masked with 0x8c5 */
	ZJ_MAXN	 = 32,
	ZJ_POOL	 = 16 << 20
};

enum
{
	T_ADD,
	T_SUB,
	T_CMP,
	T_LOGIC,
	T_SHIFT,
	T_COUNT
};

enum
{
	REASON_GO = 1, /* continue at s->pc */
	REASON_SHORT,  /* fewer steps left than the block at s->pc is long */
	REASON_ONE,	   /* the instruction at s->pc is to be run by the interpreter */
	REASON_AFTER,  /* a helper asked to leave after its instruction */
	REASON_FAULT,
	REASON_DONE /* steps used up exactly; s->pc is the next instruction */
};

enum
{
	F_Z	 = 8,
	F_GT = 16,
	F_GE = 32,
	F_C	 = 64,
	F_V	 = 1024
};

typedef struct
{
	void* blocks[ZJ_TABLE]; /* first: translated code indexes it through R15 */
	uint16_t tab[T_COUNT][ZJ_TAB_N];
	ZSP400* s;
	uint8_t* pm;
	uint8_t* dm;
	int64_t steps;
	void* target;
	uint8_t bad[ZJ_TABLE];
} ZjCtx;

#	define OFF_R(i) ((int)offsetof(ZSP400, r) + 2 * (i))
#	define OFF_C(i) ((int)offsetof(ZSP400, c) + 2 * (i))
#	define OFF_PC ((int)offsetof(ZSP400, pc))
#	define OFF_FLAGS ((int)offsetof(ZSP400, flags))
#	define OFF_SHADOW ((int)offsetof(ZSP400, shadow))
#	define OFF_TAB(t) ((int)offsetof(ZjCtx, tab) + (t) * ZJ_TAB_N * 2)

static struct
{
	ZjCtx* ctx;
	jit_pool pool;
	int ready, failed;
	uint8_t* tramp;
	uint8_t* go_stub;
	uint8_t* exit_common;
	uint32_t key;
	uint64_t gen;
	uint8_t* pm;
	ZjStats stats;
} g;

static uint8_t* g_pm;
static uint8_t* g_dm;
static uint64_t g_gen_seen;

/* ---- x86-64 encoding ------------------------------------------------- */

typedef struct
{
	int base, index, scale, disp;
} XM;

static XM mem(int base, int disp)
{
	XM m = {base, -1, 0, disp};
	return m;
}
static XM memx(int base, int index, int scale, int disp)
{
	XM m = {base, index, scale, disp};
	return m;
}
static const XM NOM = {0, -1, 0, 0};

#	define OP1(a) (const uint8_t[]){a}, 1
#	define OP2(a, c) (const uint8_t[]){a, c}, 2

static void x_op(jit_buf* b, int pfx, int w, const uint8_t* op, int nop, int reg, int rm, XM m)
{
	int rex = 0x40 | (w ? 8 : 0) | ((reg & 8) ? 4 : 0);

	if (rm >= 0)
		rex |= (rm & 8) ? 1 : 0;
	else
		rex |= ((m.index >= 0 && (m.index & 8)) ? 2 : 0) | ((m.base & 8) ? 1 : 0);
	if (pfx)
		jit_e8(b, (uint8_t)pfx);
	if (rex != 0x40)
		jit_e8(b, (uint8_t)rex);
	for (int i = 0; i < nop; i++)
		jit_e8(b, op[i]);
	if (rm >= 0)
	{
		jit_e8(b, (uint8_t)(0xc0 | ((reg & 7) << 3) | (rm & 7)));
		return;
	}
	int sib = m.index >= 0 || (m.base & 7) == 4;
	int mod = (m.disp == 0 && (m.base & 7) != 5) ? 0 : (m.disp >= -128 && m.disp <= 127) ? 1 : 2;

	jit_e8(b, (uint8_t)((mod << 6) | ((reg & 7) << 3) | (sib ? 4 : (m.base & 7))));
	if (sib)
		jit_e8(b, (uint8_t)((m.scale << 6) | ((m.index >= 0 ? (m.index & 7) : 4) << 3) | (m.base & 7)));
	if (mod == 1)
		jit_e8(b, (uint8_t)m.disp);
	else if (mod == 2)
		jit_e32(b, (uint32_t)m.disp);
}

static void e16(jit_buf* b, uint16_t v)
{
	jit_e8(b, (uint8_t)v);
	jit_e8(b, (uint8_t)(v >> 8));
}

static void x_movzx16_m(jit_buf* b, int r, XM m)
{
	x_op(b, 0, 0, OP2(0x0f, 0xb7), r, -1, m);
}
static void x_movzx16_r(jit_buf* b, int r, int src)
{
	x_op(b, 0, 0, OP2(0x0f, 0xb7), r, src, NOM);
}
static void x_movsx16_m(jit_buf* b, int r, XM m)
{
	x_op(b, 0, 0, OP2(0x0f, 0xbf), r, -1, m);
}
static void x_st16(jit_buf* b, XM m, int r)
{
	x_op(b, 0x66, 0, OP1(0x89), r, -1, m);
}
static void x_ld32(jit_buf* b, int r, XM m)
{
	x_op(b, 0, 0, OP1(0x8b), r, -1, m);
}
static void x_st32(jit_buf* b, XM m, int r)
{
	x_op(b, 0, 0, OP1(0x89), r, -1, m);
}
static void x_ld64(jit_buf* b, int r, XM m)
{
	x_op(b, 0, 1, OP1(0x8b), r, -1, m);
}
static void x_st64(jit_buf* b, XM m, int r)
{
	x_op(b, 0, 1, OP1(0x89), r, -1, m);
}
static void x_mov_rr32(jit_buf* b, int dst, int src)
{
	x_op(b, 0, 0, OP1(0x89), src, dst, NOM);
}
static void x_mov_rr64(jit_buf* b, int dst, int src)
{
	x_op(b, 0, 1, OP1(0x89), src, dst, NOM);
}
static void x_st16_i(jit_buf* b, XM m, uint16_t imm)
{
	x_op(b, 0x66, 0, OP1(0xc7), 0, -1, m);
	e16(b, imm);
}
static void x_st8_i(jit_buf* b, XM m, uint8_t imm)
{
	x_op(b, 0, 0, OP1(0xc6), 0, -1, m);
	jit_e8(b, imm);
}
static void x_mov_i32(jit_buf* b, int r, uint32_t imm)
{
	if (r & 8)
		jit_e8(b, 0x41);
	jit_e8(b, (uint8_t)(0xb8 + (r & 7)));
	jit_e32(b, imm);
}
static void x_mov_i64(jit_buf* b, int r, uint64_t imm)
{
	jit_e8(b, (uint8_t)(0x48 | ((r & 8) ? 1 : 0)));
	jit_e8(b, (uint8_t)(0xb8 + (r & 7)));
	jit_e64(b, imm);
}

enum
{
	A_ADD = 0,
	A_OR  = 1,
	A_AND = 4,
	A_SUB = 5,
	A_XOR = 6,
	A_CMP = 7
};

/* Register <- register op memory/register; `a` is the /digit of the group-1
 * opcodes, whose "r, r/m" forms are 03, 0B, 23, 2B, 33, 3B. */
static void x_alu16_m(jit_buf* b, int a, int r, XM m)
{
	x_op(b, 0x66, 0, OP1(0x03 + 8 * a), r, -1, m);
}
static void x_alu32_rr(jit_buf* b, int a, int dst, int src)
{
	x_op(b, 0, 0, OP1(0x03 + 8 * a), dst, src, NOM);
}
static void x_alu16_rr(jit_buf* b, int a, int dst, int src)
{
	x_op(b, 0x66, 0, OP1(0x03 + 8 * a), dst, src, NOM);
}
static void x_alu_i(jit_buf* b, int a, int bits, int rm, int32_t imm)
{
	int small = imm >= -128 && imm <= 127 && bits != 16;

	x_op(b, bits == 16 ? 0x66 : 0, bits == 64, OP1(small ? 0x83 : 0x81), a, rm, NOM);
	if (small)
		jit_e8(b, (uint8_t)imm);
	else if (bits == 16)
		e16(b, (uint16_t)imm);
	else
		jit_e32(b, (uint32_t)imm);
}
static void x_test16_i_m(jit_buf* b, XM m, uint16_t imm)
{
	x_op(b, 0x66, 0, OP1(0xf7), 0, -1, m);
	e16(b, imm);
}
static void x_test16_i_r(jit_buf* b, int r, uint16_t imm)
{
	x_op(b, 0x66, 0, OP1(0xf7), 0, r, NOM);
	e16(b, imm);
}
static void x_test32_i_r(jit_buf* b, int r, uint32_t imm)
{
	x_op(b, 0, 0, OP1(0xf7), 0, r, NOM);
	jit_e32(b, imm);
}
static void x_test32_rr(jit_buf* b, int a, int c)
{
	x_op(b, 0, 0, OP1(0x85), c, a, NOM);
}
static void x_test16_rr(jit_buf* b, int a, int c)
{
	x_op(b, 0x66, 0, OP1(0x85), c, a, NOM);
}
static void x_lea32(jit_buf* b, int r, XM m)
{
	x_op(b, 0, 0, OP1(0x8d), r, -1, m);
}
static void x_shift_i(jit_buf* b, int digit, int bits, int r, int imm)
{
	x_op(b, bits == 16 ? 0x66 : 0, bits == 64, OP1(0xc1), digit, r, NOM);
	jit_e8(b, (uint8_t)imm);
}
/* Shift by CL. */
static void x_shift_cl(jit_buf* b, int digit, int bits, int r)
{
	x_op(b, bits == 16 ? 0x66 : 0, 0, OP1(0xd3), digit, r, NOM);
}
static void x_neg32(jit_buf* b, int r)
{
	x_op(b, 0, 0, OP1(0xf7), 3, r, NOM);
}
static void x_neg64(jit_buf* b, int r)
{
	x_op(b, 0, 1, OP1(0xf7), 3, r, NOM);
}
static void x_alu64_rr(jit_buf* b, int a, int dst, int src)
{
	x_op(b, 0, 1, OP1(0x03 + 8 * a), dst, src, NOM);
}
static void x_movsxd(jit_buf* b, int dst, int src)
{
	x_op(b, 0, 1, OP1(0x63), dst, src, NOM);
}
static void x_movsx8_m64(jit_buf* b, int dst, XM m)
{
	x_op(b, 0, 1, OP2(0x0f, 0xbe), dst, -1, m);
}
static void x_movzx8_r(jit_buf* b, int dst, int src)
{
	x_op(b, 0, 0, OP2(0x0f, 0xb6), dst, src, NOM);
}
static void x_setcc(jit_buf* b, int cc, int r)
{
	x_op(b, 0, 0, OP2(0x0f, 0x90 | cc), 0, r, NOM);
}
static void x_cmov(jit_buf* b, int cc, int dst, int src)
{
	x_op(b, 0, 0, OP2(0x0f, 0x40 | cc), dst, src, NOM);
}
static void x_st8(jit_buf* b, XM m, int r)
{
	x_op(b, 0, 0, OP1(0x88), r, -1, m);
}
static void x_not16(jit_buf* b, int r)
{
	x_op(b, 0x66, 0, OP1(0xf7), 2, r, NOM);
}
static void x_imul32(jit_buf* b, int dst, int src)
{
	x_op(b, 0, 0, OP2(0x0f, 0xaf), dst, src, NOM);
}
static int x_jcc(jit_buf* b, int cc)
{
	jit_e8(b, 0x0f);
	jit_e8(b, (uint8_t)(0x80 | cc));
	jit_e32(b, 0);
	return (int)b->pos - 4;
}
static int x_jmp(jit_buf* b)
{
	jit_e8(b, 0xe9);
	jit_e32(b, 0);
	return (int)b->pos - 4;
}
static void x_patch(jit_buf* b, int at, int target)
{
	int32_t rel = target - (at + 4);

	if (!b->overflow && at >= 0 && (size_t)at + 4 <= b->cap)
		memcpy(b->base + at, &rel, 4);
}
static void x_jmp_to(jit_buf* b, int target)
{
	x_patch(b, x_jmp(b), target);
}
static void x_jmp_abs(jit_buf* b, const uint8_t* target)
{
	/* Same pool: the displacement fits. */
	int32_t rel = (int32_t)(target - (b->base + b->pos + 5));

	jit_e8(b, 0xe9);
	jit_e32(b, (uint32_t)rel);
}
static void x_jcc_abs(jit_buf* b, int cc, const uint8_t* target)
{
	int32_t rel = (int32_t)(target - (b->base + b->pos + 6));

	jit_e8(b, 0x0f);
	jit_e8(b, (uint8_t)(0x80 | cc));
	jit_e32(b, (uint32_t)rel);
}
static void x_jmp_m(jit_buf* b, XM m)
{
	x_op(b, 0, 0, OP1(0xff), 4, -1, m);
}
static void x_call_r(jit_buf* b, int r)
{
	x_op(b, 0, 0, OP1(0xff), 2, r, NOM);
}
static void x_push(jit_buf* b, int r)
{
	if (r & 8)
		jit_e8(b, 0x41);
	jit_e8(b, (uint8_t)(0x50 + (r & 7)));
}
static void x_pop(jit_buf* b, int r)
{
	if (r & 8)
		jit_e8(b, 0x41);
	jit_e8(b, (uint8_t)(0x58 + (r & 7)));
}
static void x_movdqu_ld(jit_buf* b, int xmm, XM m)
{
	x_op(b, 0xf3, 0, OP2(0x0f, 0x6f), xmm, -1, m);
}
static void x_movdqu_st(jit_buf* b, XM m, int xmm)
{
	x_op(b, 0xf3, 0, OP2(0x0f, 0x7f), xmm, -1, m);
}

/* ---- interpreter bridge ---------------------------------------------- */

/* Runs the instruction at s->pc with the interpreter's own code. Returns 0 when
 * the core stopped (pc untouched), 2 when the translations are stale or a
 * control register changed, else 1. */
static uint32_t zj_exec1(ZSP400* s)
{
	int ctl			= 0;
	uint64_t insns	= s->instructions;
	int ok			= Zsp400_ExecFast(s, g_pm, g_dm, &ctl);

	s->instructions = insns;
	if (!ok)
		return 0;
	return (ctl || g_zsp_code_gen != g_gen_seen) ? 2 : 1;
}

/* ---- translation ----------------------------------------------------- */

enum
{
	K_NORM,
	K_COND,
	K_END,
	K_EXIT
};

static int Sx(unsigned n, unsigned bits)
{
	return (int)(n & ((1u << bits) - 1)) - ((n & (1u << (bits - 1))) ? (1 << bits) : 0);
}

/* Control registers whose writes the interpreter's loop has to see: timers,
 * interrupt state, the flags. */
static int mtc_exit(unsigned n)
{
	return n == 1 || n == 2 || n == 3 || n == 4 || n == 8 || n == 9 || n == 23 || n == 24;
}

static int classify(uint16_t w, uint16_t c14)
{
	unsigned top = w >> 12, op = (w >> 8) & 15, x = (w >> 4) & 15, y = w & 15;

	switch (top)
	{
		case 0:
		case 1:
			return K_END;
		case 2:
		case 3:
		case 5:
		case 8:
		case 9:
		case 14:
			return K_NORM;
		case 4:
			return (op < 10 || op >= 12) ? K_COND : K_EXIT;
		case 6:
		case 7:
			if (op == 8 || op == 11)
			{
				if (x == 15)
					return K_EXIT;
			}
			else if (op == 12 || op == 13)
			{
				if (y == 15)
					return K_EXIT;
			}
			if (op >= 8 && op != 12 && y <= 12 && (c14 & (top == 7 ? 1 : 2)))
				return K_EXIT;
			return K_NORM;
		case 10:
			if (op == 7)
				return y == 0 ? K_END : K_EXIT;
			return op >= 12 ? K_EXIT : K_NORM;
		case 11:
			if (op < 8 && !(x & 1))
				return K_NORM;
			if ((w & 0xfe00) == 0xb800 || (w & 0xff00) == 0xbc00)
				return K_NORM;
			if ((w & 0xfe00) == 0xba00)
			{
				unsigned n = (w >> 4) & 31;

				return n == 16 ? K_END : mtc_exit(n) ? K_EXIT : K_NORM;
			}
			return w == 0xbf01 ? K_END : K_EXIT;
		case 12:
			return w == 0xcf00 ? K_NORM : K_EXIT;
		case 13:
		{
			unsigned n = (w >> 8) & 7;

			return (n >= 5 && n <= 7) ? K_NORM : K_EXIT;
		}
		default:
			return K_EXIT;
	}
}

enum
{
	ST_SHORT,
	ST_EXITONE, /* leave before the instruction at pc, which is counted */
	ST_TAKEN,
	ST_SLOW,
	ST_STATUS,
	ST_STEPEND
};

typedef struct
{
	int kind;
	int at;
	int back;
	int k;
	uint16_t pc;
	uint16_t target;
} Stub;

typedef struct
{
	jit_buf* b;
	int n, stepwise, entry;
	uint16_t start, c0, c14;
	Stub stubs[ZJ_MAXN * 4 + 8];
	int nstub;
	int slow_at[8], nslow;
} Tr;

static int refund_done(const Tr* t, int k)
{
	return t->stepwise ? 0 : t->n - (k + 1);
}
static int refund_unexec(const Tr* t, int k)
{
	return t->stepwise ? 1 : t->n - k;
}

static void add_stub(Tr* t, int kind, int at, int k, uint16_t pc, uint16_t target, int back)
{
	if (t->nstub < (int)(sizeof t->stubs / sizeof t->stubs[0]))
	{
		Stub* s = &t->stubs[t->nstub++];

		s->kind	  = kind;
		s->at	  = at;
		s->k	  = k;
		s->pc	  = pc;
		s->target = target;
		s->back	  = back;
	}
	else
		t->b->overflow = true;
}

static void emit_refund(Tr* t, int r)
{
	if (r > 0)
		x_alu_i(t->b, A_ADD, 64, R12, r);
}

static void emit_exit(Tr* t, int reason)
{
	x_mov_i32(t->b, RAX, (uint32_t)reason);
	x_jmp_abs(t->b, g.exit_common);
}

/* Continue at a known pc: the table holds either the translation or a stub that
 * leaves with the pc in AX. */
static void emit_goto_static(Tr* t, uint16_t target)
{
	jit_buf* b = t->b;

	if (target >= ZJ_TABLE)
	{
		x_st16_i(b, mem(RBX, OFF_PC), target);
		emit_exit(t, REASON_GO);
		return;
	}
	x_mov_i32(b, RAX, target);
	x_jmp_m(b, memx(R15, RAX, 3, 0));
}

/* Target pc in EAX (zero-extended). */
static void emit_goto_dyn(Tr* t)
{
	jit_buf* b = t->b;

	x_alu_i(b, A_CMP, 32, RAX, ZJ_TABLE);
	x_jcc_abs(b, CC_AE, g.go_stub);
	x_jmp_m(b, memx(R15, RAX, 3, 0));
}

static void emit_call_exec1(Tr* t, uint16_t pc)
{
	jit_buf* b = t->b;

	x_st16_i(b, mem(RBX, OFF_PC), pc);
	x_st16(b, mem(RBX, OFF_FLAGS), RBP);
	x_mov_i64(b, RAX, (uint64_t)(uintptr_t)zj_exec1);
#	ifdef _WIN32
	x_mov_rr64(b, RCX, RBX);
#	else
	x_mov_rr64(b, RDI, RBX);
#	endif
	x_call_r(b, RAX);
	x_movzx16_m(b, RBP, mem(RBX, OFF_FLAGS));
}

/* After a helper: EAX is 0 (the core stopped), 1 or 2. */
static void emit_status_exit(Tr* t, int k)
{
	jit_buf* b = t->b;
	int l;

	emit_refund(t, refund_done(t, k));
	x_test32_rr(b, RAX, RAX);
	l = x_jcc(b, CC_NE);
	emit_exit(t, REASON_FAULT);
	x_patch(b, l, (int)b->pos);
	emit_exit(t, REASON_AFTER);
}

static void flags_from_x86(Tr* t, int tab, uint16_t clear)
{
	jit_buf* b = t->b;

	jit_e8(b, 0x9c); /* pushfq */
	x_pop(b, RCX);
	x_alu_i(b, A_AND, 32, RCX, 0x8c5);
	x_alu_i(b, A_AND, 16, RBP, (uint16_t)~clear);
	x_alu16_m(b, A_OR, RBP, memx(R15, RCX, 1, OFF_TAB(tab)));
}

static void guard_slow(Tr* t, int cc)
{
	if (t->nslow < 8)
		t->slow_at[t->nslow++] = cc == 99 ? x_jmp(t->b) : x_jcc(t->b, cc);
	else
		t->b->overflow = true;
}

/* The common tail of an instruction with guards: the guard failures land in a
 * stub that runs the whole instruction through the interpreter and comes back. */
static void finish_slow(Tr* t, int k, uint16_t pc)
{
	for (int i = 0; i < t->nslow; i++)
		add_stub(t, ST_SLOW, t->slow_at[i], k, pc, 0, (int)t->b->pos);
	t->nslow = 0;
}

static void emit_helper_insn(Tr* t, int k, uint16_t pc)
{
	jit_buf* b = t->b;
	int at;

	emit_call_exec1(t, pc);
	x_alu_i(b, A_CMP, 32, RAX, 1);
	at = x_jcc(b, CC_NE);
	add_stub(t, ST_STATUS, at, k, pc, 0, 0);
}

static void emit_mem(Tr* t, int k, uint16_t pc, uint16_t w)
{
	jit_buf* b	 = t->b;
	unsigned top = w >> 12, op = (w >> 8) & 15, x = (w >> 4) & 15, y = w & 15;
	int load	 = top == 7;
	int pair	 = op == 8 || op == 11;
	int update	 = op >= 8 && op != 12;
	unsigned mask = 1 | (load ? 32 : 16);
	int circ	 = (op == 8 || op == 9 || op == 10) && (y == 14 || y == 15);

	x_movzx16_m(b, RAX, mem(RBX, OFF_R(y)));
	if (op < 8)
	{
		int disp = Sx(op, 3);

		if (disp)
		{
			x_lea32(b, RDX, mem(RAX, disp));
			x_movzx16_r(b, RDX, RDX);
		}
		else
			x_mov_rr32(b, RDX, RAX);
	}
	else if (op == 11)
	{
		x_lea32(b, RDX, mem(RAX, -1));
		x_movzx16_r(b, RDX, RDX);
	}
	else if (op == 12 || op == 13)
	{
		x_movzx16_m(b, RDX, mem(RBX, OFF_R(y + 1)));
		x_alu32_rr(b, A_ADD, RDX, RAX);
		x_movzx16_r(b, RDX, RDX);
	}
	else
		x_mov_rr32(b, RDX, RAX);
	x_test16_i_m(b, mem(RBX, OFF_C(15)), (uint16_t)mask);
	guard_slow(t, CC_NE);
	x_alu_i(b, A_CMP, 32, RDX, pair ? 0x9fff : 0xa000);
	guard_slow(t, CC_AE);
	if (circ)
	{
		/* A circular buffer only matters where the access wraps (or the
		 * pointer would); anywhere else it is a plain access. The wrapping
		 * ones are rare and go through the interpreter's code. */
		int inc2 = op == 9 ? 1 : 2, c = y == 14 ? 19 : 20;
		int ok1, ok2, ok3, ok4, ok5;

		x_test16_i_m(b, mem(RBX, OFF_C(15)), y == 14 ? 8 : 4);
		ok1 = x_jcc(b, CC_E);
		x_movzx16_m(b, RCX, mem(RBX, OFF_C(c + 2)));
		x_mov_rr32(b, 8, RCX);
		x_alu32_rr(b, A_SUB, 8, RAX);
		ok2 = x_jcc(b, 14); /* jle */
		x_alu_i(b, A_CMP, 32, 8, inc2);
		ok3 = x_jcc(b, 15); /* jg */
		x_movzx16_m(b, 9, mem(RBX, OFF_C(c)));
		x_alu32_rr(b, A_CMP, RAX, 9);
		ok4 = x_jcc(b, CC_B);
		x_alu_i(b, A_ADD, 32, 9, 2);
		x_alu32_rr(b, A_CMP, RCX, 9);
		ok5 = x_jcc(b, CC_B);
		guard_slow(t, 99);
		x_patch(b, ok1, (int)b->pos);
		x_patch(b, ok2, (int)b->pos);
		x_patch(b, ok3, (int)b->pos);
		x_patch(b, ok4, (int)b->pos);
		x_patch(b, ok5, (int)b->pos);
	}
	if (load)
	{
		if (pair)
		{
			x_ld32(b, RCX, memx(R13, RDX, 1, 0));
			x_st32(b, mem(RBX, OFF_R(x)), RCX);
		}
		else
		{
			x_movzx16_m(b, RCX, memx(R13, RDX, 1, 0));
			x_st16(b, mem(RBX, OFF_R(x)), RCX);
		}
	}
	else if (pair)
	{
		x_ld32(b, RCX, mem(RBX, OFF_R(x)));
		x_st32(b, memx(R13, RDX, 1, 0), RCX);
	}
	else
	{
		x_movzx16_m(b, RCX, mem(RBX, OFF_R(x)));
		x_st16(b, memx(R13, RDX, 1, 0), RCX);
	}
	if (update)
	{
		if (op == 13)
			x_st16(b, mem(RBX, OFF_R(y)), RDX);
		else
		{
			int inc = op == 8 ? 2 : op == 9 ? 1 : op == 10 ? 2 : op == 11 ? -2 : op == 14 ? -2 : -1;

			x_lea32(b, RCX, mem(RAX, inc));
			x_st16(b, mem(RBX, OFF_R(y)), RCX);
		}
	}
	finish_slow(t, k, pc);
}

/* EAX holds the value being written to control register n. Returns 1 when the
 * block ends here. */
static int emit_mtc_value(Tr* t, int k, uint16_t pc, unsigned n)
{
	jit_buf* b = t->b;

	if (n == 16)
	{
		x_st16(b, mem(RBX, OFF_C(16)), RAX);
		emit_refund(t, refund_done(t, k));
		emit_goto_dyn(t);
		return 1;
	}
	if (n == 15)
	{
		int at;

		/* Halting, or a change of what the program fetch sees, is the interpreter's
		 * business; so are bank swaps' consequences for nothing else, handled here. */
		x_test32_i_r(b, RAX, 0xe000);
		at = x_jcc(b, CC_NE);
		add_stub(t, ST_EXITONE, at, k, pc, 0, 0);
		x_movzx16_m(b, RCX, mem(RBX, OFF_C(15)));
		x_alu32_rr(b, A_XOR, RCX, RAX);
		x_test32_i_r(b, RCX, 0x402);
		at = x_jcc(b, CC_NE);
		add_stub(t, ST_EXITONE, at, k, pc, 0, 0);
		x_test32_i_r(b, RCX, 0x1000);
		at = x_jcc(b, CC_E);
		x_movdqu_ld(b, 0, mem(RBX, OFF_R(2)));
		x_movdqu_ld(b, 1, mem(RBX, OFF_SHADOW));
		x_movdqu_st(b, mem(RBX, OFF_R(2)), 1);
		x_movdqu_st(b, mem(RBX, OFF_SHADOW), 0);
		x_patch(b, at, (int)b->pos);
		x_st16(b, mem(RBX, OFF_C(15)), RAX);
		return 0;
	}
	if (n == 0 || n == 14)
	{
		int at;

		/* Only the bits the translations were made for must stay as they are. */
		x_movzx16_m(b, RCX, mem(RBX, OFF_C(n)));
		x_alu32_rr(b, A_XOR, RCX, RAX);
		x_test32_i_r(b, RCX, n == 0 ? 0x37 : 3);
		at = x_jcc(b, CC_NE);
		add_stub(t, ST_EXITONE, at, k, pc, 0, 0);
	}
	x_st16(b, mem(RBX, OFF_C(n)), RAX);
	return 0;
}

static void x_alu32_m(jit_buf* b, int a, int r, XM m)
{
	x_op(b, 0, 0, OP1(0x03 + 8 * a), r, -1, m);
}

#define F_ALL (F_Z | F_GT | F_GE | F_C | F_V)

/* Shift of the 16-bit (bits 16) or paired 32-bit (bits 32) register x by n in
 * 1..15 (immediate) or by CL; `op` is the guest's 2 lsl, 3 lsr or 5 asr. */
static void emit_shift(Tr* t, int bits, unsigned op, unsigned x, int n, int by_cl)
{
	jit_buf* b = t->b;
	int digit  = op == 2 ? 4 : op == 3 ? 5 : 7;

	if (bits == 16)
		x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
	else
		x_ld32(b, RAX, mem(RBX, OFF_R(x)));
	if (by_cl)
		x_shift_cl(b, digit, bits, RAX);
	else
		x_shift_i(b, digit, bits, RAX, n);
	if (bits == 16)
		x_st16(b, mem(RBX, OFF_R(x)), RAX);
	else
		x_st32(b, mem(RBX, OFF_R(x)), RAX);
	flags_from_x86(t, T_SHIFT, F_ALL);
}

/* Shifts by an immediate count: a count of 0 only sets the flags. */
static int emit_shift_imm(Tr* t, int bits, unsigned op, unsigned x, unsigned n)
{
	jit_buf* b = t->b;

	if (op == 4 || (op == 5 && (t->c0 & 2) && n))
		return 0;
	if (op != 2 && op != 3 && op != 5)
		return 0;
	if (n == 0)
	{
		if (bits == 16)
		{
			x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
			x_test16_rr(b, RAX, RAX);
		}
		else
		{
			x_ld32(b, RAX, mem(RBX, OFF_R(x)));
			x_test32_rr(b, RAX, RAX);
		}
		flags_from_x86(t, T_LOGIC, F_ALL);
		return 1;
	}
	emit_shift(t, bits, op, x, (int)n, 0);
	return 1;
}

/* Shifts by a register: a count of 0 (after masking) is left to the interpreter. */
static int emit_shift_reg(Tr* t, int bits, unsigned op, unsigned x, unsigned y)
{
	jit_buf* b = t->b;

	if (op != 2 && op != 3 && op != 5)
		return 0;
	if (op == 5 && (t->c0 & 2))
		return 0;
	x_movzx16_m(b, RCX, mem(RBX, OFF_R(y)));
	x_alu_i(b, A_AND, 32, RCX, bits == 16 ? 15 : 31);
	guard_slow(t, CC_E);
	emit_shift(t, bits, op, x, 0, 1);
	return 1;
}

/* Bit set / clear / toggle / test on a register (top nibble 10, ops 8..11). */
static void emit_bitop(Tr* t, unsigned op, unsigned x, unsigned y)
{
	jit_buf* b	  = t->b;
	uint16_t mask = (uint16_t)(1u << y);

	x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
	if (op == 8)
		x_alu_i(b, A_AND, 16, RAX, (uint16_t)~mask);
	else if (op == 9)
		x_alu_i(b, A_OR, 16, RAX, mask);
	else if (op == 10)
		x_alu_i(b, A_XOR, 16, RAX, mask);
	else
		x_test16_i_r(b, RAX, mask);
	if (op != 11)
		x_st16(b, mem(RBX, OFF_R(x)), RAX);
	x_setcc(b, CC_E, RCX);
	x_movzx8_r(b, RCX, RCX);
	x_shift_i(b, 4, 32, RCX, 3);
	x_alu_i(b, A_AND, 16, RBP, (uint16_t)~F_Z);
	x_alu16_rr(b, A_OR, RBP, RCX);
}

/* 32-bit ALU forms on register pairs (top nibble 9) that are plain. */
static int emit_pair_alu(Tr* t, unsigned op, unsigned x, unsigned y)
{
	jit_buf* b = t->b;
	int sat	   = (t->c0 & 16) != 0;

	if ((x & 1) || (y & 1))
		return 0;
	switch (op)
	{
		case 0:
		case 6:
		case 15:
			if (sat)
				return 0;
			if (op == 15)
				x_alu32_rr(b, A_XOR, RAX, RAX);
			else
				x_ld32(b, RAX, mem(RBX, OFF_R(x)));
			x_alu32_m(b, op == 0 ? A_ADD : A_SUB, RAX, mem(RBX, OFF_R(y)));
			x_st32(b, mem(RBX, OFF_R(x)), RAX);
			flags_from_x86(t, op == 0 ? T_ADD : T_SUB, F_ALL);
			return 1;
		case 1:
			x_ld32(b, RAX, mem(RBX, OFF_R(x)));
			x_alu32_m(b, A_CMP, RAX, mem(RBX, OFF_R(y)));
			flags_from_x86(t, T_CMP, F_ALL);
			return 1;
		case 8:
		case 9:
		case 10:
			x_ld32(b, RAX, mem(RBX, OFF_R(x)));
			x_alu32_m(b, op == 8 ? A_AND : op == 9 ? A_OR : A_XOR, RAX, mem(RBX, OFF_R(y)));
			x_st32(b, mem(RBX, OFF_R(x)), RAX);
			flags_from_x86(t, T_LOGIC, F_ALL);
			return 1;
		case 11:
			x_ld32(b, RAX, mem(RBX, OFF_R(y)));
			x_op(b, 0, 0, OP1(0xf7), 2, RAX, NOM); /* not eax */
			x_test32_rr(b, RAX, RAX);
			x_st32(b, mem(RBX, OFF_R(x)), RAX);
			flags_from_x86(t, T_LOGIC, F_ALL);
			return 1;
		default:
			return 0;
	}
}

/* Product16 of two guest registers into a 64-bit register. */
static void emit_product(Tr* t, int dst, int ra, int rb, int frac)
{
	jit_buf* b = t->b;

	x_movsx16_m(b, dst, mem(RBX, OFF_R(ra)));
	x_movsx16_m(b, RDX, mem(RBX, OFF_R(rb)));
	x_imul32(b, dst, RDX);
	if (frac)
	{
		x_lea32(b, RDX, memx(dst, dst, 0, 0));
		x_alu_i(b, A_CMP, 32, dst, 0x40000000);
		x_mov_i32(b, RCX, 0x7fffffff);
		x_cmov(b, CC_E, RDX, RCX);
		x_mov_rr32(b, dst, RDX);
	}
	x_movsxd(b, dst, dst);
}

/* The multiply-accumulate family (top nibble 5), for the mode bits the
 * translation was made for. Mirrors Mac() in zsp400.c. */
static int emit_mac(Tr* t, uint16_t w)
{
	jit_buf* b	  = t->b;
	unsigned op	  = (w >> 8) & 15, x = (w >> 4) & 15, y = w & 15;
	unsigned kind = op & 7, dest = op & 8 ? 2 : 0, gb = dest ? 1 : 0;
	int accumulate = kind >= 4 || !(op & 2);
	int frac = (t->c0 & 4) != 0, rnd = (t->c0 & 1) != 0, sat = (t->c0 & 16) != 0, hi = (t->c0 & 33) == 33;

	if (kind == 6 || (kind >= 4 && (w & 0x11)))
		return 0;
	if (!accumulate && frac && rnd)
		return 0; /* the one product that can overflow */
	if (kind < 4)
	{
		emit_product(t, RAX, x, y, frac);
		if (op & 1)
			x_neg64(b, RAX);
	}
	else if (kind == 4)
	{
		emit_product(t, RAX, x, y, frac);
		emit_product(t, 10, x + 1, y + 1, frac);
		x_alu64_rr(b, A_ADD, RAX, 10);
	}
	else if (kind == 5)
	{
		emit_product(t, RAX, x + 1, y + 1, frac);
		emit_product(t, 10, x, y, frac);
		x_alu64_rr(b, A_SUB, RAX, 10);
	}
	else
	{
		emit_product(t, RAX, x, y + 1, frac);
		emit_product(t, 10, x + 1, y, frac);
		x_alu64_rr(b, A_ADD, RAX, 10);
	}
	if (rnd)
		x_alu_i(b, A_ADD, 64, RAX, 0x8000);
	if (!accumulate)
	{
		/* No old value: nothing can overflow, only the sign of the result shows. */
		x_mov_rr32(b, 11, RAX);
		if (hi)
			x_alu_i(b, A_AND, 32, 11, (int32_t)0xffff0000);
		x_st32(b, mem(RBX, OFF_R(dest)), 11);
		x_test32_rr(b, 11, 11);
		x_setcc(b, 9 /* ns */, RCX);
		x_movzx8_r(b, RCX, RCX);
		x_shift_i(b, 4, 32, RCX, 5);
		x_alu_i(b, A_AND, 16, RBP, (uint16_t)~(F_V | F_C | F_GE));
		x_alu16_rr(b, A_OR, RBP, RCX);
		return 1;
	}
	x_ld32(b, RDX, mem(RBX, OFF_R(dest)));
	x_movsxd(b, RCX, RDX);
	x_alu64_rr(b, A_ADD, RCX, RAX);
	x_movsxd(b, 10, RCX);
	x_alu64_rr(b, A_CMP, 10, RCX);
	x_setcc(b, CC_NE, 8);
	x_movzx8_r(b, 8, 8);
	x_movsx8_m64(b, 9, mem(RBX, OFF_C(7) + (int)gb));
	x_shift_i(b, 4, 64, 9, 32);
	x_alu64_rr(b, A_ADD, 9, RDX);
	x_alu64_rr(b, A_ADD, 9, RAX);
	x_mov_rr32(b, 11, 9);
	if (sat)
	{
		x_shift_i(b, 7, 64, RCX, 63);
		x_mov_i32(b, 10, 0x7fffffff);
		x_alu32_rr(b, A_SUB, 10, RCX);
		x_test32_rr(b, 8, 8);
		x_cmov(b, CC_NE, 11, 10);
	}
	if (hi)
		x_alu_i(b, A_AND, 32, 11, (int32_t)0xffff0000);
	x_st32(b, mem(RBX, OFF_R(dest)), 11);
	/* guard overflow: the 40-bit accumulator no longer holds the sum */
	x_op(b, 0, 1, OP1(0x89), 9, 10, NOM); /* mov r10, r9 */
	x_shift_i(b, 4, 64, 10, 24);
	x_shift_i(b, 7, 64, 10, 24);
	x_alu64_rr(b, A_CMP, 10, 9);
	x_setcc(b, CC_NE, 10);
	x_movzx8_r(b, 10, 10);
	x_neg32(b, 10);
	x_alu_i(b, A_AND, 32, 10, 640);
	x_mov_rr64(b, RCX, 9);
	x_shift_i(b, 5, 64, RCX, 32);
	x_st8(b, mem(RBX, OFF_C(7) + (int)gb), RCX);
	x_alu32_rr(b, A_ADD, RDX, RAX);
	x_setcc(b, CC_B, RCX);
	x_movzx8_r(b, RCX, RCX);
	x_neg32(b, RCX);
	x_alu_i(b, A_AND, 32, RCX, F_C);
	x_test32_rr(b, 11, 11);
	x_setcc(b, 9 /* ns */, RDX);
	x_movzx8_r(b, RDX, RDX);
	x_shift_i(b, 4, 32, RDX, 5);
	x_alu32_rr(b, A_OR, RCX, RDX);
	x_neg32(b, 8);
	x_alu_i(b, A_AND, 32, 8, F_V | 256);
	x_alu32_rr(b, A_OR, RCX, 8);
	x_alu_i(b, A_AND, 16, RBP, (uint16_t)~(F_V | F_C | F_GE | 512));
	x_alu16_rr(b, A_OR, RBP, RCX);
	x_alu16_rr(b, A_OR, RBP, 10);
	return 1;
}

/* Returns 1 if the instruction ended the block. */
static int emit_one(Tr* t, int k, uint16_t pc, uint16_t w)
{
	jit_buf* b	 = t->b;
	unsigned top = w >> 12, op = (w >> 8) & 15, x = (w >> 4) & 15, y = w & 15;
	int sat		 = (t->c0 & 16) != 0;

	switch (top)
	{
		case 0:
			emit_refund(t, refund_done(t, k));
			emit_goto_static(t, (uint16_t)(pc + Sx(w, 12)));
			return 1;
		case 1:
			x_st16_i(b, mem(RBX, OFF_C(17)), (uint16_t)(pc + 1));
			emit_refund(t, refund_done(t, k));
			emit_goto_static(t, (uint16_t)(pc + 2 * Sx(w, 12)));
			return 1;
		case 2:
			x_st8_i(b, mem(RBX, OFF_R(op)), (uint8_t)w);
			return 0;
		case 3:
			x_st8_i(b, mem(RBX, OFF_R(op) + 1), (uint8_t)w);
			return 0;
		case 4:
		{
			static const uint16_t mask[5] = {F_Z, F_GE, F_GT, F_V, F_C};
			uint16_t target = (uint16_t)(pc + (op >= 12 ? (int)(w & 255) - 256 : Sx(w, 8)));
			int cc;

			if (op < 10)
			{
				x_test16_i_r(b, RBP, mask[op >> 1]);
				cc = (op & 1) ? CC_E : CC_NE;
			}
			else
			{
				static const uint8_t counter[4] = {25, 26, 5, 6};
				unsigned c = counter[op - 12];

				x_movzx16_m(b, RAX, mem(RBX, OFF_C(c)));
				x_lea32(b, RCX, mem(RAX, -1));
				x_st16(b, mem(RBX, OFF_C(c)), RCX);
				x_test32_rr(b, RAX, RAX);
				cc = CC_NE;
			}
			if (target <= pc)
			{
				/* A loop: the taken path is the hot one, so it runs inline. */
				int skip = x_jcc(b, cc ^ 1);

				emit_refund(t, refund_done(t, k));
				if (target == t->start && !t->stepwise)
					x_jmp_to(b, t->entry);
				else
					emit_goto_static(t, target);
				x_patch(b, skip, (int)b->pos);
			}
			else
				add_stub(t, ST_TAKEN, x_jcc(b, cc), k, pc, target, 0);
			return 0;
		}
		case 5:
			if (!emit_mac(t, w))
				emit_helper_insn(t, k, pc);
			return 0;
		case 6:
		case 7:
			emit_mem(t, k, pc, w);
			return 0;
		case 8:
			switch (op)
			{
				case 0:
				case 6:
				case 15:
					if (sat)
						break;
					if (op == 15)
						x_alu32_rr(b, A_XOR, RAX, RAX);
					else
						x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
					x_alu16_m(b, op == 0 ? A_ADD : A_SUB, RAX, mem(RBX, OFF_R(y)));
					x_st16(b, mem(RBX, OFF_R(x)), RAX);
					flags_from_x86(t, op == 0 ? T_ADD : T_SUB, F_Z | F_GT | F_GE | F_C | F_V);
					return 0;
				case 1:
					x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
					x_alu16_m(b, A_CMP, RAX, mem(RBX, OFF_R(y)));
					flags_from_x86(t, T_CMP, F_Z | F_GT | F_GE | F_C | F_V);
					return 0;
				case 8:
				case 9:
				case 10:
					x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
					x_alu16_m(b, op == 8 ? A_AND : op == 9 ? A_OR : A_XOR, RAX, mem(RBX, OFF_R(y)));
					x_st16(b, mem(RBX, OFF_R(x)), RAX);
					flags_from_x86(t, T_LOGIC, F_Z | F_GT | F_GE | F_C | F_V);
					return 0;
				case 11:
					x_movzx16_m(b, RAX, mem(RBX, OFF_R(y)));
					x_not16(b, RAX);
					x_test16_rr(b, RAX, RAX);
					x_st16(b, mem(RBX, OFF_R(x)), RAX);
					flags_from_x86(t, T_LOGIC, F_Z | F_GT | F_GE | F_C | F_V);
					return 0;
				case 2:
				case 3:
				case 5:
					if (emit_shift_reg(t, 16, op, x, y))
					{
						finish_slow(t, k, pc);
						return 0;
					}
					break;
				default:
					break;
			}
			emit_helper_insn(t, k, pc);
			return 0;
		case 9:
			if (op >= 2 && op <= 5)
			{
				if (!(x & 1) && emit_shift_reg(t, 32, op, x, y))
				{
					finish_slow(t, k, pc);
					return 0;
				}
			}
			else if (emit_pair_alu(t, op, x, y))
				return 0;
			emit_helper_insn(t, k, pc);
			return 0;
		case 10:
			if (op == 0 && !sat)
			{
				x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
				x_alu_i(b, A_ADD, 16, RAX, (uint16_t)Sx(y, 4));
				x_st16(b, mem(RBX, OFF_R(x)), RAX);
				flags_from_x86(t, T_ADD, F_Z | F_GT | F_GE | F_C | F_V);
			}
			else if (op == 1)
			{
				x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
				x_alu_i(b, A_CMP, 16, RAX, (uint16_t)Sx(y, 4));
				flags_from_x86(t, T_CMP, F_Z | F_GT | F_GE | F_C | F_V);
			}
			else if (op == 6)
				x_st16_i(b, mem(RBX, OFF_R(x)), (uint16_t)Sx(y, 4));
			else if (op >= 2 && op <= 5 && emit_shift_imm(t, 16, op, x, y))
				;
			else if (op >= 8 && op <= 11)
				emit_bitop(t, op, x, y);
			else if (op == 7)
			{
				x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
				x_st16_i(b, mem(RBX, OFF_C(17)), (uint16_t)(pc + 1));
				emit_refund(t, refund_done(t, k));
				emit_goto_dyn(t);
				return 1;
			}
			else
				emit_helper_insn(t, k, pc);
			return 0;
		case 11:
			if (op < 8 && !(x & 1))
			{
				if (op == 1)
				{
					x_ld32(b, RAX, mem(RBX, OFF_R(x)));
					x_alu_i(b, A_CMP, 32, RAX, Sx(y, 4));
					flags_from_x86(t, T_CMP, F_ALL);
				}
				else if (!(op >= 2 && op <= 5 && emit_shift_imm(t, 32, op, x, y)))
					emit_helper_insn(t, k, pc);
				return 0;
			}
			if ((w & 0xfe00) == 0xb800)
			{
				unsigned n = (w >> 4) & 31;

				if (n == 16)
					x_st16_i(b, mem(RBX, OFF_R(y)), pc);
				else if (n == 8)
					x_st16(b, mem(RBX, OFF_R(y)), RBP);
				else
				{
					x_movzx16_m(b, RAX, mem(RBX, OFF_C(n)));
					x_st16(b, mem(RBX, OFF_R(y)), RAX);
				}
				return 0;
			}
			if ((w & 0xfe00) == 0xba00)
			{
				x_movzx16_m(b, RAX, mem(RBX, OFF_R(y)));
				return emit_mtc_value(t, k, pc, (w >> 4) & 31);
			}
			if ((w & 0xff00) == 0xbc00)
			{
				x_movzx16_m(b, RAX, mem(RBX, OFF_R(y)));
				x_st16(b, mem(RBX, OFF_R(x)), RAX);
				return 0;
			}
			/* 0xbf01: return */
			x_movzx16_m(b, RAX, mem(RBX, OFF_C(17)));
			emit_refund(t, refund_done(t, k));
			emit_goto_dyn(t);
			return 1;
		case 12:
			return 0;
		case 13:
		{
			unsigned n = (w >> 8) & 7;

			x_st8_i(b, mem(RBX, OFF_C(n) + ((op & 8) ? 1 : 0)), (uint8_t)w);
			return 0;
		}
		case 14:
			if ((op == 2 || op == 3 || op == 10 || op == 11) && !(w & 0x11))
			{
				int sub		 = op & 1;
				unsigned dst = op & 8 ? 2 : 0;

				x_movzx16_m(b, RAX, mem(RBX, OFF_R(x)));
				x_alu16_m(b, sub ? A_SUB : A_ADD, RAX, mem(RBX, OFF_R(y)));
				x_movzx16_m(b, RCX, mem(RBX, OFF_R(x + 1)));
				x_alu16_m(b, sub ? A_SUB : A_ADD, RCX, mem(RBX, OFF_R(y + 1)));
				x_st16(b, mem(RBX, OFF_R(dst)), RAX);
				x_st16(b, mem(RBX, OFF_R(dst + 1)), RCX);
				return 0;
			}
			if (op == 4 || op == 12)
			{
				unsigned dst = op == 4 ? 0 : 2;

				x_movsx16_m(b, RAX, mem(RBX, OFF_R(x)));
				x_movsx16_m(b, RCX, mem(RBX, OFF_R(y)));
				x_imul32(b, RAX, RCX);
				x_st32(b, mem(RBX, OFF_R(dst)), RAX);
				x_shift_i(b, 5, 32, RAX, 31);
				x_alu_i(b, A_XOR, 32, RAX, 1);
				x_shift_i(b, 4, 32, RAX, 5);
				x_alu_i(b, A_AND, 16, RBP, (uint16_t)~(F_V | F_C | F_GE));
				x_alu16_rr(b, A_OR, RBP, RAX);
				return 0;
			}
			emit_helper_insn(t, k, pc);
			return 0;
		default:
			emit_helper_insn(t, k, pc);
			return 0;
	}
}

static uint16_t fetch(const uint8_t* pm, uint16_t pc)
{
	return (uint16_t)(pm[2u * pc] | pm[2u * pc + 1] << 8);
}

/* Emits one version of the block: with the steps charged up front (the fast
 * one, which hands over to `slow` when fewer steps are left than it has
 * instructions) or one step at a time (the slow one, which stops after exactly
 * the steps it is given). Returns the offset of its first byte. */
static int emit_block(jit_buf* bp, uint16_t start, int n, int tail, int stepwise, uint16_t c0, uint16_t c14, int slow)
{
	Tr* tp = malloc(sizeof *tp);
	Tr* t;
	int entry;

	if (!tp)
	{
		bp->overflow = true;
		return 0;
	}
	t = tp;
	memset(t, 0, sizeof *t);
	t->b		= bp;
	t->n		= n;
	t->stepwise = stepwise;
	t->start	= start;
	t->c0		= c0;
	t->c14		= c14;
	t->entry	= entry = (int)bp->pos;
	if (!stepwise && n > 0)
	{
		x_alu_i(bp, A_SUB, 64, R12, n);
		add_stub(t, ST_SHORT, x_jcc(bp, CC_L), 0, start, 0, 0);
	}
	for (int k = 0; k < n; k++)
	{
		uint16_t pc = (uint16_t)(start + k);
		uint16_t w	= fetch(g_pm, pc);

		if (stepwise)
		{
			x_alu_i(bp, A_SUB, 64, R12, 1);
			add_stub(t, ST_STEPEND, x_jcc(bp, CC_S), k, pc, 0, 0);
		}
		if (emit_one(t, k, pc, w))
		{
			tail = 1;
			break;
		}
	}
	if (tail == 0)
		emit_goto_static(t, (uint16_t)(start + n));
	else if (tail == 2)
	{
		x_st16_i(bp, mem(RBX, OFF_PC), (uint16_t)(start + n));
		emit_exit(t, REASON_ONE);
	}
	for (int i = 0; i < t->nstub; i++)
	{
		Stub* st = &t->stubs[i];

		x_patch(bp, st->at, (int)bp->pos);
		switch (st->kind)
		{
			case ST_SHORT:
				emit_refund(t, n);
				x_jmp_to(bp, slow);
				break;
			case ST_EXITONE:
				emit_refund(t, refund_unexec(t, st->k));
				x_st16_i(bp, mem(RBX, OFF_PC), st->pc);
				emit_exit(t, REASON_ONE);
				break;
			case ST_TAKEN:
				emit_refund(t, refund_done(t, st->k));
				emit_goto_static(t, st->target);
				break;
			case ST_SLOW:
			{
				int at;

				emit_call_exec1(t, st->pc);
				x_alu_i(bp, A_CMP, 32, RAX, 1);
				at = x_jcc(bp, CC_NE);
				x_jmp_to(bp, st->back);
				x_patch(bp, at, (int)bp->pos);
				emit_status_exit(t, st->k);
				break;
			}
			case ST_STATUS:
				emit_status_exit(t, st->k);
				break;
			case ST_STEPEND:
				emit_refund(t, 1);
				x_st16_i(bp, mem(RBX, OFF_PC), st->pc);
				emit_exit(t, REASON_DONE);
				break;
		}
	}
	free(tp);
	return entry;
}

static void* translate(uint16_t start)
{
	jit_buf b;
	int n = 0, tail = 0; /* 0: falls out, 1: ends itself, 2: next is the interpreter's */
	uint16_t c0	 = g.ctx->s->c[0];
	uint16_t c14 = g.ctx->s->c[14];
	int slow	 = -1, fast;

	for (;;)
	{
		uint16_t pc = (uint16_t)(start + n);
		int kind;

		if (pc >= ZJ_TABLE)
			break;
		kind = classify(fetch(g_pm, pc), c14);
		if (kind == K_EXIT)
		{
			tail = 2;
			break;
		}
		n++;
		if (kind == K_END)
		{
			tail = 1;
			break;
		}
		if (n == ZJ_MAXN)
			break;
	}
	if (!jit_pool_begin(&g.pool, &b))
		return NULL;
	if (n > 0)
		slow = emit_block(&b, start, n, tail, 1, c0, c14, 0);
	fast = emit_block(&b, start, n, tail, 0, c0, c14, slow);
	if (b.overflow)
	{
		jit_pool_abort(&g.pool);
		return NULL;
	}
	{
		uint8_t* base = b.base;

		if (!jit_pool_commit(&g.pool, &b))
			return NULL;
		g.stats.blocks++;
		g.stats.translated_insns += (uint64_t)n;
		return base + fast;
	}
}

/* ---- runtime ----------------------------------------------------------- */

static int emit_common(void)
{
	jit_buf b;
	Tr t;

	if (!jit_pool_begin(&g.pool, &b))
		return 0;
	memset(&t, 0, sizeof t);
	t.b			= &b;
	g.tramp		= b.base;
	x_push(&b, RBX);
	x_push(&b, RBP);
	x_push(&b, R12);
	x_push(&b, R13);
	x_push(&b, R14);
	x_push(&b, R15);
	x_alu_i(&b, A_SUB, 64, RSP, 40);
#	ifdef _WIN32
	x_mov_rr64(&b, R15, RCX);
#	else
	x_mov_rr64(&b, R15, RDI);
#	endif
	x_ld64(&b, RBX, mem(R15, (int)offsetof(ZjCtx, s)));
	x_ld64(&b, R14, mem(R15, (int)offsetof(ZjCtx, pm)));
	x_ld64(&b, R13, mem(R15, (int)offsetof(ZjCtx, dm)));
	x_ld64(&b, R12, mem(R15, (int)offsetof(ZjCtx, steps)));
	x_movzx16_m(&b, RBP, mem(RBX, OFF_FLAGS));
	x_jmp_m(&b, mem(R15, (int)offsetof(ZjCtx, target)));
	g.exit_common = b.base + b.pos;
	x_st64(&b, mem(R15, (int)offsetof(ZjCtx, steps)), R12);
	x_st16(&b, mem(RBX, OFF_FLAGS), RBP);
	x_alu_i(&b, A_ADD, 64, RSP, 40);
	x_pop(&b, R15);
	x_pop(&b, R14);
	x_pop(&b, R13);
	x_pop(&b, R12);
	x_pop(&b, RBP);
	x_pop(&b, RBX);
	jit_e8(&b, 0xc3);
	g.go_stub = b.base + b.pos;
	x_st16(&b, mem(RBX, OFF_PC), RAX);
	x_mov_i32(&b, RAX, REASON_GO);
	x_jmp_abs(&b, g.exit_common);
	if (b.overflow)
	{
		jit_pool_abort(&g.pool);
		return 0;
	}
	return jit_pool_commit(&g.pool, &b) != NULL;
}

static void reset_tables(void)
{
	for (unsigned i = 0; i < ZJ_TABLE; i++)
		g.ctx->blocks[i] = g.go_stub;
	memset(g.ctx->bad, 0, sizeof g.ctx->bad);
}

static void fill_flag_tables(ZjCtx* c)
{
	for (unsigned i = 0; i < ZJ_TAB_N; i++)
	{
		int cf = i & 1, zf = (i >> 6) & 1, sf = (i >> 7) & 1, of = (i >> 11) & 1;
		uint16_t v	 = of ? (F_V | 256) : 0;
		uint16_t res = (zf ? F_Z : 0) | (!sf ? F_GE : 0) | (!sf && !zf ? F_GT : 0);

		c->tab[T_ADD][i]   = res | (cf ? F_C : 0) | v;
		c->tab[T_SUB][i]   = res | (!cf ? F_C : 0) | v;
		c->tab[T_CMP][i]   = (zf ? F_Z : 0) | (sf == of ? F_GE : 0) | (!zf && sf == of ? F_GT : 0) | (!cf ? F_C : 0) | v;
		c->tab[T_LOGIC][i] = res;
		c->tab[T_SHIFT][i] = res | (cf ? F_C : 0);
	}
}

static int init(void)
{
	if (g.ready)
		return 1;
	if (g.failed)
		return 0;
	g.failed = 1;
	if (!jit_host_supported())
		return 0;
	g.ctx = calloc(1, sizeof *g.ctx);
	if (!g.ctx)
		return 0;
	if (!jit_pool_create(&g.pool, ZJ_POOL))
	{
		free(g.ctx);
		g.ctx = NULL;
		return 0;
	}
	fill_flag_tables(g.ctx);
	if (!emit_common())
	{
		jit_pool_destroy(&g.pool);
		free(g.ctx);
		g.ctx = NULL;
		return 0;
	}
	reset_tables();
	g.key	 = ~0u;
	g.gen	 = g_zsp_code_gen;
	g.ready	 = 1;
	g.failed = 0;
	return 1;
}

int Zsp400Jit_Available(void)
{
	return init();
}

void Zsp400Jit_Flush(void)
{
	if (!g.ready)
		return;
	jit_pool_reset(&g.pool);
	if (!emit_common())
	{
		g.ready	 = 0;
		g.failed = 1;
		return;
	}
	reset_tables();
	g.stats.flushes++;
}

void Zsp400Jit_GetStats(ZjStats* out)
{
	*out = g.stats;
}

static void apply_timers(ZSP400* s, const unsigned* active, uint64_t n)
{
	s->timer_div[0] = (uint8_t)(s->timer_div[0] + active[0] * n);
	s->timer_div[1] = (uint8_t)(s->timer_div[1] + active[1] * n);
}

uint64_t Zsp400Jit_Segment(ZSP400* s, uint8_t* pm, uint8_t* dm, const unsigned* active, uint64_t steps, int* status)
{
	uint64_t used = 0, unapplied = 0;
	uint32_t key   = (uint32_t)(s->c[0] & 0x37) | (uint32_t)(s->c[14] & 3) << 8;

	*status = ZJ_STATUS_RAN;
	if (!init())
		return 0;
	if (key != g.key || pm != g.pm || g.gen != g_zsp_code_gen || g.pool.size - g.pool.used < (256u << 10))
	{
		Zsp400Jit_Flush();
		if (!g.ready)
			return 0;
		g.key = key;
		g.pm  = pm;
		g.gen = g_zsp_code_gen;
	}
	g_pm	 = pm;
	g_dm	 = dm;
	g_gen_seen = g_zsp_code_gen;
	g.ctx->s  = s;
	g.ctx->pm = pm;
	g.ctx->dm = dm;
	while (used < steps)
	{
		uint16_t pc	 = s->pc;
		void* entry	 = NULL;
		int run_c	 = 0;

		if (pc < ZJ_TABLE && !g.ctx->bad[pc])
		{
			entry = g.ctx->blocks[pc];
			if (entry == (void*)g.go_stub)
			{
				entry = translate(pc);
				if (entry)
					g.ctx->blocks[pc] = entry;
			}
			if (!entry)
				g.ctx->bad[pc] = 1;
		}
		if (!entry)
			run_c = 1;
		if (run_c)
		{
			int ctl = 0;
			int ok;

			apply_timers(s, active, unapplied);
			unapplied = 0;
			apply_timers(s, active, 1);
			++used;
			++g.stats.c_steps;
			ok = Zsp400_ExecFast(s, pm, dm, &ctl);
			if (!ok)
			{
				*status = ZJ_STATUS_FAULT;
				return used;
			}
			if (ctl)
			{
				*status = ZJ_STATUS_CTL;
				return used;
			}
			continue;
		}
		{
			uint64_t left = steps - used, ran;
			uint32_t reason;

			g.ctx->steps  = (int64_t)left;
			g.ctx->target = entry;
			reason		  = ((uint32_t(*)(ZjCtx*))(void*)g.tramp)(g.ctx);
			ran			  = left - (uint64_t)g.ctx->steps;
			used += ran;
			unapplied += ran;
			g.stats.jit_steps += ran;
			++g.stats.entries;
			if (reason == REASON_FAULT)
			{
				/* The step that stopped the core was used but is not an instruction. */
				s->instructions += ran - 1;
				apply_timers(s, active, unapplied);
				*status = ZJ_STATUS_FAULT;
				return used;
			}
			s->instructions += ran;
			switch (reason)
			{
				case REASON_ONE:
				{
					int ctl = 0, ok;

					++g.stats.one_exits;
					if (used >= steps)
						break;
					apply_timers(s, active, unapplied);
					unapplied = 0;
					apply_timers(s, active, 1);
					++used;
					++g.stats.c_steps;
					ok = Zsp400_ExecFast(s, pm, dm, &ctl);
					if (!ok)
					{
						*status = ZJ_STATUS_FAULT;
						return used;
					}
					if (ctl)
					{
						*status = ZJ_STATUS_CTL;
						return used;
					}
					break;
				}
				case REASON_AFTER:
					if (g.gen != g_zsp_code_gen)
					{
						apply_timers(s, active, unapplied);
						unapplied = 0;
						Zsp400Jit_Flush();
						g.gen	  = g_zsp_code_gen;
						g.key	  = key;
						g.pm	  = pm;
						g_gen_seen = g_zsp_code_gen;
					}
					else
					{
						apply_timers(s, active, unapplied);
						*status = ZJ_STATUS_CTL;
						return used;
					}
					break;
				default:
					break;
			}
		}
	}
	apply_timers(s, active, unapplied);
	return used;
}

#endif
