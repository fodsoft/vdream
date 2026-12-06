// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_H
#define VFLASH_H

#include <stdbool.h>
#include <stdint.h>
#include "state.h"

/* Front door to the ARM926EJ-S machine (machine.c, hw.c). It runs the real
 * boot ROM, so a dump of it (70004.bin) is mandatory; there is no HLE path.
 * V.Flash boots from a CD image (.cue + .bin preferred, .iso or raw .bin),
 * so loading a disc builds the whole machine and implicitly resets it. */

bool VFlash_Init(void);
void VFlash_Cleanup(void);
void VFlash_RunFrame(void);
void VFlash_Reset(void);

/* Boot ROM: a file, or a folder holding 70004.bin. Set before LoadDisc. */
void VFlash_SetBios(const char* path);
bool VFlash_BiosPresent(void);
/* The memory card (8 MB) and the console's system flash (64 KB) are files,
 * memcard.bin and sysflash.bin in the save folder, made on first use. The
 * folder is set by VFlash_SetSaveDir, a single file by VFlash_SetCard /
 * VFlash_SetSysFlash. All before LoadDisc; see machine.h. */
void VFlash_SetSaveDir(const char* dir);
void VFlash_SetCard(const char* path);
void VFlash_SetSysFlash(const char* path);
/* A NULL path boots the BIOS with an empty drive: it goes to its own menu. */
bool VFlash_LoadDisc(const char* path);
bool VFlash_IsBootingBios(void);
/* The BIOS animation plays at normal speed; with SetAutoSkipIntro(true) it is
 * fast-forwarded at every boot. */
void VFlash_SetAutoSkipIntro(bool enable);
bool VFlash_IsDiscLoaded(void);

void VFlash_SetPause(bool paused);
bool VFlash_GetPaused(void);
void VFlash_Step(void);
void VFlash_SetFastPath(bool enabled);
/* Hold the whole disc in memory, from the next VFlash_LoadDisc on. */
void VFlash_SetPreloadDisc(bool enable);
/* Slowest read speed of the emulated drive: 1..64 times a 1x drive. */
void VFlash_SetDiscSpeed(int multiplier);
/* The ZSP400: recompiler (true) or interpreter (false). */
void VFlash_SetDspRecompiler(bool enable);

const char* VFlash_GetDiscImagePath(void);
uint64_t VFlash_BiosHash(void);
uint32_t VFlash_StateSignature(void);
void VFlash_SaveState(SaveStateWriter write);
bool VFlash_LoadState(SaveStateReader read);
bool VFlash_ConsumeBreak(void);

/* Takes the INPUT_* layout from core.h and remaps it to the machine's own. */
void VFlash_SetInput(uint32_t mask);

/* Debugger access, used by debugger/debugger.c. All are no-ops without a disc. */
uint32_t VFlash_DebugGetPC(void);
uint32_t VFlash_DebugGetRegister(int index);
void VFlash_DebugSetRegister(int index, uint32_t value);
uint32_t VFlash_DebugGetCPSR(void);
bool VFlash_DebugIsThumb(void);
uint32_t VFlash_DebugRead32(uint32_t address);
uint8_t VFlash_DebugRead8(uint32_t address);
uint32_t VFlash_DebugTranslate(uint32_t virtualAddress);
/* Work RAM (physical 0x10000000) for the value search; NULL without a disc. */
const uint8_t* VFlash_DebugRam(uint32_t* size);
void VFlash_DebugRamPoke(uint32_t offset, const void* data, uint32_t length);
void VFlash_DebugWrite32(uint32_t address, uint32_t value);
int VFlash_DebugStepOneInstruction(void);
void VFlash_DebugSetBreakpoint(uint32_t address);
void VFlash_DebugClearBreakpoint(uint32_t address);
void VFlash_DebugClearAllBreakpoints(void);
bool VFlash_DebugHitBreakpoint(void);
uint32_t VFlash_DebugListBreakpoints(uint32_t* out, int maxCount);
bool VFlash_DebugRunUntilBreakpoint(int maxCycles);

/* Internal resolution of the 3D engine (1 = native) and the FMV stretch. */
void VFlash_SetInternalScale(uint32_t scale);
void VFlash_SetStretchVideo(bool enable);

bool VFlash_DebugRenderMemory(uint32_t addr, int w, int h, int fmt, uint32_t* out);

#endif
