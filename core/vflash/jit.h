// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_JIT_H
#define VFLASH_JIT_H

#include "arm9.h"
#include <stdint.h>

/*
 * V.Flash execution engine: the part of the emulator that turns time into
 * ARM9 instructions, and the instrument that says where the host's time goes.
 *
 * What it is: a block runner. The ARM9 interpreter (arm9.c) is called through
 * a loop that used to ask, before and after every single instruction, whether
 * a breakpoint, a trace point or a pending interrupt needed attention. Here
 * those questions are answered once, when a slice starts: while nothing needs
 * watching the slice runs in a lean loop that looks at the interrupt line
 * only (a plain load), and drops to the careful loop the moment a debugger
 * feature is switched on. Both loops execute exactly the same instructions in
 * the same order; Jit_Selftest runs both on generated code and compares.
 *
 * Native code: when the host allows it, dynarec.c translates ARM blocks to
 * machine code and Hw_RunFrame runs those first; this runner executes whatever
 * the recompiler leaves to the interpreter (cold code, debugger features, the
 * instructions it hands back). With enough free RAM the recompiler translates
 * the code a block leads to ahead of execution and keeps it all resident.
 * Use VFLASH_PROF=1 to see where the time actually goes on a given game.
 */

typedef void (*JitIrqFn)(void* ctx);

/* Runs until cpu->cycles >= stop. `irqLines` are the interrupt controller's
 * pending lines; when either is non-zero after an instruction, `irq` is
 * called (it decides whether the CPU takes the interrupt). Returns the number
 * of instructions executed. */
uint64_t Jit_RunLean(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, void* ctx);

/* The same instructions, with the per-instruction hooks of the careful path:
 * `before` is called ahead of every instruction and returns non-zero to stop
 * the slice there (a breakpoint). */
typedef int (*JitBeforeFn)(void* ctx, uint32_t pc);
uint64_t Jit_RunChecked(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, JitBeforeFn before, void* ctx);

/* Both loops on the same generated program; returns 0 if they agree (and
 * fills *lean / *checked with nanoseconds per million instructions). */
int Jit_Selftest(double* leanNsPerMInst, double* checkedNsPerMInst);

/* ---- profiler (VFLASH_PROF=1) ------------------------------------------- */
typedef enum
{
	PROF_ARM = 0,
	PROF_DSP_TIMERS, /* the ZSP DSP, timers and audio generation */
	PROF_CD,
	PROF_LCD,
	PROF_GE, /* the 3D / 2D graphics engine */
	PROF_VE, /* the video engine: layers, YUV movies, output */
	PROF_GE_TRI,	/* inside PROF_GE: triangle rasterization */
	PROF_GE_SPRITE, /* inside PROF_GE: sprites */
	PROF_GE_FILL,	/* inside PROF_GE: rectangle fills */
	PROF_GE_SHADOW, /* inside the three above: resetting a shadow surface for a new draw target */
	PROF_GPU_KEY,	/* inside PROF_GE: hashing a texture's memory to find it in the GPU's copies */
	PROF_GPU_PREP,	/* inside PROF_GE: texture decode and upload, backdrop and stamps for the GPU */
	PROF_GPU_READ,	/* inside PROF_VE: waiting for the GPU and reading its picture back */
	PROF_VE_OUT,	/* inside PROF_VE: the finer-grid output stage (x2 and up) */
	PROF_COUNT
} ProfId;

extern int g_profOn;
void Prof_Init(void);
uint64_t Prof_Now(void);
void Prof_Add(ProfId id, uint64_t t0);
/* Call once per frame; every 120 frames prints the split through the log. */
void Prof_Frame(void);

#define PROF_BEGIN() (g_profOn ? Prof_Now() : 0)
#define PROF_END(id, t0) \
	do \
	{ \
		if (g_profOn) \
			Prof_Add((id), (t0)); \
	} while (0)

#endif
