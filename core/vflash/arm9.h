// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>
#include "cp15.h"

/* ARM926EJ-S CPU skeleton
 * Full ARMv5TEJ instruction set
 * Thumb support
 * DSP extensions
 * Java accelerator (Jazelle)
 */

#define ARM9_MODE_USR 0x10
#define ARM9_MODE_FIQ 0x11
#define ARM9_MODE_IRQ 0x12
#define ARM9_MODE_SVC 0x13
#define ARM9_MODE_ABT 0x17
#define ARM9_MODE_UND 0x1B
#define ARM9_MODE_SYS 0x1F

#define ARM9_FLAG_N (1u << 31) /* Negative */
#define ARM9_FLAG_Z (1u << 30) /* Zero */
#define ARM9_FLAG_C (1u << 29) /* Carry */
#define ARM9_FLAG_V (1u << 28) /* Overflow */
#define ARM9_FLAG_I (1 << 7)   /* IRQ disable */
#define ARM9_FLAG_F (1 << 6)   /* FIQ disable */
#define ARM9_FLAG_T (1 << 5)   /* Thumb mode */

struct ARM9
{
	uint32_t r[16]; /* r0-r15 (r15=PC, r14=LR, r13=SP) */
	uint32_t cpsr;	/* Current Program Status Register */
	uint32_t spsr;	/* Saved Program Status Register */

	/* Banked registers per mode */
	uint32_t r8_fiq, r9_fiq, r10_fiq, r11_fiq, r12_fiq;
	uint32_t r8_usr, r9_usr, r10_usr, r11_usr, r12_usr; /* R8-R12 outside FIQ */
	uint32_t r13_usr, r14_usr;							/* USR and SYS */
	uint32_t r13_fiq, r14_fiq, spsr_fiq;
	uint32_t r13_irq, r14_irq, spsr_irq;
	uint32_t r13_svc, r14_svc, spsr_svc;
	uint32_t r13_abt, r14_abt, spsr_abt;
	uint32_t r13_und, r14_und, spsr_und;

	uint64_t cycles;
	int thumb;

	CP15 cp15; /* System control coprocessor */

	/* Memory callbacks */
	void* mem_ctx;
	uint32_t (*mem_read32)(void* ctx, uint32_t addr);
	uint16_t (*mem_read16)(void* ctx, uint32_t addr);
	uint8_t (*mem_read8)(void* ctx, uint32_t addr);
	void (*mem_write32)(void* ctx, uint32_t addr, uint32_t val);
	void (*mem_write16)(void* ctx, uint32_t addr, uint16_t val);
	void (*mem_write8)(void* ctx, uint32_t addr, uint8_t val);
	/* Optional: host memory behind the 4 KB page holding addr, or NULL.
	 * Instruction fetches read through it while cp15.tlb_gen stays put. */
	const uint8_t* (*mem_page)(void* ctx, uint32_t addr);
	const uint8_t* fetch_ptr;
	uint32_t fetch_page, fetch_gen;

	/* VFP (Vector Floating-Point) coprocessor state — CP10/CP11 */
	float vfp_s[32];	/* S0-S31 single-precision registers */
	uint32_t vfp_fpscr; /* Floating-Point Status and Control Register */
	uint32_t vfp_fpexc; /* Floating-Point Exception Register */
};
typedef struct ARM9 ARM9;

void Arm9_Reset(ARM9* cpu);
int Arm9_Step(ARM9* cpu); /* returns cycles consumed */
void Arm9_Run(ARM9* cpu, int cycles);
const uint8_t* Arm9_FetchPtr(ARM9* cpu, uint32_t addr);
int Arm9_InsnCycles(uint32_t insn);
void Arm9_ExecArm(ARM9* cpu, uint32_t insn, uint32_t inst_addr);
void Arm9_Irq(ARM9* cpu);
void Arm9_Fiq(ARM9* cpu);
void Arm9_Swi(ARM9* cpu);
void Arm9_Undef(ARM9* cpu);
uint32_t Arm9_GetPc(ARM9* cpu);
