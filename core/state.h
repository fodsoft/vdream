// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef STATE_H
#define STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Machines serialize themselves through these two callbacks. The reader
	 * returns false when the stream has fewer bytes left than asked for. */
	typedef void (*SaveStateWriter)(const void* data, size_t size);
	typedef bool (*SaveStateReader)(void* data, size_t size);

	typedef enum StateResult
	{
		STATE_OK = 0,
		STATE_ERR_NO_GAME,
		STATE_ERR_IO,
		STATE_ERR_FORMAT,
		STATE_ERR_VERSION,
		STATE_ERR_CONSOLE,
		STATE_ERR_GAME_MISMATCH,
		STATE_ERR_BIOS_MISMATCH,
		STATE_ERR_CORRUPT,
		STATE_ERR_MEMORY
	} StateResult;

	const char* State_ResultText(StateResult result);

	/* Files: a header (magic, format version, console, hash of the game and of
	 * the BIOS, machine layout signature, payload CRC) followed by the
	 * compressed machine state. Loading checks every field before it touches
	 * the running machine, so a refused file never leaves it half restored. */
	StateResult Core_SaveState(const char* path);
	StateResult Core_LoadState(const char* path);

	typedef struct StateInfo
	{
		uint32_t console;
		uint64_t gameHash;
		uint64_t biosHash;
		uint64_t timestamp;
		char title[96];
	} StateInfo;

	/* Reads only the header of a state file. */
	StateResult Core_ReadStateInfo(const char* path, StateInfo* info);

	/* Identity of what is loaded, as the state files record it. */
	uint64_t Core_GetGameHash(void);
	uint64_t Core_GetBiosHash(void);

	/* Raw machine snapshots without header or compression; used for rewind.
	 * Capture returns a malloc'ed buffer the caller frees; Apply fails (false)
	 * if the snapshot does not match the loaded machine. */
	bool Core_CaptureSnapshot(uint8_t** data, size_t* size);
	bool Core_ApplySnapshot(const uint8_t* data, size_t size);

	/* Helpers shared by the machine modules and the launchers. */
	uint64_t State_HashBytes(uint64_t seed, const void* data, size_t size);
	uint64_t State_HashFile(const char* path);
	uint32_t State_Crc32(const void* data, size_t size);

	/* Zero-run compression used for state files and rewind deltas. */
	size_t State_PackBound(size_t size);
	size_t State_Pack(const uint8_t* src, size_t size, uint8_t* dst);
	bool State_Unpack(const uint8_t* src, size_t srcSize, uint8_t* dst, size_t dstSize);

#ifdef __cplusplus
}
#endif

#endif
