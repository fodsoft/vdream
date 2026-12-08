// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/*
 * Hosts that cannot run the JITs (WebAssembly, 32-bit ARM, ...) have no emitter. The pool of common.c never
 * hands out a buffer there, so the interpreters are the only thing that runs and these are never called: they
 * exist so the code that mentions the emitters still links.
 */
#include "emit_internal.h"

#if !HOST_CAN_JIT

void jit_patch_branch(jit_buf* b, uint32_t at, uint32_t target)
{
	(void)b;
	(void)at;
	(void)target;
}

void jit_prologue(jit_buf* b)
{
	(void)b;
}

void jit_ret(jit_buf* b, jit_reg src)
{
	(void)b;
	(void)src;
}

void jit_ret_imm(jit_buf* b, uint32_t imm)
{
	(void)b;
	(void)imm;
}

void jit_movi(jit_buf* b, jit_reg d, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)imm;
}

void jit_mov(jit_buf* b, jit_reg d, jit_reg s)
{
	(void)b;
	(void)d;
	(void)s;
}

void jit_movp(jit_buf* b, jit_reg d, jit_reg s)
{
	(void)b;
	(void)d;
	(void)s;
}

void jit_ld32(jit_buf* b, jit_reg d, int32_t off)
{
	(void)b;
	(void)d;
	(void)off;
}

void jit_ld16(jit_buf* b, jit_reg d, int32_t off)
{
	(void)b;
	(void)d;
	(void)off;
}

void jit_ld8(jit_buf* b, jit_reg d, int32_t off)
{
	(void)b;
	(void)d;
	(void)off;
}

void jit_st32(jit_buf* b, jit_reg s, int32_t off)
{
	(void)b;
	(void)s;
	(void)off;
}

void jit_st16(jit_buf* b, jit_reg s, int32_t off)
{
	(void)b;
	(void)s;
	(void)off;
}

void jit_st8(jit_buf* b, jit_reg s, int32_t off)
{
	(void)b;
	(void)s;
	(void)off;
}

void jit_ldp(jit_buf* b, jit_reg d, int32_t off)
{
	(void)b;
	(void)d;
	(void)off;
}

void jit_movpi(jit_buf* b, jit_reg d, const void* p)
{
	(void)b;
	(void)d;
	(void)p;
}

void jit_addp(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	(void)b;
	(void)d;
	(void)base;
	(void)index;
}

void jit_ldb32(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	(void)b;
	(void)d;
	(void)base;
	(void)off;
}

void jit_ldbp(jit_buf* b, jit_reg d, jit_reg base, int32_t off)
{
	(void)b;
	(void)d;
	(void)base;
	(void)off;
}

void jit_stb32(jit_buf* b, jit_reg s, jit_reg base, int32_t off)
{
	(void)b;
	(void)s;
	(void)base;
	(void)off;
}

void jit_ldx32(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	(void)b;
	(void)d;
	(void)base;
	(void)index;
}

void jit_ldx16(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	(void)b;
	(void)d;
	(void)base;
	(void)index;
}

void jit_ldx8(jit_buf* b, jit_reg d, jit_reg base, jit_reg index)
{
	(void)b;
	(void)d;
	(void)base;
	(void)index;
}

void jit_stx32(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	(void)b;
	(void)s;
	(void)base;
	(void)index;
}

void jit_stx16(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	(void)b;
	(void)s;
	(void)base;
	(void)index;
}

void jit_stx8(jit_buf* b, jit_reg s, jit_reg base, jit_reg index)
{
	(void)b;
	(void)s;
	(void)base;
	(void)index;
}

void jit_add(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_sub(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_and(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_or(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_xor(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_mul(jit_buf* b, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)d;
	(void)x;
	(void)y;
}

void jit_addi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_subi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_andi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_ori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_xori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_shl(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_shr(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_sar(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_ror(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_shli(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_shri(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_sari(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_rori(jit_buf* b, jit_reg d, jit_reg x, unsigned amount)
{
	(void)b;
	(void)d;
	(void)x;
	(void)amount;
}

void jit_not(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_neg(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_ext8s(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_ext16s(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_ext8u(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_ext16u(jit_buf* b, jit_reg d, jit_reg x)
{
	(void)b;
	(void)d;
	(void)x;
}

void jit_setcc(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, jit_reg y)
{
	(void)b;
	(void)c;
	(void)d;
	(void)x;
	(void)y;
}

void jit_setcci(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, uint32_t imm)
{
	(void)b;
	(void)c;
	(void)d;
	(void)x;
	(void)imm;
}

void jit_br(jit_buf* b, jit_label* target)
{
	(void)b;
	(void)target;
}

void jit_brcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	(void)b;
	(void)c;
	(void)x;
	(void)y;
	(void)target;
}

void jit_brcci(jit_buf* b, jit_cond c, jit_reg x, uint32_t imm, jit_label* target)
{
	(void)b;
	(void)c;
	(void)x;
	(void)imm;
	(void)target;
}

void jit_brpcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target)
{
	(void)b;
	(void)c;
	(void)x;
	(void)y;
	(void)target;
}

void jit_call(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	(void)b;
	(void)fn;
	(void)args;
	(void)nargs;
}

void jit_call_ptr(jit_buf* b, const void* fn, const jit_arg* args, int nargs)
{
	(void)b;
	(void)fn;
	(void)args;
	(void)nargs;
}

void jit_call_abs(jit_buf* b, const void* target)
{
	(void)b;
	(void)target;
}

void jit_ret_plain(jit_buf* b)
{
	(void)b;
}

void jit_add_ctx64(jit_buf* b, int32_t off, uint32_t imm)
{
	(void)b;
	(void)off;
	(void)imm;
}

#endif
