// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "core.h"
#include <stdint.h>

typedef struct
{
	uint32_t	crc;
	uint8_t		sha1[20];
	uint32_t	size;
	const char* name;
} KnownGame;

/* games is sorted by crc then sha1; by_sha1 holds indices into games sorted by sha1. */
typedef struct
{
	const KnownGame* games;
	const uint16_t*	 by_sha1;
	int				 count;
} KnownSet;

extern const KnownSet g_known[CONSOLE_COUNT];
