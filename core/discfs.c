// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "discfs.h"
#include "media.h"
#include "platform.h"
#include "resources.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#	include <direct.h>
#	define MKDIR(p) _mkdir(p)
#else
#	define MKDIR(p) mkdir(p, 0755)
#endif

struct DiscFs
{
	CDROM* cd;
	char   label[40];
	uint32_t root_lba, root_size;
};

DiscFs* DiscFs_Open(const char* path)
{
	DiscFs* fs = (DiscFs*)calloc(1, sizeof(*fs));
	char	resolved[1024];
	uint8_t pvd[CDROM_SECTOR_SIZE];

	if (!fs)
		return NULL;
	if (Media_Resolve(CONSOLE_VFLASH, path, resolved, sizeof resolved) != MEDIA_OK)
	{
		free(fs);
		return NULL;
	}
	fs->cd = Cdrom_Create();
	if (!fs->cd || !Cdrom_Open(fs->cd, resolved) || !Cdrom_ReadSector(fs->cd, 16, pvd) || pvd[0] != 1 ||
		memcmp(pvd + 1, "CD001", 5))
	{
		DiscFs_Close(fs);
		return NULL;
	}
	memcpy(fs->label, pvd + 40, 32);
	fs->label[32] = 0;
	for (int i = 31; i >= 0 && (fs->label[i] == ' ' || !fs->label[i]); i--)
		fs->label[i] = 0;
	memcpy(&fs->root_lba, pvd + 156 + 2, 4);
	memcpy(&fs->root_size, pvd + 156 + 10, 4);
	return fs;
}

void DiscFs_Close(DiscFs* fs)
{
	if (!fs)
		return;
	if (fs->cd)
		Cdrom_Destroy(fs->cd);
	Media_Cleanup();
	free(fs);
}

const char* DiscFs_Label(const DiscFs* fs)
{
	return fs ? fs->label : "";
}

static bool DirOf(DiscFs* fs, const char* dir, uint32_t* lba, uint32_t* size)
{
	CDEntry e;

	if (!dir || !*dir)
	{
		*lba  = fs->root_lba;
		*size = fs->root_size;
		return true;
	}
	if (!Cdrom_FindFile(fs->cd, dir, &e) || !e.is_dir)
		return false;
	*lba  = e.lba;
	*size = e.size;
	return true;
}

static int Cmp(const void* a, const void* b)
{
	const CDEntry *x = a, *y = b;

	if (x->is_dir != y->is_dir)
		return y->is_dir - x->is_dir;
	return strcasecmp(x->name, y->name);
}

int DiscFs_List(DiscFs* fs, const char* dir, CDEntry* out, int max)
{
	uint32_t lba, size;
	int		 n = 0, got;
	CDEntry* all;

	if (!fs || !DirOf(fs, dir, &lba, &size))
		return 0;
	all = (CDEntry*)malloc(sizeof(CDEntry) * 4096);
	if (!all)
		return 0;
	got = Cdrom_ListDir(fs->cd, lba, size, all, 4096);
	for (int i = 0; i < got && n < max; i++)
	{
		/* "." and ".." are stored as the one-byte names 0 and 1 */
		if ((unsigned char)all[i].name[0] <= 1)
			continue;
		out[n++] = all[i];
	}
	free(all);
	qsort(out, (size_t)n, sizeof(CDEntry), Cmp);
	return n;
}

static void MakeDirs(const char* path)
{
	char tmp[1100];
	size_t n = strlen(path);

	if (n >= sizeof tmp)
		return;
	memcpy(tmp, path, n + 1);
	for (size_t i = 1; i < n; i++)
		if (tmp[i] == '/' || tmp[i] == '\\')
		{
			char c = tmp[i];
			tmp[i] = 0;
			MKDIR(tmp);
			tmp[i] = c;
		}
	MKDIR(tmp);
}

static bool WriteEntry(DiscFs* fs, const CDEntry* e, const char* dest)
{
	FILE*	 f = fopen(dest, "wb");
	uint8_t* buf;
	uint32_t off = 0;
	bool	 ok	 = true;

	if (!f)
		return false;
	buf = (uint8_t*)malloc(1 << 20);
	if (!buf)
	{
		fclose(f);
		return false;
	}
	while (off < e->size)
	{
		uint32_t n = e->size - off > (1u << 20) ? (1u << 20) : e->size - off;

		if (Cdrom_ReadFile(fs->cd, e, buf, off, n) != (int)n || fwrite(buf, 1, n, f) != n)
		{
			ok = false;
			break;
		}
		off += n;
	}
	free(buf);
	return fclose(f) == 0 && ok;
}

bool DiscFs_ExtractFile(DiscFs* fs, const char* path, const char* dest)
{
	CDEntry e;

	if (!fs || !Cdrom_FindFile(fs->cd, path, &e) || e.is_dir)
		return false;
	return WriteEntry(fs, &e, dest);
}

static int CountTree(DiscFs* fs, const char* dir, int depth)
{
	CDEntry* list = (CDEntry*)malloc(sizeof(CDEntry) * 4096);
	int		 n = DiscFs_List(fs, dir, list, 4096), total = 0;

	for (int i = 0; i < n; i++)
	{
		if (!list[i].is_dir)
			total++;
		else if (depth < 16)
		{
			char sub[1024];
			snprintf(sub, sizeof sub, "%s%s%s", dir, *dir ? "/" : "", list[i].name);
			total += CountTree(fs, sub, depth + 1);
		}
	}
	free(list);
	return total;
}

typedef struct
{
	DiscFsProgress cb;
	void*		   user;
	int			   done, total;
	bool cancelled, resources, convert;
	int fps;
} Walk;

/* Reads a whole file and exports what is inside it next to `dest`. */
static int ExportInside(DiscFs* fs, const CDEntry* e, const char* dest)
{
	uint8_t* data;
	char	 out[1300];
	int		 n;

	if (!Resources_Handles(e->name) || e->size == 0 || e->size > (256u << 20))
		return 0;
	data = (uint8_t*)malloc(e->size);
	if (!data)
		return 0;
	if (Cdrom_ReadFile(fs->cd, e, data, 0, e->size) != (int)e->size)
	{
		free(data);
		return 0;
	}
	snprintf(out, sizeof out, "%s_resources", dest);
	n = Resources_Export(e->name, data, e->size, out);
	free(data);
	return n;
}

/* Converts a file to the form modern devices open (see Resources_Convert) into
 * destDir; false when it has none or the conversion failed. */
static bool ConvertEntry(DiscFs* fs, const CDEntry* e, const char* destDir, int fps, char* written, size_t writtenSize)
{
	uint8_t* data;
	bool ok;

	if (!Resources_Convertible(e->name) || e->size == 0 || e->size > (256u << 20))
		return false;
	data = (uint8_t*)malloc(e->size);
	if (!data)
		return false;
	ok = Cdrom_ReadFile(fs->cd, e, data, 0, e->size) == (int)e->size &&
		 Resources_Convert(e->name, data, e->size, destDir, fps, written, writtenSize);
	free(data);
	return ok;
}

bool DiscFs_ReadFile(DiscFs* fs, const char* path, uint8_t** data, size_t* size, size_t maxSize)
{
	CDEntry e;

	*data = NULL;
	*size = 0;
	if (!fs || !Cdrom_FindFile(fs->cd, path, &e) || e.is_dir || e.size == 0 || e.size > maxSize)
		return false;
	*data = (uint8_t*)malloc(e.size);
	if (*data && Cdrom_ReadFile(fs->cd, &e, *data, 0, e.size) == (int)e.size)
	{
		*size = e.size;
		return true;
	}
	free(*data);
	*data = NULL;
	return false;
}

bool DiscFs_ExtractFileConverted(DiscFs* fs, const char* path, const char* destDir, int fps, char* written,
								 size_t writtenSize)
{
	CDEntry e;

	if (!fs || !Cdrom_FindFile(fs->cd, path, &e) || e.is_dir)
		return false;
	return ConvertEntry(fs, &e, destDir, fps, written, writtenSize);
}

static int ExtractRec(DiscFs* fs, const char* dir, const char* destDir, Walk* w, int depth)
{
	CDEntry* list = (CDEntry*)malloc(sizeof(CDEntry) * 4096);
	int		 n = DiscFs_List(fs, dir, list, 4096), written = 0;

	MakeDirs(destDir);
	for (int i = 0; i < n && !w->cancelled; i++)
	{
		char src[1024], dst[1200];

		snprintf(src, sizeof src, "%s%s%s", dir, *dir ? "/" : "", list[i].name);
		snprintf(dst, sizeof dst, "%s/%s", destDir, list[i].name);
		if (list[i].is_dir)
		{
			if (depth < 16)
				written += ExtractRec(fs, src, dst, w, depth + 1);
			continue;
		}
		if (w->cb && !w->cb(src, w->done, w->total, w->user))
		{
			w->cancelled = true;
			break;
		}
		if (w->convert && ConvertEntry(fs, &list[i], destDir, w->fps, NULL, 0))
			written++;
		else if (WriteEntry(fs, &list[i], dst))
			written++;
		if (w->resources)
			written += ExportInside(fs, &list[i], dst);
		w->done++;
	}
	free(list);
	return written;
}

int DiscFs_ExtractTreeEx(DiscFs* fs, const char* dir, const char* destDir, bool resources, DiscFsProgress cb,
						 void* user)
{
	Walk w = {cb, user, 0, 0, false, resources, false, 15};

	if (!fs)
		return 0;
	w.total = CountTree(fs, dir ? dir : "", 0);
	return ExtractRec(fs, dir ? dir : "", destDir, &w, 0);
}

int DiscFs_ExtractTreeConverted(DiscFs* fs, const char* dir, const char* destDir, int fps, DiscFsProgress cb,
								void* user)
{
	Walk w = {cb, user, 0, 0, false, false, true, fps};

	if (!fs)
		return 0;
	w.total = CountTree(fs, dir ? dir : "", 0);
	return ExtractRec(fs, dir ? dir : "", destDir, &w, 0);
}

int DiscFs_ExtractTree(DiscFs* fs, const char* dir, const char* destDir, DiscFsProgress cb, void* user)
{
	return DiscFs_ExtractTreeEx(fs, dir, destDir, false, cb, user);
}

bool DiscFs_ExtractFileResources(DiscFs* fs, const char* path, const char* dest, int* resources)
{
	CDEntry e;
	bool	ok;

	if (!fs || !Cdrom_FindFile(fs->cd, path, &e) || e.is_dir)
		return false;
	ok = WriteEntry(fs, &e, dest);
	if (resources)
		*resources = ExportInside(fs, &e, dest);
	return ok;
}

bool DiscFs_ExtractIso(DiscFs* fs, const char* dest)
{
	FILE*	 f;
	uint8_t	 sector[CDROM_SECTOR_SIZE];
	uint32_t end, i;

	if (!fs)
		return false;
	f = fopen(dest, "wb");
	if (!f)
		return false;
	end = fs->cd->sector_count;
	for (i = 1; i < (uint32_t)fs->cd->ntracks; i++)
		if (fs->cd->track[i].start > fs->cd->track[0].start)
		{
			end = fs->cd->track[i].start;
			break;
		}
	for (i = fs->cd->track[0].start; i < end; i++)
		if (!Cdrom_ReadSector(fs->cd, i, sector) || fwrite(sector, 1, sizeof sector, f) != sizeof sector)
		{
			fclose(f);
			return false;
		}
	return fclose(f) == 0;
}
