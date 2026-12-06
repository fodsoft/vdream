// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "emit_internal.h"

#if defined(HOST_X64) || defined(HOST_X86)

#	if defined(HOST_X64)
#		define X86_64 1
#	else
#		define X86_64 0
#	endif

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
	R10 = 10,
	R11 = 11,
	R12 = 12,
	R13 = 13,
	R14 = 14
};

#	define CTX RBX
#	define SCRATCH RCX

#	if X86_64
static const uint8_t t_map[JR_COUNT] = {RAX, R10, R12, R13, R14};
#	else
static const uint8_t t_map[JR_COUNT] = {RAX, RDX, RSI, RDI, RBP};
#	endif

static const uint8_t cc_map[] = {
	[JC_EQ] = 0x4, [JC_NE] = 0x5, [JC_LTU] = 0x2, [JC_GEU] = 0x3, [JC_LEU] = 0x6,
	[JC_GTU] = 0x7, [JC_LT] = 0xC, [JC_GE] = 0xD, [JC_LE] = 0xE, [JC_GT] = 0xF,
};

static inline int hw(jit_reg r)
{
	return t_map[r];
}

static void emit_rex(jit_buf* b, int w, int reg, int index, int base)
{
#	if X86_64
	uint8_t rex = (uint8_t)(0x40 | (w << 3) | (((reg >> 3) & 1) << 2) | (((index >> 3) & 1) << 1) | ((base >> 3) & 1));
	if (rex != 0x40)
		jit_e8(b, rex);
#	else
	(void)b;
	(void)w;
	(void)reg;
	(void)index;
	(void)base;
#	endif
}

static void op_rr(jit_buf* b, int w, uint8_t op, int reg, int rm)
{
	emit_rex(b, w, reg, 0, rm);
	jit_e8(b, op);
	jit_e8(b, (uint8_t)(0xC0 | ((reg & 7) << 3) | (rm & 7)));
}

static void op2_rr(jit_buf* b, int w, uint8_t op, int reg, int rm)
{
	emit_rex(b, w, reg, 0, rm);
	jit_e8(b, 0x0F);
	jit_e8(b, op);
	jit_e8(b, (uint8_t)(0xC0 | ((reg & 7) << 3) | (rm & 7)));
}

static void modrm_mem(jit_buf* b, int reg, int base, int index, int32_t disp)
{
	int mod;
	int sib = index >= 0 || (base & 7) == 4;

	if (disp == 0 && (base & 7) != 5)
		mod = 0;
	else if (disp >= -128 && disp <= 127)
		mod = 1;
	else
		mod = 2;
	jit_e8(b, (uint8_t)((mod << 6) | ((reg & 7) << 3) | (sib ? 4 : (base & 7))));
	if (sib)
		jit_e8(b, (uint8_t)(((index >= 0 ? (index & 7) : 4) << 3) | (base & 7)));
	if (mod == 1)
		jit_e8(b, (uint8_t)disp);
	else if (mod == 2)
		jit_e32(b, (uint32_t)disp);
}

static void op_mem(jit_buf* b, int w, uint8_t op, int reg, int base, int index, int32_t disp)
{
	emit_rex(b, w, reg, index >= 0 ? index : 0, base);
	jit_e8(b, op);
	modrm_mem(b, reg, base, index, disp);
}

static void op2_mem(jit_buf* b, int w, uint8_t op, int reg, int base, int index, int32_t disp)
{
	emit_rex(b, w, reg, index >= 0 ? index : 0, base);
	jit_e8(b, 0x0F);
	jit_e8(b, op);
	modrm_mem(b, reg, base, index, disp);
}

static void op_ri(jit_buf* b, int ext, int reg, uint32_t imm)
{
	emit_rex(b, 0, 0, 0, reg);
	if ((int32_t)imm >= -128 && (int32_t)imm <= 127)
	{
		jit_e8(b, 0x83);
		jit_e8(b, (uint8_t)(0xC0 | (ext << 3) | (reg & 7)));
		jit_e8(b, (uint8_t)imm);
	}
	else
	{
		jit_e8(b, 0x81);
		jit_e8(b, (uint8_t)(0xC0 | (ext << 3) | (reg & 7)));
		jit_e32(b, imm);
	}
}

static void mov_rr(jit_buf* b, int d, int s)
{
	if (d != s)
		op_rr(b, 0, 0x89, s, d);
}

static void mov_ri(jit_buf* b, int d, uint32_t imm)
{
	emit_rex(b, 0, 0, 0, d);
	jit_e8(b, (uint8_t)(0xB8 + (d & 7)));
	jit_e32(b, imm);
}

void jit_patch_branch(jit_buf* b, uint32_t at, uint32_t target)
{
	int32_t rel = (int32_t)target - (int32_t)(at + 4);

	if (b->overflow)
		return;
	memcpy(b->base + at, &rel, 4);
}

static void branch_to(jit_buf* b, jit_label* l)
{
	uint32_t at = (uint32_t)b->pos;

	jit_e32(b, 0);
	jit_label_ref(b, l, at);
}

void jit_prologue(jit_buf* b)
{
#	if X86_64
	jit_e8(b, 0x53);
	jit_e8(b, 0x41);
	jit_e8(b, 0x54);
	jit_e8(b, 0x41);
	jit_e8(b, 0x55);
	jit_e8(b, 0x41);
	jit_e8(b, 0x56);
	jit_e8(b, 0x48);
	jit_e8(b, 0x83);
	jit_e8(b, 0xEC);
	jit_e8(b, 40);
#		if defined(_WIN32)
	op_rr(b, 1, 0x89, RCX, RBX);
#		else
	op_rr(b, 1, 0x89, RDI, RBX);
#		endif
#	else
	jit_e8(b, 0x53);
	jit_e8(b, 0x56);
	jit_e8(b, 0x57);
	jit_e8(b, 0x55);
	jit_e8(b, 0x83);
	jit_e8(b, 0xEC);
	jit_e8(b, 28);
	op_mem(b, 0, 0x8B, RBX, RSP, -1, 48);
#	endif
}

static void epilogue(jit_buf* b)
{
#	if X86_64
	jit_e8(b, 0x48);
	jit_e8(b, 0x83);
	jit_e8(b, 0xC4);
	jit_e8(b, 40);
	jit_e8(b, 0x41);
	jit_e8(b, 0x5E);
	jit_e8(b, 0x41);
	jit_e8(b, 0x5D);
	jit_e8(b, 0x41);
	jit_e8(b, 0x5C);
	jit_e8(b, 0x5B);
#	else
	jit_e8(b, 0x83);
	jit_e8(b, 0xC4);
	jit_e8(b, 28);
	jit_e8(b, 0x5D);
	jit_e8(b, 0x5F);
	jit_e8(b, 0x5E);
	jit_e8(b, 0x5B);
#	endif
	jit_e8(b, 0xC3);
}

void jit_ret(jit_buf* b, jit_reg src)
{
	mov_rr(b, RAX, hw(src));
	epilogue(b);
}

void jit_ret_imm(jit_buf* b, uint32_t imm)
{
	mov_ri(b, RAX, imm);
	epilogue(b);
}

void jit_movi(jit_buf* b, jit_reg d, uint32_t imm)
{
	mov_ri(b, hw(d), imm);
}

void jit_mov(jit_buf* b, jit_reg d, jit_reg s)
{
	mov_rr(b, hw(d), hw(s));
}

void jit_movp(jit_buf* b, jit_reg d, jit_reg s)
{
	if (hw(d) != hw(s))
		op_rr(b, X86_64, 0x89, hw(s), hw(d));
}

void jit_ld32(jit_buf* b, jit_reg d, int32_t off)
{
	op_mem(b, 0, 0x8B, hw(d), CTX, -1, off);
}

void jit_ld16(jit_buf* b, jit_reg d, int32_t off)
{
	op2_mem(b, 0, 0xB7, hw(d), CTX, -1, off);
}

void jit_ld8(jit_buf* b, jit_reg d, int32_t off)
{
	op2_mem(b, 0, 0xB6, hw(d), CTX, -1, off);
}

void jit_ldp(jit_buf* b, jit_reg d, int32_t off)
{
	op_mem(b, X86_64, 0x8B, hw(d), CTX, -1, off);
}

void jit_st32(jit_buf* b, jit_reg s, int32_t off)
{
	op_mem(b, 0, 0x89, hw(s), CTX, -1, off);
}

void jit_st16(jit_buf* b, jit_reg s, int32_t off)
{
	jit_e8(b, 0x66);
	op_mem(b, 0, 0x89, hw(s), CTX, -1, off);
}

static int byte_src(jit_buf* b, jit_reg s)
{
#	if X86_64
	(void)b;
	return hw(s);
#	else
	if (hw(s) < 4)
		return hw(s);
	mov_rr(b, SCRATCH, hw(s));
	return SCRATCH;
#	endif
}

static void byte_store_rex(jit_buf* b, int reg)
{
#	if X86_64
	if (reg >= 4 && reg < 8)
		jit_e8(b, 0x40);
#	else
	(void)b;
	(void)reg;
#	endif
}

void jit_st8(jit_buf* b, jit_reg s, int32_t off)
{
	int r = byte_src(b, s);

	byte_store_rex(b, r);
	op_mem(b, 0, 0x88, r, CTX, -1, off);
}

void jit_ldx32(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	op_mem(b, 0, 0x8B, hw(d), hw(base), hw(index), 0);
}

void jit_ldx16(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	op2_mem(b, 0, 0xB7, hw(d), hw(base), hw(index), 0);
}

void jit_ldx8(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	op2_mem(b, 0, 0xB6, hw(d), hw(base), hw(index), 0);
}

void jit_movpi(jit_buf* b, jit_reg d, const void* p)
{
#	if X86_64
	emit_rex(b, 1, 0, 0, hw(d));
	jit_e8(b, (uint8_t)(0xB8 + (hw(d) & 7)));
	jit_e64(b, (uint64_t)(uintptr_t)p);
#	else
	mov_ri(b, hw(d), (uint32_t)(uintptr_t)p);
#	endif
}

void jit_addp(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	op_mem(b, X86_64, 0x8D, hw(d), hw(base), hw(index), 0);
}

void jit_ldb32(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	op_mem(b, 0, 0x8B, hw(d), hw(base), -1, off);
}

void jit_ldbp(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	op_mem(b, X86_64, 0x8B, hw(d), hw(base), -1, off);
}

void jit_stb32(jit_buf* b, jit_reg s, jit_reg base, int32_t off)
{
	op_mem(b, 0, 0x89, hw(s), hw(base), -1, off);
}

void jit_stx32(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	op_mem(b, 0, 0x89, hw(s), hw(base), hw(index), 0);
}

void jit_stx16(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	jit_e8(b, 0x66);
	op_mem(b, 0, 0x89, hw(s), hw(base), hw(index), 0);
}

void jit_stx8(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	int r = byte_src(b, s);

	byte_store_rex(b, r);
	op_mem(b, 0, 0x88, r, hw(base), hw(index), 0);
}

static void alu3(jit_buf* b, uint8_t op, bool commutative, jit_reg d, jit_reg x, jit_reg y)
{
	int hd = hw(d), hx = hw(x), hy = hw(y);

	if (hd == hx)
		op_rr(b, 0, op, hy, hd);
	else if (hd == hy && commutative)
		op_rr(b, 0, op, hx, hd);
	else if (hd == hy)
	{
		mov_rr(b, SCRATCH, hx);
		op_rr(b, 0, op, hy, SCRATCH);
		mov_rr(b, hd, SCRATCH);
	}
	else
	{
		mov_rr(b, hd, hx);
		op_rr(b, 0, op, hy, hd);
	}
}

void jit_add(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu3(b, 0x01, true, d, x, y);
}

void jit_sub(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu3(b, 0x29, false, d, x, y);
}

void jit_and(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu3(b, 0x21, true, d, x, y);
}

void jit_or(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu3(b, 0x09, true, d, x, y);
}

void jit_xor(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu3(b, 0x31, true, d, x, y);
}

void jit_mul(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	int hd = hw(d), hx = hw(x), hy = hw(y);

	if (hd == hx)
		op2_rr(b, 0, 0xAF, hd, hy);
	else if (hd == hy)
		op2_rr(b, 0, 0xAF, hd, hx);
	else
	{
		mov_rr(b, hd, hx);
		op2_rr(b, 0, 0xAF, hd, hy);
	}
}

static void alu_imm(jit_buf* b, int ext, jit_reg d, jit_reg x, uint32_t imm)
{
	mov_rr(b, hw(d), hw(x));
	op_ri(b, ext, hw(d), imm);
}

void jit_addi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm(b, 0, d, x, imm);
}

void jit_subi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm(b, 5, d, x, imm);
}

void jit_andi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm(b, 4, d, x, imm);
}

void jit_ori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm(b, 1, d, x, imm);
}

void jit_xori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm(b, 6, d, x, imm);
}

static void shift_var(jit_buf* b, int ext, jit_reg d, jit_reg x, jit_reg amount)
{
	mov_rr(b, SCRATCH, hw(amount));
	mov_rr(b, hw(d), hw(x));
	op_rr(b, 0, 0xD3, ext, hw(d));
}

void jit_shl(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	shift_var(b, 4, d, x, amount);
}

void jit_shr(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	shift_var(b, 5, d, x, amount);
}

void jit_sar(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	shift_var(b, 7, d, x, amount);
}

void jit_ror(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	shift_var(b, 1, d, x, amount);
}

static void shift_imm(jit_buf* b, int ext, jit_reg d, jit_reg x, unsigned amount)
{
	mov_rr(b, hw(d), hw(x));
	if (!(amount & 31))
		return;
	op_rr(b, 0, 0xC1, ext, hw(d));
	jit_e8(b, (uint8_t)(amount & 31));
}

void jit_shli(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	shift_imm(b, 4, d, x, amount);
}

void jit_shri(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	shift_imm(b, 5, d, x, amount);
}

void jit_sari(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	shift_imm(b, 7, d, x, amount);
}

void jit_rori(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	shift_imm(b, 1, d, x, amount);
}

void jit_not(jit_buf* b, jit_reg d, jit_reg x)
{
	mov_rr(b, hw(d), hw(x));
	op_rr(b, 0, 0xF7, 2, hw(d));
}

void jit_neg(jit_buf* b, jit_reg d, jit_reg x)
{
	mov_rr(b, hw(d), hw(x));
	op_rr(b, 0, 0xF7, 3, hw(d));
}

void jit_ext8s(jit_buf* b, jit_reg d, jit_reg x)
{
	int r = byte_src(b, x);

	byte_store_rex(b, r);
	op2_rr(b, 0, 0xBE, hw(d), r);
}

void jit_ext8u(jit_buf* b, jit_reg d, jit_reg x)
{
	int r = byte_src(b, x);

	byte_store_rex(b, r);
	op2_rr(b, 0, 0xB6, hw(d), r);
}

void jit_ext16s(jit_buf* b, jit_reg d, jit_reg x)
{
	op2_rr(b, 0, 0xBF, hw(d), hw(x));
}

void jit_ext16u(jit_buf* b, jit_reg d, jit_reg x)
{
	op2_rr(b, 0, 0xB7, hw(d), hw(x));
}

static void setcc_scratch(jit_buf* b, jit_cond c, jit_reg d)
{
	emit_rex(b, 0, 0, 0, SCRATCH);
	jit_e8(b, 0x0F);
	jit_e8(b, (uint8_t)(0x90 | cc_map[c]));
	jit_e8(b, (uint8_t)(0xC0 | (SCRATCH & 7)));
	op2_rr(b, 0, 0xB6, hw(d), SCRATCH);
}

void jit_setcc(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, jit_reg y)
{
	op_rr(b, 0, 0x39, hw(y), hw(x));
	setcc_scratch(b, c, d);
}

void jit_setcci(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, uint32_t imm)
{
	op_ri(b, 7, hw(x), imm);
	setcc_scratch(b, c, d);
}

void jit_br(jit_buf* b, jit_label* target)
{
	jit_e8(b, 0xE9);
	branch_to(b, target);
}

static void jcc(jit_buf* b, jit_cond c, jit_label* target)
{
	jit_e8(b, 0x0F);
	jit_e8(b, (uint8_t)(0x80 | cc_map[c]));
	branch_to(b, target);
}

void jit_brcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	op_rr(b, 0, 0x39, hw(y), hw(x));
	jcc(b, c, target);
}

void jit_brpcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	op_rr(b, X86_64, 0x39, hw(y), hw(x));
	jcc(b, c, target);
}

void jit_brcci(jit_buf* b, jit_cond c, jit_reg x, uint32_t imm, jit_label* target)
{
	op_ri(b, 7, hw(x), imm);
	jcc(b, c, target);
}

#	if X86_64

#		if defined(_WIN32)
static const uint8_t arg_regs[] = {RCX, RDX, 8, 9};
#		else
static const uint8_t arg_regs[] = {RDI, RSI, RDX, RCX};
#		endif

static void load_arg(jit_buf* b, int dst, jit_arg a)
{
	switch (a.kind)
	{
		case JA_KIND_REG:
			op_rr(b, 1, 0x89, hw((jit_reg)a.val), dst);
			break;
		case JA_KIND_IMM:
			mov_ri(b, dst, (uint32_t)a.val);
			break;
		case JA_KIND_PTR:
			emit_rex(b, 1, 0, 0, dst);
			jit_e8(b, (uint8_t)(0xB8 + (dst & 7)));
			jit_e64(b, a.val);
			break;
		case JA_KIND_CTX:
			op_rr(b, 1, 0x89, CTX, dst);
			break;
		case JA_KIND_CTX_OFF:
			op_mem(b, 1, 0x8D, dst, CTX, -1, (int32_t)a.val);
			break;
	}
}

static void call_common(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	for (int i = 0; i < nargs && i < JIT_MAX_CALL_ARGS; i++)
		load_arg(b, arg_regs[i], args[i]);
	emit_rex(b, 1, 0, 0, R11);
	jit_e8(b, (uint8_t)(0xB8 + (R11 & 7)));
	jit_e64(b, (uint64_t)(uintptr_t)fn);
	jit_e8(b, 0x41);
	jit_e8(b, 0xFF);
	jit_e8(b, 0xD3);
}

void jit_call(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
	mov_rr(b, RAX, RAX);
}

void jit_call_ptr(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
}

#	else

static void call_common(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	for (int i = 0; i < nargs && i < JIT_MAX_CALL_ARGS; i++)
	{
		jit_arg a = args[i];

		switch (a.kind)
		{
			case JA_KIND_REG:
				op_mem(b, 0, 0x89, hw((jit_reg)a.val), RSP, -1, 4 * i);
				break;
			case JA_KIND_IMM:
			case JA_KIND_PTR:
				jit_e8(b, 0xC7);
				modrm_mem(b, 0, RSP, -1, 4 * i);
				jit_e32(b, (uint32_t)a.val);
				break;
			case JA_KIND_CTX:
				op_mem(b, 0, 0x89, CTX, RSP, -1, 4 * i);
				break;
			case JA_KIND_CTX_OFF:
				op_mem(b, 0, 0x8D, SCRATCH, CTX, -1, (int32_t)a.val);
				op_mem(b, 0, 0x89, SCRATCH, RSP, -1, 4 * i);
				break;
		}
	}
	mov_ri(b, SCRATCH, (uint32_t)(uintptr_t)fn);
	jit_e8(b, 0xFF);
	jit_e8(b, (uint8_t)(0xD0 | SCRATCH));
}

void jit_call(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
}

void jit_call_ptr(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
}

#	endif

void jit_call_abs(jit_buf* b, const void* target)
{
	intptr_t rel = (intptr_t)target - (intptr_t)(b->base + b->pos + 5);

	if (rel > INT32_MAX || rel < INT32_MIN)
	{
		b->overflow = true;
		return;
	}
	jit_e8(b, 0xE8);
	jit_e32(b, (uint32_t)(int32_t)rel);
}

void jit_ret_plain(jit_buf* b)
{
	jit_e8(b, 0xC3);
}

void jit_add_ctx64(jit_buf* b, int32_t off, uint32_t imm)
{
#	if X86_64
	emit_rex(b, 1, 0, 0, CTX);
	jit_e8(b, 0x81);
	modrm_mem(b, 0, CTX, -1, off);
	jit_e32(b, imm);
#	else
	jit_e8(b, 0x81);
	modrm_mem(b, 0, CTX, -1, off);
	jit_e32(b, imm);
	jit_e8(b, 0x83);
	modrm_mem(b, 2, CTX, -1, off + 4);
	jit_e8(b, 0);
#	endif
}

#endif
