// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>
#include "arm9.h"
#include "state.h"

/* The V.Flash machine: the ARM core runs the real boot ROM, and everything it
 * talks to is a device model behind a physical memory map. Accesses to
 * addresses nothing models are logged as [HW?], which is how the next device
 * to write is found. */

typedef struct HW HW;
struct CDROM;

HW* Hw_Create(ARM9* cpu, const uint8_t* rom, uint32_t rom_size, struct CDROM* cd, uint32_t* framebuf);
void Hw_Destroy(HW* hw);
/* The memory card, an 8 MB DataFlash on the SPI. Insert copies the image in
 * (a shorter one is padded erased, NULL is a blank card) and formats a blank
 * card as the games' file system wants; Card gives its contents to save and
 * CardDirty says whether it was written since the last save (clear = 1
 * forgets that). A machine with no card inserted has none. */
int Hw_CardInsert(HW* hw, const uint8_t* data, uint32_t len);
uint8_t* Hw_Card(HW* hw, uint32_t* len);
int Hw_CardDirty(HW* hw, int clear);
/* The console's own flash (SST25VF512, 64 KB): always fitted, erased until an
 * image goes in. It keeps the console's settings and some games' profiles. */
int Hw_SysFlashInsert(HW* hw, const uint8_t* data, uint32_t len);
uint8_t* Hw_SysFlash(HW* hw, uint32_t* len);
int Hw_SysFlashDirty(HW* hw, int clear);
void Hw_SetInput(HW* hw, uint32_t buttons);
/* Generic idle-loop detection; see FastIdle in hw.c. */
void Hw_SetFastPath(HW* hw, int enabled);
void Hw_SetAudioSink(HW* hw, void* ctx, void (*push)(void*, const int16_t*, uint32_t));
/* One video frame's worth of emulation; stops early at a breakpoint. */
void Hw_RunFrame(HW* hw);
void Hw_ScreenSize(HW* hw, int* w, int* h);
int Hw_Booting(HW* hw);
/* True while the BIOS start-up (logo animation, game launch) is running and
 * could be fast-forwarded. Also true for a short while with an empty drive. */
int Hw_IntroActive(HW* hw);

/* For the debugger: physical address of a virtual one (0 if unmapped). */
uint32_t Hw_Translate(HW* hw, uint32_t va);
/* The 16 MB of work RAM (physical 0x10000000), for the debugger's value search. A poke goes in through
 * the same bookkeeping as a CPU store, so a changed page table is noticed. */
const uint8_t* Hw_Ram(HW* hw, uint32_t* size);
void Hw_RamPoke(HW* hw, uint32_t offset, const void* data, uint32_t length);

/* One instruction, with interrupts and timers; returns cycles taken. */
int Hw_Step(HW* hw);
void Hw_BpSet(HW* hw, uint32_t addr);
void Hw_BpClear(HW* hw, uint32_t addr);
void Hw_BpClearAll(HW* hw);
int Hw_BpHit(HW* hw);
uint32_t Hw_BpList(HW* hw, uint32_t* out, int maxn);

/* Memory callbacks installed on the ARM core (ctx = HW*), virtual addresses. */
uint32_t Hw_Read32(void* ctx, uint32_t va);
uint16_t Hw_Read16(void* ctx, uint32_t va);
uint8_t Hw_Read8(void* ctx, uint32_t va);
void Hw_Write32(void* ctx, uint32_t va, uint32_t v);
void Hw_Write16(void* ctx, uint32_t va, uint16_t v);
void Hw_Write8(void* ctx, uint32_t va, uint8_t v);

/* Whole-machine snapshots (CPU, devices, 16 MB of SDRAM). Pointers into the
 * host process are never stored: loading keeps the live ones and flushes
 * every cache derived from them. Debugger settings survive a load. */
size_t Hw_StateSize(void);
void Hw_SaveState(HW* hw, SaveStateWriter write);
bool Hw_LoadState(HW* hw, SaveStateReader read);

/* Output stage: internal resolution (1-4) and stretching of FMV. */
void Hw_SetScale(int k);
void Hw_SetStretch(int on);
