// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "state.h"

/* V.Flash (V.Smile Pro)
 * SoC: LSI Logic ZEVIO 1020 - ARM926EJ-S @ 150 MHz, the chip in the TI-Nspire Classic
 * RAM: 16 MB SDRAM
 * Media: CD-ROM, ISO 9660, no copy protection
 * OS: uMORE v4.0 RTOS, booted by the 2 MB boot ROM (70004.bin, required)
 *
 * The machine itself is hw.c; this is the interface the rest of the core uses. */

#define VFLASH_SCREEN_W 320
#define VFLASH_SCREEN_H 240
/* Largest picture the video engine produces (PAL, 352x288); the framebuffer
 * is this big and Machine_GetScreenSize() says how much of it is used. */
#define VFLASH_FB_MAX_W 512
#define VFLASH_FB_MAX_H 288
#define VFLASH_SCALE_MAX 4 /* largest internal resolution */

#define VFLASH_BTN_UP (1 << 0)
#define VFLASH_BTN_DOWN (1 << 1)
#define VFLASH_BTN_LEFT (1 << 2)
#define VFLASH_BTN_RIGHT (1 << 3)
#define VFLASH_BTN_RED (1 << 4)
#define VFLASH_BTN_YELLOW (1 << 5)
#define VFLASH_BTN_GREEN (1 << 6)
#define VFLASH_BTN_BLUE (1 << 7)
#define VFLASH_BTN_ENTER (1 << 8)

typedef struct Machine Machine;

/* Boot ROM location: a file, or a folder holding 70004.bin (optionally under
 * flashem/). $FLASHEM_BIOS, ./bios/70004.bin and ./70004.bin are tried next. */
void Machine_SetBios(const char* path);
/* True when the boot ROM can be found with the current search path. */
bool Machine_BiosPresent(void);
/* The console always has an 8 MB memory card in and its own 64 KB system
 * flash fitted. They are kept in memcard.bin and sysflash.bin in the folder
 * Machine_SetSaveDir names (made if missing); Machine_SetCard and
 * Machine_SetSysFlash name another file for one of them. With none of these
 * set they start blank and are not kept. All of it before Machine_Create.
 * What the games write is saved every few seconds and when the machine goes. */
void Machine_SetSaveDir(const char* dir);
void Machine_SetCard(const char* path);
void Machine_SetSysFlash(const char* path);
/* NULL if the boot ROM cannot be found or the disc image cannot be opened. */
Machine* Machine_Create(const char* disc_path);
void Machine_Destroy(Machine* m);
void Machine_RunFrame(Machine* m);
/* Non-zero while the ROM is still starting the disc's game: hosts may run
 * frames back to back and show only some of them. */
int Machine_FastBooting(Machine* m);
/* The BIOS start-up animation is shown at normal speed; Machine_SetAutoSkipIntro
 * fast-forwards it at every start (or VFLASH_FASTBOOT=1). */
void Machine_SetAutoSkipIntro(int enable);
void Machine_SetInput(Machine* m, uint32_t buttons);
uint32_t* Machine_GetFramebuffer(Machine* m);
/* Current picture size; the framebuffer's pitch is width * 4 bytes. */
void Machine_GetScreenSize(Machine* m, int* w, int* h);
void Machine_SetOutput(int scale, int stretch);
void* Machine_GetAudio(Machine* m);
/* Idle-loop fast path (see FastIdle in hw.c). */
void Machine_SetFastPath(Machine* m, int enabled);
/* Hold the whole disc image in memory (set before Machine_Create). */
void Machine_SetPreloadDisc(int enable);
void Machine_ApplyPreload(Machine* m);
/* Slowest rate, in multiples of the 75 sectors/s of a 1x drive, the emulated
 * drive reads data at. */
void Machine_SetDiscSpeed(int multiplier);
/* ZSP400: 1 runs it through the recompiler, 0 through the interpreter. */
void Machine_SetDspRecompiler(int enable);
/* Resolved path of the disc image (a .cue is followed to its .bin). */
const char* Machine_GetDiscPath(Machine* m);
uint64_t Machine_BiosHash(Machine* m);
uint32_t Machine_StateSignature(void);
void Machine_SaveState(Machine* m, SaveStateWriter write);
int Machine_LoadState(Machine* m, SaveStateReader read);

/* ---- Debugger access ---- */
uint32_t Machine_GetPc(Machine* m);
uint32_t Machine_GetReg(Machine* m, int r);
void Machine_SetReg(Machine* m, int r, uint32_t val);
uint32_t Machine_GetCpsr(Machine* m);
int Machine_IsThumb(Machine* m);
/* Memory as the CPU sees it (virtual addresses, through the MMU). */
uint32_t Machine_Read32(Machine* m, uint32_t addr);
uint8_t Machine_Read8(Machine* m, uint32_t addr);
void Machine_Write32(Machine* m, uint32_t addr, uint32_t val);
uint32_t Machine_Translate(Machine* m, uint32_t va);
const uint8_t* Machine_Ram(Machine* m, uint32_t* size);
void Machine_RamPoke(Machine* m, uint32_t offset, const void* data, uint32_t length);
/* Executes exactly one instruction; returns cycles consumed. */
int Machine_Step(Machine* m);
/* Breakpoints (max 16). Machine_RunFrame stops at one. */
void Machine_BpSet(Machine* m, uint32_t addr);
void Machine_BpClear(Machine* m, uint32_t addr);
void Machine_BpClearAll(Machine* m);
int Machine_BpHit(Machine* m);
uint32_t Machine_BpList(Machine* m, uint32_t* out, int maxn);
int Machine_RunUntilBp(Machine* m, int max_cycles);
