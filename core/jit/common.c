// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "emit_internal.h"
#include "../platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#	define WIN32_LEAN_AND_MEAN
#	include <windows.h>
#else
#	include <unistd.h>
#	if HOST_CAN_JIT
#		include <sys/mman.h>
#		ifndef MAP_ANONYMOUS
#			define MAP_ANONYMOUS MAP_ANON
#		endif
#	endif
#endif

bool jit_host_supported(void)
{
	return HOST_CAN_JIT;
}

uint64_t jit_available_ram(void)
{
#ifdef _WIN32
	MEMORYSTATUSEX m;

	m.dwLength = sizeof m;
	return GlobalMemoryStatusEx(&m) ? (uint64_t)m.ullAvailPhys : 0;
#else
	/* MemAvailable counts the page cache that can be given back, which is
	 * what a new allocation can really use; sysconf only knows free pages. */
	FILE* f = fopen("/proc/meminfo", "r");

	if (f)
	{
		char line[128];

		while (fgets(line, sizeof line, f))
		{
			unsigned long long kb;

			if (sscanf(line, "MemAvailable: %llu kB", &kb) == 1)
			{
				fclose(f);
				return (uint64_t)kb * 1024u;
			}
		}
		fclose(f);
	}
#	if defined(_SC_AVPHYS_PAGES) && defined(_SC_PAGESIZE)
	{
		long pages = sysconf(_SC_AVPHYS_PAGES), size = sysconf(_SC_PAGESIZE);

		if (pages > 0 && size > 0)
			return (uint64_t)pages * (uint64_t)size;
	}
#	endif
	return 0;
#endif
}

#if HOST_CAN_JIT

/* Largest block that may be written in one go when pages are toggled. */
#	define WRITE_WINDOW (64u * 1024u)

static size_t system_page_size(void)
{
#	ifdef _WIN32
	SYSTEM_INFO si;

	GetSystemInfo(&si);
	return si.dwPageSize;
#	else
	long p = sysconf(_SC_PAGESIZE);

	return p > 0 ? (size_t)p : 4096u;
#	endif
}

static bool protect_range(uint8_t* at, size_t len, bool executable)
{
#	ifdef _WIN32
	DWORD old;

	return VirtualProtect(at, len, executable ? PAGE_EXECUTE_READ : PAGE_READWRITE, &old) != 0;
#	else
	return mprotect(at, len, executable ? (PROT_READ | PROT_EXEC) : (PROT_READ | PROT_WRITE)) == 0;
#	endif
}

static void icache_flush(void* start, size_t len)
{
#	if defined(HOST_ARM64)
#		ifdef _WIN32
	FlushInstructionCache(GetCurrentProcess(), start, len);
#		else
	__builtin___clear_cache((char*)start, (char*)start + len);
#		endif
#	else
	(void)start;
	(void)len;
#	endif
}

static uint8_t* map_pool(size_t size, bool rwx)
{
#	ifdef _WIN32
	return (uint8_t*)VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, rwx ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE);
#	else
	void* mem = mmap(NULL, size, PROT_READ | PROT_WRITE | (rwx ? PROT_EXEC : 0), MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	return mem == MAP_FAILED ? NULL : (uint8_t*)mem;
#	endif
}

bool jit_pool_create_mode(jit_pool* pool, size_t size, bool prefer_rwx)
{
	memset(pool, 0, sizeof *pool);
	pool->page = system_page_size();
	size	   = (size + pool->page - 1) & ~(pool->page - 1);
	if (prefer_rwx)
	{
		pool->base = map_pool(size, true);
		pool->rwx  = pool->base != NULL;
	}
	if (!pool->base)
	{
		pool->base = map_pool(size, false);
		if (!pool->base)
			return false;
		pool->size = size;
		if (!protect_range(pool->base, size, true))
		{
			jit_pool_destroy(pool);
			return false;
		}
	}
	pool->size = size;
	return true;
}

bool jit_pool_create(jit_pool* pool, size_t size)
{
	return jit_pool_create_mode(pool, size, true);
}

void jit_pool_destroy(jit_pool* pool)
{
	if (pool->base)
	{
#	ifdef _WIN32
		VirtualFree(pool->base, 0, MEM_RELEASE);
#	else
		munmap(pool->base, pool->size);
#	endif
	}
	memset(pool, 0, sizeof *pool);
}

void jit_pool_reset(jit_pool* pool)
{
	pool->used = 0;
}

bool jit_pool_begin(jit_pool* pool, jit_buf* buf)
{
	size_t room;

	if (!pool->base || pool->used + 256 > pool->size)
		return false;
	room = pool->size - pool->used;
	if (!pool->rwx)
	{
		size_t lo = pool->used & ~(pool->page - 1);
		size_t hi = (pool->used + WRITE_WINDOW + pool->page - 1) & ~(pool->page - 1);

		if (hi > pool->size)
			hi = pool->size;
		if (!protect_range(pool->base + lo, hi - lo, false))
			return false;
		pool->win_lo = lo;
		pool->win_hi = hi;
		room		 = hi - pool->used;
	}
	buf->base	  = pool->base + pool->used;
	buf->cap	  = room;
	buf->pos	  = 0;
	buf->overflow = false;
	return true;
}

void jit_pool_abort(jit_pool* pool)
{
	if (!pool->rwx)
		protect_range(pool->base + pool->win_lo, pool->win_hi - pool->win_lo, true);
}

jit_fn jit_pool_commit(jit_pool* pool, jit_buf* buf)
{
	uint8_t* start = buf->base;
	size_t len	   = buf->pos;
	bool ok		   = !buf->overflow;

	if (ok)
		pool->used += (len + 15) & ~(size_t)15;
	icache_flush(start, len);
	if (!pool->rwx && !protect_range(pool->base + pool->win_lo, pool->win_hi - pool->win_lo, true))
		return NULL;
	return ok ? (jit_fn)(void*)start : NULL;
}

#else

bool jit_pool_create_mode(jit_pool* pool, size_t size, bool prefer_rwx)
{
	(void)size;
	(void)prefer_rwx;
	memset(pool, 0, sizeof *pool);
	return false;
}

bool jit_pool_create(jit_pool* pool, size_t size)
{
	return jit_pool_create_mode(pool, size, true);
}

void jit_pool_destroy(jit_pool* pool)
{
	memset(pool, 0, sizeof *pool);
}

void jit_pool_reset(jit_pool* pool)
{
	pool->used = 0;
}

bool jit_pool_begin(jit_pool* pool, jit_buf* buf)
{
	(void)pool;
	(void)buf;
	return false;
}

void jit_pool_abort(jit_pool* pool)
{
	(void)pool;
}

jit_fn jit_pool_commit(jit_pool* pool, jit_buf* buf)
{
	(void)pool;
	(void)buf;
	return NULL;
}

#endif

void jit_label_init(jit_label* label)
{
	label->pos	= -1;
	label->nfix = 0;
	label->overflow = false;
}

void jit_label_ref(jit_buf* b, jit_label* label, uint32_t at)
{
	if (label->pos >= 0)
		jit_patch_branch(b, at, (uint32_t)label->pos);
	else if (label->nfix < JIT_LABEL_FIXUPS)
		label->fix[label->nfix++] = at;
	else
		label->overflow = true;
}

void jit_label_bind(jit_buf* b, jit_label* label)
{
	label->pos = (int32_t)b->pos;
	for (int i = 0; i < label->nfix; i++)
		jit_patch_branch(b, label->fix[i], (uint32_t)label->pos);
	label->nfix = 0;
	if (label->overflow)
		b->overflow = true;
}
