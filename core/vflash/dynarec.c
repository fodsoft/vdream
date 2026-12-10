// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "dynarec.h"
#include "../jit/emit.h"
#include "../log.h"
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if HOST_CAN_JIT

#define MAX_BLOCK_INSNS 32
/* Blocks are kept in one array and found through hash chains, so a busy
 * stretch of the address space can never push blocks out of the cache; the
 * only reset is a full flush once the array or the code pool is used up. */
#define DEFAULT_BLOCKS 32768u
#define DEFAULT_BUCKETS 16384u
#define HEAT_SIZE 65536
#define FRONT_SIZE 16384
/* Translating a block costs about as much as interpreting it a few dozen
 * times, so code that runs only once or twice is never worth compiling. */
#define HOT_THRESHOLD 8
/* One byte per host page that holds translated code, indexed by page number. */
#define CODE_MAP_SIZE 16384u
#define NEVER_TRANSLATE 0xFFFFFFFFu
/* Below this much free space a failed translation means the pool is full. */
#define POOL_LOW_WATER (512u * 1024u)
/* One summary line in the log per this many calls (about ten seconds). */
#define JIT_LOG_INTERVAL 6000000u
#define DEFAULT_POOL_BYTES (64u << 20)
/* How much of the free RAM the code cache may grow into. Memory is only
 * committed as blocks are written, so a generous ceiling costs nothing until
 * a game needs it. */
#define AHEAD_RAM_ROOMY (3ull << 30)
#define AHEAD_RAM_PLENTY (6ull << 30)
/* Code that follows a freshly translated block is translated before it is
 * reached, up to this many blocks per trigger (see precompile). */
#define AHEAD_QUEUE 128u
#define AHEAD_BUDGET_ROOMY 24u
#define AHEAD_BUDGET_PLENTY 96u

#define OFF_REG(i) ((int32_t)(offsetof(ARM9, r) + 4u * (unsigned)(i)))
#define OFF_CPSR ((int32_t)offsetof(ARM9, cpsr))
#define OFF_CYCLES ((int32_t)offsetof(ARM9, cycles))
#define OFF_TLBGEN ((int32_t)offsetof(ARM9, cp15.tlb_gen))

#define RA JR_T0
#define RB JR_T1
#define RR JR_T2
#define RF JR_T3
#define RX JR_T4

typedef struct
{
	uint32_t pc;
	uint32_t n;
	uint32_t cyc_guard;
	jit_fn fn;
	uint32_t epoch;
	uint32_t gen;
	uint32_t next;
	const uint8_t* host;
	uint32_t words[MAX_BLOCK_INSNS];
} block_t;

typedef struct
{
	uint32_t pc;
	uint32_t runs;
} heat_t;

/* One entry per recently dispatched address: when it matches the current
 * epoch and mapping, the block is known to be valid and no search is needed. */
typedef struct
{
	uint32_t pc;
	uint32_t epoch;
	uint32_t gen;
	uint32_t pad;
	block_t* blk;
} front_t;

typedef struct
{
	jit_buf b;
	uint32_t pending;
	uint32_t done;
	jit_label stub[MAX_BLOCK_INSNS];
	bool stub_used[MAX_BLOCK_INSNS];
	jit_label slow[MAX_BLOCK_INSNS];
	jit_label cont[MAX_BLOCK_INSNS];
	bool slow_used[MAX_BLOCK_INSNS];
	uint32_t slow_insn[MAX_BLOCK_INSNS];
	uint32_t slow_pending[MAX_BLOCK_INSNS];
	uint32_t slow_cost[MAX_BLOCK_INSNS];
	jit_label epi;
} emit_t;

static uint32_t s_hot	  = HOT_THRESHOLD;
static bool s_hot_forced = false;

static struct
{
	jit_pool pool;
	block_t* slots;
	uint32_t* buckets;
	uint32_t nblocks;
	uint32_t max_blocks;
	uint32_t bucket_mask;
	uint32_t ahead_budget;
	heat_t* heat;
	front_t* front;
	const block_t* cur;
	const uint8_t* cur_host;
	const void* stub_probe[4];
	const void* stub_fl_add;
	const void* stub_fl_sub;
	const void* stub_fl_logic;
	const void* stub_fl_logic_c;
	size_t stub_end;
	uint32_t epoch;
	uint8_t code_map[CODE_MAP_SIZE];
	ArmJitMemView view;
	bool have_view;
	const int* irq;
	bool ready;
	bool failed;
	uint64_t st_blocks;
	uint64_t st_block_insns;
	uint64_t st_stepped;
	uint64_t st_translated;
	uint64_t st_flushes;
	uint64_t st_helpers;
	uint64_t st_revalidated;
	uint64_t st_ahead;
	uint64_t calls;
	uint64_t last_blocks, last_insns, last_stepped, last_translated, last_flushes, last_helpers, last_revalidated, last_ahead;
} g;

static const uint16_t cond_tab[16] = {0xF0F0, 0x0F0F, 0xCCCC, 0x3333, 0xFF00, 0x00FF, 0xAAAA, 0x5555,
									  0x0C0C, 0xF3F3, 0xAA55, 0x55AA, 0x0A05, 0xF5FA, 0xFFFF, 0x0000};

bool ArmJit_Available(void)
{
	return jit_host_supported();
}

static uint32_t helper_exec(ARM9* cpu, uint32_t insn, uint32_t pc, uint32_t pending)
{
	uint32_t gen = cpu->cp15.tlb_gen;

	cpu->cycles += pending;
#ifdef DYN_TRACE
	printf("J pc=%08X insn=%08X cyc=%llu cpsr=%08X\n", pc, insn, (unsigned long long)cpu->cycles, cpu->cpsr);
#endif
	Arm9_ExecArm(cpu, insn, pc);
	/* A store that rewrites a page table flushes the TLB, and from then on the
	 * rest of the block would be fetched from somewhere else. */
	return cpu->r[15] != pc + 4 || (g.irq[0] | g.irq[1]) || cpu->cp15.tlb_gen != gen;
}

/* A store can rewrite instructions further down the block that is running,
 * which the interpreter would then execute in their new form. */
static uint32_t helper_exec_chk(ARM9* cpu, uint32_t insn, uint32_t pc, uint32_t pending)
{
	uint32_t stop = helper_exec(cpu, insn, pc, pending);
	uint32_t next = (pc - g.cur->pc) / 4 + 1;

	if (!stop && next < g.cur->n && memcmp(g.cur_host + 4 * next, g.cur->words + next, 4u * (g.cur->n - next)))
		stop = 1;
	return stop;
}

/* Instructions that cannot change memory, a device or the translation of
 * addresses. Everything else, once run through the interpreter, may have
 * rewritten code, so blocks have to be checked against memory again. */
static bool pure_compute(uint32_t insn)
{
	return (insn & 0x0FC000F0) == 0x00000090 || (insn & 0x0F8000F0) == 0x00800090 || (insn & 0x0FFF0FF0) == 0x016F0F10;
}

#define SITE_CHK (1u << 31)
#define SITE_ENDER (1u << 30)

/* The one entry point generated code uses to run an instruction through the
 * interpreter. `packed` carries the cycles of the instructions before it in
 * the block that are not yet committed (low 16 bits), this instruction's own
 * cost (next 12 bits) and two flags. The earlier cycles are added for the
 * duration of the call, because the hardware reads the clock, and taken back
 * unless the block ends here, in which case everything up to and including
 * this instruction is committed. Returns whether the block has to stop. */
static uint32_t helper_site(ARM9* cpu, uint32_t insn, uint32_t pc, uint32_t packed)
{
	uint32_t pending = packed & 0xFFFFu;
	uint32_t cost	 = (packed >> 16) & 0xFFFu;
	uint32_t stop;

	g.st_helpers++;
	cpu->cycles += pending;
	stop = (packed & SITE_CHK) ? helper_exec_chk(cpu, insn, pc, 0) : helper_exec(cpu, insn, pc, 0);
	if (!pure_compute(insn))
		g.epoch++;
	if (stop || (packed & SITE_ENDER))
	{
		cpu->cycles += cost;
		return 1;
	}
	cpu->cycles -= pending;
	return 0;
}

static bool may_store(uint32_t insn)
{
	uint32_t top = (insn >> 25) & 7;

	if (top == 2 || top == 3 || top == 4)
		return !((insn >> 20) & 1);
	return true;
}

static bool is_branch(uint32_t insn)
{
#ifdef DYN_NO_BR
	(void)insn;
	return false;
#endif
	return (insn >> 28) != 0xF && (insn & 0x0E000000) == 0x0A000000;
}

static bool is_bx_blx(uint32_t insn)
{
	return (insn & 0x0FFFFFD0) == 0x012FFF10;
}

static bool is_msr(uint32_t insn)
{
	return (insn & 0x0FB00000) == 0x03200000 || (insn & 0x0FB00FF0) == 0x01200000;
}

/* Mirrors every test ExecArm makes ahead of its data-processing case. */
static bool reaches_data_processing(uint32_t insn)
{
	if ((insn >> 26) & 3)
		return false;
	if (is_bx_blx(insn) || is_msr(insn))
		return false;
	if ((insn & 0x0FBF0FFF) == 0x010F0000)
		return false;
	if ((insn & 0x0FC000F0) == 0x00000090 || (insn & 0x0F8000F0) == 0x00800090 || (insn & 0x0FB00FF0) == 0x01000090)
		return false;
	if ((insn & 0x0E000090) == 0x00000090 && (insn & 0x60))
		return false;
	if ((insn & 0x0FFF0FF0) == 0x016F0F10)
		return false;
	if ((insn & 0x0E1000D0) == 0x000000D0 && ((insn >> 5) & 3) == 2)
		return false;
	if ((insn & 0x0E1000F0) == 0x000000F0)
		return false;
	if ((insn & 0x0F900090) == 0x01000080 || (insn & 0x0F900FF0) == 0x01000050)
		return false;
	return true;
}

static bool native_dp(uint32_t insn)
{
#ifdef DYN_NO_DP
	(void)insn;
	return false;
#endif
	uint32_t op = (insn >> 21) & 15;
	bool cmp	= op >= 8 && op <= 11;
	bool setf	= ((insn >> 20) & 1) || cmp;

	if ((insn >> 28) == 0xF || !reaches_data_processing(insn))
		return false;
	if (!((insn >> 25) & 1) && (insn & 0x10))
		return false;
	if (!cmp && ((insn >> 12) & 15) == 15 && setf)
		return false;
	if (op >= 5 && op <= 7 && setf)
		return false;
	return true;
}

/* True when the instruction can redirect execution, change the translation
 * of the code that follows it, or is not understood well enough to continue
 * the block past it. */
static bool ends_block(uint32_t insn)
{
	uint32_t top = (insn >> 25) & 7;

	if ((insn >> 28) == 0xF || top > 4 || is_bx_blx(insn) || is_msr(insn))
		return true;
	if ((insn & 0x0E000010) == 0x06000010)
		return true;
	if (top <= 1 && ((insn >> 12) & 15) == 15)
		return true;
	if (top >= 2 && top <= 3 && ((insn >> 20) & 1) && ((insn >> 12) & 15) == 15)
		return true;
	if (top == 4 && ((insn >> 20) & 1) && (insn & 0x8000))
		return true;
	return false;
}

static void emit_commit(jit_buf* b, uint32_t delta)
{
	if (delta)
		jit_add_ctx64(b, OFF_CYCLES, delta);
}

static void emit_exit(emit_t* e, uint32_t cost, uint32_t executed, bool set_pc, uint32_t next_pc)
{
	emit_commit(&e->b, e->pending + cost);
	e->pending = 0;
	if (set_pc)
	{
		jit_movi(&e->b, RA, next_pc);
		jit_st32(&e->b, RA, OFF_REG(15));
	}
	jit_ret_imm(&e->b, executed);
}

static void load_operand(jit_buf* b, jit_reg t, int r, uint32_t pc)
{
	if (r == 15)
		jit_movi(b, t, pc + 8);
	else
		jit_ld32(b, t, OFF_REG(r));
}

static void load_carry(jit_buf* b, jit_reg t)
{
	jit_ld32(b, t, OFF_CPSR);
	jit_shri(b, t, t, 29);
	jit_andi(b, t, t, 1);
}

/* Branches to skip when the condition fails. */
static void emit_cond_skip(jit_buf* b, uint32_t cond, jit_label* skip)
{
	static const uint32_t bit[] = {[0] = ARM9_FLAG_Z, [1] = ARM9_FLAG_Z, [2] = ARM9_FLAG_C, [3] = ARM9_FLAG_C,
								   [4] = ARM9_FLAG_N, [5] = ARM9_FLAG_N, [6] = ARM9_FLAG_V, [7] = ARM9_FLAG_V};

	jit_ld32(b, RA, OFF_CPSR);
	if (cond < 8)
	{
		jit_andi(b, RA, RA, bit[cond]);
		jit_brcci(b, (cond & 1) ? JC_NE : JC_EQ, RA, 0, skip);
		return;
	}
	jit_shri(b, RA, RA, 28);
	jit_movi(b, RB, cond_tab[cond]);
	jit_shr(b, RB, RB, RA);
	jit_andi(b, RB, RB, 1);
	jit_brcci(b, JC_EQ, RB, 0, skip);
}

/* Operand 2 for a register shifted by an immediate: result in RB, the shifter
 * carry out in RF when wanted. Returns true when that carry equals the carry
 * flag already in the CPSR. */
static bool emit_shift_imm(jit_buf* b, uint32_t insn, uint32_t pc, bool want_c)
{
	int rm	 = insn & 15;
	int type = (insn >> 5) & 3;
	int amt	 = (insn >> 7) & 31;

	load_operand(b, RB, rm, pc);
	if (!amt)
	{
		if (type == 0)
			return true;
		if (type == 3)
		{
			if (want_c)
				jit_andi(b, RF, RB, 1);
			load_carry(b, RX);
			jit_shli(b, RX, RX, 31);
			jit_shri(b, RB, RB, 1);
			jit_or(b, RB, RB, RX);
			return false;
		}
		amt = 32;
	}
	switch (type)
	{
		case 0:
			if (want_c)
			{
				jit_shri(b, RF, RB, 32 - amt);
				jit_andi(b, RF, RF, 1);
			}
			jit_shli(b, RB, RB, amt);
			break;
		case 1:
			if (want_c)
			{
				jit_shri(b, RF, RB, amt - 1);
				jit_andi(b, RF, RF, 1);
			}
			if (amt == 32)
				jit_movi(b, RB, 0);
			else
				jit_shri(b, RB, RB, amt);
			break;
		case 2:
			if (want_c)
			{
				jit_shri(b, RF, RB, amt == 32 ? 31 : amt - 1);
				jit_andi(b, RF, RF, 1);
			}
			jit_sari(b, RB, RB, amt == 32 ? 31 : amt);
			break;
		default:
			if (want_c)
			{
				jit_shri(b, RF, RB, amt - 1);
				jit_andi(b, RF, RF, 1);
			}
			jit_rori(b, RB, RB, amt);
			break;
	}
	return false;
}

static void emit_dp(jit_buf* b, uint32_t insn, uint32_t pc)
{
	int op		 = (insn >> 21) & 15;
	int rn		 = (insn >> 16) & 15;
	int rd		 = (insn >> 12) & 15;
	bool imm	 = (insn >> 25) & 1;
	bool cmp	 = op >= 8 && op <= 11;
	bool setf	 = ((insn >> 20) & 1) || cmp;
	bool logical = op <= 1 || op == 8 || op == 9 || op >= 12;
	bool need_c	 = setf && logical;
	bool c_same	 = false;

	if (op != 13 && op != 15)
		load_operand(b, RA, rn, pc);
	if (imm)
	{
		uint32_t i	 = insn & 0xFF;
		uint32_t rot = ((insn >> 8) & 15) * 2;
		uint32_t v	 = rot ? (i >> rot) | (i << (32 - rot)) : i;

		jit_movi(b, RB, v);
		if (!rot)
			c_same = true;
		else if (need_c)
			jit_movi(b, RF, v >> 31);
	}
	else
		c_same = emit_shift_imm(b, insn, pc, need_c);

	switch (op)
	{
		case 0:
		case 8:
			jit_and(b, RR, RA, RB);
			break;
		case 1:
		case 9:
			jit_xor(b, RR, RA, RB);
			break;
		case 12:
			jit_or(b, RR, RA, RB);
			break;
		case 13:
			jit_mov(b, RR, RB);
			break;
		case 14:
			jit_not(b, RX, RB);
			jit_and(b, RR, RA, RX);
			break;
		case 15:
			jit_not(b, RR, RB);
			break;
		case 5:
			load_carry(b, RF);
			jit_add(b, RR, RA, RB);
			jit_add(b, RR, RR, RF);
			break;
		case 6:
			load_carry(b, RF);
			jit_xori(b, RF, RF, 1);
			jit_sub(b, RR, RA, RB);
			jit_sub(b, RR, RR, RF);
			break;
		case 7:
			load_carry(b, RF);
			jit_xori(b, RF, RF, 1);
			jit_sub(b, RR, RB, RA);
			jit_sub(b, RR, RR, RF);
			break;
		default:
		{
			bool add	= op == 4 || op == 11;
			jit_reg x	= op == 3 ? RB : RA;
			jit_reg y	= op == 3 ? RA : RB;

			if (add)
				jit_add(b, RR, x, y);
			else
				jit_sub(b, RR, x, y);
			if (!setf)
				break;
			if (op == 3)
			{
				jit_mov(b, RX, RA);
				jit_mov(b, RA, RB);
				jit_mov(b, RB, RX);
			}
			jit_call_abs(b, add ? g.stub_fl_add : g.stub_fl_sub);
			break;
		}
	}

	if (setf && logical)
		jit_call_abs(b, c_same ? g.stub_fl_logic : g.stub_fl_logic_c);
	if (!cmp)
	{
		if (rd == 15)
			jit_andi(b, RR, RR, ~3u);
		jit_st32(b, RR, OFF_REG(rd));
	}
}

static bool dp_writes_pc(uint32_t insn)
{
	uint32_t op = (insn >> 21) & 15;

	return (op < 8 || op > 11) && ((insn >> 12) & 15) == 15;
}

/* MUL and MLA; the long forms and anything touching the PC stay with the
 * interpreter. */
static bool native_mul(uint32_t insn)
{
	if ((insn >> 28) == 0xF || (insn & 0x0FC000F0) != 0x00000090)
		return false;
	if (((insn >> 16) & 15) == 15 || ((insn >> 8) & 15) == 15 || (insn & 15) == 15)
		return false;
	return !((insn >> 21) & 1) || ((insn >> 12) & 15) != 15;
}

static void emit_mul(jit_buf* b, uint32_t insn)
{
	int rd = (insn >> 16) & 15;
	int rn = (insn >> 12) & 15;
	int rs = (insn >> 8) & 15;
	int rm = insn & 15;

	jit_ld32(b, RA, OFF_REG(rm));
	jit_ld32(b, RB, OFF_REG(rs));
	jit_mul(b, RR, RA, RB);
	if ((insn >> 21) & 1)
	{
		jit_ld32(b, RA, OFF_REG(rn));
		jit_add(b, RR, RR, RA);
	}
	if ((insn >> 20) & 1)
		jit_call_abs(b, g.stub_fl_logic);
	jit_st32(b, RR, OFF_REG(rd));
}

static bool native_bx(uint32_t insn)
{
	return is_bx_blx(insn) && (insn >> 28) != 0xF && (insn & 15) != 15;
}

/* The interworking branch: bit 0 of the target selects the instruction set. */
static void emit_bx(jit_buf* b, uint32_t insn, uint32_t ipc)
{
	jit_ld32(b, RA, OFF_REG(insn & 15));
	if (insn & 0x20)
	{
		jit_movi(b, RB, ipc + 4);
		jit_st32(b, RB, OFF_REG(14));
	}
	jit_andi(b, RB, RA, 1);
	jit_shli(b, RX, RB, 5);
	jit_ld32(b, RF, OFF_CPSR);
	jit_andi(b, RF, RF, ~(uint32_t)ARM9_FLAG_T);
	jit_or(b, RF, RF, RX);
	jit_st32(b, RF, OFF_CPSR);
	jit_shli(b, RB, RB, 1);
	jit_movi(b, RF, 3);
	jit_sub(b, RF, RF, RB);
	jit_not(b, RF, RF);
	jit_and(b, RA, RA, RF);
	jit_st32(b, RA, OFF_REG(15));
}

/* Halfword and signed byte transfers with an immediate or an unshifted
 * register offset. The doubleword forms and loads into the PC stay out. */
static bool native_half(uint32_t insn)
{
	int p	 = (insn >> 24) & 1;
	int w	 = (insn >> 21) & 1;
	int l	 = (insn >> 20) & 1;
	int sh	 = (insn >> 5) & 3;
	int rn	 = (insn >> 16) & 15;
	int rd	 = (insn >> 12) & 15;
	bool imm = (insn >> 22) & 1;

	if (!g.have_view || !g.stub_probe[0] || (insn >> 28) == 0xF || (insn & 0x0E000090) != 0x00000090 || !sh)
		return false;
	if (!l && sh != 1)
		return false;
	if (rd == 15 || (!imm && ((insn & 15) == 15 || (insn & 0xF00))))
		return false;
	if ((!p || w) && (rn == 15 || (!p && !imm)))
		return false;
	return true;
}

static void emit_half(jit_buf* b, uint32_t insn, uint32_t ipc, jit_label* slow)
{
	int p		 = (insn >> 24) & 1;
	int u		 = (insn >> 23) & 1;
	int imm		 = (insn >> 22) & 1;
	int w		 = (insn >> 21) & 1;
	int l		 = (insn >> 20) & 1;
	int sh		 = (insn >> 5) & 3;
	int rn		 = (insn >> 16) & 15;
	int rd		 = (insn >> 12) & 15;
	uint32_t off = ((insn >> 4) & 0xF0) | (insn & 15);

	load_operand(b, RA, rn, ipc);
	if (imm)
		jit_movi(b, RB, off);
	else
		jit_ld32(b, RB, OFF_REG(insn & 15));
	if (!p)
		jit_mov(b, RR, RA);
	else if (u)
		jit_add(b, RR, RA, RB);
	else
		jit_sub(b, RR, RA, RB);

	jit_call_abs(b, g.stub_probe[(l ? 0 : 2) + 1]);
	jit_brcci(b, JC_EQ, RX, 0, slow);
	if (sh != 2)
		jit_andi(b, RB, RB, ~1u);
	if (l)
	{
		if (sh == 2)
		{
			jit_ldx8(b, RX, RF, RB);
			jit_ext8s(b, RX, RX);
		}
		else
		{
			jit_ldx16(b, RX, RF, RB);
			if (sh == 3)
				jit_ext16s(b, RX, RX);
		}
		jit_st32(b, RX, OFF_REG(rd));
	}
	else
	{
		jit_ld32(b, RX, OFF_REG(rd));
		jit_stx16(b, RX, RF, RB);
	}
	if (!p || w)
	{
		if (p)
			jit_st32(b, RR, OFF_REG(rn));
		else
		{
			if (u)
				jit_addi(b, RA, RR, off);
			else
				jit_subi(b, RA, RR, off);
			jit_st32(b, RA, OFF_REG(rn));
		}
	}
}

/* LDM and STM of general registers. A load that replaces the base register
 * and the forms that touch the user bank or store the PC stay with the
 * interpreter, which keeps a failed probe harmless: running the instruction
 * again from the start gives the same result. */
static bool native_block(uint32_t insn)
{
	int l		   = (insn >> 20) & 1;
	int rn		   = (insn >> 16) & 15;
	uint32_t rlist = insn & 0xFFFF;

	if (!g.have_view || !g.stub_probe[0] || (insn >> 28) == 0xF || (insn & 0x0E000000) != 0x08000000 || !rlist)
		return false;
	if (rn == 15 || (insn & (1u << 22)))
		return false;
	if (l ? (rlist >> rn) & 1 : (rlist & 0x8000))
		return false;
	return true;
}

static bool block_loads_pc(uint32_t insn)
{
	return ((insn >> 20) & 1) && (insn & 0x8000);
}

static void emit_block(jit_buf* b, uint32_t insn, jit_label* slow)
{
	int p		   = (insn >> 24) & 1;
	int u		   = (insn >> 23) & 1;
	int w		   = (insn >> 21) & 1;
	int l		   = (insn >> 20) & 1;
	int rn		   = (insn >> 16) & 15;
	uint32_t rlist = insn & 0xFFFF;
	uint32_t cnt   = 0;
	uint32_t at;

	for (uint32_t m = rlist; m; m &= m - 1)
		cnt++;
	at = u ? (p ? 4u : 0u) : (0u - cnt * 4u + (p ? 0u : 4u));
	for (int i = 0; i < 16; i++, rlist >>= 1)
	{
		if (!(rlist & 1))
			continue;
		jit_ld32(b, RR, OFF_REG(rn));
		jit_addi(b, RR, RR, at);
		at += 4;
		jit_call_abs(b, g.stub_probe[l ? 0 : 2]);
		jit_brcci(b, JC_EQ, RX, 0, slow);
		if (!l)
		{
			jit_ld32(b, RX, OFF_REG(i));
			jit_stx32(b, RX, RF, RB);
		}
		else if (i != 15)
		{
			jit_ldx32(b, RX, RF, RB);
			jit_st32(b, RX, OFF_REG(i));
		}
		else
		{
			jit_ldx32(b, RX, RF, RB);
			jit_andi(b, RA, RX, 1);
			jit_shli(b, RB, RA, 5);
			jit_ld32(b, RF, OFF_CPSR);
			jit_or(b, RF, RF, RB);
			jit_st32(b, RF, OFF_CPSR);
			jit_shli(b, RB, RA, 1);
			jit_movi(b, RF, 3);
			jit_sub(b, RF, RF, RB);
			jit_not(b, RF, RF);
			jit_and(b, RX, RX, RF);
			jit_st32(b, RX, OFF_REG(15));
		}
	}
	if (w)
	{
		jit_ld32(b, RA, OFF_REG(rn));
		if (u)
			jit_addi(b, RA, RA, cnt * 4);
		else
			jit_subi(b, RA, RA, cnt * 4);
		jit_st32(b, RA, OFF_REG(rn));
	}
}

static bool native_mrs(uint32_t insn)
{
	return (insn >> 28) != 0xF && (insn & 0x0FBF0FFF) == 0x010F0000 && !(insn & (1u << 22)) &&
		   ((insn >> 12) & 15) != 15;
}

/* The flag updates and the TLB probe are the bulk of the code a naive
 * translation would repeat in every instruction, so they are written once, in
 * generated code, and called. They use only the scratch registers the inline
 * sequences used, so a call can sit anywhere such a sequence did. */

/* x in RA, y in RB, result in RR: updates N, Z, C and V. */
static void emit_stub_flags_arith(jit_buf* b, bool add)
{
	if (add)
		jit_setcc(b, JC_LTU, RF, RR, RA);
	else
		jit_setcc(b, JC_GEU, RF, RA, RB);
	jit_shli(b, RF, RF, 29);
	jit_xor(b, RX, RA, RB);
	if (add)
		jit_not(b, RX, RX);
	jit_xor(b, RA, RA, RR);
	jit_and(b, RX, RX, RA);
	jit_andi(b, RX, RX, 0x80000000u);
	jit_shri(b, RX, RX, 3);
	jit_or(b, RF, RF, RX);
	jit_andi(b, RB, RR, 0x80000000u);
	jit_or(b, RF, RF, RB);
	jit_setcci(b, JC_EQ, RX, RR, 0);
	jit_shli(b, RX, RX, 30);
	jit_or(b, RF, RF, RX);
	jit_ld32(b, RX, OFF_CPSR);
	jit_andi(b, RX, RX, 0x0FFFFFFFu);
	jit_or(b, RF, RF, RX);
	jit_st32(b, RF, OFF_CPSR);
	jit_ret_plain(b);
}

/* result in RR; with a carry, the carry bit (0 or 1) in RF. */
static void emit_stub_flags_logic(jit_buf* b, bool carry_in_rf)
{
	jit_ld32(b, RX, OFF_CPSR);
	jit_andi(b, RX, RX, carry_in_rf ? 0x1FFFFFFFu : 0x3FFFFFFFu);
	jit_andi(b, RA, RR, 0x80000000u);
	jit_or(b, RX, RX, RA);
	jit_setcci(b, JC_EQ, RA, RR, 0);
	jit_shli(b, RA, RA, 30);
	jit_or(b, RX, RX, RA);
	if (carry_in_rf)
	{
		jit_shli(b, RF, RF, 29);
		jit_or(b, RX, RX, RF);
	}
	jit_st32(b, RX, OFF_CPSR);
	jit_ret_plain(b);
}

static void emit_stub_probe(jit_buf* b, bool word, bool store)
{
	const ArmJitMemView* v = &g.view;
	jit_label fail;

	jit_label_init(&fail);
	if (word)
		jit_andi(b, RA, RR, ~3u);
	else
		jit_mov(b, RA, RR);
	jit_movpi(b, RB, v->gen);
	jit_ldb32(b, RB, RB, 0);
	jit_ld32(b, RX, OFF_TLBGEN);
	jit_brcc(b, JC_NE, RB, RX, &fail);
	jit_shri(b, RB, RA, 12);
	jit_andi(b, RB, RB, v->entries - 1);
	jit_movi(b, RX, v->stride);
	jit_mul(b, RB, RB, RX);
	jit_movpi(b, RF, v->tlb);
	jit_addp(b, RF, RF, RB);
	jit_andi(b, RB, RA, 0xFFFFF000u);
	jit_ori(b, RB, RB, 1);
	jit_ldb32(b, RX, RF, (int32_t)v->off_tag);
	jit_brcc(b, JC_NE, RB, RX, &fail);
	jit_ldbp(b, RF, RF, (int32_t)(store ? v->off_wr : v->off_rd));
	jit_movpi(b, RX, NULL);
	jit_brpcc(b, JC_EQ, RF, RX, &fail);
	if (store)
	{
		jit_shri(b, RB, RF, 12);
		jit_andi(b, RB, RB, CODE_MAP_SIZE - 1);
		jit_movpi(b, RX, g.code_map);
		jit_ldx8(b, RX, RX, RB);
		jit_brcci(b, JC_NE, RX, 0, &fail);
	}
	jit_andi(b, RB, RA, 0xFFF);
	if (store)
	{
		jit_label done;

		jit_label_init(&done);
		jit_movpi(b, RA, g.view.touch);
		jit_ldb32(b, RX, RA, 0);
		jit_addi(b, RX, RX, 1);
		jit_stb32(b, RX, RA, 0);
		jit_brcci(b, JC_NE, RX, 0, &done);
		jit_ldb32(b, RX, RA, 4);
		jit_addi(b, RX, RX, 1);
		jit_stb32(b, RX, RA, 4);
		jit_label_bind(b, &done);
	}
	jit_movi(b, RX, 1);
	jit_ret_plain(b);
	jit_label_bind(b, &fail);
	jit_movi(b, RX, 0);
	jit_ret_plain(b);
}

/* Writes the shared routines at the start of the pool. Returns false if the
 * pool cannot hold them. */
static bool build_stubs(void)
{
	jit_buf b;

	if (!jit_pool_begin(&g.pool, &b))
		return false;
	g.stub_fl_add = b.base + b.pos;
	emit_stub_flags_arith(&b, true);
	g.stub_fl_sub = b.base + b.pos;
	emit_stub_flags_arith(&b, false);
	g.stub_fl_logic = b.base + b.pos;
	emit_stub_flags_logic(&b, false);
	g.stub_fl_logic_c = b.base + b.pos;
	emit_stub_flags_logic(&b, true);
	memset(g.stub_probe, 0, sizeof g.stub_probe);
	if (g.have_view)
		for (int k = 0; k < 4; k++)
		{
			g.stub_probe[k] = b.base + b.pos;
			emit_stub_probe(&b, (k & 1) == 0, k >= 2);
		}
	if (!jit_pool_commit(&g.pool, &b))
		return false;
	g.stub_end = g.pool.used;
	return true;
}

/* LDR/STR/LDRB/STRB that can probe the TLB inline. The instruction either runs
 * completely on the fast path or, with nothing changed, completely through
 * the interpreter. Loads into the PC, and anything that would write back to
 * the PC or compute a post-indexed register offset, stay with the interpreter. */
static bool native_mem(uint32_t insn)
{
	int p  = (insn >> 24) & 1;
	int i  = (insn >> 25) & 1;
	int w  = (insn >> 21) & 1;
	int rn = (insn >> 16) & 15;
	int rd = (insn >> 12) & 15;
	bool wb = !p || w;

	if (!g.have_view || !g.stub_probe[0] || (insn >> 28) == 0xF || (insn & 0x0C000000) != 0x04000000 || rd == 15)
		return false;
	if (i && (insn & 0x10))
		return false;
	if (wb && (rn == 15 || (!p && i)))
		return false;
	return true;
}

static void emit_mem(jit_buf* b, uint32_t insn, uint32_t ipc, jit_label* slow)
{
	int i  = (insn >> 25) & 1;
	int p  = (insn >> 24) & 1;
	int u  = (insn >> 23) & 1;
	int by = (insn >> 22) & 1;
	int w  = (insn >> 21) & 1;
	int l  = (insn >> 20) & 1;
	int rn = (insn >> 16) & 15;
	int rd = (insn >> 12) & 15;
	bool wb = (!p || w) && rn != rd;

	load_operand(b, RA, rn, ipc);
	if (i)
		emit_shift_imm(b, insn, ipc, false);
	else
		jit_movi(b, RB, insn & 0xFFF);
	if (!p)
		jit_mov(b, RR, RA);
	else if (u)
		jit_add(b, RR, RA, RB);
	else
		jit_sub(b, RR, RA, RB);

	jit_call_abs(b, g.stub_probe[(l ? 0 : 2) + (by ? 1 : 0)]);
	jit_brcci(b, JC_EQ, RX, 0, slow);
	if (l)
	{
		if (by)
			jit_ldx8(b, RX, RF, RB);
		else
		{
			jit_ldx32(b, RX, RF, RB);
			jit_andi(b, RA, RR, 3);
			jit_shli(b, RA, RA, 3);
			jit_ror(b, RX, RX, RA);
		}
		jit_st32(b, RX, OFF_REG(rd));
	}
	else
	{
		jit_ld32(b, RX, OFF_REG(rd));
		if (by)
			jit_stx8(b, RX, RF, RB);
		else
			jit_stx32(b, RX, RF, RB);
	}
	if (wb)
	{
		if (p)
			jit_st32(b, RR, OFF_REG(rn));
		else
		{
			if (u)
				jit_addi(b, RA, RR, insn & 0xFFF);
			else
				jit_subi(b, RA, RR, insn & 0xFFF);
			jit_st32(b, RA, OFF_REG(rn));
		}
	}
}

static bool translate(uint32_t pc, const uint32_t* words, uint32_t max_words, block_t* out)
{
	emit_t e;
	uint32_t n		   = 0;
	uint32_t cost_all  = 0;
	uint32_t last_cost = 0;
	bool open		   = true;

	/* only the small members need clearing; the labels are initialised below */
	memset(e.stub_used, 0, sizeof e.stub_used);
	memset(e.slow_used, 0, sizeof e.slow_used);
	e.pending = 0;
	if (!jit_pool_begin(&g.pool, &e.b))
		return false;
	jit_prologue(&e.b);
	jit_label_init(&e.epi);
	for (uint32_t i = 0; i < MAX_BLOCK_INSNS; i++)
	{
		jit_label_init(&e.stub[i]);
		jit_label_init(&e.slow[i]);
		jit_label_init(&e.cont[i]);
	}

	while (open && n < max_words && n < MAX_BLOCK_INSNS)
	{
		uint32_t insn	 = words[n];
		uint32_t ipc	 = pc + 4 * n;
		uint32_t cost	 = (uint32_t)Arm9_InsnCycles(insn);
		uint32_t cond	 = insn >> 28;
		bool conditional = cond != 14 && cond != 15;
		jit_label skip;

		if (e.pending > 0xF000u)
		{
			emit_commit(&e.b, e.pending);
			e.pending = 0;
		}
		out->words[n] = insn;
#ifdef DYN_TRACE
		printf("T block=%08X n=%u ipc=%08X insn=%08X branch=%d dp=%d ends=%d\n", pc, n, ipc, insn, is_branch(insn), native_dp(insn), ends_block(insn));
#endif
		last_cost	  = cost;
		cost_all += cost;
		jit_label_init(&skip);

		if (is_branch(insn))
		{
			uint32_t target = ipc + 8 + (uint32_t)((int32_t)(insn << 8) >> 6);
			uint32_t pend	= e.pending;

			if (conditional)
				emit_cond_skip(&e.b, cond, &skip);
			if (insn & (1u << 24))
			{
				jit_movi(&e.b, RA, ipc + 4);
				jit_st32(&e.b, RA, OFF_REG(14));
			}
			emit_exit(&e, cost, n + 1, true, target);
			if (conditional)
			{
				jit_label_bind(&e.b, &skip);
				e.pending = pend;
				emit_exit(&e, cost, n + 1, true, ipc + 4);
			}
			n++;
			open = false;
			break;
		}

		if (native_bx(insn) || (native_dp(insn) && dp_writes_pc(insn)))
		{
			uint32_t pend = e.pending;

			if (conditional)
				emit_cond_skip(&e.b, cond, &skip);
			if (is_bx_blx(insn))
				emit_bx(&e.b, insn, ipc);
			else
				emit_dp(&e.b, insn, ipc);
			emit_exit(&e, cost, n + 1, false, 0);
			if (conditional)
			{
				jit_label_bind(&e.b, &skip);
				e.pending = pend;
				emit_exit(&e, cost, n + 1, true, ipc + 4);
			}
			n++;
			open = false;
			break;
		}

		if (native_dp(insn) || native_mul(insn) || native_mrs(insn))
		{
			if (conditional)
				emit_cond_skip(&e.b, cond, &skip);
			if (native_dp(insn))
				emit_dp(&e.b, insn, ipc);
			else if (native_mul(insn))
				emit_mul(&e.b, insn);
			else
			{
				jit_ld32(&e.b, RA, OFF_CPSR);
				jit_st32(&e.b, RA, OFF_REG((insn >> 12) & 15));
			}
			if (conditional)
				jit_label_bind(&e.b, &skip);
			e.pending += cost;
			n++;
			continue;
		}

		if (native_mem(insn) || native_half(insn) || native_block(insn))
		{
			bool half	  = !native_mem(insn) && native_half(insn);
			bool blk	  = !native_mem(insn) && !half;
			bool ender	  = blk && block_loads_pc(insn);
			uint32_t pend = e.pending;

			if (conditional)
				emit_cond_skip(&e.b, cond, &skip);
			if (blk)
				emit_block(&e.b, insn, &e.slow[n]);
			else if (half)
				emit_half(&e.b, insn, ipc, &e.slow[n]);
			else
				emit_mem(&e.b, insn, ipc, &e.slow[n]);
			e.slow_used[n]	 = true;
			e.slow_insn[n]	 = insn;
			e.slow_pending[n] = e.pending;
			e.slow_cost[n]	 = cost;
			e.stub_used[n]	 = true;
			if (ender)
			{
				emit_exit(&e, cost, n + 1, false, 0);
				if (conditional)
					jit_label_bind(&e.b, &skip);
				jit_label_bind(&e.b, &e.cont[n]);
				e.pending = pend;
				emit_exit(&e, cost, n + 1, true, ipc + 4);
				n++;
				open = false;
				break;
			}
			if (conditional)
				jit_label_bind(&e.b, &skip);
			jit_label_bind(&e.b, &e.cont[n]);
			e.pending += cost;
			n++;
			continue;
		}

		{
			bool ender = ends_block(insn);

			if (conditional)
				emit_cond_skip(&e.b, cond, &skip);
			{
				uint32_t packed = (e.pending & 0xFFFFu) | (cost << 16) | (may_store(insn) ? SITE_CHK : 0) | (ender ? SITE_ENDER : 0);
				jit_arg args[4] = {JA_CTX, JA_IMM(insn), JA_IMM(ipc), JA_IMM(packed)};

				jit_call(&e.b, (const void*)helper_site, args, 4);
			}
			if (ender)
			{
				uint32_t pend = e.pending;

				jit_ret_imm(&e.b, n + 1);
				if (conditional)
				{
					jit_label_bind(&e.b, &skip);
					e.pending = pend;
					emit_exit(&e, cost, n + 1, true, ipc + 4);
				}
				n++;
				open = false;
				break;
			}
			jit_brcci(&e.b, JC_NE, RA, 0, &e.stub[n]);
			e.stub_used[n] = true;
			if (conditional)
				jit_label_bind(&e.b, &skip);
			e.pending += cost;
			n++;
		}
	}

	if (open)
		emit_exit(&e, 0, n, true, pc + 4 * n);
	for (uint32_t i = 0; i < n; i++)
	{
		if (!e.slow_used[i])
			continue;
		jit_label_bind(&e.b, &e.slow[i]);
		{
			uint32_t packed = (e.slow_pending[i] & 0xFFFFu) | (e.slow_cost[i] << 16) | (may_store(e.slow_insn[i]) ? SITE_CHK : 0);
			jit_arg args[4] = {JA_CTX, JA_IMM(e.slow_insn[i]), JA_IMM(pc + 4 * i), JA_IMM(packed)};

			jit_call(&e.b, (const void*)helper_site, args, 4);
		}
		jit_brcci(&e.b, JC_NE, RA, 0, &e.stub[i]);
		jit_br(&e.b, &e.cont[i]);
	}
	{
		bool any = false;

		for (uint32_t i = 0; i < n; i++)
		{
			if (!e.stub_used[i])
				continue;
			jit_label_bind(&e.b, &e.stub[i]);
			jit_movi(&e.b, RA, i + 1);
			jit_br(&e.b, &e.epi);
			any = true;
		}
		if (any)
		{
			jit_label_bind(&e.b, &e.epi);
			jit_ret(&e.b, RA);
		}
	}

	out->fn = jit_pool_commit(&g.pool, &e.b);
	if (!out->fn)
		return false;
	out->pc		   = pc;
	out->n		   = n;
	out->cyc_guard = cost_all - last_cost;
	return true;
}

/* Sizes the caches from the RAM the machine has to spare. With plenty of it
 * the recompiler stops waiting for code to prove itself hot: whatever a block
 * can reach is translated ahead of time and stays resident, so a game runs
 * from native code almost from the first frame. */
/* Set when the big caches could not be allocated: the next attempt uses the default sizes. */
static bool s_modest;

static void tune(uint32_t* pool_bytes)
{
	/* A 32-bit process has no address space for caches of hundreds of MiB, whatever the RAM of the machine. */
	uint64_t ram = (s_modest || sizeof(void*) < 8) ? 0 : jit_available_ram();

	g.max_blocks   = DEFAULT_BLOCKS;
	g.bucket_mask  = DEFAULT_BUCKETS - 1;
	g.ahead_budget = 0;
	*pool_bytes	   = DEFAULT_POOL_BYTES;
	if (ram >= AHEAD_RAM_PLENTY)
	{
		g.max_blocks   = DEFAULT_BLOCKS * 8;
		g.bucket_mask  = DEFAULT_BUCKETS * 8 - 1;
		g.ahead_budget = AHEAD_BUDGET_PLENTY;
		*pool_bytes	   = 512u << 20;
	}
	else if (ram >= AHEAD_RAM_ROOMY)
	{
		g.max_blocks   = DEFAULT_BLOCKS * 4;
		g.bucket_mask  = DEFAULT_BUCKETS * 4 - 1;
		g.ahead_budget = AHEAD_BUDGET_ROOMY;
		*pool_bytes	   = 256u << 20;
	}
	if (!s_hot_forced)
		s_hot = g.ahead_budget ? 1 : HOT_THRESHOLD;
	Log_Info("V.Flash JIT", "%llu MiB of RAM available: code cache up to %u MiB, %u blocks, %s", (unsigned long long)(ram >> 20), (unsigned)(*pool_bytes >> 20),
			 (unsigned)g.max_blocks, g.ahead_budget ? "translating ahead of execution" : "translating hot code only");
}

static void release(void)
{
	free(g.slots);
	free(g.buckets);
	free(g.heat);
	free(g.front);
	g.slots	  = NULL;
	g.buckets = NULL;
	g.heat	  = NULL;
	g.front	  = NULL;
}

static bool init(void)
{
	uint32_t pool_bytes;

	if (g.ready)
		return true;
	if (g.failed || !jit_host_supported())
		return false;
retry:
	tune(&pool_bytes);
	g.slots	  = (block_t*)calloc(g.max_blocks, sizeof(block_t));
	g.buckets = (uint32_t*)calloc((size_t)g.bucket_mask + 1, sizeof(uint32_t));
	g.heat	  = (heat_t*)calloc(HEAT_SIZE, sizeof(heat_t));
	g.front	  = (front_t*)calloc(FRONT_SIZE, sizeof(front_t));
	if (!g.slots || !g.buckets || !g.heat || !g.front || !jit_pool_create(&g.pool, pool_bytes))
	{
		release();
		if (g.ahead_budget && !s_modest)
		{
			s_modest = true;
			goto retry;
		}
		g.failed = true;
		return false;
	}
	if (!build_stubs())
	{
		jit_pool_destroy(&g.pool);
		release();
		g.failed = true;
		return false;
	}
	g.ready = true;
	return true;
}

void ArmJit_GetStats(uint64_t* blocks, uint64_t* block_insns, uint64_t* stepped)
{
	*blocks		 = g.st_blocks;
	*block_insns = g.st_block_insns;
	*stepped	 = g.st_stepped;
}

void ArmJit_SetHotThreshold(uint32_t runs)
{
	s_hot		 = runs;
	s_hot_forced = true;
}

uint32_t ArmJit_PoolUsed(void)
{
	return (uint32_t)g.pool.used;
}

/* Starts over with an empty pool: the shared routines depend on the memory
 * view, so a change to it means they are written again. */
static void rebuild(void)
{
	if (!g.ready)
		return;
	g.st_flushes++;
	jit_pool_reset(&g.pool);
	g.stub_end = 0;
	memset(g.code_map, 0, sizeof g.code_map);
	memset(g.front, 0, (size_t)FRONT_SIZE * sizeof(front_t));
	g.epoch++;
	g.nblocks = 0;
	memset(g.buckets, 0, ((size_t)g.bucket_mask + 1) * sizeof(uint32_t));
	if (!build_stubs())
		g.ready = false;
}

/* Field by field, because the padding of the struct is not initialized and a
 * memcmp over it reports a change on every call. */
static bool same_view(const ArmJitMemView* a, const ArmJitMemView* b)
{
	return a->tlb == b->tlb && a->entries == b->entries && a->stride == b->stride && a->off_tag == b->off_tag && a->off_rd == b->off_rd &&
		   a->off_wr == b->off_wr && a->gen == b->gen && a->touch == b->touch;
}

void ArmJit_SetMemView(const ArmJitMemView* view)
{
	if (!view)
	{
		if (g.have_view)
		{
			g.have_view = false;
			rebuild();
		}
		return;
	}
	if (g.have_view && same_view(&g.view, view))
		return;
	g.view		= *view;
	g.have_view = true;
	rebuild();
}

void ArmJit_Flush(void)
{
	if (!g.ready)
		return;
	g.st_flushes++;
	jit_pool_reset(&g.pool);
	g.pool.used = g.stub_end;
	memset(g.code_map, 0, sizeof g.code_map);
	memset(g.front, 0, (size_t)FRONT_SIZE * sizeof(front_t));
	g.epoch++;
	g.nblocks = 0;
	memset(g.buckets, 0, ((size_t)g.bucket_mask + 1) * sizeof(uint32_t));
}

void ArmJit_Shutdown(void)
{
	if (g.ready)
	{
		jit_pool_destroy(&g.pool);
		release();
	}
	memset(&g, 0, sizeof g);
}

/* Returns the block for the code at pc (host pointer h), translating when
 * there is none or the code in memory has changed since. */
static inline uint32_t hash_pc(uint32_t pc)
{
	uint32_t x = pc >> 2;

	return x ^ (x >> 11) ^ (x >> 17);
}

/* Marks the host page a block was read from as holding code, so a store to
 * it takes the slow path and is noticed. */
static void mark_code(const uint8_t* host, uint32_t pc)
{
	g.code_map[((uintptr_t)(host - (pc & 0xFFFu)) >> 12) & (CODE_MAP_SIZE - 1)] = 1;
}

/* Hotness counters live in two-way sets: an address uses the way that already
 * counts it, or takes over the colder one, so two busy addresses that share a
 * set cannot keep resetting each other. */
static heat_t* heat_of(uint32_t pc)
{
	/* a different hash from the cache's, so addresses that crowd one cache set do not crowd one set here too */
	heat_t* set = &g.heat[(((pc >> 2) * 2654435761u) >> 17 & (HEAT_SIZE / 2 - 1)) * 2];

	if (set[0].pc == pc)
		return &set[0];
	if (set[1].pc == pc)
		return &set[1];
	{
		heat_t* victim = set[0].runs <= set[1].runs ? &set[0] : &set[1];

		victim->pc	 = pc;
		victim->runs = 0;
		return victim;
	}
}

static inline front_t* front_of(uint32_t pc)
{
	return &g.front[((pc >> 2) ^ (pc >> 16)) & (FRONT_SIZE - 1)];
}

/* True if the words at host still equal the block's. */
static inline bool same_code(const uint8_t* host, const block_t* blk)
{
	const uint32_t* a = (const uint32_t*)host;

	for (uint32_t i = 0; i < blk->n; i++)
	{
		uint32_t w;

		memcpy(&w, a + i, 4);
		if (w != blk->words[i])
			return false;
	}
	return true;
}

static inline block_t* remember(front_t* f, ARM9* cpu, uint32_t pc, block_t* blk)
{
	f->pc	 = pc;
	f->epoch = g.epoch;
	f->gen	 = cpu->cp15.tlb_gen;
	f->blk	 = blk;
	return blk;
}

/* Translates the block at pc into blk, keeping its place in its chain. */
static bool translate_into(block_t* blk, uint32_t pc, const uint32_t* words, uint32_t want)
{
	uint32_t next = blk->next;
	bool ok;

	memset(blk, 0, sizeof *blk);
	ok		  = translate(pc, words, want, blk);
	blk->next = next;
	if (!ok)
		blk->pc = 1;
	return ok;
}

/* True when some block (current or stale) already exists for pc. */
static bool has_block(uint32_t pc)
{
	for (uint32_t i = g.buckets[hash_pc(pc) & g.bucket_mask]; i; i = g.slots[i - 1].next)
		if (g.slots[i - 1].pc == pc)
			return true;
	return false;
}

/* Addresses a block can lead to without going through a register: the target
 * of its closing branch and the instruction after it, wherever execution can
 * fall through or come back to (a call returns there). */
static void successors(const block_t* blk, uint32_t* queue, uint32_t* tail)
{
	uint32_t insn = blk->words[blk->n - 1];
	uint32_t ipc  = blk->pc + 4 * (blk->n - 1);
	bool cond	  = (insn >> 28) != 14;
	bool next	  = false;

	if (is_branch(insn))
	{
		if (*tail < AHEAD_QUEUE)
			queue[(*tail)++] = ipc + 8 + (uint32_t)((int32_t)(insn << 8) >> 6);
		next = cond || (insn & (1u << 24));
	}
	else if (((insn >> 24) & 15) == 15)
		next = true; /* a software interrupt returns to the next instruction */
	else
		next = cond || !ends_block(insn);
	if (next && *tail < AHEAD_QUEUE)
		queue[(*tail)++] = ipc + 4;
}

/* Translates the code a fresh block leads to before the game gets there, and
 * the code that one leads to in turn, until the budget is spent. What is
 * reachable through direct branches ends up compiled and resident, so only
 * computed jumps still wait for a first visit. Nothing here can change what
 * runs: a block is only ever entered through lookup, which checks it against
 * memory first, and bytes that are not code simply fail to translate. */
static void precompile(ARM9* cpu, const block_t* root)
{
	uint32_t queue[AHEAD_QUEUE], head = 0, tail = 0, budget = g.ahead_budget;

	if (!budget)
		return;
	successors(root, queue, &tail);
	while (head < tail && budget)
	{
		uint32_t pc = queue[head++], want, bucket, in_page;
		uint32_t words[MAX_BLOCK_INSNS];
		const uint8_t* h;
		heat_t* heat;
		block_t* blk;

		if ((pc & 3) || has_block(pc))
			continue;
		if (g.nblocks >= g.max_blocks || g.pool.size - g.pool.used <= POOL_LOW_WATER)
			return;
		h = Arm9_FetchPtr(cpu, pc);
		if (!h)
			continue;
		heat = heat_of(pc);
		if (heat->runs == NEVER_TRANSLATE)
			continue;
		in_page = (0x1000u - (pc & 0xFFFu)) / 4;
		want	= in_page < MAX_BLOCK_INSNS ? in_page : MAX_BLOCK_INSNS;
		memcpy(words, h, want * 4u);
		budget--;
		g.st_ahead++;
		blk		  = &g.slots[g.nblocks];
		blk->next = 0;
		if (!translate_into(blk, pc, words, want))
		{
			heat->runs = NEVER_TRANSLATE;
			continue;
		}
		bucket			  = hash_pc(pc) & g.bucket_mask;
		blk->next		  = g.buckets[bucket];
		g.buckets[bucket] = ++g.nblocks;
		blk->epoch		  = g.epoch;
		blk->gen		  = cpu->cp15.tlb_gen;
		blk->host		  = h;
		mark_code(h, pc);
		successors(blk, queue, &tail);
	}
}

static block_t* lookup(ARM9* cpu, uint32_t pc)
{
	front_t* front = front_of(pc);
	uint32_t bucket, in_page, want;
	block_t *stale = NULL, *blk;
	const uint8_t* h = NULL;
	uint32_t words[MAX_BLOCK_INSNS];
	heat_t* heat;

	if (front->pc == pc && front->epoch == g.epoch && front->gen == cpu->cp15.tlb_gen)
		return front->blk;
	bucket = hash_pc(pc) & g.bucket_mask;
	for (uint32_t i = g.buckets[bucket]; i; i = blk->next)
	{
		blk = &g.slots[i - 1];
		if (blk->pc != pc)
			continue;
		if (blk->epoch == g.epoch && blk->gen == cpu->cp15.tlb_gen)
			return remember(front, cpu, pc, blk);
		/* the mapping is unchanged while the generation is, so the host
		 * pointer saved with the block is still the right one */
		h = blk->gen == cpu->cp15.tlb_gen ? blk->host : Arm9_FetchPtr(cpu, pc);
		if (!h)
			return NULL;
		g.st_revalidated++;
		if (same_code(h, blk))
		{
			blk->epoch = g.epoch;
			blk->gen   = cpu->cp15.tlb_gen;
			blk->host  = h;
			mark_code(h, pc);
			return remember(front, cpu, pc, blk);
		}
		stale = blk;
		break;
	}
	if (!h)
		h = Arm9_FetchPtr(cpu, pc);
	if (!h)
		return NULL;
	heat = heat_of(pc);
	if (heat->runs == NEVER_TRANSLATE)
		return NULL;
	if (heat->runs < s_hot)
	{
		heat->runs++;
		return NULL;
	}
	in_page = (0x1000u - (pc & 0xFFFu)) / 4;
	want	= in_page < MAX_BLOCK_INSNS ? in_page : MAX_BLOCK_INSNS;
	memcpy(words, h, want * 4u);
	g.st_translated++;

	for (int attempt = 0; attempt < 2; attempt++)
	{
		bool fresh = !stale;

		if (fresh)
		{
			if (g.nblocks >= g.max_blocks)
			{
				ArmJit_Flush();
				bucket = hash_pc(pc) & g.bucket_mask;
			}
			blk		  = &g.slots[g.nblocks];
			blk->next = 0;
		}
		else
			blk = stale;
		if (translate_into(blk, pc, words, want))
		{
			if (fresh)
			{
				blk->next		  = g.buckets[bucket];
				g.buckets[bucket] = ++g.nblocks;
			}
			blk->epoch = g.epoch;
			blk->gen   = cpu->cp15.tlb_gen;
			blk->host  = h;
			mark_code(h, pc);
			remember(front, cpu, pc, blk);
			if (fresh)
				precompile(cpu, blk);
			return blk;
		}
		if (g.pool.size - g.pool.used > POOL_LOW_WATER)
		{
			/* Not a lack of room, so this block cannot be translated; remember
			 * that instead of throwing the whole cache away. */
			heat->runs = NEVER_TRANSLATE;
			return NULL;
		}
		ArmJit_Flush();
		stale  = NULL;
		bucket = hash_pc(pc) & g.bucket_mask;
		heat   = heat_of(pc);
	}
	return NULL;
}

uint64_t ArmJit_Run(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, void* ctx)
{
	uint64_t n	   = 0;
	bool straight = false;

	if (!init())
		return Jit_RunLean(cpu, stop, irqLines, irq, ctx);
	g.irq = irqLines;
	g.epoch++;
	if (++g.calls % JIT_LOG_INTERVAL == 0)
	{
		Log_Info("V.Flash JIT",
				 "last %u slices: %llu blocks run (%llu instructions), %llu instructions interpreted, %llu interpreter calls from translated code, "
				 "%llu blocks revalidated, %llu blocks translated (%llu ahead of execution), %llu cache flushes",
				 (unsigned)JIT_LOG_INTERVAL, (unsigned long long)(g.st_blocks - g.last_blocks), (unsigned long long)(g.st_block_insns - g.last_insns),
				 (unsigned long long)(g.st_stepped - g.last_stepped), (unsigned long long)(g.st_helpers - g.last_helpers),
				 (unsigned long long)(g.st_revalidated - g.last_revalidated), (unsigned long long)(g.st_translated - g.last_translated), (unsigned long long)(g.st_ahead - g.last_ahead),
				 (unsigned long long)(g.st_flushes - g.last_flushes));
		g.last_helpers	  = g.st_helpers;
		g.last_revalidated = g.st_revalidated;
		g.last_blocks = g.st_blocks;
		g.last_insns = g.st_block_insns;
		g.last_stepped = g.st_stepped;
		g.last_translated = g.st_translated;
		g.last_ahead	  = g.st_ahead;
		g.last_flushes = g.st_flushes;
	}
	while (cpu->cycles < stop)
	{
		block_t* blk = NULL;

		/* Blocks start at branch targets, so while cold code is being
		 * interpreted in a straight line there is nothing to look up. */
		if (!straight && !(irqLines[0] | irqLines[1]) && !(cpu->cpsr & ARM9_FLAG_T) && !(cpu->r[15] & 3))
			blk = lookup(cpu, cpu->r[15]);
		if (blk && cpu->cycles + blk->cyc_guard < stop)
		{
			g.cur	   = blk;
			g.cur_host = blk->host;
			uint32_t ran = blk->fn(cpu);

			g.st_blocks++;
			g.st_block_insns += ran;
			n += ran;
			straight = false;
		}
		else
		{
			uint32_t before = cpu->r[15];
			bool cold		= !blk && !straight;

			Arm9_Step(cpu);
			g.epoch++;
			g.st_stepped++;
			n++;
			if (irqLines[0] | irqLines[1])
				irq(ctx);
			straight = (cold || straight) && cpu->r[15] == before + 4;
			continue;
		}
		if (irqLines[0] | irqLines[1])
			irq(ctx);
	}
	return n;
}

#else

bool ArmJit_Available(void)
{
	return false;
}

uint64_t ArmJit_Run(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, void* ctx)
{
	return Jit_RunLean(cpu, stop, irqLines, irq, ctx);
}

void ArmJit_GetStats(uint64_t* blocks, uint64_t* block_insns, uint64_t* stepped)
{
	*blocks		 = 0;
	*block_insns = 0;
	*stepped	 = 0;
}

void ArmJit_SetMemView(const ArmJitMemView* view)
{
	(void)view;
}

void ArmJit_SetHotThreshold(uint32_t runs)
{
	(void)runs;
}

uint32_t ArmJit_PoolUsed(void)
{
	return 0;
}

void ArmJit_Flush(void)
{
}

void ArmJit_Shutdown(void)
{
}

#endif
