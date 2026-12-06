// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "vflash/cdrom.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Browsing and extracting the files of a V.Flash disc (an ISO 9660 volume),
 * for Tools > Disc file system. Opens the same things a game can be started
 * from: .cue / .bin / .iso / .chd, and archives holding one of them. */

typedef struct DiscFs DiscFs;

/* Progress while extracting: return false to stop. `done` / `total` count files. */
typedef bool (*DiscFsProgress)(const char* name, int done, int total, void* user);

DiscFs*		DiscFs_Open(const char* path);
void		DiscFs_Close(DiscFs* fs);
const char* DiscFs_Label(const DiscFs* fs);

/* Entries of a directory ("" is the root, "GAME/DATA" a sub-folder),
 * folders first. Returns how many were written to out. */
int DiscFs_List(DiscFs* fs, const char* dir, CDEntry* out, int max);

/* Writes one file / a whole folder (recursively, keeping its layout) / the
 * whole data track as a plain 2048-byte-sector .iso. Return false on failure. */
bool DiscFs_ExtractFile(DiscFs* fs, const char* path, const char* dest);
int	 DiscFs_ExtractTree(DiscFs* fs, const char* dir, const char* destDir, DiscFsProgress cb, void* user);
bool DiscFs_ExtractIso(DiscFs* fs, const char* dest);

/* Reads a whole file into memory (malloc'd, free it); false when it is a
 * folder, empty, unreadable or larger than maxSize. */
bool DiscFs_ReadFile(DiscFs* fs, const char* path, uint8_t** data, size_t* size, size_t maxSize);

/* Modern formats (see Resources_Convert): textures become .png, sounds .wav,
 * movies Motion-JPEG .avi at `fps`. Files with no such form are copied as they
 * are, so the result is the whole tree. The single-file form writes only the
 * converted file into destDir and returns false when there is nothing to convert. */
bool DiscFs_ExtractFileConverted(DiscFs* fs, const char* path, const char* destDir, int fps, char* written,
								 size_t writtenSize);
int DiscFs_ExtractTreeConverted(DiscFs* fs, const char* dir, const char* destDir, int fps, DiscFsProgress cb,
								void* user);

/* Like the two above, and also takes apart the files that hold resources
 * (see resources.h): next to "FILE.VFF" a folder "FILE.VFF_resources" holds
 * its sections, textures, sounds and video frames. Returns how many files
 * were written, resources included. */
bool DiscFs_ExtractFileResources(DiscFs* fs, const char* path, const char* dest, int* resources);
int	 DiscFs_ExtractTreeEx(DiscFs* fs, const char* dir, const char* destDir, bool resources, DiscFsProgress cb,
						  void* user);
