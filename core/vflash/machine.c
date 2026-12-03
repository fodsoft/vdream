// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Builds the V.Flash from its parts: finds the boot ROM, opens the disc and
 * hands everything else to the machine in hw.c. */
#include "machine.h"
#include "arm9.h"
#include "audio.h"
#include "cdrom.h"
#include "cdsp.h"
#include "core.h"
#include "hw.h"
#include "log.h"
#include "zevio_dsp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#	include <direct.h>
#	define MKDIR(p) _mkdir(p)
#else
#	define MKDIR(p) mkdir(p, 0755)
#endif

#define ROM_MAX (2u * 1024 * 1024)

struct Machine
{
	ARM9 cpu;
	CDROM* cd;
	Audio* audio;
	HW* hw;
	char cardPath[1100];	/* where the memory card and the system flash are kept, "" = nowhere */
	char flashPath[1100];
	unsigned saveTick;		/* frames since the files were last looked at */
	uint8_t* rom;
	uint32_t rom_size;
	uint32_t framebuf[VFLASH_FB_MAX_W * VFLASH_FB_MAX_H * VFLASH_SCALE_MAX * VFLASH_SCALE_MAX];
};

static char s_bios[1024];
static int s_preload;
static char s_card[1024];	  /* a memory card file the user chose */
static char s_sysflash[1024]; /* likewise for the system flash */
static char s_saveDir[1024];  /* where they live otherwise: memcard.bin and sysflash.bin */

/* How often a card or flash written to is saved while the game runs, so a
 * crash or a kill loses little: the games write a card in bursts. */
#define SAVE_CHECK_FRAMES 180

static void PushHardwareAudio(void* ctx, const int16_t* samples, uint32_t count)
{
	Audio_PushSamples((Audio*)ctx, samples, count);
}

void Machine_SetBios(const char* path)
{
	snprintf(s_bios, sizeof(s_bios), "%s", path ? path : "");
}

void Machine_SetCard(const char* path)
{
	snprintf(s_card, sizeof(s_card), "%s", path ? path : "");
}

void Machine_SetSysFlash(const char* path)
{
	snprintf(s_sysflash, sizeof(s_sysflash), "%s", path ? path : "");
}

void Machine_SetSaveDir(const char* dir)
{
	snprintf(s_saveDir, sizeof(s_saveDir), "%s", dir ? dir : "");
}

/* The file for one of the two chips: the one the user named, else name in the
 * save folder (made on the way), else none and the chip lives in memory only. */
static void ChipPath(char* out, size_t size, const char* chosen, const char* name)
{
	out[0] = 0;
	if (chosen[0])
		snprintf(out, size, "%s", chosen);
	else if (s_saveDir[0])
	{
		MKDIR(s_saveDir);
		snprintf(out, size, "%s/%s", s_saveDir, name);
	}
}

static uint8_t* ReadAll(const char* path, uint32_t* len)
{
	FILE* f = path[0] ? fopen(path, "rb") : NULL;
	uint8_t* data;
	long n;

	if (!f)
		return (NULL);
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n <= 0 || n > (64l << 20) || !(data = (uint8_t*)malloc((size_t)n)))
	{
		fclose(f);
		return (NULL);
	}
	if (fread(data, 1, (size_t)n, f) != (size_t)n)
	{
		free(data);
		fclose(f);
		return (NULL);
	}
	fclose(f);
	*len = (uint32_t)n;
	return (data);
}

/* Written beside the file first, so a crash half way never leaves a card cut short. */
static bool WriteAll(const char* path, const uint8_t* data, uint32_t len)
{
	char tmp[1110];
	FILE* f;
	bool ok;

	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	f = fopen(tmp, "wb");
	if (!f)
		return (false);
	ok = fwrite(data, 1, len, f) == len;
	ok = fclose(f) == 0 && ok;
	if (!ok)
	{
		remove(tmp);
		return (false);
	}
#ifdef _WIN32
	remove(path); /* rename does not replace an existing file there */
#endif
	if (rename(tmp, path) != 0)
	{
		remove(tmp);
		return (false);
	}
	return (true);
}

/* Writes whatever was written to since the last time. */
static void SaveChips(Machine* m)
{
	uint32_t len;
	uint8_t* data;

	if (m->cardPath[0] && Hw_CardDirty(m->hw, 0) && (data = Hw_Card(m->hw, &len)))
	{
		if (WriteAll(m->cardPath, data, len))
			Hw_CardDirty(m->hw, 1);
		else
			Log_Error("VFlash", "Cannot write the memory card: %s", m->cardPath);
	}
	if (m->flashPath[0] && Hw_SysFlashDirty(m->hw, 0) && (data = Hw_SysFlash(m->hw, &len)))
	{
		if (WriteAll(m->flashPath, data, len))
			Hw_SysFlashDirty(m->hw, 1);
		else
			Log_Error("VFlash", "Cannot write the system flash: %s", m->flashPath);
	}
}

static void LoadChips(Machine* m)
{
	uint32_t len = 0;
	uint8_t* data;

	ChipPath(m->cardPath, sizeof m->cardPath, s_card, "memcard.bin");
	ChipPath(m->flashPath, sizeof m->flashPath, s_sysflash, "sysflash.bin");
	/* the console always has a card in and its own flash fitted: without
	 * files they simply start blank and are not kept */
	data = ReadAll(m->cardPath, &len);
	Hw_CardInsert(m->hw, data, data ? len : 0);
	if (m->cardPath[0])
		Log_Info("VFlash", "Memory card %s%s", m->cardPath, data ? "" : " (new)");
	free(data);
	data = ReadAll(m->flashPath, &len);
	Hw_SysFlashInsert(m->hw, data, data ? len : 0);
	free(data);
}

/* Where the boot ROM may live, most specific first: what the user pointed at
 * (a file, or a folder holding 70004.bin), $FLASHEM_BIOS, then the usual
 * places beside the program. */
static bool LoadRom(Machine* m)
{
	char inFolder[1100], inSub[1100], inData[1200];
	const char* paths[9];
	int n = 0;

	if (s_bios[0])
	{
		snprintf(inSub, sizeof(inSub), "%s/flashem/70004.bin", s_bios);
		snprintf(inFolder, sizeof(inFolder), "%s/70004.bin", s_bios);
		paths[n++] = s_bios;
		paths[n++] = inSub;
		paths[n++] = inFolder;
	}
	if (getenv("FLASHEM_BIOS"))
		paths[n++] = getenv("FLASHEM_BIOS");
	if (Core_GetDataDir()[0])
	{
		snprintf(inData, sizeof(inData), "%sbios/70004.bin", Core_GetDataDir());
		paths[n++] = inData;
	}
	paths[n++] = "bios/70004.bin";
	paths[n++] = "70004.bin";

	for (int i = 0; i < n; i++)
	{
		FILE* file = fopen(paths[i], "rb");
		long size;

		if (!file)
			continue;
		fseek(file, 0, SEEK_END);
		size = ftell(file);
		fseek(file, 0, SEEK_SET);
		if (size > 0 && (unsigned long)size <= ROM_MAX)
		{
			m->rom = (uint8_t*)malloc((size_t)size);
			if (m->rom && fread(m->rom, 1, (size_t)size, file) == (size_t)size)
			{
				m->rom_size = (uint32_t)size;
				fclose(file);
				Log_Info("VFlash", "Boot ROM: %s (%ld bytes)", paths[i], size);
				return (true);
			}
			free(m->rom);
			m->rom = NULL;
		}
		fclose(file);
	}
	return (false);
}

bool Machine_BiosPresent(void)
{
	Machine* probe = (Machine*)calloc(1, sizeof(Machine));
	bool	 found;

	if (!probe)
		return (false);
	found = LoadRom(probe);
	free(probe->rom);
	free(probe);
	return (found);
}

Machine* Machine_Create(const char* disc_path)
{
	Machine* m = (Machine*)calloc(1, sizeof(Machine));

	if (!m)
		return (NULL);
	m->cd	 = Cdrom_Create();
	m->audio = Audio_Create();

	if (!LoadRom(m))
	{
		Log_Error("VFlash", "Boot ROM 70004.bin (2 MB) not found: pass -bios <file or folder>, "
							"set FLASHEM_BIOS, or put it in ./bios/");
		Machine_Destroy(m);
		return (NULL);
	}
	if (disc_path && !Cdrom_Open(m->cd, disc_path))
	{
		Log_Error("VFlash", "Cannot open disc image: %s", disc_path);
		Machine_Destroy(m);
		return (NULL);
	}
	if (disc_path && s_preload)
	{
		if (Cdrom_Preload(m->cd))
			Log_Info("VFlash", "Disc image loaded into memory (%u sectors)", m->cd->sector_count);
		else
			Log_Warn("VFlash", "Disc image not preloaded (too large or out of memory), reading from the file");
	}
	m->hw = Hw_Create(&m->cpu, m->rom, m->rom_size, m->cd, m->framebuf);
	LoadChips(m);
	Hw_SetAudioSink(m->hw, m->audio, PushHardwareAudio);
	return (m);
}

void Machine_Destroy(Machine* m)
{
	if (!m)
		return;
	if (m->hw)
		SaveChips(m);
	Hw_Destroy(m->hw);
	Cdrom_Destroy(m->cd);
	Audio_Destroy(m->audio);
	free(m->rom);
	free(m);
}

void Machine_RunFrame(Machine* m)
{
	Hw_RunFrame(m->hw);
	if (++m->saveTick >= SAVE_CHECK_FRAMES)
	{
		m->saveTick = 0;
		SaveChips(m);
	}
}

/* While the ROM is still starting a disc's game, frontends may run frames
 * back to back and show only some. VFLASH_FASTBOOT=0 turns that off. */
static int s_autoSkip;

void Machine_SetAutoSkipIntro(int enable)
{
	s_autoSkip = enable != 0;
}

int Machine_FastBooting(Machine* m)
{
	static int env = -1;

	if (env < 0)
		env = getenv("VFLASH_FASTBOOT") && atoi(getenv("VFLASH_FASTBOOT")) != 0;
	return (Hw_IntroActive(m->hw) && (s_autoSkip || env));
}

void Machine_SetInput(Machine* m, uint32_t buttons)
{
	Hw_SetInput(m->hw, buttons);
}
uint32_t* Machine_GetFramebuffer(Machine* m)
{
	return (m->framebuf);
}
void Machine_SetOutput(int scale, int stretch)
{
	Hw_SetScale(scale);
	Hw_SetStretch(stretch);
}

void Machine_GetScreenSize(Machine* m, int* w, int* h)
{
	Hw_ScreenSize(m->hw, w, h);
}
void* Machine_GetAudio(Machine* m)
{
	return (m ? m->audio : NULL);
}
void Machine_SetFastPath(Machine* m, int enabled)
{
	Hw_SetFastPath(m->hw, enabled);
}

void Machine_SetPreloadDisc(int enable)
{
	s_preload = enable != 0;
}

/* The option changed while a game runs: bring the running disc in line. */
void Machine_ApplyPreload(Machine* m)
{
	if (!m || !m->cd || !m->cd->is_open)
		return;
	if (s_preload)
	{
		if (!m->cd->pre && Cdrom_Preload(m->cd))
			Log_Info("VFlash", "Disc image loaded into memory (%u sectors)", m->cd->sector_count);
	}
	else if (m->cd->pre)
	{
		Cdrom_Unpreload(m->cd);
		Log_Info("VFlash", "Disc image released from memory");
	}
}

void Machine_SetDiscSpeed(int multiplier)
{
	Cdsp_SetMinSpeed((double)(multiplier < 1 ? 1 : multiplier > 64 ? 64 : multiplier));
}

void Machine_SetDspRecompiler(int enable)
{
	ZevioDsp_SetRecompiler(enable);
}
const char* Machine_GetDiscPath(Machine* m)
{
	return (m && m->cd ? m->cd->path : "");
}
uint64_t Machine_BiosHash(Machine* m)
{
	return (State_HashBytes(0, m->rom, m->rom_size));
}

uint32_t Machine_StateSignature(void)
{
	uint32_t sizes[] = {sizeof(ARM9), (uint32_t)Hw_StateSize()};

	return (State_Crc32(sizes, sizeof(sizes)));
}

/* The video engine redraws the whole picture every frame, so the framebuffer
 * itself is not part of a state. The audio ring is dropped: it holds sound
 * that belongs to the moment before the load. */
void Machine_SaveState(Machine* m, SaveStateWriter write)
{
	Hw_SaveState(m->hw, write);
}

int Machine_LoadState(Machine* m, SaveStateReader read)
{
	int ok = Hw_LoadState(m->hw, read);

	Audio_Clear(m->audio);
	return (ok);
}

/* ---- Debugger access ---- */

uint32_t Machine_GetPc(Machine* m)
{
	return (m->cpu.r[15]);
}
uint32_t Machine_GetReg(Machine* m, int r)
{
	return ((r >= 0 && r < 16) ? m->cpu.r[r] : 0);
}
void Machine_SetReg(Machine* m, int r, uint32_t val)
{
	if (r >= 0 && r < 16)
		m->cpu.r[r] = val;
}
uint32_t Machine_GetCpsr(Machine* m)
{
	return (m->cpu.cpsr);
}
int Machine_IsThumb(Machine* m)
{
	return ((m->cpu.cpsr >> 5) & 1);
}

uint32_t Machine_Read32(Machine* m, uint32_t a)
{
	return (Hw_Read32(m->hw, a));
}
uint8_t Machine_Read8(Machine* m, uint32_t a)
{
	return (Hw_Read8(m->hw, a));
}
void Machine_Write32(Machine* m, uint32_t a, uint32_t v)
{
	Hw_Write32(m->hw, a, v);
}

const uint8_t* Machine_Ram(Machine* m, uint32_t* size)
{
	return (Hw_Ram(m->hw, size));
}

void Machine_RamPoke(Machine* m, uint32_t offset, const void* data, uint32_t length)
{
	Hw_RamPoke(m->hw, offset, data, length);
}

uint32_t Machine_Translate(Machine* m, uint32_t va)
{
	return (Hw_Translate(m->hw, va));
}

int Machine_Step(Machine* m)
{
	return (Hw_Step(m->hw));
}

/* Runs instruction by instruction until a breakpoint hits or `max_cycles`
 * have passed. Returns 1 when stopped by a breakpoint. */
int Machine_RunUntilBp(Machine* m, int max_cycles)
{
	int spent = 0;

	while (spent < max_cycles)
	{
		spent += Hw_Step(m->hw);
		if (Hw_BpHit(m->hw))
			return (1);
	}
	return (0);
}
void Machine_BpSet(Machine* m, uint32_t addr)
{
	Hw_BpSet(m->hw, addr);
}
void Machine_BpClear(Machine* m, uint32_t addr)
{
	Hw_BpClear(m->hw, addr);
}
void Machine_BpClearAll(Machine* m)
{
	Hw_BpClearAll(m->hw);
}
int Machine_BpHit(Machine* m)
{
	return (Hw_BpHit(m->hw));
}
uint32_t Machine_BpList(Machine* m, uint32_t* out, int n)
{
	return (Hw_BpList(m->hw, out, n));
}
