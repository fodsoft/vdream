// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "zsp400.h"

/* Recompiler for the ZSP400 core. It only runs inside a window in which no
 * timer can expire and no interrupt can be taken (the caller proves that), and
 * leaves exactly the state the interpreter would. Forms it does not translate
 * natively are run by the interpreter's own code, one step at a time.
 * Only x86-64 hosts have it; elsewhere Zsp400Jit_Available() is 0. */
int Zsp400Jit_Available(void);

/* Throws away all translations (program memory changed, state was loaded). */
void Zsp400Jit_Flush(void);

enum
{
	ZJ_STATUS_RAN	= 0, /* every step of the budget was used */
	ZJ_STATUS_CTL	= 1, /* a control-register write ran; the caller must re-evaluate its window */
	ZJ_STATUS_FAULT = 2	 /* the core stopped; the step that faulted counts as used */
};

/* Runs up to `steps` steps. Advances s->instructions and the timer dividers of
 * the running timers (`active`) like the interpreter's loop does. Returns the
 * number of steps used. */
uint64_t Zsp400Jit_Segment(ZSP400* s, uint8_t* pm, uint8_t* dm, const unsigned* active, uint64_t steps, int* status);

typedef struct
{
	uint64_t blocks, flushes, translated_insns;
	uint64_t entries, jit_steps, c_steps, short_exits, one_exits;
} ZjStats;
void Zsp400Jit_GetStats(ZjStats* out);

/* Shared with the interpreter. */
extern uint64_t g_zsp_code_gen;
int Zsp400_ExecFast(ZSP400* s, uint8_t* pm, uint8_t* dm, int* ctl);
