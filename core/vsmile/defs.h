// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef DEFS_H
#define DEFS_H

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include "core.h"

#define RGB5A1_TO_RGBA8(color) (((color & 0x1f) << 19) | ((color & 0x3e0) << 6) | ((color & 0x7c00) >> 7) | 0xff000000)
#define CYCLES_PER_LINE 1716
#define LINES_PER_FIELD 262
#define SYSCLOCK 27000000
#define OUTPUT_FREQUENCY 48000

/* CONSOLE_VSMILE or CONSOLE_VSMILEBABY: the two share all hardware and only
 * differ in the controller protocol and a couple of GPIO/SPU quirks. */
extern Console g_console;

enum
{
	INPUT_DIRECTIONS = (1 << INPUT_UP) | (1 << INPUT_DOWN) | (1 << INPUT_LEFT) | (1 << INPUT_RIGHT),
	INPUT_COLORS	 = (1 << INPUT_RED) | (1 << INPUT_YELLOW) | (1 << INPUT_BLUE) | (1 << INPUT_GREEN),
	INPUT_BUTTONS	 = (1 << INPUT_ENTER) | (1 << INPUT_HELP) | (1 << INPUT_EXIT) | (1 << INPUT_ABC)
};

/* Region straps the BIOS samples at boot. */
enum
{
	REGION_US		  = 0xf,
	REGION_UK		  = 0xe,
	REGION_FRENCH	  = 0xd,
	REGION_SPANISH	  = 0xc,
	REGION_GERMAN	  = 0xb,
	REGION_ITALIAN	  = 0xa,
	REGION_DUTCH	  = 0x9,
	REGION_POLISH	  = 0x8,
	REGION_PORTUGUESE = 0x8,
	REGION_CHINESE	  = 0x7
};

#endif
