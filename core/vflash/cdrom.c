// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "trace.h"
#include "platform.h"
#include "cdrom.h"
#include "hash.h"
#include "threads.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

CDROM* Cdrom_Create(void)
{
	return calloc(1, sizeof(CDROM));
}

void Cdrom_Destroy(CDROM* cd)
{
	if (cd)
	{
		Cdrom_Close(cd);
		free(cd);
	}
}

#define CD_CACHE_SECTORS 64

static const char* PathExt(const char* path)
{
	const char* dot = strrchr(path, '.');
	return dot ? dot : "";
}

/* Directory part of a path, with the trailing separator. */
static size_t DirLen(const char* path)
{
	const char* slash = strrchr(path, '/');
#ifdef _WIN32
	const char* bslash = strrchr(path, '\\');
	if (bslash && (!slash || bslash > slash))
		slash = bslash;
#endif
	return slash ? (size_t)(slash - path + 1) : 0;
}

static int AddFile(CDROM* cd, const char* path, uint32_t ssize, uint32_t start)
{
	CdFile* f;
	long	size;

	if (cd->nfiles >= 99)
		return 0;
	f = &cd->files[cd->nfiles];
	f->fp = fopen(path, "rb");
	if (!f->fp)
	{
		TRACE(TRACE_DISC, "[CDROM] Cannot open: %s\n", path);
		return 0;
	}
	fseek(f->fp, 0, SEEK_END);
	size = ftell(f->fp);
	if (size < 0)
	{
		fclose(f->fp);
		f->fp = NULL;
		return 0;
	}
	f->ssize	= ssize;
	f->start	= start;
	f->sectors	= (uint32_t)(size / ssize);
	cd->nfiles++;
	return 1;
}

/* A cue sheet: FILE / TRACK / INDEX lines. Files are laid end to end, so
 * INDEX 01 of a track in the second file is relative to that file. */
static int OpenCue(CDROM* cd, const char* path)
{
	FILE*	 f = fopen(path, "r");
	char	 line[1024];
	uint32_t next_start = 0; /* disc LBA where the next FILE begins */
	uint32_t cur_start	= 0; /* disc LBA where the current FILE begins */
	uint32_t cur_ssize	= CDROM_RAW_SIZE;
	int		 have_file	= 0;

	if (!f)
		return 0;
	cd->ntracks = 0;
	while (fgets(line, sizeof line, f))
	{
		unsigned n, m, s, fr;
		char	 mode[32];
		char*	 q1 = strchr(line, '"');

		if (q1 && strstr(line, "FILE") && (strstr(line, "FILE") < q1))
		{
			char* q2 = strchr(q1 + 1, '"');
			char  full[1100];
			size_t dl = DirLen(path);

			if (!q2)
				continue;
			*q2 = 0;
			if (have_file)
				next_start = cd->files[cd->nfiles - 1].start + cd->files[cd->nfiles - 1].sectors;
			if (dl + strlen(q1 + 1) >= sizeof full)
				continue;
			memcpy(full, path, dl);
			strcpy(full + dl, q1 + 1);
			cur_start  = next_start;
			cur_ssize  = CDROM_RAW_SIZE; /* fixed up by the TRACK mode below */
			have_file  = 0;
			/* The sector size is only known from the first TRACK that follows. */
			strncpy(cd->path, full, sizeof cd->path - 1);
			have_file = 2; /* pending: opened at the first TRACK line */
		}
		else if (sscanf(line, " TRACK %u %31s", &n, mode) == 2 && cd->ntracks < 99)
		{
			if (have_file == 2)
			{
				cur_ssize = (strstr(mode, "2048") || !strncasecmp(mode, "MODE1/2048", 10)) ? CDROM_SECTOR_SIZE
																						  : CDROM_RAW_SIZE;
				if (!AddFile(cd, cd->path, cur_ssize, cur_start))
				{
					fclose(f);
					return 0;
				}
				have_file = 1;
			}
			cd->track[cd->ntracks].num	 = (uint8_t)n;
			cd->track[cd->ntracks].ctrl	 = strncasecmp(mode, "AUDIO", 5) ? 4 : 0;
			cd->track[cd->ntracks].start = 0;
			cd->ntracks++;
		}
		else if (sscanf(line, " INDEX 01 %u:%u:%u", &m, &s, &fr) == 3 && cd->ntracks && have_file == 1)
		{
			cd->track[cd->ntracks - 1].start = cur_start + (m * 60 + s) * 75 + fr;
		}
	}
	fclose(f);
	if (!cd->nfiles)
		return 0;
	(void)cur_ssize;
	snprintf(cd->path, sizeof cd->path, "%s", path);
	return 1;
}

/* Bare .bin / .iso / .img: sector size from the CD sync pattern or the size. */
static int OpenBareImage(CDROM* cd, const char* path)
{
	static const uint8_t cd_sync[12] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
	uint8_t				 sync[12]	 = {0};
	long				 size;
	FILE*				 f = fopen(path, "rb");

	if (!f)
	{
		TRACE(TRACE_DISC, "[CDROM] Cannot open: %s\n", path);
		return 0;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (fread(sync, 1, 12, f) != 12)
		memset(sync, 0, sizeof sync); /* too short to be a disc */
	fclose(f);
	snprintf(cd->path, sizeof cd->path, "%s", path);
	if (!AddFile(cd, path,
				 (memcmp(sync, cd_sync, 12) == 0 || (size % CDROM_RAW_SIZE == 0 && size % CDROM_SECTOR_SIZE != 0))
					 ? CDROM_RAW_SIZE
					 : CDROM_SECTOR_SIZE,
				 0))
		return 0;
	return 1;
}

/* ---- CHD (libchdr) ---- */

#ifdef VDREAM_HAVE_CHD
#	include <libchdr/chd.h>

static int OpenChd(CDROM* cd, const char* path)
{
	chd_file*		 chd = NULL;
	const chd_header* hd;
	char			 meta[512];
	uint32_t		 len, tag, lba = 0, ofs = 0;
	uint8_t			 flags;
	int				 i;

	if (chd_open(path, CHD_OPEN_READ, NULL, &chd) != CHDERR_NONE)
	{
		TRACE(TRACE_DISC, "[CDROM] Cannot open CHD: %s\n", path);
		return 0;
	}
	hd = chd_get_header(chd);
	if (hd->unitbytes != 2448 || hd->hunkbytes % 2448)
	{
		TRACE(TRACE_DISC, "[CDROM] CHD is not a CD image: %s\n", path);
		chd_close(chd);
		return 0;
	}
	cd->chd			   = chd;
	cd->chd_hunk_bytes = hd->hunkbytes;
	cd->chd_hunk	   = malloc(hd->hunkbytes);
	cd->chd_hunk_no	   = -1;
	if (!cd->chd_hunk)
		return 0;

	cd->ntracks = 0;
	for (i = 0; i < 99; i++)
	{
		unsigned tn = 0, frames = 0, pregap = 0, postgap = 0;
		char	 type[32] = "", sub[32] = "", pgtype[32] = "", pgsub[32] = "";
		int		 ok = 0;

		if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, i, meta, sizeof meta - 1, &len, &tag, &flags) ==
			CHDERR_NONE)
		{
			meta[len] = 0;
			ok = sscanf(meta, "TRACK:%u TYPE:%31s SUBTYPE:%31s FRAMES:%u PREGAP:%u PGTYPE:%31s PGSUB:%31s POSTGAP:%u",
						&tn, type, sub, &frames, &pregap, pgtype, pgsub, &postgap) >= 4;
		}
		else if (chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, i, meta, sizeof meta - 1, &len, &tag, &flags) ==
				 CHDERR_NONE)
		{
			meta[len] = 0;
			ok = sscanf(meta, "TRACK:%u TYPE:%31s SUBTYPE:%31s FRAMES:%u", &tn, type, sub, &frames) >= 4;
		}
		else
			break;
		if (!ok || tn == 0 || tn > 99)
			break;

		/* A virtual ("V...") pregap is not stored in the file but still
		 * occupies disc addresses. */
		if (pgtype[0] != 'V')
			pregap = 0;
		lba += pregap;
		cd->chdtrack[i].lba	   = lba;
		cd->chdtrack[i].pregap = pregap;
		cd->chdtrack[i].frames = frames;
		cd->chdtrack[i].chd_ofs = ofs;
		cd->chdtrack[i].raw	   = (strcmp(type, "MODE1") != 0 && strcmp(type, "MODE2_FORM1") != 0) ? 1 : 0;

		cd->track[cd->ntracks].num	 = (uint8_t)tn;
		cd->track[cd->ntracks].ctrl	 = strcmp(type, "AUDIO") ? 4 : 0;
		cd->track[cd->ntracks].start = lba;
		cd->ntracks++;

		lba += frames;
		ofs += (frames + 3) & ~3u; /* CD_TRACK_PADDING */
	}
	if (!cd->ntracks)
	{
		TRACE(TRACE_DISC, "[CDROM] CHD has no CD tracks: %s\n", path);
		return 0;
	}
	snprintf(cd->path, sizeof cd->path, "%s", path);
	cd->sector_count	 = lba;
	cd->raw_sector_size	 = cd->chdtrack[0].raw ? CDROM_RAW_SIZE : CDROM_SECTOR_SIZE;
	cd->is_chd			 = 1;
	return 1;
}

/* One 2352 (or 2048 for cooked tracks) byte frame of the disc. */
static int ChdReadFrame(CDROM* cd, uint32_t lba, uint8_t* out, int* raw)
{
	int t = cd->ntracks - 1;

	while (t > 0 && lba < cd->chdtrack[t].lba - cd->chdtrack[t].pregap)
		t--;
	if (lba < cd->chdtrack[t].lba)
	{
		memset(out, 0, CDROM_RAW_SIZE); /* virtual pregap */
		*raw = cd->chdtrack[t].raw;
		return 1;
	}
	if (lba - cd->chdtrack[t].lba >= cd->chdtrack[t].frames)
		return 0;
	{
		uint32_t frame	= cd->chdtrack[t].chd_ofs + (lba - cd->chdtrack[t].lba);
		uint32_t perh	= cd->chd_hunk_bytes / 2448;
		int64_t	 hunk	= frame / perh;

		if (cd->chd_hunk_no != hunk)
		{
			if (chd_read(cd->chd, (uint32_t)hunk, cd->chd_hunk) != CHDERR_NONE)
			{
				cd->chd_hunk_no = -1;
				return 0;
			}
			cd->chd_hunk_no = hunk;
		}
		memcpy(out, cd->chd_hunk + (frame % perh) * 2448, cd->chdtrack[t].raw ? CDROM_RAW_SIZE : CDROM_SECTOR_SIZE);
		*raw = cd->chdtrack[t].raw;
	}
	return 1;
}
#endif /* VDREAM_HAVE_CHD */

int Cdrom_Open(CDROM* cd, const char* path)
{
	const char* ext = PathExt(path);
	int			ok;
	uint8_t		probe[CDROM_RAW_SIZE];

	memset(cd->files, 0, sizeof cd->files);
	cd->nfiles = cd->ntracks = 0;
	cd->is_chd				 = 0;
	cd->cache				 = malloc((size_t)CD_CACHE_SECTORS * CDROM_RAW_SIZE);
	cd->cache_file			 = -1;
	cd->cache_count			 = 0;
	if (!cd->cache)
		return 0;

	if (!strcasecmp(ext, ".chd"))
	{
#ifdef VDREAM_HAVE_CHD
		ok = OpenChd(cd, path);
#else
		TRACE(TRACE_DISC, "[CDROM] This build has no CHD support\n");
		ok = 0;
#endif
		if (!ok)
		{
			Cdrom_Close(cd);
			return 0;
		}
	}
	else
	{
		if (!strcasecmp(ext, ".cue"))
			ok = OpenCue(cd, path);
		else
			ok = OpenBareImage(cd, path);
		if (!ok)
		{
			Cdrom_Close(cd);
			return 0;
		}
		{
			uint32_t i, total = 0;
			for (i = 0; i < (uint32_t)cd->nfiles; i++)
				total = cd->files[i].start + cd->files[i].sectors;
			cd->sector_count	= total;
			cd->raw_sector_size = cd->files[0].ssize;
		}
	}
	cd->is_open = 1;
	cd->data_offset = cd->raw_sector_size == CDROM_RAW_SIZE ? 16 : 0;
	/* Mode 2 raw sectors carry an 8-byte subheader before the user data. */
	if (cd->raw_sector_size == CDROM_RAW_SIZE && Cdrom_ReadRaw(cd, 0, probe) && probe[15] == 2)
		cd->data_offset = 24;
	if (!cd->ntracks)
	{
		cd->ntracks		   = 1;
		cd->track[0].num   = 1;
		cd->track[0].ctrl  = 4;
		cd->track[0].start = 0;
	}
	TRACE(TRACE_DISC, "[CDROM] Opened %s: %s (%u sectors, %u bytes each)\n", cd->is_chd ? "CHD" : "image", cd->path,
		  cd->sector_count, cd->raw_sector_size);
	return 1;
}

void Cdrom_Close(CDROM* cd)
{
	int i;

	for (i = 0; i < cd->nfiles; i++)
		if (cd->files[i].fp)
			fclose(cd->files[i].fp);
	cd->nfiles = 0;
#ifdef VDREAM_HAVE_CHD
	if (cd->chd)
		chd_close((chd_file*)cd->chd);
#endif
	cd->chd = NULL;
	free(cd->chd_hunk);
	cd->chd_hunk = NULL;
	free(cd->cache);
	cd->cache = NULL;
	free(cd->pre);
	free(cd->pre_kind);
	cd->pre		= NULL;
	cd->pre_kind = NULL;
	cd->is_open = 0;
}

/* Reads one sector as stored (2352 or 2048 bytes) through the read-ahead. */
static int ReadStored(CDROM* cd, uint32_t lba, uint8_t* out, uint32_t* ssize)
{
	int i;

	if (cd->pre)
	{
		uint8_t kind = cd->pre_kind[lba];

		if (!kind)
			return 0;
		*ssize = kind == 2 ? CDROM_RAW_SIZE : CDROM_SECTOR_SIZE;
		memcpy(out, cd->pre + (size_t)lba * cd->pre_stride, *ssize);
		return 1;
	}
#ifdef VDREAM_HAVE_CHD
	if (cd->is_chd)
	{
		int raw;
		if (!ChdReadFrame(cd, lba, out, &raw))
			return 0;
		*ssize = raw ? CDROM_RAW_SIZE : CDROM_SECTOR_SIZE;
		return 1;
	}
#endif
	for (i = 0; i < cd->nfiles; i++)
	{
		CdFile* f = &cd->files[i];
		if (lba < f->start || lba >= f->start + f->sectors)
			continue;
		*ssize = f->ssize;
		if (cd->cache_file != i || lba < cd->cache_first || lba >= cd->cache_first + cd->cache_count)
		{
			uint32_t first = lba - ((lba - f->start) % CD_CACHE_SECTORS);
			uint32_t want  = f->start + f->sectors - first;
			size_t	 got;

			if (want > CD_CACHE_SECTORS)
				want = CD_CACHE_SECTORS;
			if (fseek(f->fp, (long)((first - f->start) * (uint64_t)f->ssize), SEEK_SET))
				return 0;
			got				= fread(cd->cache, f->ssize, want, f->fp);
			cd->cache_file	= i;
			cd->cache_first = first;
			cd->cache_count = (uint32_t)got;
			if (lba >= first + got)
				return 0;
		}
		memcpy(out, cd->cache + (size_t)(lba - cd->cache_first) * f->ssize, f->ssize);
		return 1;
	}
	return 0;
}

/* Largest disc held in memory; a full 80-minute CD is about 850 MB. */
#define PRELOAD_MAX ((uint64_t)1280 << 20)

typedef struct
{
	CDROM*	 cd;
	uint8_t* pre;
	uint8_t* kind;
	uint32_t stride;
	uint32_t base; /* first sector of the slice being filled */
} PreloadJob;

/* Fills the slots of sectors [begin, end). A CHD is decompressed by several
 * threads at once, each through a handle of its own, since a handle keeps one
 * decoded hunk and is not shared safely. */
static void PreloadRange(uint32_t begin, uint32_t end, void* user)
{
	PreloadJob* job = (PreloadJob*)user;
	CDROM		local = *job->cd;
	uint8_t		tmp[CDROM_RAW_SIZE];
	uint32_t	ssize, lba;

#ifdef VDREAM_HAVE_CHD
	if (local.is_chd)
	{
		chd_file* chd = NULL;

		if (chd_open(local.path, CHD_OPEN_READ, NULL, &chd) != CHDERR_NONE)
			return;
		local.chd		 = chd;
		local.chd_hunk	 = (uint8_t*)malloc(local.chd_hunk_bytes);
		local.chd_hunk_no = -1;
		if (!local.chd_hunk)
		{
			chd_close(chd);
			return;
		}
	}
#endif
	for (lba = begin; lba < end; lba++)
	{
		if (!ReadStored(&local, lba, tmp, &ssize))
			continue;
		memcpy(job->pre + (size_t)lba * job->stride, tmp, ssize);
		job->kind[lba] = ssize == CDROM_RAW_SIZE ? 2 : 1;
	}
#ifdef VDREAM_HAVE_CHD
	if (local.is_chd)
	{
		chd_close((chd_file*)local.chd);
		free(local.chd_hunk);
	}
#endif
}

static void PreloadSliceRange(uint32_t begin, uint32_t end, void* user)
{
	PreloadJob* job = (PreloadJob*)user;

	PreloadRange(job->base + begin, job->base + end, job);
}

static void PreloadSlice(PreloadJob* job, uint32_t at, uint32_t count)
{
	job->base = at;
	Threads_ParallelFor(count, 2048, PreloadSliceRange, job);
}

int Cdrom_Preload(CDROM* cd)
{
	uint8_t *pre, *kind;
	uint32_t stride = CDROM_SECTOR_SIZE;
	int		 i;

	if (!cd->is_open)
		return 0;
	if (cd->pre)
		return 1;
	if (cd->is_chd)
		stride = CDROM_RAW_SIZE;
	for (i = 0; i < cd->nfiles; i++)
		if (cd->files[i].ssize == CDROM_RAW_SIZE)
			stride = CDROM_RAW_SIZE;
	if ((uint64_t)cd->sector_count * stride > PRELOAD_MAX)
	{
		TRACE(TRACE_DISC, "[CDROM] Disc too large to preload: %u sectors\n", cd->sector_count);
		return 0;
	}
	pre	 = (uint8_t*)malloc((size_t)cd->sector_count * stride);
	kind = (uint8_t*)calloc(cd->sector_count ? cd->sector_count : 1, 1);
	if (!pre || !kind)
	{
		free(pre);
		free(kind);
		return 0;
	}
	{
		PreloadJob job = {cd, pre, kind, stride, 0};

		/* Plain files are read in order by one thread: the disc is the limit. */
		if (cd->is_chd)
		{
			/* in slices, so the caller's window can be kept alive between them */
			const uint32_t slice = 16384;

			for (uint32_t at = 0; at < cd->sector_count; at += slice)
			{
				uint32_t n = cd->sector_count - at < slice ? cd->sector_count - at : slice;

				Hash_Busy();
				PreloadSlice(&job, at, n);
			}
		}
		else
		{
			for (uint32_t at = 0; at < cd->sector_count; at += 4096)
			{
				uint32_t e = at + 4096 < cd->sector_count ? at + 4096 : cd->sector_count;

				Hash_Busy();
				PreloadRange(at, e, &job);
			}
		}
	}
	cd->pre_stride = stride;
	cd->pre_kind   = kind;
	cd->pre		   = pre;
	return 1;
}

void Cdrom_Unpreload(CDROM* cd)
{
	free(cd->pre);
	free(cd->pre_kind);
	cd->pre		   = NULL;
	cd->pre_kind   = NULL;
	cd->pre_stride = 0;
}

int Cdrom_ReadSector(CDROM* cd, uint32_t lba, uint8_t* buf)
{
	uint8_t	 tmp[CDROM_RAW_SIZE];
	uint32_t ssize;

	if (!cd->is_open || lba >= cd->sector_count || !ReadStored(cd, lba, tmp, &ssize))
		return 0;
	memcpy(buf, tmp + (ssize == CDROM_RAW_SIZE ? cd->data_offset : 0), CDROM_SECTOR_SIZE);
	return 1;
}

/* ---- ISO 9660 path parsing ---- */

/* Parse a single directory entry at sector+off into CDEntry.
 * Returns record length (0 = end of sector). */
static int ParseDe(const uint8_t* sector, uint32_t off, CDEntry* e)
{
	uint8_t rl = sector[off];
	if (rl == 0)
		return 0;

	uint8_t nl = sector[off + 32];
	int n	   = nl < (int)sizeof(e->name) - 1 ? nl : (int)sizeof(e->name) - 1;
	memcpy(e->name, sector + off + 33, n);
	e->name[n] = 0;
	char* semi = strchr(e->name, ';');
	if (semi)
		*semi = 0;

	e->lba	  = *(uint32_t*)(sector + off + 2);
	e->size	  = *(uint32_t*)(sector + off + 10);
	e->is_dir = (sector[off + 25] & 0x02) != 0;
	return rl;
}

/* Search a directory for a NAME component (single path element, no slashes).
 * Returns 1 and fills *out if found. */
static int DirFindName(CDROM* cd, uint32_t dir_lba, uint32_t dir_size, const char* name, CDEntry* out)
{
	uint8_t sector[CDROM_SECTOR_SIZE];
	uint32_t remaining = dir_size;
	uint32_t cur_lba   = dir_lba;

	while (remaining > 0)
	{
		if (!Cdrom_ReadSector(cd, cur_lba, sector))
			break;
		uint32_t off = 0;
		while (off < CDROM_SECTOR_SIZE)
		{
			CDEntry e;
			int rl = ParseDe(sector, off, &e);
			if (!rl)
				break;
			if (e.name[0] && strcasecmp(e.name, name) == 0)
			{
				*out = e;
				return 1;
			}
			off += (uint32_t)rl;
		}
		cur_lba++;
		remaining -= remaining > CDROM_SECTOR_SIZE ? CDROM_SECTOR_SIZE : remaining;
	}
	return 0;
}

/* Recursively Walk path components split by '/'.
 * path = "GAME/DATA/BOOT.BIN" or just "BOOT.BIN" */
int Cdrom_FindFile(CDROM* cd, const char* path, CDEntry* entry)
{
	uint8_t pvd[CDROM_SECTOR_SIZE];
	if (!Cdrom_ReadSector(cd, 16, pvd) || pvd[0] != 1)
		return 0;

	uint32_t dir_lba  = *(uint32_t*)(pvd + 156 + 2);
	uint32_t dir_size = *(uint32_t*)(pvd + 156 + 10);

	/* Split path on '/' and Walk component by component */
	char buf[512];
	strncpy(buf, path, sizeof(buf) - 1);
	buf[sizeof(buf) - 1] = 0;

	char* saveptr = NULL;
	char* tok	  = strtok_r(buf, "/\\", &saveptr);
	CDEntry cur	  = {0};

	while (tok)
	{
		if (!DirFindName(cd, dir_lba, dir_size, tok, &cur))
		{
			/* Not found in this directory — also try scanning all subdirs
			 * one level deep as a fallback for flat path searches */
			return 0;
		}
		char* next = strtok_r(NULL, "/\\", &saveptr);
		if (!next)
		{
			/* Found the target */
			*entry = cur;
			TRACE(TRACE_DISC, "[CDROM] Found: %s  LBA=%u size=%u\n", path, entry->lba, entry->size);
			return 1;
		}
		if (!cur.is_dir)
			return 0; /* Intermediate component is not a directory */
		dir_lba	 = cur.lba;
		dir_size = cur.size;
		tok		 = next;
	}
	return 0;
}

/* Recursive disc-wide search for a bare filename (no path prefix).
 * Searches all directories depth-first. */
static int FindRecursive(CDROM* cd, uint32_t dir_lba, uint32_t dir_size, const char* name, CDEntry* out, int depth)
{
	if (depth > 8)
		return 0; /* Safety limit */

	uint8_t sector[CDROM_SECTOR_SIZE];
	uint32_t remaining = dir_size;
	uint32_t cur_lba   = dir_lba;

	/* Collect subdirs to recurse into after checking files */
	CDEntry subdirs[64];
	int nsubs = 0;

	while (remaining > 0)
	{
		if (!Cdrom_ReadSector(cd, cur_lba, sector))
			break;
		uint32_t off = 0;
		while (off < CDROM_SECTOR_SIZE)
		{
			CDEntry e;
			int rl = ParseDe(sector, off, &e);
			if (!rl)
				break;
			if (!e.name[0] || strcmp(e.name, ".") == 0 || strcmp(e.name, "..") == 0)
			{
				off += (uint32_t)rl;
				continue;
			}
			if (!e.is_dir && strcasecmp(e.name, name) == 0)
			{
				*out = e;
				return 1;
			}
			if (e.is_dir && nsubs < 64)
				subdirs[nsubs++] = e;
			off += (uint32_t)rl;
		}
		cur_lba++;
		remaining -= remaining > CDROM_SECTOR_SIZE ? CDROM_SECTOR_SIZE : remaining;
	}

	/* Recurse into subdirectories */
	for (int i = 0; i < nsubs; i++)
	{
		if (FindRecursive(cd, subdirs[i].lba, subdirs[i].size, name, out, depth + 1))
			return 1;
	}
	return 0;
}

/* Find a bare filename anywhere on the disc (depth-first search) */
int Cdrom_FindFileAny(CDROM* cd, const char* name, CDEntry* entry)
{
	uint8_t pvd[CDROM_SECTOR_SIZE];
	if (!Cdrom_ReadSector(cd, 16, pvd) || pvd[0] != 1)
		return 0;

	uint32_t root_lba  = *(uint32_t*)(pvd + 156 + 2);
	uint32_t root_size = *(uint32_t*)(pvd + 156 + 10);

	if (FindRecursive(cd, root_lba, root_size, name, entry, 0))
	{
		TRACE(TRACE_DISC, "[CDROM] Found (any): %s  LBA=%u size=%u\n", name, entry->lba, entry->size);
		return 1;
	}
	return 0;
}

/* List all files in a directory (non-recursive) */
int Cdrom_ListDir(CDROM* cd, uint32_t dir_lba, uint32_t dir_size, CDEntry* entries, int maxentries)
{
	uint8_t sector[CDROM_SECTOR_SIZE];
	uint32_t remaining = dir_size;
	uint32_t cur_lba   = dir_lba;
	int count		   = 0;

	while (remaining > 0 && count < maxentries)
	{
		if (!Cdrom_ReadSector(cd, cur_lba, sector))
			break;
		uint32_t off = 0;
		while (off < CDROM_SECTOR_SIZE && count < maxentries)
		{
			CDEntry e;
			int rl = ParseDe(sector, off, &e);
			if (!rl)
				break;
			if (e.name[0] && strcmp(e.name, ".") && strcmp(e.name, ".."))
				entries[count++] = e;
			off += (uint32_t)rl;
		}
		cur_lba++;
		remaining -= remaining > CDROM_SECTOR_SIZE ? CDROM_SECTOR_SIZE : remaining;
	}
	return count;
}

int Cdrom_ReadFile(CDROM* cd, const CDEntry* entry, uint8_t* buf, uint32_t offset, uint32_t size)
{
	uint32_t lba  = entry->lba + offset / CDROM_SECTOR_SIZE;
	uint32_t skip = offset % CDROM_SECTOR_SIZE;
	uint32_t read = 0;
	uint8_t sector[CDROM_SECTOR_SIZE];

	while (read < size)
	{
		if (!Cdrom_ReadSector(cd, lba, sector))
			break;
		uint32_t chunk = CDROM_SECTOR_SIZE - skip;
		if (chunk > size - read)
			chunk = size - read;
		memcpy(buf + read, sector + skip, chunk);
		read += chunk;
		skip = 0;
		lba++;
	}
	return (int)read;
}

/* The whole 2352-byte sector (sync, header, data, EDC/ECC). A 2048-byte
 * image has no ECC to give; the caller gets 0 and must make its own. */
int Cdrom_ReadRaw(CDROM* cd, uint32_t lba, uint8_t* buf)
{
	uint32_t ssize;

	if (!cd->is_open || lba >= cd->sector_count)
		return 0;
	if (!ReadStored(cd, lba, buf, &ssize))
		return 0;
	return ssize == CDROM_RAW_SIZE;
}

int Cdrom_HashDataTrack(CDROM* cd, char sha1Hex[41], uint32_t* crc)
{
	uint8_t	 sector[CDROM_RAW_SIZE], digest[20];
	uint32_t lba, end = cd->sector_count, ssize, c = 0;
	Sha1	 ctx;
	int		 i;

	if (!cd->is_open)
		return 0;
	/* The first data track runs until the next track starts. */
	for (i = 1; i < cd->ntracks; i++)
		if (cd->track[i].start > cd->track[0].start)
		{
			end = cd->track[i].start;
			break;
		}
	Sha1_Init(&ctx);
	for (lba = cd->track[0].start; lba < end; lba++)
	{
		if (!(lba & 255))
			Hash_Busy();
		if (!ReadStored(cd, lba, sector, &ssize))
			return 0;
		Sha1_Update(&ctx, sector, ssize);
		c = Crc32_Update(c, sector, ssize);
	}
	Sha1_Final(&ctx, digest);
	Hash_ToHex(digest, 20, sha1Hex);
	if (crc)
		*crc = c;
	return 1;
}
