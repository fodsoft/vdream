// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "cpuinfo.h"
#include "platform.h"
#include <stdio.h>
#include <string.h>

#if defined(HOST_X64) || defined(HOST_X86)
#	define HOST_X86_FAMILY 1
#	if defined(_MSC_VER) && !defined(__clang__)
#		include <intrin.h>
#	else
#		include <cpuid.h>
#	endif
#endif

static HostCpu s_cpu;

#ifdef HOST_X86_FAMILY
static void Cpuid(unsigned leaf, unsigned sub, unsigned out[4])
{
#	if defined(_MSC_VER) && !defined(__clang__)
	int regs[4];
	__cpuidex(regs, (int)leaf, (int)sub);
	for (int i = 0; i < 4; i++)
		out[i] = (unsigned)regs[i];
#	else
	__cpuid_count(leaf, sub, out[0], out[1], out[2], out[3]);
#	endif
}

static void DetectX86(void)
{
	unsigned r[4];

	Cpuid(0, 0, r);
	unsigned maxLeaf = r[0];
	if (maxLeaf < 1)
		return;

	Cpuid(1, 0, r);
	s_cpu.sse2	= (r[3] >> 26) & 1;
	s_cpu.sse41 = (r[2] >> 19) & 1;
	s_cpu.sse42 = (r[2] >> 20) & 1;
	s_cpu.fma3	= (r[2] >> 12) & 1;

	/* AVX needs the OS to save the wide registers too (OSXSAVE + XCR0). */
	bool osxsave = (r[2] >> 27) & 1;
	bool avx	 = (r[2] >> 28) & 1;
	if (osxsave && avx)
	{
		unsigned lo, hi;
#	if defined(_MSC_VER) && !defined(__clang__)
		unsigned long long xcr0 = _xgetbv(0);
		lo						= (unsigned)xcr0;
		(void)hi;
#	else
		__asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
#	endif
		if ((lo & 6) == 6)
		{
			s_cpu.avx = true;
			if (maxLeaf >= 7)
			{
				Cpuid(7, 0, r);
				s_cpu.avx2 = (r[1] >> 5) & 1;
			}
		}
	}
	if (!s_cpu.avx)
		s_cpu.fma3 = false;

	Cpuid(0x80000000u, 0, r);
	if (r[0] >= 0x80000004u)
	{
		unsigned regs[12];
		char raw[49];

		Cpuid(0x80000002u, 0, regs + 0);
		Cpuid(0x80000003u, 0, regs + 4);
		Cpuid(0x80000004u, 0, regs + 8);
		memcpy(raw, regs, 48);
		raw[48]			  = '\0';
		const char* start = raw;
		while (*start == ' ')
			start++;
		snprintf(s_cpu.brand, sizeof(s_cpu.brand), "%s", start);
	}
}
#endif

void HostCpu_Detect(void)
{
	memset(&s_cpu, 0, sizeof(s_cpu));
	snprintf(s_cpu.brand, sizeof(s_cpu.brand), "Unknown CPU");

#if defined(HOST_X86_FAMILY)
	DetectX86();
#elif defined(HOST_ARM64) || defined(__ARM_NEON) || defined(__ARM_NEON__)
	/* NEON is mandatory on AArch64, so the architecture is the detection. */
	s_cpu.neon = true;
	snprintf(s_cpu.brand, sizeof(s_cpu.brand), "ARM (NEON)");
#endif
	s_cpu.detected = true;
}

const HostCpu* HostCpu_Get(void)
{
	if (!s_cpu.detected)
		HostCpu_Detect();
	return (&s_cpu);
}

void HostCpu_Summary(char* out, unsigned size)
{
	const HostCpu* cpu = HostCpu_Get();
	const struct
	{
		bool on;
		const char* name;
	} flags[]  = {{cpu->sse2, "SSE2"}, {cpu->sse41, "SSE4.1"}, {cpu->sse42, "SSE4.2"}, {cpu->avx, "AVX"},
				  {cpu->avx2, "AVX2"}, {cpu->fma3, "FMA3"},	   {cpu->neon, "NEON"}};
	bool first = true;

	out[0] = '\0';
	for (unsigned i = 0; i < sizeof(flags) / sizeof(flags[0]); i++)
	{
		if (!flags[i].on)
			continue;
		size_t used = strlen(out);
		snprintf(out + used, size - used, "%s%s", first ? "" : ", ", flags[i].name);
		first = false;
	}
	if (first)
		snprintf(out, size, "Baseline (no SIMD extensions detected)");
}
