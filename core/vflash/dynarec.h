// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_DYNAREC_H
#define VFLASH_DYNAREC_H

#include "arm9.h"
#include "jit.h"
#include <stdbool.h>
#include <stdint.h>

bool ArmJit_Available(void);

/* Where the memory system keeps its software TLB, so translated loads and
 * stores can probe it directly. Entries are {tag, ..., read page, write page}
 * at the given offsets; a tag is (virtual page | 1), a NULL page pointer means
 * the access has to go through the memory callbacks, and entries are only
 * valid while *gen equals cpu->cp15.tlb_gen. Every store also bumps *touch.
 * Without a view (or with NULL) loads and stores run through the interpreter. */
typedef struct
{
	void* tlb;
	uint32_t entries; /* power of two */
	uint32_t stride;
	uint32_t off_tag, off_rd, off_wr;
	const uint32_t* gen;
	uint64_t* touch;
} ArmJitMemView;

void ArmJit_SetMemView(const ArmJitMemView* view);

/* How many times a block must be reached before it is translated; code that
 * runs less often is interpreted. 0 translates everything (for tests). */
void ArmJit_SetHotThreshold(uint32_t runs);

/* Bytes of the code pool in use, including the shared routines. For tests. */
uint32_t ArmJit_PoolUsed(void);

/* Same contract as Jit_RunLean: runs until cpu->cycles >= stop and returns the
 * number of instructions executed. Falls back to the interpreter on hosts
 * without a code generator. */
uint64_t ArmJit_Run(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, void* ctx);

/* Counters since start: blocks entered, instructions run inside blocks, and
 * instructions that went through the interpreter instead. */
void ArmJit_GetStats(uint64_t* blocks, uint64_t* block_insns, uint64_t* stepped);

void ArmJit_Flush(void);
void ArmJit_Shutdown(void);

#endif
