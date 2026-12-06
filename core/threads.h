// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef THREADS_H
#define THREADS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	typedef void (*ThreadsRangeFn)(uint32_t begin, uint32_t end, void* user);

	/* 0 uses every logical processor. Safe to call again with another count. */
	void Threads_Init(uint32_t count);
	void Threads_Shutdown(void);
	uint32_t Threads_Count(void);
	uint32_t Threads_HostCount(void);

	/* Splits [0, count) into chunks of at least `minChunk` items and runs them on
	 * the pool plus the caller. Returns when all are done. Falls back to a plain
	 * call where threads are unavailable. */
	void Threads_ParallelFor(uint32_t count, uint32_t minChunk, ThreadsRangeFn fn, void* user);

#ifdef __cplusplus
}
#endif

#endif
