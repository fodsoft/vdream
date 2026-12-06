// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "emit_internal.h"

#if defined(HOST_ARM64)

#	define CTX 19
#	define SCRATCH 16
#	define SCRATCH2 17
#	define XZR 31

static const uint8_t t_map[JR_COUNT] = {9, 10, 11, 12, 13};

static const uint8_t cc_map[] = {
	[JC_EQ] = 0, [JC_NE] = 1, [JC_LTU] = 3, [JC_GEU] = 2, [JC_LEU] = 9,
	[JC_GTU] = 8, [JC_LT] = 11, [JC_GE] = 10, [JC_LE] = 13, [JC_GT] = 12,
};

static inline int hw(jit_reg r)
{
	return t_map[r];
}

static void emit(jit_buf* b, uint32_t insn)
{
	jit_e32(b, insn);
}

static void mov_ri(jit_buf* b, int d, uint32_t imm)
{
	emit(b, 0x52800000u | ((imm & 0xFFFFu) << 5) | (uint32_t)d);
	if (imm >> 16)
		emit(b, 0x72A00000u | ((imm >> 16) << 5) | (uint32_t)d);
}

static void mov_rr(jit_buf* b, int d, int s)
{
	if (d != s)
		emit(b, 0x2A0003E0u | ((uint32_t)s << 16) | (uint32_t)d);
}

static void mov_ri64(jit_buf* b, int d, uint64_t imm)
{
	emit(b, 0xD2800000u | ((uint32_t)(imm & 0xFFFF) << 5) | (uint32_t)d);
	for (int hwd = 1; hwd < 4; hwd++)
		if ((imm >> (16 * hwd)) & 0xFFFF)
			emit(b, 0xF2800000u | ((uint32_t)hwd << 21) | ((uint32_t)((imm >> (16 * hwd)) & 0xFFFF) << 5) | (uint32_t)d);
}

void jit_patch_branch(jit_buf* b, uint32_t at, uint32_t target)
{
	int32_t words = ((int32_t)target - (int32_t)at) / 4;
	uint32_t insn;

	if (b->overflow)
		return;
	memcpy(&insn, b->base + at, 4);
	if ((insn & 0xFC000000u) == 0x14000000u)
		insn = (insn & 0xFC000000u) | ((uint32_t)words & 0x03FFFFFFu);
	else
		insn = (insn & 0xFF00001Fu) | (((uint32_t)words & 0x7FFFFu) << 5);
	memcpy(b->base + at, &insn, 4);
}

void jit_prologue(jit_buf* b)
{
	emit(b, 0xA9BE7BFDu);
	emit(b, 0xF9000BF3u);
	emit(b, 0xAA0003F3u);
}

static void epilogue(jit_buf* b)
{
	emit(b, 0xF9400BF3u);
	emit(b, 0xA8C27BFDu);
	emit(b, 0xD65F03C0u);
}

void jit_ret(jit_buf* b, jit_reg src)
{
	mov_rr(b, 0, hw(src));
	epilogue(b);
}

void jit_ret_imm(jit_buf* b, uint32_t imm)
{
	mov_ri(b, 0, imm);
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
		emit(b, 0xAA0003E0u | ((uint32_t)hw(s) << 16) | (uint32_t)hw(d));
}

static void mem_base(jit_buf* b, uint32_t base_op, int scale, int rt, int base, int off)
{
	if (off >= 0 && (off & ((1 << scale) - 1)) == 0 && (off >> scale) < 4096)
		emit(b, base_op | ((uint32_t)(off >> scale) << 10) | ((uint32_t)base << 5) | (uint32_t)rt);
	else
	{
		mov_ri(b, SCRATCH2, (uint32_t)off);
		emit(b, 0x8B000000u | ((uint32_t)SCRATCH2 << 16) | ((uint32_t)base << 5) | (uint32_t)SCRATCH);
		emit(b, base_op | ((uint32_t)SCRATCH << 5) | (uint32_t)rt);
	}
}

static void mem_imm(jit_buf* b, uint32_t base_op, int scale, int rt, int off)
{
	mem_base(b, base_op, scale, rt, CTX, off);
}

void jit_movpi(jit_buf* b, jit_reg d, const void* p)
{
	mov_ri64(b, hw(d), (uint64_t)(uintptr_t)p);
}

void jit_addp(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	emit(b, 0x8B200000u | ((uint32_t)hw(index) << 16) | (2u << 13) | ((uint32_t)hw(base) << 5) | (uint32_t)hw(d));
}

void jit_ldb32(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	mem_base(b, 0xB9400000u, 2, hw(d), hw(base), off);
}

void jit_ldbp(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	mem_base(b, 0xF9400000u, 3, hw(d), hw(base), off);
}

void jit_stb32(jit_buf* b, jit_reg s, jit_reg base, int32_t off)
{
	mem_base(b, 0xB9000000u, 2, hw(s), hw(base), off);
}

void jit_ld32(jit_buf* b, jit_reg d, int32_t off)
{
	mem_imm(b, 0xB9400000u, 2, hw(d), off);
}

void jit_ld16(jit_buf* b, jit_reg d, int32_t off)
{
	mem_imm(b, 0x79400000u, 1, hw(d), off);
}

void jit_ld8(jit_buf* b, jit_reg d, int32_t off)
{
	mem_imm(b, 0x39400000u, 0, hw(d), off);
}

void jit_ldp(jit_buf* b, jit_reg d, int32_t off)
{
	mem_imm(b, 0xF9400000u, 3, hw(d), off);
}

void jit_st32(jit_buf* b, jit_reg s, int32_t off)
{
	mem_imm(b, 0xB9000000u, 2, hw(s), off);
}

void jit_st16(jit_buf* b, jit_reg s, int32_t off)
{
	mem_imm(b, 0x79000000u, 1, hw(s), off);
}

void jit_st8(jit_buf* b, jit_reg s, int32_t off)
{
	mem_imm(b, 0x39000000u, 0, hw(s), off);
}

static void mem_idx(jit_buf* b, uint32_t op, int rt, int base, int index)
{
	emit(b, op | ((uint32_t)index << 16) | (2u << 13) | ((uint32_t)base << 5) | (uint32_t)rt);
}

void jit_ldx32(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	mem_idx(b, 0xB8600800u, hw(d), hw(base), hw(index));
}

void jit_ldx16(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	mem_idx(b, 0x78600800u, hw(d), hw(base), hw(index));
}

void jit_ldx8(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	mem_idx(b, 0x38600800u, hw(d), hw(base), hw(index));
}

void jit_stx32(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	mem_idx(b, 0xB8200800u, hw(s), hw(base), hw(index));
}

void jit_stx16(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	mem_idx(b, 0x78200800u, hw(s), hw(base), hw(index));
}

void jit_stx8(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	mem_idx(b, 0x38200800u, hw(s), hw(base), hw(index));
}

static void alu_rrr(jit_buf* b, uint32_t op, jit_reg d, jit_reg x, jit_reg y)
{
	emit(b, op | ((uint32_t)hw(y) << 16) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_add(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x0B000000u, d, x, y);
}

void jit_sub(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x4B000000u, d, x, y);
}

void jit_and(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x0A000000u, d, x, y);
}

void jit_or(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x2A000000u, d, x, y);
}

void jit_xor(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x4A000000u, d, x, y);
}

void jit_mul(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	alu_rrr(b, 0x1B007C00u, d, x, y);
}

static void alu_imm_via_scratch(jit_buf* b, uint32_t op, jit_reg d, jit_reg x, uint32_t imm)
{
	mov_ri(b, SCRATCH, imm);
	emit(b, op | ((uint32_t)SCRATCH << 16) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_addi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	if (imm < 4096)
		emit(b, 0x11000000u | (imm << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
	else
		alu_imm_via_scratch(b, 0x0B000000u, d, x, imm);
}

void jit_subi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	if (imm < 4096)
		emit(b, 0x51000000u | (imm << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
	else
		alu_imm_via_scratch(b, 0x4B000000u, d, x, imm);
}

void jit_andi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm_via_scratch(b, 0x0A000000u, d, x, imm);
}

void jit_ori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm_via_scratch(b, 0x2A000000u, d, x, imm);
}

void jit_xori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	alu_imm_via_scratch(b, 0x4A000000u, d, x, imm);
}

void jit_shl(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	alu_rrr(b, 0x1AC02000u, d, x, amount);
}

void jit_shr(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	alu_rrr(b, 0x1AC02400u, d, x, amount);
}

void jit_sar(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	alu_rrr(b, 0x1AC02800u, d, x, amount);
}

void jit_ror(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	alu_rrr(b, 0x1AC02C00u, d, x, amount);
}

void jit_shli(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	unsigned s = amount & 31;

	if (!s)
		mov_rr(b, hw(d), hw(x));
	else
		emit(b, 0x53000000u | ((uint32_t)((32 - s) & 31) << 16) | ((uint32_t)(31 - s) << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_shri(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	unsigned s = amount & 31;

	if (!s)
		mov_rr(b, hw(d), hw(x));
	else
		emit(b, 0x53000000u | ((uint32_t)s << 16) | (31u << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_sari(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	unsigned s = amount & 31;

	if (!s)
		mov_rr(b, hw(d), hw(x));
	else
		emit(b, 0x13000000u | ((uint32_t)s << 16) | (31u << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_rori(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	unsigned s = amount & 31;

	if (!s)
		mov_rr(b, hw(d), hw(x));
	else
		emit(b, 0x13800000u | ((uint32_t)hw(x) << 16) | ((uint32_t)s << 10) | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_not(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x2A2003E0u | ((uint32_t)hw(x) << 16) | (uint32_t)hw(d));
}

void jit_neg(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x4B0003E0u | ((uint32_t)hw(x) << 16) | (uint32_t)hw(d));
}

void jit_ext8s(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x13001C00u | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_ext16s(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x13003C00u | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_ext8u(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x53001C00u | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

void jit_ext16u(jit_buf* b, jit_reg d, jit_reg x)
{
	emit(b, 0x53003C00u | ((uint32_t)hw(x) << 5) | (uint32_t)hw(d));
}

static void cmp_rr(jit_buf* b, int x, int y)
{
	emit(b, 0x6B00001Fu | ((uint32_t)y << 16) | ((uint32_t)x << 5));
}

static void cmp_ri(jit_buf* b, int x, uint32_t imm)
{
	if (imm < 4096)
		emit(b, 0x7100001Fu | (imm << 10) | ((uint32_t)x << 5));
	else
	{
		mov_ri(b, SCRATCH, imm);
		cmp_rr(b, x, SCRATCH);
	}
}

static void cset(jit_buf* b, jit_cond c, int d)
{
	emit(b, 0x1A9F07E0u | ((uint32_t)(cc_map[c] ^ 1) << 12) | (uint32_t)d);
}

void jit_setcc(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, jit_reg y)
{
	cmp_rr(b, hw(x), hw(y));
	cset(b, c, hw(d));
}

void jit_setcci(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, uint32_t imm)
{
	cmp_ri(b, hw(x), imm);
	cset(b, c, hw(d));
}

void jit_br(jit_buf* b, jit_label* target)
{
	uint32_t at = (uint32_t)b->pos;

	emit(b, 0x14000000u);
	jit_label_ref(b, target, at);
}

static void bcond(jit_buf* b, jit_cond c, jit_label* target)
{
	uint32_t at = (uint32_t)b->pos;

	emit(b, 0x54000000u | cc_map[c]);
	jit_label_ref(b, target, at);
}

void jit_brcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	cmp_rr(b, hw(x), hw(y));
	bcond(b, c, target);
}

void jit_brpcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	emit(b, 0xEB00001Fu | ((uint32_t)hw(y) << 16) | ((uint32_t)hw(x) << 5));
	bcond(b, c, target);
}

void jit_brcci(jit_buf* b, jit_cond c, jit_reg x, uint32_t imm, jit_label* target)
{
	cmp_ri(b, hw(x), imm);
	bcond(b, c, target);
}

static void call_common(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	for (int i = 0; i < nargs && i < JIT_MAX_CALL_ARGS; i++)
	{
		jit_arg a = args[i];

		switch (a.kind)
		{
			case JA_KIND_REG:
				emit(b, 0xAA0003E0u | ((uint32_t)hw((jit_reg)a.val) << 16) | (uint32_t)i);
				break;
			case JA_KIND_IMM:
				mov_ri(b, i, (uint32_t)a.val);
				break;
			case JA_KIND_PTR:
				mov_ri64(b, i, a.val);
				break;
			case JA_KIND_CTX:
				emit(b, 0xAA0003E0u | ((uint32_t)CTX << 16) | (uint32_t)i);
				break;
			case JA_KIND_CTX_OFF:
				mov_ri(b, SCRATCH, (uint32_t)a.val);
				emit(b, 0x8B000000u | ((uint32_t)SCRATCH << 16) | ((uint32_t)CTX << 5) | (uint32_t)i);
				break;
		}
	}
	mov_ri64(b, SCRATCH, (uint64_t)(uintptr_t)fn);
	emit(b, 0xD63F0000u | ((uint32_t)SCRATCH << 5));
}

void jit_call(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
	mov_rr(b, hw(JR_T0), 0);
}

void jit_call_ptr(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	call_common(b, fn, args, nargs);
	emit(b, 0xAA0003E0u | ((uint32_t)0 << 16) | (uint32_t)hw(JR_T0));
}

void jit_call_abs(jit_buf* b, const void* target)
{
	intptr_t words = ((intptr_t)target - (intptr_t)(b->base + b->pos)) / 4;

	if (words > 0x1FFFFFF || words < -0x2000000)
	{
		b->overflow = true;
		return;
	}
	emit(b, 0x94000000u | ((uint32_t)words & 0x03FFFFFFu));
}

void jit_ret_plain(jit_buf* b)
{
	emit(b, 0xD65F03C0u);
}

void jit_add_ctx64(jit_buf* b, int32_t off, uint32_t imm)
{
	/* x16 = address, x17 = value, x8 = a large immediate */
	if ((uint32_t)off < 4096)
		emit(b, 0x91000000u | ((uint32_t)off << 10) | ((uint32_t)CTX << 5) | (uint32_t)SCRATCH);
	else
	{
		mov_ri(b, SCRATCH, (uint32_t)off);
		emit(b, 0x8B000000u | ((uint32_t)SCRATCH << 16) | ((uint32_t)CTX << 5) | (uint32_t)SCRATCH);
	}
	emit(b, 0xF9400000u | ((uint32_t)SCRATCH << 5) | (uint32_t)SCRATCH2);
	if (imm < 4096)
		emit(b, 0x91000000u | (imm << 10) | ((uint32_t)SCRATCH2 << 5) | (uint32_t)SCRATCH2);
	else
	{
		mov_ri(b, 8, imm);
		emit(b, 0x8B000000u | (8u << 16) | ((uint32_t)SCRATCH2 << 5) | (uint32_t)SCRATCH2);
	}
	emit(b, 0xF9000000u | ((uint32_t)SCRATCH << 5) | (uint32_t)SCRATCH2);
}

#endif
