// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef JIT_EMIT_H
#define JIT_EMIT_H

#include "../platform.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Forward references one label can collect before it is bound. */
#define JIT_LABEL_FIXUPS 40

typedef enum
{
	JR_T0,
	JR_T1,
	JR_T2,
	JR_T3,
	JR_T4,
	JR_COUNT
} jit_reg;

typedef enum
{
	JC_EQ,
	JC_NE,
	JC_LTU,
	JC_GEU,
	JC_LEU,
	JC_GTU,
	JC_LT,
	JC_GE,
	JC_LE,
	JC_GT
} jit_cond;

typedef enum
{
	JA_KIND_REG,
	JA_KIND_IMM,
	JA_KIND_PTR,
	JA_KIND_CTX,
	JA_KIND_CTX_OFF
} jit_arg_kind;

typedef struct
{
	jit_arg_kind kind;
	uint64_t val;
} jit_arg;

#define JA_REG(r) ((jit_arg){JA_KIND_REG, (uint64_t)(r)})
#define JA_IMM(v) ((jit_arg){JA_KIND_IMM, (uint64_t)(uint32_t)(v)})
#define JA_PTR(p) ((jit_arg){JA_KIND_PTR, (uint64_t)(uintptr_t)(p)})
#define JA_CTX ((jit_arg){JA_KIND_CTX, 0})
#define JA_CTX_OFF(o) ((jit_arg){JA_KIND_CTX_OFF, (uint64_t)(o)})

#define JIT_MAX_CALL_ARGS 4

typedef struct
{
	uint8_t* base;
	size_t cap;
	size_t pos;
	bool overflow;
} jit_buf;

typedef struct
{
	int32_t pos;
	uint8_t nfix;
	uint32_t fix[JIT_LABEL_FIXUPS];
	bool overflow;
} jit_label;

/* Executable memory for generated code. Where the system allows a mapping
 * that is writable and executable at once, blocks are written in place with
 * no protection changes at all. Otherwise only the pages a block is written
 * into are made writable, never the whole pool. */
typedef struct
{
	uint8_t* base;
	size_t size;
	size_t used;
	bool rwx;
	size_t page;
	size_t win_lo;
	size_t win_hi;
} jit_pool;

typedef uint32_t (*jit_fn)(void* ctx);

bool jit_host_supported(void);

/* Physical memory that is free or can be reclaimed right now, in bytes; 0 when
 * the system does not say. Used to decide how much code a recompiler may keep. */
uint64_t jit_available_ram(void);

bool jit_pool_create(jit_pool* pool, size_t size);

/* As jit_pool_create; prefer_rwx = false forces the page-by-page scheme. */
bool jit_pool_create_mode(jit_pool* pool, size_t size, bool prefer_rwx);
void jit_pool_destroy(jit_pool* pool);
void jit_pool_reset(jit_pool* pool);
bool jit_pool_begin(jit_pool* pool, jit_buf* buf);
jit_fn jit_pool_commit(jit_pool* pool, jit_buf* buf);
void jit_pool_abort(jit_pool* pool);

void jit_label_init(jit_label* label);
void jit_label_bind(jit_buf* b, jit_label* label);

void jit_prologue(jit_buf* b);
void jit_ret(jit_buf* b, jit_reg src);
void jit_ret_imm(jit_buf* b, uint32_t imm);

void jit_movi(jit_buf* b, jit_reg d, uint32_t imm);
void jit_mov(jit_buf* b, jit_reg d, jit_reg s);
void jit_movp(jit_buf* b, jit_reg d, jit_reg s);

void jit_ld32(jit_buf* b, jit_reg d, int32_t off);
void jit_ld16(jit_buf* b, jit_reg d, int32_t off);
void jit_ld8(jit_buf* b, jit_reg d, int32_t off);
void jit_st32(jit_buf* b, jit_reg s, int32_t off);
void jit_st16(jit_buf* b, jit_reg s, int32_t off);
void jit_st8(jit_buf* b, jit_reg s, int32_t off);
void jit_ldp(jit_buf* b, jit_reg d, int32_t off);

/* Pointer-sized immediates and arithmetic, and loads and stores relative to a
 * pointer held in a register (off is a small constant displacement). */
void jit_movpi(jit_buf* b, jit_reg d, const void* p);
void jit_addp(jit_buf* b, jit_reg d, jit_reg base, jit_reg index);
void jit_ldb32(jit_buf* b, jit_reg d, jit_reg base, int32_t off);
void jit_ldbp(jit_buf* b, jit_reg d, jit_reg base, int32_t off);
void jit_stb32(jit_buf* b, jit_reg s, jit_reg base, int32_t off);

void jit_ldx32(jit_buf* b, jit_reg d, jit_reg base, jit_reg index);
void jit_ldx16(jit_buf* b, jit_reg d, jit_reg base, jit_reg index);
void jit_ldx8(jit_buf* b, jit_reg d, jit_reg base, jit_reg index);
void jit_stx32(jit_buf* b, jit_reg s, jit_reg base, jit_reg index);
void jit_stx16(jit_buf* b, jit_reg s, jit_reg base, jit_reg index);
void jit_stx8(jit_buf* b, jit_reg s, jit_reg base, jit_reg index);

void jit_add(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_sub(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_and(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_or(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_xor(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_mul(jit_buf* b, jit_reg d, jit_reg x, jit_reg y);
void jit_addi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm);
void jit_subi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm);
void jit_andi(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm);
void jit_ori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm);
void jit_xori(jit_buf* b, jit_reg d, jit_reg x, uint32_t imm);

void jit_shl(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount);
void jit_shr(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount);
void jit_sar(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount);
void jit_ror(jit_buf* b, jit_reg d, jit_reg x, jit_reg amount);
void jit_shli(jit_buf* b, jit_reg d, jit_reg x, unsigned amount);
void jit_shri(jit_buf* b, jit_reg d, jit_reg x, unsigned amount);
void jit_sari(jit_buf* b, jit_reg d, jit_reg x, unsigned amount);
void jit_rori(jit_buf* b, jit_reg d, jit_reg x, unsigned amount);

void jit_not(jit_buf* b, jit_reg d, jit_reg x);
void jit_neg(jit_buf* b, jit_reg d, jit_reg x);
void jit_ext8s(jit_buf* b, jit_reg d, jit_reg x);
void jit_ext16s(jit_buf* b, jit_reg d, jit_reg x);
void jit_ext8u(jit_buf* b, jit_reg d, jit_reg x);
void jit_ext16u(jit_buf* b, jit_reg d, jit_reg x);

void jit_setcc(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, jit_reg y);
void jit_setcci(jit_buf* b, jit_cond c, jit_reg d, jit_reg x, uint32_t imm);

void jit_br(jit_buf* b, jit_label* target);
void jit_brcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target);
void jit_brcci(jit_buf* b, jit_cond c, jit_reg x, uint32_t imm, jit_label* target);

/* Pointer-width compare of two registers; only JC_EQ and JC_NE. */
void jit_brpcc(jit_buf* b, jit_cond c, jit_reg x, jit_reg y, jit_label* target);

void jit_call(jit_buf* b, const void* fn, const jit_arg* args, int nargs);
void jit_call_ptr(jit_buf* b, const void* fn, const jit_arg* args, int nargs);

/* Shared routines written in generated code. jit_call_abs calls one that
 * lives in the same pool; it passes nothing and the routine may use any
 * register except the context, and must end with jit_ret_plain. */
void jit_call_abs(jit_buf* b, const void* target);
void jit_ret_plain(jit_buf* b);

/* *(uint64_t*)(ctx + off) += imm, with the carry, in a few instructions. */
void jit_add_ctx64(jit_buf* b, int32_t off, uint32_t imm);

#endif
