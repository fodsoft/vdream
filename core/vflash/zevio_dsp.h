// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>
#include "zsp400.h"

/* DSP Transfer Bus is distinct from the ARM Bus: DC000000 is DSP data
 * memory here, but the interrupt controller on the ARM side. */
typedef struct
{
	uint8_t p[0x20000], d[0x20000];
	uint8_t* ram;
	uint32_t ram_base, ram_size;
	uint32_t dma[0x100 / 4], control[0x120 / 4];
	uint64_t transfers, words;
	int trace;
	ZSP400 core;
	int running, fault_reported;
} ZevioDSP;

void ZevioDsp_Init(ZevioDSP* z, uint8_t* ram, uint32_t base, uint32_t size);
void ZevioDsp_Reset(ZevioDSP* z);
uint32_t ZevioDsp_DmaRead(ZevioDSP* z, uint32_t offset);
void ZevioDsp_DmaWrite(ZevioDSP* z, uint32_t offset, uint32_t value);
uint32_t ZevioDsp_ControlRead(ZevioDSP* z, uint32_t offset);
void ZevioDsp_ControlWrite(ZevioDSP* z, uint32_t offset, uint32_t value);
void ZevioDsp_Run(ZevioDSP* z, uint64_t budget);
/* Which executor Zsp400_Run uses: nonzero lets it recompile hot blocks. A
 * setting of the host, not of the console, so it is not part of a save state. */
void ZevioDsp_SetRecompiler(int enable);
int ZevioDsp_GetRecompiler(void);
