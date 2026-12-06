// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>
#include <stdio.h>

/* V.Flash CD-ROM subsystem
 * ISO 9660 filesystem, no copy protection
 */

#define CDROM_SECTOR_SIZE 2048
#define CDROM_RAW_SIZE 2352

/* One backing file of the disc. A cue sheet may name one file per track; the
 * LBA of the disc is the concatenation of them. */
typedef struct
{
	FILE*	 fp;
	uint32_t start;	  /* disc LBA of the file's first sector */
	uint32_t sectors; /* sectors in the file */
	uint32_t ssize;	  /* bytes per sector in the file: 2048 or 2352 */
} CdFile;

struct CDROM
{
	char path[1024];
	uint32_t sector_count;
	uint32_t raw_sector_size; /* 2048 for ISO, 2352 for BIN/CHD */
	uint32_t data_offset;	  /* 0 for ISO, 16 (mode 1) or 24 (mode 2) for raw */
	int is_open;
	int is_chd;

	CdFile files[99];
	int	   nfiles;

	/* CHD backend (libchdr). The disc is addressed in 2448-byte frames,
	 * 8 per hunk; one decoded hunk is kept so streaming reads decode each
	 * hunk once. */
	void*	 chd;
	uint32_t chd_hunk_bytes;
	uint8_t* chd_hunk;
	int64_t	 chd_hunk_no;
	struct
	{
		uint32_t lba;	  /* first LBA of the track (after its virtual pregap) */
		uint32_t pregap;  /* virtual pregap frames, read as zeroes */
		uint32_t frames;  /* frames stored in the CHD for the track */
		uint32_t chd_ofs; /* first CHD frame of the track */
		uint8_t	 raw;	  /* 1 if the frame holds all 2352 bytes */
	} chdtrack[99];

	/* Read-ahead: the emulated drive reads sector after sector and every
	 * fseek+fread pair is a system call. */
	uint8_t* cache;
	int		 cache_file;
	uint32_t cache_first, cache_count;

	/* The whole disc held in memory (Cdrom_Preload): one slot of pre_stride
	 * bytes per sector, pre_kind says what a slot holds (0 unreadable,
	 * 1 a 2048-byte sector, 2 a 2352-byte one). */
	uint8_t* pre;
	uint8_t* pre_kind;
	uint32_t pre_stride;

	/* Table of contents from the cue sheet (one data track for a bare image):
	 * start is the LBA of each track's INDEX 01, ctrl the Q control nibble
	 * (4 = data, 0 = audio). */
	int ntracks;
	struct
	{
		uint8_t num, ctrl;
		uint32_t start;
	} track[99];
};
typedef struct CDROM CDROM;

typedef struct
{
	char name[256]; /* Full ISO 9660 filename (no version suffix) */
	uint32_t lba;
	uint32_t size;
	int is_dir;
} CDEntry;

CDROM* Cdrom_Create(void);
void Cdrom_Destroy(CDROM* cd);
int Cdrom_Open(CDROM* cd, const char* path);
void Cdrom_Close(CDROM* cd);
/* Reads every sector into memory, so later reads neither decompress nor touch
 * the file. Returns 0 (and keeps streaming) when the disc does not fit the
 * memory limit or cannot be allocated. */
int Cdrom_Preload(CDROM* cd);
/* Drops the in-memory copy (reads go back to the file). */
void Cdrom_Unpreload(CDROM* cd);
int Cdrom_ReadSector(CDROM* cd, uint32_t lba, uint8_t* buf);
int Cdrom_ReadRaw(CDROM* cd, uint32_t lba, uint8_t* buf); /* 2352 bytes, raw images only */

/* Digest of the first data track as it sits on the disc (raw 2352-byte
 * sectors, or 2048 for a cooked image). This is what the embedded V.Flash list
 * (core/known_games.c) holds, and it is the same for a .bin, a .cue/.bin and a .chd of the same disc.
 * Returns 0 if the disc cannot be read. */
int Cdrom_HashDataTrack(CDROM* cd, char sha1Hex[41], uint32_t* crc);

/* Find file by path (supports subdirs: "GAME/DATA/BOOT.BIN") */
int Cdrom_FindFile(CDROM* cd, const char* path, CDEntry* entry);

/* Find bare filename anywhere on disc (depth-first recursive search) */
int Cdrom_FindFileAny(CDROM* cd, const char* name, CDEntry* entry);

/* List directory entries (non-recursive) */
int Cdrom_ListDir(CDROM* cd, uint32_t dir_lba, uint32_t dir_size, CDEntry* entries, int maxentries);

/* Read file data into buffer */
int Cdrom_ReadFile(CDROM* cd, const CDEntry* entry, uint8_t* buf, uint32_t offset, uint32_t size);
