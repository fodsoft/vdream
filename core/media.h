// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "core.h"
#include <stdbool.h>
#include <stddef.h>

/* Turns whatever the user points at into something the core can open.
 *
 *  - plain ROM / .cue / .iso / .chd: used as they are;
 *  - any archive libarchive reads (zip, 7z, rar, tar, gz, bz2, xz, zst...):
 *    the game files are pulled out into a temporary folder. Only what the
 *    console can use is kept: V.Smile and V.Smile Baby look for a ROM
 *    (.bin .rom .vsm); V.Flash looks for a disc (.cue with its .bin files,
 *    .chd, .iso or a lone .bin). Anything else in the archive is ignored and
 *    an archive with nothing useful is rejected.
 *
 * The temporary files are removed by Media_Cleanup (Core_Shutdown calls it). */

typedef enum
{
	MEDIA_OK = 0,
	MEDIA_NOT_FOUND,	 /* the file does not exist or cannot be opened */
	MEDIA_NOTHING_USEFUL, /* archive without a game for this console */
	MEDIA_EXTRACT_FAILED, /* corrupt archive, disk full, ... */
	MEDIA_UNSUPPORTED	 /* archive / CHD support not compiled in */
} MediaStatus;

/* True for extensions that are containers (not for .iso/.bin/.cue/.chd,
 * which are game images themselves). */
bool Media_IsArchive(const char* path);

/* Fills out with the path to hand to Core_LoadRom. */
MediaStatus Media_Resolve(Console console, const char* path, char* out, size_t outSize);

const char* Media_StatusText(MediaStatus status);

/* Deletes everything Media_Resolve extracted. */
void Media_Cleanup(void);

/* Extensions the library scanner and the file dialogs should accept, as a
 * space-separated list of "*.ext" patterns for the given console. */
const char* Media_GameExtensions(Console console);
const char* Media_ArchiveExtensions(void);
