// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef JIT_EMIT_INTERNAL_H
#define JIT_EMIT_INTERNAL_H

#include "emit.h"
#include <string.h>

static inline bool jit_room(jit_buf* b, size_t n)
{
	if (b->overflow || b->pos + n > b->cap)
	{
		b->overflow = true;
		return false;
	}
	return true;
}

static inline void jit_e8(jit_buf* b, uint8_t v)
{
	if (jit_room(b, 1))
		b->base[b->pos++] = v;
}

static inline void jit_e32(jit_buf* b, uint32_t v)
{
	if (jit_room(b, 4))
	{
		memcpy(b->base + b->pos, &v, 4);
		b->pos += 4;
	}
}

static inline void jit_e64(jit_buf* b, uint64_t v)
{
	if (jit_room(b, 8))
	{
		memcpy(b->base + b->pos, &v, 8);
		b->pos += 8;
	}
}

void jit_patch_branch(jit_buf* b, uint32_t at, uint32_t target);
void jit_label_ref(jit_buf* b, jit_label* label, uint32_t at);

#endif
