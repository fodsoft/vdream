// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "vflash.h"
#include "dynarec.h"
#include "gpu_ge.h"
#include "audio.h"
#include "core.h"
#include "log.h"
#include "machine.h"
#include "sound.h"
#include "threads.h"
#include "trace.h"
#include "video.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define AUDIO_CHUNK 2048
/* Host time one frame may spend catching up while the ROM boots a game. */
#define FAST_BOOT_MS 12

static Machine* s_machine;
static char s_discPath[1024];
static bool s_paused;
static bool s_fastPath = true;
static bool s_breakHit;
static bool s_bootBios;
static void ResetResampler(void);

bool VFlash_Init(void)
{
	s_machine = NULL;
	s_paused  = false;
	memset(s_discPath, 0, sizeof(s_discPath));
	return (true);
}

void VFlash_Cleanup(void)
{
	if (s_machine)
		Machine_Destroy(s_machine);
	s_machine = NULL;
}

void VFlash_SetBios(const char* path)
{
	Machine_SetBios(path);
}

static uint32_t s_internalScale = 1;
static bool		s_stretchVideo;

void VFlash_SetInternalScale(uint32_t scale)
{
	s_internalScale = scale < 1 ? 1 : scale > 4 ? 4 : scale;
	if (s_machine)
		Machine_SetOutput((int)s_internalScale, s_stretchVideo);
}

void VFlash_SetStretchVideo(bool enable)
{
	s_stretchVideo = enable;
	if (s_machine)
		Machine_SetOutput((int)s_internalScale, s_stretchVideo);
}

bool VFlash_BiosPresent(void)
{
	return (Machine_BiosPresent());
}

void VFlash_SetSaveDir(const char* dir)
{
	Machine_SetSaveDir(dir);
}

void VFlash_SetCard(const char* path)
{
	Machine_SetCard(path);
}

void VFlash_SetSysFlash(const char* path)
{
	Machine_SetSysFlash(path);
}

bool VFlash_LoadDisc(const char* path)
{
	if (s_machine)
	{
		/* A reset replaces the whole machine: let the GPU thread finish what the old engine queued, and
		 * drop the translated blocks, before the memory they refer to goes. */
		GpuGe_Sync();
		ArmJit_Flush();
		Machine_Destroy(s_machine);
		s_machine = NULL;
	}
	s_machine = Machine_Create(path);
	if (!s_machine)
		return (false);
	s_bootBios = path == NULL;
	Machine_SetFastPath(s_machine, s_fastPath);
	Machine_SetOutput((int)s_internalScale, s_stretchVideo);
	ResetResampler();
	/* The host pulls samples itself, so mark the output as live or the
	 * machine never queues any WAV/movie audio. */
	Audio_InitExternal((Audio*)Machine_GetAudio(s_machine));
	snprintf(s_discPath, sizeof(s_discPath), "%s", path ? path : "");
	s_paused = false;
	if (path)
		Log_Info("VFlash", "Disc loaded: %s", path);
	else
		Log_Info("VFlash", "BIOS started with an empty drive");
	return (true);
}

bool VFlash_IsBootingBios(void)
{
	return (s_machine != NULL && s_bootBios);
}

void VFlash_SetAutoSkipIntro(bool enable)
{
	Machine_SetAutoSkipIntro(enable);
}

bool VFlash_IsDiscLoaded(void)
{
	return (s_machine != NULL);
}

void VFlash_Reset(void)
{
	if (s_bootBios)
		VFlash_LoadDisc(NULL);
	else if (s_discPath[0])
		VFlash_LoadDisc(s_discPath);
}

/* The machine's sound hardware runs at 44.1 kHz and the host output at a
 * different rate (48 kHz). The two must be reconciled here: handing the raw
 * samples over would play everything at the wrong pitch and starve the host
 * buffer. The interpolation is the one chosen in the audio settings (see
 * Sound_Interpolate), with the fractional position carried over from one call
 * to the next. */
static float s_histL[4], s_histR[4];
static double s_phase;

static void ResetResampler(void)
{
	memset(s_histL, 0, sizeof(s_histL));
	memset(s_histR, 0, sizeof(s_histR));
	s_phase = 0.0;
}

static void PumpAudio(Audio* audio)
{
	const double step = (double)AUDIO_SAMPLE_RATE / (double)Sound_GetRate();
	int16_t chunk[AUDIO_CHUNK];

	for (;;)
	{
		uint32_t avail = Audio_Available(audio);
		uint32_t want  = avail < AUDIO_CHUNK ? avail : AUDIO_CHUNK;
		uint32_t got   = want ? Audio_PullSamples(audio, chunk, want) : 0;

		if (got == 0)
			break;
		/* Interleaved stereo: an odd tail would swap channels from then on. */
		for (uint32_t i = 0; i + 1 < got; i += 2)
		{
			float l = chunk[i] / 32768.0f;
			float r = chunk[i + 1] / 32768.0f;

			memmove(s_histL, s_histL + 1, 3 * sizeof(float));
			memmove(s_histR, s_histR + 1, 3 * sizeof(float));
			s_histL[3] = l;
			s_histR[3] = r;
			while (s_phase < 1.0)
			{
				float t = (float)s_phase;

				Sound_Push(Sound_Interpolate(s_histL[0], s_histL[1], s_histL[2], s_histL[3], t),
						   Sound_Interpolate(s_histR[0], s_histR[1], s_histR[2], s_histR[3], t));
				s_phase += step;
			}
			s_phase -= 1.0;
		}
		if (got < want)
			break;
	}
}

typedef struct
{
	const uint32_t* src;
	uint32_t* dst;
} SwizzleJob;

static void SwizzleRows(uint32_t begin, uint32_t end, void* user)
{
	const SwizzleJob* job = user;

	for (uint32_t i = begin; i < end; i++)
	{
		uint32_t px = job->src[i];

		job->dst[i] = (px & 0xff00ff00u) | ((px & 0x00ff0000u) >> 16) | ((px & 0x000000ffu) << 16);
	}
}

static void PublishFrame(void)
{
	int w = VFLASH_SCREEN_W, h = VFLASH_SCREEN_H;

	Machine_GetScreenSize(s_machine, &w, &h);
	Video_SetSize((uint32_t)w, (uint32_t)h);
	if (Video_ShouldRender())
	{
		uint32_t* dst		= Video_GetLine(0);
		const uint32_t* src = Machine_GetFramebuffer(s_machine);

		if (dst && src)
		{
			SwizzleJob job = {src, dst};

			/* The engine writes BGRA; the host wants RGBA. */
			Threads_ParallelFor((uint32_t)((size_t)w * (size_t)h), 16384, SwizzleRows, &job);
		}
	}
}

void VFlash_RunFrame(void)
{
	Audio* audio;
	int accelerated;

	if (!s_machine || s_paused)
		return;

	audio		= (Audio*)Machine_GetAudio(s_machine);
	accelerated = Machine_FastBooting(s_machine);
	Audio_SetDiscard(audio, accelerated);

	Video_BeginFrame();
	Machine_RunFrame(s_machine);
	if (Machine_BpHit(s_machine))
	{
		s_breakHit = true;
		s_paused   = true;
	}
	if (accelerated)
	{
		/* Boot is silent and invisible, so squeeze in as many frames as fit
		 * in a slice of host time instead of crawling at 60 per second. */
		clock_t until = clock() + CLOCKS_PER_SEC * FAST_BOOT_MS / 1000;

		while (Machine_FastBooting(s_machine) && clock() < until)
			Machine_RunFrame(s_machine);
	}
	PublishFrame();
	Video_EndFrame();

	if (accelerated)
		Audio_SetDiscard(audio, 0);
	PumpAudio(audio);
}

void VFlash_SetPause(bool paused)
{
	s_paused = paused;
}

bool VFlash_GetPaused(void)
{
	return (s_paused);
}

void VFlash_Step(void)
{
	bool wasPaused = s_paused;

	s_paused = false;
	VFlash_RunFrame();
	s_paused = wasPaused;
}

void VFlash_SetPreloadDisc(bool enable)
{
	Machine_SetPreloadDisc(enable);
	Machine_ApplyPreload(s_machine); /* no-op without a running disc */
}

void VFlash_SetDiscSpeed(int multiplier)
{
	Machine_SetDiscSpeed(multiplier);
}

void VFlash_SetDspRecompiler(bool enable)
{
	Machine_SetDspRecompiler(enable);
}

void VFlash_SetFastPath(bool enabled)
{
	s_fastPath = enabled;
	if (s_machine)
		Machine_SetFastPath(s_machine, enabled);
}

const char* VFlash_GetDiscImagePath(void)
{
	return (s_machine ? Machine_GetDiscPath(s_machine) : "");
}

uint64_t VFlash_BiosHash(void)
{
	return (s_machine ? Machine_BiosHash(s_machine) : 0);
}

uint32_t VFlash_StateSignature(void)
{
	return (Machine_StateSignature());
}

void VFlash_SaveState(SaveStateWriter write)
{
	if (s_machine)
		Machine_SaveState(s_machine, write);
}

bool VFlash_LoadState(SaveStateReader read)
{
	return (s_machine && Machine_LoadState(s_machine, read));
}

bool VFlash_ConsumeBreak(void)
{
	bool hit = s_breakHit;

	s_breakHit = false;
	return (hit);
}

void VFlash_SetInput(uint32_t mask)
{
	/* Core_SetInput's layout -> the machine's. Kept explicit instead of a
	 * shift so either side can change without silently swapping buttons. */
	static const struct
	{
		int input;
		uint32_t button;
	} map[]			 = {{INPUT_UP, VFLASH_BTN_UP},		 {INPUT_DOWN, VFLASH_BTN_DOWN},	  {INPUT_LEFT, VFLASH_BTN_LEFT},
						{INPUT_RIGHT, VFLASH_BTN_RIGHT}, {INPUT_RED, VFLASH_BTN_RED},	  {INPUT_YELLOW, VFLASH_BTN_YELLOW},
						{INPUT_BLUE, VFLASH_BTN_BLUE},	 {INPUT_GREEN, VFLASH_BTN_GREEN}, {INPUT_ENTER, VFLASH_BTN_ENTER}};
	uint32_t buttons = 0;

	if (!s_machine)
		return;
	for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++)
	{
		if (mask & (1u << map[i].input))
			buttons |= map[i].button;
	}
	Machine_SetInput(s_machine, buttons);
}

uint32_t VFlash_DebugGetPC(void)
{
	return (s_machine ? Machine_GetPc(s_machine) : 0);
}
uint32_t VFlash_DebugGetRegister(int index)
{
	return (s_machine ? Machine_GetReg(s_machine, index) : 0);
}
void VFlash_DebugSetRegister(int index, uint32_t v)
{
	if (s_machine)
		Machine_SetReg(s_machine, index, v);
}
uint32_t VFlash_DebugGetCPSR(void)
{
	return (s_machine ? Machine_GetCpsr(s_machine) : 0);
}
bool VFlash_DebugIsThumb(void)
{
	return (s_machine ? Machine_IsThumb(s_machine) != 0 : false);
}
uint32_t VFlash_DebugRead32(uint32_t address)
{
	return (s_machine ? Machine_Read32(s_machine, address) : 0);
}
uint8_t VFlash_DebugRead8(uint32_t address)
{
	return (s_machine ? Machine_Read8(s_machine, address) : 0);
}
const uint8_t* VFlash_DebugRam(uint32_t* size)
{
	*size = 0;
	return (s_machine ? Machine_Ram(s_machine, size) : NULL);
}
void VFlash_DebugRamPoke(uint32_t offset, const void* data, uint32_t length)
{
	if (s_machine)
		Machine_RamPoke(s_machine, offset, data, length);
}
uint32_t VFlash_DebugTranslate(uint32_t va)
{
	return (s_machine ? Machine_Translate(s_machine, va) : 0);
}
void VFlash_DebugWrite32(uint32_t a, uint32_t v)
{
	if (s_machine)
		Machine_Write32(s_machine, a, v);
}
int VFlash_DebugStepOneInstruction(void)
{
	return (s_machine ? Machine_Step(s_machine) : 0);
}
void VFlash_DebugSetBreakpoint(uint32_t address)
{
	if (s_machine)
		Machine_BpSet(s_machine, address);
}
void VFlash_DebugClearBreakpoint(uint32_t address)
{
	if (s_machine)
		Machine_BpClear(s_machine, address);
}
void VFlash_DebugClearAllBreakpoints(void)
{
	if (s_machine)
		Machine_BpClearAll(s_machine);
}
bool VFlash_DebugHitBreakpoint(void)
{
	return (s_machine ? Machine_BpHit(s_machine) != 0 : false);
}
uint32_t VFlash_DebugListBreakpoints(uint32_t* out, int max)
{
	return (s_machine ? Machine_BpList(s_machine, out, max) : 0);
}
bool VFlash_DebugRunUntilBreakpoint(int maxCycles)
{
	return (s_machine ? Machine_RunUntilBp(s_machine, maxCycles) != 0 : false);
}


bool VFlash_DebugRenderMemory(uint32_t addr, int w, int h, int fmt, uint32_t* out)
{
	if (!s_machine || w <= 0 || h <= 0 || w > 2048 || h > 2048)
		return (false);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			uint32_t px = 0xFF000000u;

			if (fmt == 0 || fmt == 1)
			{
				uint32_t a = fmt == 0 ? addr + ((uint32_t)y * (uint32_t)w + (uint32_t)x) * 2
									  : addr + (uint32_t)(y >> 3) * 16384 + (uint32_t)(x >> 5) * 512 +
											(uint32_t)(y & 7) * 64 + (uint32_t)(x & 31) * 2;
				uint32_t c = VFlash_DebugRead8(a) | (uint32_t)VFlash_DebugRead8(a + 1) << 8;
				uint32_t r = (c & 31) << 3, g = (c >> 5 & 31) << 3, b = (c >> 10 & 31) << 3;

				px |= (r | r >> 5) | (g | g >> 5) << 8 | (b | b >> 5) << 16;
			}
			else if (fmt == 2)
			{
				uint32_t v = VFlash_DebugRead8(addr + (uint32_t)y * (uint32_t)w + (uint32_t)x);

				px |= v | v << 8 | v << 16;
			}
			else
			{
				uint32_t o = (uint32_t)y * (uint32_t)w + (uint32_t)x;
				uint32_t v = VFlash_DebugRead8(addr + o / 2) >> ((o & 1) * 4) & 15;

				v *= 17;
				px |= v | v << 8 | v << 16;
			}
			out[(size_t)y * (size_t)w + (size_t)x] = px;
		}
	return (true);
}
