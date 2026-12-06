// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "debugger.h"
#include "platform.h"
#include "cheats.h"
#include "log.h"
#include "sound.h"
#include "trace.h"
#include "vflash/disasm.h"
#include "vflash/vflash.h"
#include "vsmile/bus.h"
#include "vsmile/cpu.h"
#include "vsmile/unsp_disasm.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_BREAKPOINTS 64

static Console s_attached = CONSOLE_NONE;
static DebugBreakpoint s_unspBreakpoints[MAX_BREAKPOINTS];
static int s_unspBreakpointCount;

static bool IsSmile(void)
{
	return (s_attached == CONSOLE_VSMILE || s_attached == CONSOLE_VSMILEBABY);
}

/* ------------------------------------------------------ breakpoint hook */

/* V.Smile breakpoints are checked after every instruction through a hook the
 * core calls; V.Flash has its own cheaper check inside the ARM9 loop. The
 * hook is only installed while a breakpoint exists, because it forces the
 * interpreter. */
static bool UnspBreakHook(uint32_t pc)
{
	for (int i = 0; i < s_unspBreakpointCount; i++)
	{
		if (s_unspBreakpoints[i].enabled && s_unspBreakpoints[i].address == pc)
			return (true);
	}
	return (false);
}

static void UpdateHook(void)
{
	Core_SetBreakHook(IsSmile() && s_unspBreakpointCount > 0 ? UnspBreakHook : NULL);
}

void Debugger_Attach(Console console)
{
	s_attached			  = console;
	s_unspBreakpointCount = 0;
	UpdateHook();
	Log_Info("Debugger", "Attached to %s", Console_Name(console));
}

void Debugger_Detach(void)
{
	Core_SetBreakHook(NULL);
	s_attached = CONSOLE_NONE;
}

bool Debugger_IsAttached(void)
{
	return (s_attached != CONSOLE_NONE);
}

/* ----------------------------------------------------------- registers */

/* unSP layout, matching CPU_t's register union (see vsmile/cpu.h). */
static const char* const s_unspNames[8] = {"SP", "R1", "R2", "R3", "R4", "BP", "SR", "PC"};

/* ARM9: R0-R12, SP, LR, PC, plus CPSR as a 17th pseudo-register so a flat
 * register list can show the flags without special cases. */
static const char* const s_armNames[17] = {"R0", "R1",	"R2",  "R3",  "R4", "R5", "R6", "R7",  "R8",
										   "R9", "R10", "R11", "R12", "SP", "LR", "PC", "CPSR"};

uint32_t Debug_GetProgramCounter(void)
{
	if (s_attached == CONSOLE_VFLASH)
		return (VFlash_DebugGetPC());
	return (IsSmile() ? CPU_GetCSPC() : 0);
}

bool Debug_IsThumbMode(void)
{
	return (s_attached == CONSOLE_VFLASH ? VFlash_DebugIsThumb() : false);
}

int Debug_GetRegisterCount(void)
{
	if (s_attached == CONSOLE_VFLASH)
		return (17);
	return (IsSmile() ? 8 : 0);
}

DebugRegister Debug_GetRegister(int index)
{
	DebugRegister reg;

	memset(&reg, 0, sizeof(reg));
	if (s_attached == CONSOLE_VFLASH && index >= 0 && index < 17)
	{
		snprintf(reg.name, sizeof(reg.name), "%s", s_armNames[index]);
		reg.value			 = (index == 16) ? VFlash_DebugGetCPSR() : VFlash_DebugGetRegister(index);
		reg.isProgramCounter = (index == 15);
		reg.isFlags			 = (index == 16);
	}
	else if (IsSmile() && index >= 0 && index < 8)
	{
		snprintf(reg.name, sizeof(reg.name), "%s", s_unspNames[index]);
		reg.value			 = CPU_GetCpuPtr()->r[index];
		reg.isProgramCounter = (index == 7);
		reg.isFlags			 = (index == 6);
	}
	return (reg);
}

void Debug_SetRegister(int index, uint32_t value)
{
	if (s_attached == CONSOLE_VFLASH)
		VFlash_DebugSetRegister(index, value);
	else if (IsSmile() && index >= 0 && index < 8)
		CPU_GetCpuPtr()->r[index] = (uint16_t)value;
}

/* -------------------------------------------------------------- memory */

uint8_t Debug_ReadByte(uint32_t address)
{
	uint16_t word;

	if (s_attached == CONSOLE_VFLASH)
		return (VFlash_DebugRead8(address));
	/* Never reads the I/O window: some hardware registers have side effects. */
	Unsp_PeekWord(address >> 1, &word);
	return ((address & 1) ? (uint8_t)(word >> 8) : (uint8_t)(word & 0xff));
}

uint32_t Debug_ReadWord32(uint32_t address)
{
	uint16_t lo, hi;

	if (s_attached == CONSOLE_VFLASH)
		return (VFlash_DebugRead32(address));
	Unsp_PeekWord(address >> 1, &lo);
	Unsp_PeekWord((address >> 1) + 1, &hi);
	return (((uint32_t)hi << 16) | lo);
}

uint32_t Debug_TranslateAddress(uint32_t virtualAddress)
{
	return (s_attached == CONSOLE_VFLASH ? VFlash_DebugTranslate(virtualAddress) : virtualAddress);
}

void Debug_WriteByte(uint32_t address, uint8_t value)
{
	if (s_attached == CONSOLE_VFLASH)
	{
		uint32_t existing = VFlash_DebugRead32(address & ~3u);
		uint32_t shift	  = (address & 3u) * 8u;

		existing = (existing & ~(0xffu << shift)) | ((uint32_t)value << shift);
		VFlash_DebugWrite32(address & ~3u, existing);
	}
	else if (IsSmile())
	{
		uint32_t wordAddr = address >> 1;
		uint16_t word	  = Bus_Load(wordAddr);

		word = (address & 1) ? (uint16_t)((word & 0x00ff) | (value << 8)) : (uint16_t)((word & 0xff00) | value);
		Bus_Store(wordAddr, word);
	}
}

void Debug_WriteWord32(uint32_t address, uint32_t value)
{
	if (s_attached == CONSOLE_VFLASH)
		VFlash_DebugWrite32(address, value);
	else if (IsSmile())
	{
		Bus_Store(address >> 1, (uint16_t)(value & 0xffff));
		Bus_Store((address >> 1) + 1, (uint16_t)(value >> 16));
	}
}

/* ------------------------------------------------------------ execution */

void Debug_Pause(void)
{
	Core_SetPause(true);
}

void Debug_Resume(void)
{
	Core_SetPause(false);
}

bool Debug_IsPaused(void)
{
	return (Core_GetPaused());
}

void Debug_StepInstruction(void)
{
	if (s_attached == CONSOLE_VFLASH)
		VFlash_DebugStepOneInstruction();
	else if (IsSmile())
		VSmile_DebugStep();
}

bool Debug_RunUntilBreakpoint(int maxInstructions)
{
	if (s_attached == CONSOLE_VFLASH)
		return (VFlash_DebugRunUntilBreakpoint(maxInstructions));
	if (IsSmile())
	{
		for (int i = 0; i < maxInstructions; i++)
		{
			VSmile_DebugStep();
			if (UnspBreakHook(CPU_GetCSPC()))
				return (true);
		}
	}
	return (false);
}

void Debug_SetBreakpoint(uint32_t address)
{
	if (s_attached == CONSOLE_VFLASH)
	{
		VFlash_DebugSetBreakpoint(address);
		return;
	}
	for (int i = 0; i < s_unspBreakpointCount; i++)
	{
		if (s_unspBreakpoints[i].address == address)
			return;
	}
	if (s_unspBreakpointCount < MAX_BREAKPOINTS)
	{
		s_unspBreakpoints[s_unspBreakpointCount].address = address;
		s_unspBreakpoints[s_unspBreakpointCount].enabled = true;
		s_unspBreakpointCount++;
	}
	UpdateHook();
}

void Debug_ClearBreakpoint(uint32_t address)
{
	if (s_attached == CONSOLE_VFLASH)
	{
		VFlash_DebugClearBreakpoint(address);
		return;
	}
	for (int i = 0; i < s_unspBreakpointCount; i++)
	{
		if (s_unspBreakpoints[i].address == address)
		{
			s_unspBreakpoints[i] = s_unspBreakpoints[--s_unspBreakpointCount];
			break;
		}
	}
	UpdateHook();
}

void Debug_ClearAllBreakpoints(void)
{
	if (s_attached == CONSOLE_VFLASH)
		VFlash_DebugClearAllBreakpoints();
	s_unspBreakpointCount = 0;
	UpdateHook();
}

bool Debug_HitBreakpoint(void)
{
	if (s_attached == CONSOLE_VFLASH)
		return (VFlash_DebugHitBreakpoint());
	return (IsSmile() && UnspBreakHook(CPU_GetCSPC()));
}

int Debug_ListBreakpoints(DebugBreakpoint* out, int maxCount)
{
	int count;

	if (s_attached == CONSOLE_VFLASH)
	{
		uint32_t addresses[64];
		uint32_t n = VFlash_DebugListBreakpoints(addresses, maxCount < 64 ? maxCount : 64);

		for (uint32_t i = 0; i < n; i++)
		{
			out[i].address = addresses[i];
			out[i].enabled = true;
		}
		return ((int)n);
	}
	count = s_unspBreakpointCount < maxCount ? s_unspBreakpointCount : maxCount;
	memcpy(out, s_unspBreakpoints, (size_t)count * sizeof(DebugBreakpoint));
	return (count);
}

int Debug_Disassemble(uint32_t address, char* out, uint32_t outSize)
{
	if (s_attached == CONSOLE_VFLASH)
	{
		if (VFlash_DebugIsThumb())
		{
			uint16_t insn = (uint16_t)(VFlash_DebugRead8(address) | (VFlash_DebugRead8(address + 1) << 8));

			ThumbDisasm(address, insn, out, (int)outSize);
			return (2);
		}
		ArmDisasm(address, VFlash_DebugRead32(address), out, (int)outSize);
		return (4);
	}
	if (IsSmile())
	{
		/* unSP addresses are 22-bit word addresses (CS:PC) */
		return (Unsp_Disassemble(address, out, outSize));
	}
	snprintf(out, outSize, "?");
	return (1);
}

/* ------------------------------------------------------------- commands */

static void Say(DebugPrint print, void* user, const char* format, ...)
{
	char text[1024];
	va_list args;

	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	print(text, user);
}

static bool ParseNumber(const char* text, uint32_t* out)
{
	char* end;
	unsigned long value;

	if (!text || !*text)
		return (false);
	/* Hexadecimal unless written as #123. */
	if (*text == '#')
		value = strtoul(text + 1, &end, 10);
	else
		value = strtoul(text, &end, 16);
	if (*end)
		return (false);
	*out = (uint32_t)value;
	return (true);
}

static void CmdHelp(DebugPrint print, void* user)
{
	Say(print, user,
		"Commands (numbers are hexadecimal, #n is decimal):\n"
		"  pause | continue | step [n] | frame [n]   run control (step = instructions, frame = video frames)\n"
		"  regs                       show registers\n"
		"  set <reg> <value>          change a register\n"
		"  mem <addr> [bytes]         dump memory\n"
		"  poke <addr> <byte>         write a byte\n"
		"  dis [addr] [count]         disassemble (default: at PC)\n"
		"  bp <addr> | bpd <addr>     add / delete a breakpoint\n"
		"  bpl | bpc                  list / clear breakpoints\n"
		"  trace [<channel|all> on|off]   internal machine diagnostics (silent by default)\n"
		"  find <type> <cmp> [v] [v2] search the work RAM (type u8 i8 u16 i16 u32 i32 f32; cmp eq ne gt lt between unknown)\n"
		"  next <cmp> [v] [v2]        narrow the search (cmp also changed same up down upby downby)\n"
		"  hits [skip]                list the addresses found\n"
		"  freeze <addr> <type> <v>   hold a value (decimal); cheats | unfreeze <n> | cheatdel <n>\n"
		"  cheatsave|cheatload <file> keep / bring back the cheat table\n"
		"  audio                      sound ring statistics\n"
		"  state save|load <file>     save state\n"
		"  quit                       leave the debugger and close the emulator\n"
		"V.Smile: dis/bp use word addresses (CS:PC), mem/poke use byte addresses.\n");
}

static bool ParseType(const char* text, CheatType* out)
{
	for (int t = 0; text && t < CHEAT_TYPE_COUNT; t++)
	{
		if (!strcmp(text, Cheat_TypeName((CheatType)t)))
		{
			*out = (CheatType)t;
			return (true);
		}
	}
	return (false);
}

static bool ParseCompare(const char* text, CheatCompare* out)
{
	static const struct
	{
		const char* name;
		CheatCompare compare;
	} names[] = {{"eq", CHEAT_EQUAL},		  {"ne", CHEAT_NOT_EQUAL},		{"gt", CHEAT_GREATER},
				 {"lt", CHEAT_LESS},		  {"between", CHEAT_BETWEEN},	{"unknown", CHEAT_UNKNOWN},
				 {"changed", CHEAT_CHANGED}, {"same", CHEAT_UNCHANGED},	{"up", CHEAT_INCREASED},
				 {"down", CHEAT_DECREASED},	  {"upby", CHEAT_INCREASED_BY}, {"downby", CHEAT_DECREASED_BY}};

	for (size_t i = 0; text && i < sizeof(names) / sizeof(names[0]); i++)
	{
		if (!strcmp(text, names[i].name))
		{
			*out = names[i].compare;
			return (true);
		}
	}
	return (false);
}

static void CmdScan(DebugPrint print, void* user, bool first, char** tok)
{
	CheatType type = Cheat_ScanType();
	CheatCompare compare;
	char** args = tok + 1;
	uint32_t count;

	if (first)
	{
		if (!ParseType(args[0], &type))
		{
			Say(print, user, "usage: find <u8|i8|u16|i16|u32|i32|f32> <eq|ne|gt|lt|between|unknown> [value] [value2]\n");
			return;
		}
		args++;
		Cheat_ScanReset();
	}
	else if (!Cheat_Scanning())
	{
		Say(print, user, "no search yet: start one with find\n");
		return;
	}
	if (!ParseCompare(args[0], &compare))
	{
		Say(print, user, "comparison: eq ne gt lt between unknown changed same up down upby downby\n");
		return;
	}
	const double a = args[1] ? strtod(args[1], NULL) : 0, b = args[1] && args[2] ? strtod(args[2], NULL) : 0;

	if (!Cheat_Scan(type, compare, a, b, &count))
		Say(print, user, "nothing could be scanned (no game with work RAM, or a first scan that compares with the last)\n");
	else
		Say(print, user, "%u addresses left\n", count);
}

static void CmdHits(DebugPrint print, void* user, const char* skipText)
{
	CheatHit hits[32];
	uint32_t skip = 0;

	if (skipText)
		ParseNumber(skipText, &skip);
	const uint32_t n = Cheat_Hits(skip, hits, 32);

	for (uint32_t i = 0; i < n; i++)
		Say(print, user, "%08X  %.9g  (was %.9g)\n", hits[i].address, hits[i].value, hits[i].previous);
	Say(print, user, "%u of %u shown\n", n, Cheat_ScanCount());
}

static void CmdCheats(DebugPrint print, void* user)
{
	for (int i = 0; i < Cheat_TableCount(); i++)
	{
		CheatEntry e;
		double now = 0;

		Cheat_Entry(i, &e);
		Cheat_Read(e.address, e.type, &now);
		Say(print, user, "%2d  %08X  %-3s  now %.9g  %s %.9g  %s\n", i, e.address, Cheat_TypeName(e.type), now,
			e.frozen ? "held at" : "set   ", e.value, e.name);
	}
}

static void CmdRegs(DebugPrint print, void* user)
{
	int count = Debug_GetRegisterCount();

	for (int i = 0; i < count; i++)
	{
		DebugRegister r = Debug_GetRegister(i);

		Say(print, user, "%-4s %08X%s", r.name, r.value, (i % 4 == 3 || i == count - 1) ? "\n" : "   ");
	}
}

static void CmdMem(DebugPrint print, void* user, const char* a, const char* n)
{
	uint32_t address, length = 64;

	if (!ParseNumber(a, &address) || (n && !ParseNumber(n, &length)))
	{
		Say(print, user, "usage: mem <addr> [bytes]\n");
		return;
	}
	if (length > 4096)
		length = 4096;
	for (uint32_t row = 0; row < length; row += 16)
	{
		char line[128];
		int pos = snprintf(line, sizeof(line), "%08X ", address + row);

		for (uint32_t i = 0; i < 16 && row + i < length; i++)
			pos += snprintf(line + pos, sizeof(line) - (size_t)pos, " %02X", Debug_ReadByte(address + row + i));
		Say(print, user, "%s\n", line);
	}
}

static void CmdDis(DebugPrint print, void* user, const char* a, const char* n)
{
	uint32_t address = Debug_GetProgramCounter(), count = 8;

	if ((a && !ParseNumber(a, &address)) || (n && !ParseNumber(n, &count)))
	{
		Say(print, user, "usage: dis [addr] [count]\n");
		return;
	}
	for (uint32_t i = 0; i < count && i < 256; i++)
	{
		char text[160];
		int length = Debug_Disassemble(address, text, sizeof(text));

		Say(print, user, "%08X  %s\n", address, text);
		address += (uint32_t)length;
	}
}

static void CmdTrace(DebugPrint print, void* user, const char* channel, const char* mode)
{
	if (!channel)
	{
		for (int i = 0; i < TRACE_COUNT; i++)
			Say(print, user, "  %-6s %s\n", Trace_ChannelName((TraceChannel)i),
				Trace_IsEnabled((TraceChannel)i) ? "on" : "off");
		return;
	}
	if (!mode)
	{
		Say(print, user, "usage: trace <channel|all> on|off\n");
		return;
	}
	{
		int on = !strcmp(mode, "on") || !strcmp(mode, "1");

		if (!strcmp(channel, "all"))
			Trace_SetMask(on ? 0xffffffffu : 0);
		else if (Trace_ChannelFromName(channel) >= 0)
			Trace_SetChannel((TraceChannel)Trace_ChannelFromName(channel), on);
		else
			Say(print, user, "unknown channel '%s'\n", channel);
	}
}

static void CmdAudio(DebugPrint print, void* user)
{
    static SoundStats prev;
    static double prevTime;
    SoundStats now;
    double t, dt;

#if defined(_WIN32)
    LARGE_INTEGER freq, count;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&count);
    t = (double)count.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts); /* timespec_get needs Android 10 */
    t = (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif

    dt = prevTime > 0 ? t - prevTime : 0;
    Sound_GetStats(&now);
    Say(print, user, "host rate %u Hz, queued %u frames\n", Core_GetSampleRate(), now.queued);
    Say(print, user, "total: produced %llu, consumed %llu, dropped %llu, silence %llu frames\n",
        (unsigned long long)now.pushed, (unsigned long long)now.pulled, (unsigned long long)now.dropped,
        (unsigned long long)now.starved);
    if (dt > 0.2)
    {
        Say(print, user, "since last call: produced %.0f/s, consumed %.0f/s, silence %.0f/s\n",
            (double)(now.pushed - prev.pushed) / dt, (double)(now.pulled - prev.pulled) / dt,
            (double)(now.starved - prev.starved) / dt);
    }
    prev     = now;
    prevTime = t;
}

static void CmdBp(DebugPrint print, void* user, const char* cmd, const char* a)
{
	uint32_t address;

	if (!strcmp(cmd, "bpl"))
	{
		DebugBreakpoint list[MAX_BREAKPOINTS];
		int n = Debug_ListBreakpoints(list, MAX_BREAKPOINTS);

		for (int i = 0; i < n; i++)
			Say(print, user, "  %08X\n", list[i].address);
		if (!n)
			Say(print, user, "no breakpoints\n");
	}
	else if (!strcmp(cmd, "bpc"))
		Debug_ClearAllBreakpoints();
	else if (!ParseNumber(a, &address))
		Say(print, user, "usage: %s <addr>\n", cmd);
	else if (!strcmp(cmd, "bp"))
		Debug_SetBreakpoint(address);
	else
		Debug_ClearBreakpoint(address);
}

bool Debugger_Execute(const char* line, DebugPrint print, void* user)
{
	char buf[256];
	char* tok[6] = {NULL, NULL, NULL, NULL, NULL, NULL};
	int n		 = 0;

	snprintf(buf, sizeof(buf), "%s", line);
	for (char* p = strtok(buf, " \t\r\n"); p && n < 6; p = strtok(NULL, " \t\r\n"))
		tok[n++] = p;
	if (!n)
		return (true);

	if (!strcmp(tok[0], "help") || !strcmp(tok[0], "?"))
		CmdHelp(print, user);
	else if (!strcmp(tok[0], "pause"))
		Core_SetPause(true);
	else if (!strcmp(tok[0], "continue") || !strcmp(tok[0], "c"))
		Core_SetPause(false);
	else if (!strcmp(tok[0], "step") || !strcmp(tok[0], "s"))
	{
		uint32_t count = 1;

		if (tok[1])
			ParseNumber(tok[1], &count);
		Core_SetPause(true);
		for (uint32_t i = 0; i < count && i < 100000; i++)
			Debug_StepInstruction();
		Say(print, user, "PC=%08X\n", Debug_GetProgramCounter());
	}
	else if (!strcmp(tok[0], "frame") || !strcmp(tok[0], "f"))
	{
		uint32_t count = 1;

		if (tok[1])
			ParseNumber(tok[1], &count);
		for (uint32_t i = 0; i < count && i < 10000; i++)
			Core_Step();
	}
	else if (!strcmp(tok[0], "regs") || !strcmp(tok[0], "r"))
		CmdRegs(print, user);
	else if (!strcmp(tok[0], "set") && tok[1] && tok[2])
	{
		uint32_t value;
		int count = Debug_GetRegisterCount(), index = -1;

		for (int i = 0; i < count; i++)
		{
			if (!strcasecmp(Debug_GetRegister(i).name, tok[1]))
				index = i;
		}
		if (index < 0 || !ParseNumber(tok[2], &value))
			Say(print, user, "usage: set <register name> <value>\n");
		else
			Debug_SetRegister(index, value);
	}
	else if (!strcmp(tok[0], "mem") || !strcmp(tok[0], "x"))
		CmdMem(print, user, tok[1], tok[2]);
	else if (!strcmp(tok[0], "poke") && tok[1] && tok[2])
	{
		uint32_t a, v;

		if (ParseNumber(tok[1], &a) && ParseNumber(tok[2], &v))
			Debug_WriteByte(a, (uint8_t)v);
		else
			Say(print, user, "usage: poke <addr> <byte>\n");
	}
	else if (!strcmp(tok[0], "find") || !strcmp(tok[0], "next"))
		CmdScan(print, user, tok[0][0] == 'f', tok);
	else if (!strcmp(tok[0], "hits"))
		CmdHits(print, user, tok[1]);
	else if (!strcmp(tok[0], "freeze") && tok[1] && tok[2] && tok[3])
	{
		uint32_t address;
		CheatType type;

		if (ParseNumber(tok[1], &address) && ParseType(tok[2], &type) &&
			Cheat_Add(address, type, strtod(tok[3], NULL), true, tok[4] ? tok[4] : "") >= 0)
			Cheat_Apply();
		else
			Say(print, user, "usage: freeze <addr> <u8|i8|u16|i16|u32|i32|f32> <value> [name]\n");
	}
	else if (!strcmp(tok[0], "cheats"))
		CmdCheats(print, user);
	else if ((!strcmp(tok[0], "unfreeze") || !strcmp(tok[0], "cheatdel")) && tok[1])
	{
		const int index = atoi(tok[1]);

		if (tok[0][1] == 'n')
			Cheat_SetFrozen(index, false);
		else
			Cheat_Remove(index);
	}
	else if (!strcmp(tok[0], "cheatsave") && tok[1])
		Say(print, user, "%s\n", Cheat_SaveTable(tok[1]) ? "saved" : "the file could not be written");
	else if (!strcmp(tok[0], "cheatload") && tok[1])
	{
		const int n = Cheat_LoadTable(tok[1]);

		if (n < 0)
			Say(print, user, "the file could not be read\n");
		else
			Say(print, user, "%d entries added\n", n);
	}
	else if (!strcmp(tok[0], "dis") || !strcmp(tok[0], "d"))
		CmdDis(print, user, tok[1], tok[2]);
	else if (!strcmp(tok[0], "bp") || !strcmp(tok[0], "bpd") || !strcmp(tok[0], "bpl") || !strcmp(tok[0], "bpc"))
		CmdBp(print, user, tok[0], tok[1]);
	else if (!strcmp(tok[0], "trace"))
		CmdTrace(print, user, tok[1], tok[2]);
	else if (!strcmp(tok[0], "audio"))
		CmdAudio(print, user);
	else if (!strcmp(tok[0], "state") && tok[1] && tok[2])
	{
		StateResult r = !strcmp(tok[1], "save") ? Core_SaveState(tok[2]) : Core_LoadState(tok[2]);

		Say(print, user, "%s\n", State_ResultText(r));
	}
	else if (!strcmp(tok[0], "quit") || !strcmp(tok[0], "q"))
		return (false);
	else
		Say(print, user, "unknown command '%s' (try: help)\n", tok[0]);
	return (true);
}

void Debugger_NotifyBreak(DebugPrint print, void* user)
{
	char text[160];

	Debug_Disassemble(Debug_GetProgramCounter(), text, sizeof(text));
	Say(print, user, "Breakpoint hit at %08X  %s\n", Debug_GetProgramCounter(), text);
}
