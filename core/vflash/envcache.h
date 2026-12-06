// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_ENVCACHE_H
#define VFLASH_ENVCACHE_H

#include <stdlib.h>

/* getenv() walks the whole environment with string compares; called from a
 * register handler it showed up in every frame (a movie does thousands of
 * DMA / video-engine register writes per frame). Each call site reads its
 * variable once and remembers the answer. The diagnostics switches these
 * guard are meant to be set before the program starts. */
#define ENVC(name) EnvCached((name), __COUNTER__)

static inline const char* EnvCached(const char* name, int slot)
{
	static const char* value[512];
	static unsigned char done[512];

	if (slot < 0 || slot >= 512)
		return getenv(name);
	if (!done[slot])
	{
		value[slot] = getenv(name);
		done[slot]	= 1;
	}
	return value[slot];
}

#endif
