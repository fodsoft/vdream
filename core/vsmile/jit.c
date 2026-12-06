// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "jit.h"
#include "../jit/emit.h"
#include "bus.h"
#include "cpu.h"
#include "log.h"
#include "platform.h"
#include "vsmile.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define SETS 1024
#define WAYS 4
#define HEAT_SIZE 8192
/* Translating a block costs far more than interpreting it a few times, so
 * code that runs only once or twice is never worth compiling. */
#define HOT_THRESHOLD 8
#define NEVER 0xFFFFFFFFu
#define MAX_INSNS 24
#define MAX_WORDS 48
/* A block has to fit in one slice of the run loop (64 cycles) to ever run. */
#define MAX_BLOCK_CYCLES 40
#define POOL_BYTES (4u << 20)

#define OFF_R16(i) ((int32_t)(offsetof(CPU_t, r) + 2u * (unsigned)(i)))
#define OFF_SR OFF_R16(6)
#define OFF_PC OFF_R16(7)
#define OFF_SB ((int32_t)offsetof(CPU_t, sb))

#define SR_C 0x0040u
#define SR_S 0x0080u
#define SR_N 0x0100u
#define SR_Z 0x0200u

#define RA JR_T0
#define RB JR_T1
#define RR JR_T2
#define RF JR_T3
#define RX JR_T4

typedef struct
{
	uint32_t addr;
	uint32_t runs;
} heat_t;

typedef struct
{
	uint32_t addr;
	uint32_t nwords;
	uint32_t guard;
	jit_fn fn;
	uint16_t words[MAX_WORDS];
} block_t;

static uint32_t s_hot = HOT_THRESHOLD;

static struct
{
	jit_pool pool;
	block_t* slots;
	uint8_t* rr;
	heat_t* heat;
	bool ready;
	int32_t acc;
	uint64_t st_blocks;
	uint64_t st_stepped;
} g;

static inline unsigned f_op0(uint16_t i)
{
	return (i >> 12) & 15;
}
static inline unsigned f_opa(uint16_t i)
{
	return (i >> 9) & 7;
}
static inline unsigned f_op1(uint16_t i)
{
	return (i >> 6) & 7;
}
static inline unsigned f_opn(uint16_t i)
{
	return (i >> 3) & 7;
}
static inline unsigned f_opb(uint16_t i)
{
	return i & 7;
}
static inline unsigned f_imm(uint16_t i)
{
	return i & 0x3f;
}

/* The row of the interpreter's dispatch table an instruction lands in. */
static inline unsigned insn_type(uint16_t i)
{
	return ((f_op1(i) == 2) << 1) | (f_opa(i) == 7 && f_op1(i) < 2);
}

int UnspJit_InsnLength(uint16_t ins)
{
	if (f_op0(ins) == 15)
		return (f_op1(ins) == 1 || f_op1(ins) == 2) ? 2 : 1;
	if (f_op0(ins) == 5 || f_op0(ins) == 7 || f_op0(ins) == 14)
		return 1;
	if (insn_type(ins) == 0 && f_op1(ins) == 4 && f_opn(ins) >= 1 && f_opn(ins) <= 3)
		return 2;
	return 1;
}

static int operand_cycles(uint16_t ins)
{
	bool pc = f_opa(ins) == 7;

	switch (f_op1(ins))
	{
		case 0:
			return 6;
		case 1:
			return 2;
		case 3:
			return pc ? 7 : 6;
		case 4:
			switch (f_opn(ins))
			{
				case 1:
					return pc ? 5 : 4;
				case 2:
				case 3:
					return pc ? 8 : 7;
				default:
					return pc ? 5 : 3;
			}
		case 5:
			return pc ? 5 : 3;
		case 6:
		case 7:
			return pc ? 6 : 5;
	}
	return 0;
}

int UnspJit_InsnCycles(uint16_t ins)
{
	unsigned op0 = f_op0(ins);
	int cycles;

	if (op0 == 15)
	{
		switch (f_op1(ins))
		{
			case 0:
			case 4:
				cycles = 12;
				break;
			case 1:
				cycles = 9;
				break;
			case 2:
				cycles = 5;
				break;
			case 5:
				cycles = 2;
				break;
			default:
				cycles = 0;
		}
	}
	else if (insn_type(ins) == 1)
		cycles = 2;
	else if (insn_type(ins) == 2)
	{
		if (op0 == 9)
			cycles = ins == 0x9a98 ? 8 : 2 * (int)f_opn(ins) + 4;
		else if (op0 == 13)
			cycles = 2 * (int)f_opn(ins) + 4;
		else
			cycles = 0;
	}
	else if (op0 == 5 || op0 == 7 || op0 == 14)
		cycles = 0;
	else
		cycles = operand_cycles(ins);
	return cycles < 1 ? 1 : cycles;
}

/* A POP of more registers than exist runs past the end of the register file
 * in the interpreter and overwrites the instruction's own fields, so its cost
 * is not a function of the opcode. Never translated. */
static bool is_unsafe_pop(uint16_t ins)
{
	return insn_type(ins) == 2 && f_op0(ins) == 9 && ins != 0x9a98 && f_opa(ins) + f_opn(ins) > 7;
}

static bool is_jump(uint16_t ins)
{
	return insn_type(ins) == 1 && f_op0(ins) != 15;
}

/* Register ALU forms that need no bus access. The destination must be a
 * plain register: r6 holds the code segment and r7 is the program counter. */
static bool is_native_alu(uint16_t ins)
{
	unsigned op0 = f_op0(ins);
	unsigned op1 = f_op1(ins);
	unsigned opn = f_opn(ins);

	if (insn_type(ins) != 0 || f_opa(ins) > 5)
		return false;
	switch (op0)
	{
		case 0:
		case 1:
		case 2:
		case 3:
		case 4:
		case 6:
		case 8:
		case 9:
		case 10:
		case 11:
		case 12:
			break;
		default:
			return false;
	}
	if (op1 == 1 || op1 == 5 || op1 == 6)
		return true;
	return op1 == 4 && opn != 2 && opn != 3;
}

/* Instructions after which the block cannot continue: they redirect the
 * program counter or the code segment. */
static bool ends_block(uint16_t ins)
{
	unsigned op0 = f_op0(ins);

	if (op0 == 15)
		return f_op1(ins) == 1 || f_op1(ins) == 2 || f_op1(ins) == 3 || f_op1(ins) >= 6;
	if (insn_type(ins) == 2)
		return true;
	if (insn_type(ins) == 0 && (f_opa(ins) == 6 || f_opa(ins) == 7))
		return true;
	return op0 == 5 || op0 == 7 || op0 == 14;
}

static void ld_reg(jit_buf* b, jit_reg t, unsigned r, uint32_t ipc)
{
	if (r == 7)
		jit_movi(b, t, (ipc + 1) & 0xffff);
	else
		jit_ld16(b, t, OFF_R16(r));
}

/* RA = first operand, RB = second operand, with the shift buffer updated the
 * way the addressing mode does. */
static void emit_operands(jit_buf* b, uint16_t ins, uint16_t w2, uint32_t ipc)
{
	unsigned op1 = f_op1(ins);
	unsigned opn = f_opn(ins);
	unsigned opb = f_opb(ins);

	jit_ld16(b, RA, OFF_R16(f_opa(ins)));
	if (op1 == 1)
	{
		jit_movi(b, RB, f_imm(ins));
		return;
	}
	if (op1 == 4 && opn == 0)
	{
		ld_reg(b, RB, opb, ipc);
		return;
	}
	if (op1 == 4 && opn == 1)
	{
		ld_reg(b, RA, opb, ipc);
		jit_movi(b, RB, w2);
		return;
	}
	if (op1 == 6)
	{
		jit_ld8(b, RX, OFF_SB);
		ld_reg(b, RB, opb, ipc);
		jit_shli(b, RF, RX, 16);
		jit_or(b, RB, RB, RF);
		jit_shli(b, RB, RB, 4);
		jit_or(b, RB, RB, RX);
		if (opn & 4)
		{
			jit_shri(b, RB, RB, opn - 3);
			jit_andi(b, RX, RB, 0xf);
		}
		else
		{
			jit_shli(b, RB, RB, opn + 1);
			jit_shri(b, RX, RB, 20);
			jit_andi(b, RX, RX, 0xf);
		}
		jit_st8(b, RX, OFF_SB);
		jit_shri(b, RB, RB, 4);
		jit_andi(b, RB, RB, 0xffff);
		return;
	}
	if (op1 == 5 && !(opn & 4))
	{
		jit_ld8(b, RX, OFF_SB);
		jit_shli(b, RX, RX, 16);
		ld_reg(b, RB, opb, ipc);
		jit_or(b, RB, RB, RX);
		jit_shli(b, RB, RB, opn + 1);
		jit_shri(b, RX, RB, 16);
		jit_andi(b, RX, RX, 0xf);
		jit_st8(b, RX, OFF_SB);
		jit_andi(b, RB, RB, 0xffff);
		return;
	}
	ld_reg(b, RB, opb, ipc);
	jit_shli(b, RB, RB, 4);
	jit_ld8(b, RX, OFF_SB);
	jit_or(b, RB, RB, RX);
	if (op1 == 4)
	{
		jit_shri(b, RF, RB, 19);
		jit_andi(b, RF, RF, 1);
		jit_neg(b, RF, RF);
		jit_andi(b, RF, RF, 0xf00000u);
		jit_or(b, RB, RB, RF);
	}
	jit_shri(b, RB, RB, opn - 3);
	jit_andi(b, RX, RB, 0xf);
	jit_st8(b, RX, OFF_SB);
	jit_shri(b, RB, RB, 4);
	jit_andi(b, RB, RB, 0xffff);
}

static void emit_alu(jit_buf* b, uint16_t ins, uint16_t w2, uint32_t ipc)
{
	unsigned op0	= f_op0(ins);
	bool carry_flag = op0 <= 4 && op0 != 6;
	bool sub		= op0 == 2 || op0 == 3 || op0 == 4;
	bool store		= op0 != 4 && op0 != 12;

	emit_operands(b, ins, w2, ipc);
	switch (op0)
	{
		case 0:
			jit_add(b, RR, RA, RB);
			break;
		case 1:
			jit_ld16(b, RX, OFF_SR);
			jit_shri(b, RX, RX, 6);
			jit_andi(b, RX, RX, 1);
			jit_add(b, RR, RA, RB);
			jit_add(b, RR, RR, RX);
			break;
		case 2:
		case 4:
			jit_xori(b, RX, RB, 0xffff);
			jit_add(b, RR, RA, RX);
			jit_addi(b, RR, RR, 1);
			break;
		case 3:
			jit_xori(b, RX, RB, 0xffff);
			jit_add(b, RR, RA, RX);
			jit_ld16(b, RX, OFF_SR);
			jit_shri(b, RX, RX, 6);
			jit_andi(b, RX, RX, 1);
			jit_add(b, RR, RR, RX);
			break;
		case 6:
			jit_neg(b, RR, RB);
			jit_andi(b, RR, RR, 0xffff);
			break;
		case 8:
			jit_xor(b, RR, RA, RB);
			break;
		case 9:
			jit_mov(b, RR, RB);
			break;
		case 10:
			jit_or(b, RR, RA, RB);
			break;
		default:
			jit_and(b, RR, RA, RB);
	}

	if (carry_flag)
	{
		jit_xor(b, RA, RA, RB);
		if (sub)
			jit_xori(b, RA, RA, 0x8000);
		jit_shri(b, RA, RA, 15);
		jit_andi(b, RA, RA, 1);
		jit_shri(b, RB, RR, 16);
		jit_andi(b, RB, RB, 1);
		jit_xor(b, RA, RA, RB);
		jit_shli(b, RB, RB, 6);
		jit_shli(b, RA, RA, 7);
		jit_or(b, RB, RB, RA);
		jit_shri(b, RA, RR, 7);
		jit_andi(b, RA, RA, SR_N);
		jit_or(b, RB, RB, RA);
		jit_andi(b, RR, RR, 0xffff);
		jit_setcci(b, JC_EQ, RA, RR, 0);
		jit_shli(b, RA, RA, 9);
		jit_or(b, RB, RB, RA);
		jit_ld16(b, RX, OFF_SR);
		jit_andi(b, RX, RX, ~(SR_C | SR_S | SR_N | SR_Z));
		jit_or(b, RB, RB, RX);
		jit_st16(b, RB, OFF_SR);
	}
	else
	{
		jit_shri(b, RA, RR, 7);
		jit_andi(b, RA, RA, SR_N);
		jit_setcci(b, JC_EQ, RB, RR, 0);
		jit_shli(b, RB, RB, 9);
		jit_or(b, RA, RA, RB);
		jit_ld16(b, RX, OFF_SR);
		jit_andi(b, RX, RX, ~(SR_N | SR_Z));
		jit_or(b, RX, RX, RA);
		jit_st16(b, RX, OFF_SR);
	}
	if (store)
		jit_st16(b, RR, OFF_R16(f_opa(ins)));
}

/* Branches to `skip` when the jump's condition is false. */
static void emit_jump_cond(jit_buf* b, unsigned op0, jit_label* skip)
{
	if (op0 == 14)
		return;
	jit_ld16(b, RA, OFF_SR);
	switch (op0)
	{
		case 0:
			jit_andi(b, RA, RA, SR_C);
			jit_brcci(b, JC_NE, RA, 0, skip);
			break;
		case 1:
			jit_andi(b, RA, RA, SR_C);
			jit_brcci(b, JC_EQ, RA, 0, skip);
			break;
		case 2:
			jit_andi(b, RA, RA, SR_S);
			jit_brcci(b, JC_NE, RA, 0, skip);
			break;
		case 3:
			jit_andi(b, RA, RA, SR_S);
			jit_brcci(b, JC_EQ, RA, 0, skip);
			break;
		case 4:
			jit_andi(b, RA, RA, SR_Z);
			jit_brcci(b, JC_NE, RA, 0, skip);
			break;
		case 5:
			jit_andi(b, RA, RA, SR_Z);
			jit_brcci(b, JC_EQ, RA, 0, skip);
			break;
		case 6:
			jit_andi(b, RA, RA, SR_N);
			jit_brcci(b, JC_NE, RA, 0, skip);
			break;
		case 7:
			jit_andi(b, RA, RA, SR_N);
			jit_brcci(b, JC_EQ, RA, 0, skip);
			break;
		case 8:
			jit_andi(b, RA, RA, SR_Z | SR_C);
			jit_brcci(b, JC_EQ, RA, SR_C, skip);
			break;
		case 9:
			jit_andi(b, RA, RA, SR_Z | SR_C);
			jit_brcci(b, JC_NE, RA, SR_C, skip);
			break;
		case 10:
			jit_andi(b, RA, RA, SR_Z | SR_S);
			jit_brcci(b, JC_EQ, RA, 0, skip);
			break;
		case 11:
			jit_andi(b, RA, RA, SR_Z | SR_S);
			jit_brcci(b, JC_NE, RA, 0, skip);
			break;
		case 12:
		case 13:
			jit_shri(b, RB, RA, 1);
			jit_xor(b, RA, RA, RB);
			jit_andi(b, RA, RA, SR_S);
			jit_brcci(b, op0 == 12 ? JC_NE : JC_EQ, RA, 0, skip);
			break;
	}
}

/* Leaves the block at linear address `next`, charging `cycles` natively. */
static void emit_exit(jit_buf* b, uint32_t cur_cs, uint32_t next, uint32_t cycles)
{
	next &= 0x3fffffu;
	jit_movi(b, RA, next & 0xffff);
	jit_st16(b, RA, OFF_PC);
	if ((next >> 16) != cur_cs)
	{
		jit_ld16(b, RA, OFF_SR);
		jit_andi(b, RA, RA, 0xffc0u);
		jit_ori(b, RA, RA, next >> 16);
		jit_st16(b, RA, OFF_SR);
	}
	jit_ret_imm(b, cycles);
}

/* Runs one instruction through the interpreter. Reports whether the block
 * must stop: the program counter is not where straight-line code puts it, an
 * interrupt became pending, or the CPU halted. */
static uint32_t helper_tick(CPU_t* cpu, uint32_t ipc, uint32_t next, uint32_t pending)
{
	g.acc += (int32_t)pending;
	CPU_SetCSPC(ipc);
	g.acc += CPU_Tick();
	return CPU_GetCSPC() != next || cpu->irqPending || VSmile_IsHalted();
}

typedef struct
{
	jit_buf b;
	jit_label stub[MAX_INSNS];
	bool stub_used[MAX_INSNS];
} emit_t;

static bool translate(uint32_t addr, const uint16_t* words, uint32_t avail, block_t* out)
{
	emit_t* e = (emit_t*)calloc(1, sizeof *e);
	uint32_t w = 0, n = 0, cost_all = 0, last_cost = 0, pending = 0;
	uint32_t cur_cs = addr >> 16;
	bool open		= true;
	bool ok			= false;

	if (!e)
		return false;
	if (!jit_pool_begin(&g.pool, &e->b))
		goto done;
	jit_prologue(&e->b);
	for (uint32_t i = 0; i < MAX_INSNS; i++)
		jit_label_init(&e->stub[i]);

	while (open && n < MAX_INSNS && w < avail && w < MAX_WORDS)
	{
		uint16_t ins = words[w];
		uint32_t len = (uint32_t)UnspJit_InsnLength(ins);
		uint32_t ipc = addr + w;
		uint32_t cost;

		if (w + len > avail || w + len > MAX_WORDS || (ipc & 0xffff) + len > 0xffff || is_unsafe_pop(ins))
			break;
		cost = (uint32_t)UnspJit_InsnCycles(ins);
		if (n > 0 && cost_all + cost > MAX_BLOCK_CYCLES)
			break;
		out->words[w] = ins;
		if (len == 2)
			out->words[w + 1] = words[w + 1];
		last_cost = cost;
		cost_all += cost;

		if (is_jump(ins))
		{
			unsigned op0   = f_op0(ins);
			int32_t off	   = f_op1(ins) ? -(int32_t)f_imm(ins) : (int32_t)f_imm(ins);
			uint32_t taken = (ipc + 1 + (uint32_t)off) & 0x3fffffu;
			jit_label skip;

			jit_label_init(&skip);
			emit_jump_cond(&e->b, op0, &skip);
			emit_exit(&e->b, cur_cs, taken, pending + cost + 2);
			if (op0 != 14)
			{
				jit_label_bind(&e->b, &skip);
				emit_exit(&e->b, cur_cs, ipc + 1, pending + cost);
			}
			w += len;
			n++;
			open = false;
			break;
		}
		if (is_native_alu(ins))
		{
			emit_alu(&e->b, ins, len == 2 ? words[w + 1] : 0, ipc);
			pending += cost;
			w += len;
			n++;
			continue;
		}
		{
			jit_arg args[4] = {JA_CTX, JA_IMM(ipc), JA_IMM(ipc + len), JA_IMM(pending)};

			jit_call(&e->b, (const void*)helper_tick, args, 4);
			pending = 0;
		}
		w += len;
		n++;
		if (ends_block(ins))
		{
			jit_ret_imm(&e->b, 0);
			open = false;
			break;
		}
		jit_brcci(&e->b, JC_NE, RA, 0, &e->stub[n - 1]);
		e->stub_used[n - 1] = true;
	}

	if (n == 0)
	{
		jit_pool_abort(&g.pool);
		goto done;
	}
	if (open)
		emit_exit(&e->b, cur_cs, addr + w, pending);
	for (uint32_t i = 0; i < n; i++)
	{
		if (!e->stub_used[i])
			continue;
		jit_label_bind(&e->b, &e->stub[i]);
		jit_ret_imm(&e->b, 0);
	}
	out->fn = jit_pool_commit(&g.pool, &e->b);
	if (!out->fn)
		goto done;
	out->addr	 = addr;
	out->nwords	 = w;
	out->guard	 = cost_all - last_cost;
	ok			 = true;
done:
	free(e);
	return ok;
}

bool UnspJit_IsSupported(void)
{
	return g.ready;
}

void UnspJit_Init(void)
{
	UnspJit_Shutdown();
	if (!jit_host_supported())
		return;
	g.slots = (block_t*)calloc((size_t)SETS * WAYS, sizeof(block_t));
	g.rr	= (uint8_t*)calloc(SETS, 1);
	g.heat	= (heat_t*)calloc(HEAT_SIZE, sizeof(heat_t));
	if (!g.slots || !g.rr || !g.heat || !jit_pool_create(&g.pool, POOL_BYTES))
	{
		free(g.slots);
		free(g.rr);
		free(g.heat);
		g.slots = NULL;
		g.rr	= NULL;
		g.heat	= NULL;
		Log_Warn("unSP JIT", "Executable memory unavailable, using the interpreter");
		return;
	}
	g.ready = true;
	Log_Info("unSP JIT", "Ready");
}

void UnspJit_Shutdown(void)
{
	if (g.ready)
	{
		jit_pool_destroy(&g.pool);
		free(g.slots);
		free(g.rr);
		free(g.heat);
	}
	memset(&g, 0, sizeof g);
}

void UnspJit_FlushCache(void)
{
	if (!g.ready)
		return;
	jit_pool_reset(&g.pool);
	memset(g.slots, 0, (size_t)SETS * WAYS * sizeof(block_t));
	memset(g.rr, 0, SETS);
	memset(g.heat, 0, (size_t)HEAT_SIZE * sizeof(heat_t));
}

static inline uint32_t hash_addr(uint32_t a)
{
	return a ^ (a >> 10) ^ (a >> 16);
}

void UnspJit_SetHotThreshold(uint32_t runs)
{
	s_hot = runs;
}

static block_t* lookup(uint32_t addr, const uint16_t* code, uint32_t avail)
{
	uint32_t set_index = hash_addr(addr) & (SETS - 1);
	block_t* set	   = &g.slots[set_index * WAYS];
	block_t *stale = NULL, *empty = NULL, *blk;
	uint32_t want = avail < MAX_WORDS ? avail : MAX_WORDS;
	heat_t* heat  = &g.heat[hash_addr(addr) & (HEAT_SIZE - 1)];

	for (uint32_t w = 0; w < WAYS; w++)
	{
		if (!set[w].fn)
			empty = empty ? empty : &set[w];
		else if (set[w].addr == addr)
		{
			if (!memcmp(code, set[w].words, set[w].nwords * 2u))
				return &set[w];
			stale = &set[w];
		}
	}
	if (heat->addr != addr)
	{
		heat->addr = addr;
		heat->runs = 0;
	}
	if (heat->runs == NEVER)
		return NULL;
	if (heat->runs < s_hot)
	{
		heat->runs++;
		return NULL;
	}
	blk = stale ? stale : empty ? empty : &set[g.rr[set_index]++ % WAYS];
	memset(blk, 0, sizeof *blk);
	if (translate(addr, code, want, blk))
		return blk;
	if (g.pool.used + 4096 > g.pool.size)
	{
		UnspJit_FlushCache();
		blk = &g.slots[set_index * WAYS];
		if (translate(addr, code, want, blk))
			return blk;
	}
	memset(blk, 0, sizeof *blk);
	g.heat[hash_addr(addr) & (HEAT_SIZE - 1)] = (heat_t){addr, NEVER};
	return NULL;
}

void UnspJit_GetStats(uint64_t* blocks, uint64_t* stepped)
{
	*blocks	 = g.st_blocks;
	*stepped = g.st_stepped;
}

int32_t UnspJit_Run(int32_t budget)
{
	int32_t total	= 0;
	CPU_t* cpu		= CPU_GetCpuPtr();
	bool straight	= false;

	while (total < budget && !VSmile_IsHalted())
	{
		block_t* blk = NULL;

		/* Blocks start at jump targets, so while cold code is interpreted in
		 * a straight line there is nothing to look up. */
		if (g.ready && !cpu->irqPending && !straight)
		{
			uint32_t addr  = CPU_GetCSPC();
			uint32_t avail = 0;
			const uint16_t* code = Bus_CodePtr(addr, &avail);

			if (code)
				blk = lookup(addr, code, avail);
		}
		if (blk && total + (int32_t)blk->guard < budget)
		{
			g.acc = 0;
			total += (int32_t)blk->fn(cpu) + g.acc;
			g.st_blocks++;
			straight = false;
		}
		else
		{
			uint32_t before = CPU_GetCSPC();
			bool cold		= !blk && !straight;
			uint32_t delta;

			total += CPU_Tick();
			g.st_stepped++;
			delta	 = (CPU_GetCSPC() - before) & 0x3fffffu;
			straight = (cold || straight) && (delta == 1 || delta == 2);
		}
	}
	return total;
}
