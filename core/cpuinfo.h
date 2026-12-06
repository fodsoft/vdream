// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CPUINFO_H
#define CPUINFO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Extensions of the machine running the emulator, not of the emulated CPUs.
	 * Detected once and cached; informational for the frontends. */
	typedef struct HostCpu
	{
		bool detected;
		bool sse2;
		bool sse41;
		bool sse42;
		bool avx;
		bool avx2;
		bool fma3;
		bool neon;
		char brand[64];
	} HostCpu;

	void HostCpu_Detect(void);
	const HostCpu* HostCpu_Get(void);
	/* e.g. "SSE4.1, AVX2, FMA3" or "NEON". */
	void HostCpu_Summary(char* out, unsigned size);

#ifdef __cplusplus
}
#endif

#endif
