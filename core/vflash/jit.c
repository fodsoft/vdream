// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "jit.h"
#include "ge.h"
#include "trace.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#	include <windows.h>
#else
#	include <time.h>
#endif

uint64_t Jit_RunLean(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, void* ctx)
{
	uint64_t n = 0;

	while (cpu->cycles < stop)
	{
		Arm9_Step(cpu);
		n++;
		if (irqLines[0] | irqLines[1])
			irq(ctx);
	}
	return n;
}

uint64_t Jit_RunChecked(ARM9* cpu, uint64_t stop, const int* irqLines, JitIrqFn irq, JitBeforeFn before, void* ctx)
{
	uint64_t n = 0;

	while (cpu->cycles < stop)
	{
		if (before && before(ctx, cpu->r[15]))
			break;
		Arm9_Step(cpu);
		n++;
		if (irqLines[0] | irqLines[1])
			irq(ctx);
	}
	return n;
}

/* ---- profiler --------------------------------------------------------------- */

int g_profOn;
static uint64_t s_ns[PROF_COUNT];
static uint64_t s_frames, s_start;
static const char* const s_names[PROF_COUNT] = {"arm9",						 "dsp+timers+audio", "cd", "lcd", "graphics engine", "video engine",
														 "ge triangles", "ge sprites", "ge fills", "ge shadow reset",
														 "gpu texture keys", "gpu prepare", "gpu read-back", "ve output x2+"};

uint64_t Prof_Now(void)
{
#ifdef _WIN32
	static LARGE_INTEGER freq;
	LARGE_INTEGER now;

	if (!freq.QuadPart)
		QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&now);
	return (uint64_t)(now.QuadPart * 1000000000.0 / (double)freq.QuadPart);
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

void Prof_Init(void)
{
	g_profOn = getenv("VFLASH_PROF") != NULL;
	memset(s_ns, 0, sizeof s_ns);
	s_frames = 0;
	s_start	 = g_profOn ? Prof_Now() : 0;
}

void Prof_Add(ProfId id, uint64_t t0)
{
	s_ns[id] += Prof_Now() - t0;
}

void Prof_Frame(void)
{
	uint64_t now, wall, accounted = 0;
	char	 line[512];
	int		 n = 0;

	if (!g_profOn || ++s_frames < 120)
		return;
	now	 = Prof_Now();
	wall = now - s_start;
	for (int i = 0; i < PROF_GE_TRI; i++)
		accounted += s_ns[i];
	n += snprintf(line + n, sizeof line - (size_t)n, "[PROF] %.1f fps, %.2f ms/frame:", 120.0e9 / (double)wall,
				  (double)wall / 120.0e6);
	for (int i = 0; i < PROF_COUNT; i++)
		n += snprintf(line + n, sizeof line - (size_t)n, " %s %.0f%%", s_names[i], 100.0 * (double)s_ns[i] / (double)wall);
	snprintf(line + n, sizeof line - (size_t)n, " other %.0f%%\n",
			 100.0 * (double)(wall > accounted ? wall - accounted : 0) / (double)wall);
	TRACE(TRACE_HW, "%s", line);
	fputs(line, stderr);
		{
			char ge[320];

			Ge_ProfReport(ge, sizeof ge);
			TRACE(TRACE_HW, "%s", ge);
			fputs(ge, stderr);
		}
	memset(s_ns, 0, sizeof s_ns);
	s_frames = 0;
	s_start	 = now;
}

/* ---- self-test ------------------------------------------------------------ */

typedef struct
{
	uint8_t* ram;
} TestMem;

static uint32_t TRead32(void* c, uint32_t a)
{
	uint32_t v;
	memcpy(&v, ((TestMem*)c)->ram + (a & 0xFFFFF), 4);
	return v;
}
static uint16_t TRead16(void* c, uint32_t a)
{
	uint16_t v;
	memcpy(&v, ((TestMem*)c)->ram + (a & 0xFFFFF), 2);
	return v;
}
static uint8_t TRead8(void* c, uint32_t a)
{
	return ((TestMem*)c)->ram[a & 0xFFFFF];
}
static void TWrite32(void* c, uint32_t a, uint32_t v)
{
	memcpy(((TestMem*)c)->ram + (a & 0xFFFFF), &v, 4);
}
static void TWrite16(void* c, uint32_t a, uint16_t v)
{
	memcpy(((TestMem*)c)->ram + (a & 0xFFFFF), &v, 2);
}
static void TWrite8(void* c, uint32_t a, uint8_t v)
{
	((TestMem*)c)->ram[a & 0xFFFFF] = v;
}
static void NoIrq(void* c)
{
	(void)c;
}

/* A loop of mixed ALU, load/store and branch instructions that keeps changing
 * state, so any divergence between the two runners shows up in the registers. */
static const uint32_t s_prog[] = {
	0xE3A00001, /* mov r0,#1           */
	0xE3A01000, /* mov r1,#0           */
	0xE3A0B901, /* mov r11,#0x4000     */
	0xE0811000, /* L: add r1,r1,r0     */
	0xE2800003, /*    add r0,r0,#3     */
	0xE58B1000, /*    str r1,[r11]     */
	0xE59B2000, /*    ldr r2,[r11]     */
	0xE0222001, /*    eor r2,r2,r1     */
	0xE0033002, /*    and r3,r3,r2     */
	0xE1A04F80, /*    mov r4,r0,lsl #31*/
	0xE0944004, /*    adds r4,r4,r4    */
	0x2A000000, /*    bcs +0           */
	0xE2511001, /*    subs r1,r1,#1    */
	0xE1500001, /*    cmp r0,r1        */
	0xEAFFFFF3, /*    b L              */
};

static void LoadProgram(ARM9* cpu, TestMem* m)
{
	memset(m->ram, 0, 0x100000);
	memcpy(m->ram, s_prog, sizeof s_prog);
	memset(cpu, 0, sizeof *cpu);
	cpu->mem_ctx	 = m;
	cpu->mem_read32	 = TRead32;
	cpu->mem_read16	 = TRead16;
	cpu->mem_read8	 = TRead8;
	cpu->mem_write32 = TWrite32;
	cpu->mem_write16 = TWrite16;
	cpu->mem_write8	 = TWrite8;
	Arm9_Reset(cpu);
	cpu->r[15] = 0;
	cpu->cpsr  = ARM9_MODE_SVC | ARM9_FLAG_I | ARM9_FLAG_F;
}

int Jit_Selftest(double* leanNs, double* checkedNs)
{
	static uint8_t ramA[0x100000], ramB[0x100000];
	TestMem		   ma = {ramA}, mb = {ramB};
	ARM9		   a, b;
	const int	   zero[2] = {0, 0};
	uint64_t	   ia, ib, t0;
	const uint64_t span = 40000000ull;
	int			   same;

	LoadProgram(&a, &ma);
	LoadProgram(&b, &mb);
	t0 = Prof_Now();
	ia = Jit_RunLean(&a, span, zero, NoIrq, NULL);
	if (leanNs)
		*leanNs = (double)(Prof_Now() - t0) * 1e6 / (double)(ia ? ia : 1);
	t0 = Prof_Now();
	ib = Jit_RunChecked(&b, span, zero, NoIrq, NULL, NULL);
	if (checkedNs)
		*checkedNs = (double)(Prof_Now() - t0) * 1e6 / (double)(ib ? ib : 1);
	same = ia == ib && !memcmp(a.r, b.r, sizeof a.r) && a.cpsr == b.cpsr && a.cycles == b.cycles &&
		   !memcmp(ramA, ramB, 0x100000);
	return same ? 0 : 1;
}
