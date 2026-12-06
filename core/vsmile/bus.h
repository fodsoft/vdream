// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef BUS_H
#	define BUS_H
#	include "vsmile.h"
#	include "gpio.h"
#	include "timers.h"
#	include "misc.h"
#	include "uart.h"
#	include "dma.h"
#	include "cpu.h"
#	include "misc.h"
#	include "vsmile.h"
#	include "defs.h"
#	define BUS_START 0x000000
#	define BUS_SIZE 0x400000
#	define RAM_START 0x000000
#	define RAM_SIZE 0x002800
#	define PPU_START 0x002800
#	define PPU_SIZE 0x000800
#	define SPU_START 0x003000
#	define SPU_SIZE 0x000800
#	define IO_START 0x003d00
#	define IO_SIZE 0x000200
#	define SYSROM_SIZE 0x100000
#	define SYSROM_START 0x300000

typedef struct Bus_t
{
	uint16_t ram[RAM_SIZE];
	uint16_t* romBuffer;
	uint16_t* sysRomBuffer;
	uint32_t romSize;
	uint32_t sysRomSize;
	uint8_t romDecodeMode;
	uint8_t ramDecodeMode;
	uint8_t chipSelectMode;
} Bus_t;

bool Bus_Init();
void Bus_Cleanup();
void Bus_SaveState(SaveStateWriter write);
bool Bus_LoadState(SaveStateReader read);
void Bus_Reset();
bool Bus_LoadRom(const char* filePath);
bool Bus_LoadBios(const char* filePath);
uint64_t Bus_BiosHash(void);
void Bus_Update(int32_t cycles);
/* The work RAM, for the debugger's value search (no side effects, unlike Bus_Load). */
const uint16_t* Bus_RamPtr(uint32_t* words);
uint16_t Bus_Load(uint32_t addr);
const uint16_t* Bus_CodePtr(uint32_t addr, uint32_t* words);
void Bus_Store(uint32_t addr, uint16_t data);
uint16_t Bus_GetChipSelectMode();
void Bus_SetChipSelectMode(uint16_t data);
uint16_t Bus_GetRamDecode();
void Bus_SetRamDecode(uint16_t data);
uint16_t Bus_GetRomDecode();
void Bus_SetRomDecode(uint16_t data);

#endif
// FODSOFT(TM). Neo Fodere de Frutos.