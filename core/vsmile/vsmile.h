// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VSMILE_H
#define VSMILE_H

#include "defs.h"
#include "bus.h"
#include "cpu.h"
#include "ppu.h"
#include "spu.h"
#include "controller.h"
#include "gpio.h"
#include "misc.h"
#include "dma.h"
#include "timers.h"
#include "uart.h"

typedef struct
{
	bool paused;
	bool isHalted;
	bool step;
	bool romLoaded;
	bool introEnabled;
	float clockScale;
	float cyclesLeft;
	uint32_t resetCount;
} VSmile_t;

/* V.Smile and V.Smile Baby are the same machine; `console` only selects the
 * controller protocol and a few GPIO/SPU quirks. */
bool VSmile_Init(Console console);
void VSmile_Cleanup(void);
void VSmile_RunFrame(void);
void VSmile_Reset(void);

/* Loading a ROM also resets the machine, so the CPU starts at the ROM's
 * reset vector instead of wherever the previous program left off. */
bool VSmile_LoadRom(const char* path);
bool VSmile_LoadBios(const char* path);
/* Searches bios/vsmile.bin (or bios/vsmilebaby.bin) and the working dir.
 * No-op while the HLE BIOS is enabled, which is the default. */
void VSmile_AutoLoadBios(void);

void VSmile_SetHleBios(bool enable);
bool VSmile_GetHleBios(void);

/* Bit layout is INPUT_* for V.Smile and INPUT_BABY_* for V.Smile Baby (one
 * pad only). V.Smile has two ports; port 0 is always plugged in, port 1 only
 * after VSmile_SetPortConnected(1, true). Call it whenever the state changes
 * or once per frame; repeating the same state costs nothing. */
void VSmile_SetInput(uint32_t port, uint32_t mask);
void VSmile_SetPortConnected(uint32_t port, bool connected);

void VSmile_SetJit(bool enable);
bool VSmile_IsJitAvailable(void);

void VSmile_SetRegion(uint8_t region);
void VSmile_SetIntroEnable(bool enable);
void VSmile_ApplyBootStraps(void);
int32_t VSmile_DebugStep(void);
bool VSmile_GetIntroEnable(void);
void VSmile_SetPause(bool paused);
bool VSmile_GetPaused(void);
void VSmile_SetClockScale(float scale);
float VSmile_GetClockScale(void);
void VSmile_Step(void);

/* Whole-machine snapshot: every module below the CPU, in a fixed order.
 * Pointers into the host process are never stored. */
void VSmile_SaveState(SaveStateWriter write);
bool VSmile_LoadState(SaveStateReader read);
uint32_t VSmile_StateSignature(void);
uint64_t VSmile_BiosHash(void);

/* Debugger: runs after every instruction while set; true stops the machine. */
void VSmile_SetBreakHook(bool (*hook)(uint32_t pc));
bool VSmile_ConsumeBreak(void);

bool VSmile_IsRomLoaded(void);
uint32_t VSmile_GetResetCount(void);
void VSmile_ClearResetCount(void);

/* Stops the machine after an unrecoverable emulated-program error (bad
 * opcode, ...) instead of taking the whole process down. Reset clears it. */
void VSmile_Fault(const char* reason);
bool VSmile_IsHalted(void);
const char* VSmile_GetHaltReason(void);

#endif
