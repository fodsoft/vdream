// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef JIT_H
#define JIT_H

#include <stdbool.h>
#include <stdint.h>

/* Block recompiler for the unSP CPU, for x86-64, x86 and arm64 hosts.
 *
 * Code that runs from ROM is translated in straight-line blocks. Register
 * ALU instructions and conditional jumps become native code; every other
 * instruction (anything that touches the bus, calls, pushes, multiplies)
 * runs through CPU_Tick itself, so its side effects and their order are the
 * interpreter's. RAM-resident code is never translated, which is why nothing
 * needs invalidating when the emulated program writes memory.
 *
 * Timing matches the interpreter: a block only runs when the interpreter
 * would also have run every instruction in it before the budget ran out. */

void UnspJit_Init(void);
void UnspJit_Shutdown(void);
bool UnspJit_IsSupported(void);
void UnspJit_FlushCache(void);

/* How many times a block must be reached before it is translated; code that
 * runs less often is interpreted. 0 translates everything (for tests). */
void UnspJit_SetHotThreshold(uint32_t runs);

/* Runs for at least `budget` cycles, or until the CPU halts. Returns the
 * cycles actually spent (may overshoot by one instruction). */
int32_t UnspJit_Run(int32_t budget);

/* Blocks run, and instructions that went straight to CPU_Tick instead. */
void UnspJit_GetStats(uint64_t* blocks, uint64_t* stepped);

/* Words an instruction occupies (1 or 2) and the cycles CPU_Tick charges for
 * it when a conditional jump is not taken. Exposed so the tests can check
 * both against the interpreter for every opcode. */
int UnspJit_InsnLength(uint16_t ins);
int UnspJit_InsnCycles(uint16_t ins);

#endif
