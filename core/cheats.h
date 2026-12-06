// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef CHEATS_H
#define CHEATS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Value search and freezing over the running game's work RAM, the way Cheat Engine does it, for every
	 * console. Addresses are byte addresses: on the V.Smile the work RAM is the byte view of its 16-bit
	 * words (address 0 is the low byte of word 0), on the V.Flash the physical address (RAM starts at
	 * 0x10000000). Everything runs on the thread that runs the machine. */

	typedef enum CheatType
	{
		CHEAT_U8,
		CHEAT_I8,
		CHEAT_U16,
		CHEAT_I16,
		CHEAT_U32,
		CHEAT_I32,
		CHEAT_F32,
		CHEAT_TYPE_COUNT
	} CheatType;

	typedef enum CheatCompare
	{
		/* both scans */
		CHEAT_EQUAL,
		CHEAT_NOT_EQUAL,
		CHEAT_GREATER,
		CHEAT_LESS,
		CHEAT_BETWEEN,
		CHEAT_UNKNOWN, /* first scan: keep every address and remember its value */
		/* next scans: against the value at the previous scan */
		CHEAT_CHANGED,
		CHEAT_UNCHANGED,
		CHEAT_INCREASED,
		CHEAT_DECREASED,
		CHEAT_INCREASED_BY,
		CHEAT_DECREASED_BY
	} CheatCompare;

	typedef struct CheatHit
	{
		uint32_t address;
		double value;	 /* now */
		double previous; /* at the previous scan */
	} CheatHit;

	typedef struct CheatEntry
	{
		uint32_t address;
		CheatType type;
		double value; /* what a frozen entry is held at */
		bool frozen;
		char name[32];
	} CheatEntry;

#define CHEAT_TABLE_MAX 256

	/* A game with work RAM is running. */
	bool Cheat_Available(void);
	const char* Cheat_TypeName(CheatType type);
	/* The size of a value of this type in bytes. */
	uint32_t Cheat_TypeSize(CheatType type);

	/* ---------------------------------------------------------- the search */

	/* The first scan starts a search (and fixes its type); each later one narrows it. `a` is the value
	 * compared against (the amount for INCREASED_BY / DECREASED_BY, the low end for BETWEEN), `b` the high
	 * end of BETWEEN. Returns false when nothing could be scanned; `count` receives the addresses left. */
	bool Cheat_Scan(CheatType type, CheatCompare compare, double a, double b, uint32_t* count);
	/* Forgets the search (the table is kept). */
	void Cheat_ScanReset(void);
	bool Cheat_Scanning(void);
	CheatType Cheat_ScanType(void);
	uint32_t Cheat_ScanCount(void);
	/* Fills `out` with up to `max` of the addresses left, from the `skip`th; returns how many. */
	uint32_t Cheat_Hits(uint32_t skip, CheatHit* out, uint32_t max);

	/* -------------------------------------------------------------- memory */

	bool Cheat_Read(uint32_t address, CheatType type, double* value);
	bool Cheat_Write(uint32_t address, CheatType type, double value);

	/* ----------------------------------------------------- the cheat table */

	/* Adds an entry; returns its index or -1 when the table is full. */
	int Cheat_Add(uint32_t address, CheatType type, double value, bool frozen, const char* name);
	void Cheat_Remove(int index);
	int Cheat_TableCount(void);
	bool Cheat_Entry(int index, CheatEntry* out);
	void Cheat_SetFrozen(int index, bool frozen);
	/* Changes what the entry holds and writes it now. */
	void Cheat_SetValue(int index, double value);
	void Cheat_SetName(int index, const char* name);
	/* Writes every frozen entry back; the core calls it after each frame. */
	void Cheat_Apply(void);
	/* Empties the table and the search (a new game was loaded). */
	void Cheat_Clear(void);

	/* One line per entry: "<hex address> <type> <0|1 frozen> <value> <name>". Load adds to the table and
	 * returns how many entries it read, or -1 when the file could not be opened. */
	bool Cheat_SaveTable(const char* path);
	int Cheat_LoadTable(const char* path);

#ifdef __cplusplus
}
#endif

#endif
