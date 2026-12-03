// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "vsmile.h"
#include "baby.h"
#include "core.h"
#include "config.h"
#include "platform.h"
#include "jit.h"
#include "log.h"
#include "video.h"

Console g_console = CONSOLE_VSMILE;

static VSmile_t this;

static bool s_hleBios = true;
static bool s_jit;
static bool (*s_breakHook)(uint32_t pc);
static bool s_breakHit;
static bool s_breakSkip;   /* first instruction after a stop is not checked */
static bool s_breakResume; /* the last frame ended on a breakpoint */

/* Cycles handed to the JIT per call. SPU_Tick and the interrupt lines are
 * only serviced between calls, so this bounds how coarse that gets. */
#define JIT_SLICE 64

bool VSmile_Init(Console console)
{
	memset(&this, 0, sizeof(VSmile_t));
	g_console = console;
	if (!Bus_Init() || !CPU_Init() || !PPU_Init() || !SPU_Init() || !Controller_Init())
		return (false);
	UnspJit_Init();
	this.clockScale = 1.0f;
	VSmile_ApplyBootStraps();
	return (true);
}

/* The BIOS samples a few GPIO straps at boot: the language (IOC0-3) and
 * whether to play the VTech intro (IOC4). MAME exposes them as DIP switches
 * with the intro ON; nothing ever initialised them here, so the BIOS saw
 * language 0 with the intro OFF and jumped straight past its logo.
 * vdcore.ini: [Emulation] SkipIntro and Region. Takes effect on reset. */
static const struct
{
	const char* name;
	uint8_t code;
} s_regions[] = {{"us", REGION_US},		   {"uk", REGION_UK},		   {"french", REGION_FRENCH},
				 {"spanish", REGION_SPANISH}, {"german", REGION_GERMAN},	   {"italian", REGION_ITALIAN},
				 {"dutch", REGION_DUTCH},	   {"portuguese", REGION_PORTUGUESE}, {"chinese", REGION_CHINESE}};

void VSmile_ApplyBootStraps(void)
{
	const char* name = Config_GetString("Emulation", "Region", "us");
	uint8_t region	 = REGION_US;
	size_t i;

	for (i = 0; i < sizeof(s_regions) / sizeof(s_regions[0]); i++)
	{
		if (!strcasecmp(name, s_regions[i].name))
		{
			region = s_regions[i].code;
			break;
		}
	}
	if (i == sizeof(s_regions) / sizeof(s_regions[0]) && *name)
		region = (uint8_t)(strtoul(name, NULL, 0) & 0xf);
	GPIO_SetRegion(region);
	VSmile_SetIntroEnable(!Config_GetBool("Emulation", "SkipIntro", false));
}

void VSmile_Cleanup()
{
	UnspJit_Shutdown();
	Controller_Cleanup();
	PPU_Cleanup();
	SPU_Cleanup();
	CPU_Cleanup();
	Bus_Cleanup();
}

/* Runs the CPU for one scanline's worth of cycles. */
/* One instruction for the debugger, with the rest of the machine kept in step
 * (the sound unit advances by the cycles it took, and the frame's cycle budget
 * is charged) so that single-stepping does not let it drift. */
int32_t VSmile_DebugStep(void)
{
	int32_t cycles = CPU_Tick();

	SPU_Tick(cycles);
	this.cyclesLeft -= cycles;
	return (cycles);
}

static void RunLine(void)
{
	while (this.cyclesLeft > 0 && !this.isHalted)
	{
		int32_t cycles;

		if (s_breakHook)
		{
			/* Breakpoints need every instruction, so the fast path is off. */
			cycles = CPU_Tick();
			SPU_Tick(cycles);
			this.cyclesLeft -= cycles;
			if (s_breakSkip)
				s_breakSkip = false;
			else if (s_breakHook(CPU_GetCSPC()))
			{
				s_breakHit	  = true;
				s_breakResume = true;
				this.paused	  = true;
				return;
			}
			continue;
		}
		if (s_jit)
		{
			int32_t budget = (int32_t)this.cyclesLeft + 1;
			cycles		   = UnspJit_Run(budget < JIT_SLICE ? budget : JIT_SLICE);
		}
		else
			cycles = CPU_Tick();
		SPU_Tick(cycles);
		this.cyclesLeft -= cycles;
	}
}

void VSmile_RunFrame()
{
	if (this.isHalted || (this.paused && !this.step))
		return;
	float cyclesPerLine = CYCLES_PER_LINE * this.clockScale;

	s_breakSkip	  = s_breakResume;
	s_breakResume = false;
	Video_BeginFrame();
	while (true)
	{
		this.cyclesLeft += cyclesPerLine;
		RunLine();
		if (this.isHalted || s_breakHit)
			return;
		Bus_Update(cyclesPerLine - this.cyclesLeft);
		Controller_Tick(cyclesPerLine - this.cyclesLeft);
		if (PPU_RenderLine())
			break;
	}
	Video_EndFrame();
	this.step = false;
}

void VSmile_Reset()
{
	if (this.romLoaded)
		this.resetCount++;
	Bus_Reset();
	CPU_Reset();
	PPU_Reset();
	if (g_console == CONSOLE_VSMILEBABY)
		Baby_Reset();
	UnspJit_FlushCache();
	this.cyclesLeft = 0;
	this.isHalted	= false;
}

void VSmile_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(VSmile_t));
	Bus_SaveState(write);
	CPU_SaveState(write);
	PPU_SaveState(write);
	SPU_SaveState(write);
	Controller_SaveState(write);
	GPIO_SaveState(write);
	Timers_SaveState(write);
	Misc_SaveState(write);
	UART_SaveState(write);
	DMA_SaveState(write);
}

/* Host-side flags (pause, loaded ROM) stay as they are: a state restores
 * the console, not what the player is doing with the emulator. */
bool VSmile_LoadState(SaveStateReader read)
{
	VSmile_t live = this;
	bool ok;

	ok				= read(&this, sizeof(VSmile_t));
	this.paused		= live.paused;
	this.step		= live.step;
	this.romLoaded	= live.romLoaded;
	this.resetCount = live.resetCount;
	this.isHalted	= false;
	ok				= ok && Bus_LoadState(read) && CPU_LoadState(read) && PPU_LoadState(read) && SPU_LoadState(read) &&
		 Controller_LoadState(read) && GPIO_LoadState(read) && Timers_LoadState(read) && Misc_LoadState(read) &&
		 UART_LoadState(read) && DMA_LoadState(read);
	UnspJit_FlushCache();
	return (ok);
}

uint32_t VSmile_StateSignature(void)
{
	uint32_t sizes[] = {sizeof(VSmile_t), sizeof(Bus_t),  sizeof(CPU_t),	   sizeof(PPU_t),
						sizeof(SPU_t),	  sizeof(GPIO_t), sizeof(Timers_t),	   sizeof(Misc_t),
						sizeof(UART_t),	  sizeof(DMA_t),  sizeof(Controller_t)};

	return (State_Crc32(sizes, sizeof(sizes)));
}

uint64_t VSmile_BiosHash(void)
{
	return (s_hleBios ? 0 : Bus_BiosHash());
}

void VSmile_SetBreakHook(bool (*hook)(uint32_t pc))
{
	s_breakHook = hook;
}

bool VSmile_ConsumeBreak(void)
{
	bool hit = s_breakHit;

	s_breakHit = false;
	return (hit);
}

bool VSmile_LoadRom(const char* path)
{
	if (!Bus_LoadRom(path))
	{
		Log_Error("VSmile", "Cannot read ROM: %s", path);
		return (false);
	}
	this.romLoaded	= false;
	this.resetCount = 0;
	VSmile_Reset();
	this.romLoaded = true;
	Log_Info("VSmile", "ROM loaded: %s", path);
	return (true);
}

bool VSmile_LoadBios(const char* path)
{
	if (!Bus_LoadBios(path))
	{
		Log_Error("VSmile", "Cannot read BIOS: %s", path);
		return (false);
	}
	Log_Info("VSmile", "BIOS loaded: %s", path);
	return (true);
}

void VSmile_AutoLoadBios()
{
	static const char* const smilePaths[] = {"bios/vsmile.bin", "bios.bin", NULL};
	static const char* const babyPaths[]  = {"bios/vsmilebaby.bin", "vsmilebaby.bin", NULL};
	const char* const* paths			  = (g_console == CONSOLE_VSMILEBABY) ? babyPaths : smilePaths;
	char inData[1200];

	if (s_hleBios)
		return;
	/* the data folder first (where the installed program keeps the user's BIOS), then beside the program */
	if (Core_GetDataDir()[0])
	{
		snprintf(inData, sizeof(inData), "%s%s", Core_GetDataDir(), paths[0]);
		FILE* file = fopen(inData, "rb");

		if (file)
		{
			fclose(file);
			VSmile_LoadBios(inData);
			return;
		}
	}
	for (int i = 0; paths[i]; i++)
	{
		FILE* file = fopen(paths[i], "rb");

		if (file)
		{
			fclose(file);
			VSmile_LoadBios(paths[i]);
			return;
		}
	}
	Log_Warn("VSmile", "No real BIOS found on disk, continuing with HLE-only boot");
}

void VSmile_SetHleBios(bool enable)
{
	s_hleBios = enable;
}

bool VSmile_GetHleBios()
{
	return (s_hleBios);
}

void VSmile_SetInput(uint32_t port, uint32_t mask)
{
	if (g_console == CONSOLE_VSMILEBABY)
	{
		if (port == 0)
			Baby_SetButtons(mask);
	}
	else if (port < 2)
		Controller_SetButtons((uint8_t)port, mask);
}

void VSmile_SetPortConnected(uint32_t port, bool connected)
{
	if (g_console != CONSOLE_VSMILEBABY && port < 2)
		Controller_Connect((uint8_t)port, connected);
}

void VSmile_SetJit(bool enable)
{
	s_jit = enable && UnspJit_IsSupported();
}

bool VSmile_IsJitAvailable()
{
	return (UnspJit_IsSupported());
}

void VSmile_SetRegion(uint8_t region)
{
	GPIO_SetRegion(region);
}

void VSmile_SetIntroEnable(bool enable)
{
	this.introEnabled = enable;
	GPIO_SetIntroEnable(enable);
}

bool VSmile_GetIntroEnable()
{
	return (this.introEnabled);
}

bool VSmile_GetPaused()
{
	return (this.paused);
}

void VSmile_SetPause(bool paused)
{
	/* Nothing to run yet, so stay paused until a ROM arrives. */
	this.paused = this.romLoaded ? paused : true;
}

float VSmile_GetClockScale()
{
	return (this.clockScale);
}

void VSmile_SetClockScale(float scale)
{
	this.clockScale = scale;
}

void VSmile_Step()
{
	this.paused = true;
	this.step	= true;
}

bool VSmile_IsRomLoaded()
{
	return (this.romLoaded);
}

uint32_t VSmile_GetResetCount()
{
	return (this.resetCount);
}

void VSmile_ClearResetCount()
{
	this.resetCount = 0;
}

static char s_haltReason[128];

const char* VSmile_GetHaltReason(void)
{
	return (s_haltReason);
}

void VSmile_Fault(const char* reason)
{
	if (this.isHalted)
		return;
	this.isHalted = true;
	snprintf(s_haltReason, sizeof(s_haltReason), "%s at %06X", reason, (unsigned)CPU_GetCSPC());
	Log_Error("VSmile", "Halted: %s at %06X", reason, (unsigned)CPU_GetCSPC());
}

bool VSmile_IsHalted()
{
	return (this.isHalted);
}
