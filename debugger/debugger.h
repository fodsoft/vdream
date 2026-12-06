// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef DEBUGGER_H
#define DEBUGGER_H

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

	/* The debugger is a module of its own, used by the terminal launcher
	 * (`vdcore -debug`) and by the Qt frontend's menus alike. It is written
	 * against this one interface and never needs to know which machine it is
	 * attached to: Debugger_Attach() points it at whichever is running.
	 *
	 * Register semantics are system specific (unSP has 8 registers, ARM9 has 16
	 * plus CPSR), so registers are exposed as an indexed list with names. */

	typedef struct DebugRegister
	{
		char name[16];
		uint32_t value;
		bool isProgramCounter;
		bool isFlags;
	} DebugRegister;

	typedef struct DebugBreakpoint
	{
		uint32_t address;
		bool enabled;
	} DebugBreakpoint;

	/* ------------------------------------------------------------ machine */

	void Debugger_Attach(Console console);
	void Debugger_Detach(void);
	bool Debugger_IsAttached(void);

	uint32_t Debug_GetProgramCounter(void);
	bool Debug_IsThumbMode(void); /* always false outside V.Flash */
	int Debug_GetRegisterCount(void);
	DebugRegister Debug_GetRegister(int index);
	void Debug_SetRegister(int index, uint32_t value);

	uint8_t Debug_ReadByte(uint32_t address);
	uint32_t Debug_ReadWord32(uint32_t address);
	/* Current MMU mapping; V.Flash only, the address itself elsewhere. */
	uint32_t Debug_TranslateAddress(uint32_t virtualAddress);
	void Debug_WriteByte(uint32_t address, uint8_t value);
	void Debug_WriteWord32(uint32_t address, uint32_t value);

	void Debug_Pause(void);
	void Debug_Resume(void);
	bool Debug_IsPaused(void);
	void Debug_StepInstruction(void);
	bool Debug_RunUntilBreakpoint(int maxInstructions);

	void Debug_SetBreakpoint(uint32_t address);
	void Debug_ClearBreakpoint(uint32_t address);
	void Debug_ClearAllBreakpoints(void);
	bool Debug_HitBreakpoint(void);
	int Debug_ListBreakpoints(DebugBreakpoint* out, int maxCount);

	/* One-line disassembly at `address`; returns the instruction's length in
	 * bytes so callers can advance. */
	int Debug_Disassemble(uint32_t address, char* out, uint32_t outSize);

	/* ------------------------------------------------------------ commands */

	typedef void (*DebugPrint)(const char* text, void* user);

	/* Runs one command line ("regs", "bp 1000", "trace hw on", ...). Output goes
	 * through `print`. Returns false when the command asks to quit. */
	bool Debugger_Execute(const char* line, DebugPrint print, void* user);

	/* Tells the debugger a frame ended on a breakpoint (printed once). */
	void Debugger_NotifyBreak(DebugPrint print, void* user);

	/* -------------------------------------------------------- terminal UI */

	/* Reads commands from stdin on a helper thread; they are executed by
	 * Debugger_Poll() on the caller's thread so they never race the emulation.
	 * Poll returns false once the user asked to quit. */
	bool Debugger_TerminalStart(void);
	void Debugger_TerminalStop(void);
	bool Debugger_Poll(void);

#ifdef __cplusplus
}
#endif

#if defined(_WIN32)
#include <windows.h>
#endif

#endif
