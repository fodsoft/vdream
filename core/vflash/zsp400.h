// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>

/* Incremental architectural interpreter. Unsupported operations stop with
 * fault_pc/fault_op; they are never treated as NOPs. Cycle counts currently
 * count instructions, not superscalar issue groups. */
typedef struct
{
	uint16_t r[16], c[32], pc, flags;
	uint16_t fault_pc, fault_op;
	uint64_t instructions;
	int fault;
	uint16_t shadow[8], timer_reload[2];
	uint8_t timer_div[2];
	void* ctx;
	uint16_t (*read)(void*, uint16_t, int program);
	void (*write)(void*, uint16_t, uint16_t, int program);
} ZSP400;
void Zsp400_Reset(ZSP400* s);
int Zsp400_Step(ZSP400* s);
void Zsp400_RequestIrq(ZSP400* s, unsigned line);
/* Runs up to `budget` steps (same results as Zsp400_Step in a loop) and returns
 * how many were used. The two SRAM arrays are optional (NULL: none); they are
 * the program / data memories the host's callbacks would return for the
 * addresses the core reaches directly. */
/* Program memory may have been written behind the core's back (DMA, a loaded
 * state): translations made from it are no longer valid. */
void Zsp400_CodeChanged(void);
/* Whether Zsp400_Run may translate hot code (default on). */
void Zsp400_SetRecompiler(int enable);
uint64_t Zsp400_Run(ZSP400* s, uint8_t* program_sram, uint8_t* data_sram, uint64_t budget);
