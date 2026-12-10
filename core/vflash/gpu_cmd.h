// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_GPU_CMD_H
#define VFLASH_GPU_CMD_H

/* The command queue and the render thread shared by the Vulkan and Direct3D back
 * ends (the OpenGL one has its own copy). The engine thread records commands
 * into a buffer; a full buffer, GpuCmd_Sync and GpuCmd_Read hand it over to the
 * render thread, which owns every API object. Include it from exactly one
 * source file per back end: everything here is static. */

#include "gpu_ge.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#	ifndef WIN32_LEAN_AND_MEAN
#		define WIN32_LEAN_AND_MEAN
#	endif
#	include <windows.h>
typedef CRITICAL_SECTION CmdMutex;
typedef CONDITION_VARIABLE CmdCond;
typedef HANDLE CmdThread;
#	define CMD_MUTEX_INIT(m) InitializeCriticalSection(m)
#	define CMD_MUTEX_LOCK(m) EnterCriticalSection(m)
#	define CMD_MUTEX_UNLOCK(m) LeaveCriticalSection(m)
#	define CMD_COND_INIT(c) InitializeConditionVariable(c)
#	define CMD_COND_WAIT(c, m) SleepConditionVariableCS(c, m, INFINITE)
#	define CMD_COND_BROADCAST(c) WakeAllConditionVariable(c)
#	define CMD_THREAD_RET DWORD WINAPI
#	define CMD_THREAD_RETURN 0
typedef DWORD(WINAPI* CmdThreadFn)(void*);
static bool CmdThreadStart(CmdThread* t, CmdThreadFn fn, void* arg)
{
	*t = CreateThread(NULL, 0, fn, arg, 0, NULL);
	return *t != NULL;
}
static void CmdThreadJoin(CmdThread t)
{
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
}
#else
#	include <pthread.h>
typedef pthread_mutex_t CmdMutex;
typedef pthread_cond_t CmdCond;
typedef pthread_t CmdThread;
#	define CMD_MUTEX_INIT(m) pthread_mutex_init(m, NULL)
#	define CMD_MUTEX_LOCK(m) pthread_mutex_lock(m)
#	define CMD_MUTEX_UNLOCK(m) pthread_mutex_unlock(m)
#	define CMD_COND_INIT(c) pthread_cond_init(c, NULL)
#	define CMD_COND_WAIT(c, m) pthread_cond_wait(c, m)
#	define CMD_COND_BROADCAST(c) pthread_cond_broadcast(c)
#	define CMD_THREAD_RET void*
#	define CMD_THREAD_RETURN NULL
typedef void* (*CmdThreadFn)(void*);
static bool CmdThreadStart(CmdThread* t, CmdThreadFn fn, void* arg)
{
	return pthread_create(t, NULL, fn, arg) == 0;
}
static void CmdThreadJoin(CmdThread t)
{
	pthread_join(t, NULL);
}
#endif

/* What a back end implements; all of it runs on the render thread. */
typedef struct GpuCmdOps
{
	bool (*init)(GpuGeApi api, int device);
	void (*shutdown)(void);
	bool (*scale)(int scale); /* (re)creates the targets; true when they exist */
	void (*clear_slot)(int slot);
	void (*clear_planes)(void);
	void (*texture)(int id, int w, int h, const uint8_t* rgba);
	void (*backdrop)(int x0, int y0, int w, int h, const uint16_t* px);
	void (*fill)(const GpuFill* f);
	void (*depth_fill)(int x0, int y0, int x1, int y1, float depth);
	void (*sprite)(const GpuSprite* s);
	void (*tris)(const GpuTriState* st, const float* tris, int count);
	void (*read)(int slot, uint16_t* dst, int row0, int row1, int col0, int col1);
	void (*flush)(void); /* after each batch of commands; may be NULL */
} GpuCmdOps;

enum
{
	CMD_SCALE = 1,
	CMD_CLEARSLOT,
	CMD_CLEARPLANES,
	CMD_TEXTURE,
	CMD_BACKDROP,
	CMD_FILL,
	CMD_DEPTHFILL,
	CMD_SPRITE,
	CMD_TRIS,
	CMD_READ
};

typedef struct
{
	uint8_t* p;
	size_t len, cap;
} CmdBuf;

#define CMD_QN 4
#define CMD_FLUSH_BYTES (1u << 20)

static struct
{
	const GpuCmdOps* ops;
	CmdMutex m;
	CmdCond work, done;
	CmdBuf q[CMD_QN];
	int head, count;
	CmdBuf freeBuf[CMD_QN + 2];
	int nfree;
	uint64_t submitted, finished;
	bool quit, inited, initOk, open;
	bool ready;
	int scale;
	CmdThread th;
	GpuGeApi api;
	int device;
	CmdBuf cur;
} CQ;

static void CmdExec(const uint8_t* p, size_t len)
{
	const GpuCmdOps* ops = CQ.ops;
	size_t at			 = 0;

	while (at + 8 <= len)
	{
		uint32_t cmd, size;
		const uint8_t* d;

		memcpy(&cmd, p + at, 4);
		memcpy(&size, p + at + 4, 4);
		d = p + at + 8;
		at += 8 + size;
		switch (cmd)
		{
			case CMD_SCALE:
			{
				int s;

				memcpy(&s, d, sizeof(s));
				CQ.ready = ops->scale(s);
				CQ.scale = CQ.ready ? s : 0;
				break;
			}
			case CMD_CLEARSLOT:
			{
				int s;

				memcpy(&s, d, sizeof(s));
				if (CQ.ready && s >= 0 && s < GPUGE_SLOTS)
					ops->clear_slot(s);
				break;
			}
			case CMD_CLEARPLANES:
				if (CQ.ready)
					ops->clear_planes();
				break;
			case CMD_TEXTURE:
			{
				int hdr[3];

				memcpy(hdr, d, sizeof(hdr));
				ops->texture(hdr[0], hdr[1], hdr[2], d + sizeof(hdr));
				break;
			}
			case CMD_BACKDROP:
			{
				int hdr[4];

				memcpy(hdr, d, sizeof(hdr));
				ops->backdrop(hdr[0], hdr[1], hdr[2], hdr[3], (const uint16_t*)(d + sizeof(hdr)));
				break;
			}
			case CMD_FILL:
			{
				GpuFill f;

				memcpy(&f, d, sizeof(f));
				if (CQ.ready)
					ops->fill(&f);
				break;
			}
			case CMD_DEPTHFILL:
			{
				struct
				{
					int x0, y0, x1, y1;
					float z;
				} a;

				memcpy(&a, d, sizeof(a));
				if (CQ.ready)
					ops->depth_fill(a.x0, a.y0, a.x1, a.y1, a.z);
				break;
			}
			case CMD_SPRITE:
			{
				GpuSprite s;

				memcpy(&s, d, sizeof(s));
				if (CQ.ready)
					ops->sprite(&s);
				break;
			}
			case CMD_TRIS:
			{
				GpuTriState st;
				int n;

				memcpy(&st, d, sizeof(st));
				memcpy(&n, d + sizeof(st), sizeof(n));
				if (CQ.ready)
					ops->tris(&st, (const float*)(d + sizeof(st) + 8), n);
				break;
			}
			case CMD_READ:
			{
				struct
				{
					int slot, r0, r1, c0, c1;
					uint16_t* dst;
				} a;

				memcpy(&a, d, sizeof(a));
				if (CQ.ready)
					ops->read(a.slot, a.dst, a.r0, a.r1, a.c0, a.c1);
				break;
			}
			default:
				break;
		}
	}
	if (ops->flush)
		ops->flush();
}

static CMD_THREAD_RET CmdThreadMain(void* arg)
{
	bool ok;

	(void)arg;
	ok = CQ.ops->init(CQ.api, CQ.device);
	CMD_MUTEX_LOCK(&CQ.m);
	CQ.initOk = ok;
	CQ.inited = true;
	CMD_COND_BROADCAST(&CQ.done);
	CMD_MUTEX_UNLOCK(&CQ.m);
	if (!ok)
	{
		CQ.ops->shutdown();
		return CMD_THREAD_RETURN;
	}
	for (;;)
	{
		CmdBuf b;

		CMD_MUTEX_LOCK(&CQ.m);
		while (!CQ.count && !CQ.quit)
			CMD_COND_WAIT(&CQ.work, &CQ.m);
		if (!CQ.count && CQ.quit)
		{
			CMD_MUTEX_UNLOCK(&CQ.m);
			break;
		}
		b		= CQ.q[CQ.head];
		CQ.head = (CQ.head + 1) % CMD_QN;
		CQ.count--;
		CMD_MUTEX_UNLOCK(&CQ.m);
		CmdExec(b.p, b.len);
		b.len = 0;
		CMD_MUTEX_LOCK(&CQ.m);
		if (CQ.nfree < CMD_QN + 2)
			CQ.freeBuf[CQ.nfree++] = b;
		else
			free(b.p);
		CQ.finished++;
		CMD_COND_BROADCAST(&CQ.done);
		CMD_MUTEX_UNLOCK(&CQ.m);
	}
	CQ.ops->shutdown();
	return CMD_THREAD_RETURN;
}

static void CmdSubmit(void)
{
	if (!CQ.cur.len)
		return;
	CMD_MUTEX_LOCK(&CQ.m);
	while (CQ.count == CMD_QN)
		CMD_COND_WAIT(&CQ.done, &CQ.m);
	CQ.q[(CQ.head + CQ.count) % CMD_QN] = CQ.cur;
	CQ.count++;
	CQ.submitted++;
	CMD_COND_BROADCAST(&CQ.work);
	if (CQ.nfree)
		CQ.cur = CQ.freeBuf[--CQ.nfree];
	else
		memset(&CQ.cur, 0, sizeof(CQ.cur));
	CMD_MUTEX_UNLOCK(&CQ.m);
}

static void* CmdEmit(uint32_t cmd, size_t size)
{
	size_t total = 8 + ((size + 7) & ~(size_t)7);
	uint32_t sz	 = (uint32_t)((size + 7) & ~(size_t)7);
	uint8_t* d;

	if (CQ.cur.len + total > CQ.cur.cap)
	{
		size_t cap = CQ.cur.cap ? CQ.cur.cap : (size_t)CMD_FLUSH_BYTES * 2;
		uint8_t* np;

		while (cap < CQ.cur.len + total)
			cap *= 2;
		np = (uint8_t*)realloc(CQ.cur.p, cap);
		if (!np)
			return NULL;
		CQ.cur.p   = np;
		CQ.cur.cap = cap;
	}
	d = CQ.cur.p + CQ.cur.len;
	memcpy(d, &cmd, 4);
	memcpy(d + 4, &sz, 4);
	if (sz)
		memset(d + 8 + sz - 8, 0, 8);
	CQ.cur.len += total;
	return d + 8;
}

static void CmdMaybeSubmit(void)
{
	if (CQ.cur.len >= CMD_FLUSH_BYTES)
		CmdSubmit();
}

/* ---- the GpuGe_ calls, as the back end's vtable entries ---------------------------- */

static bool GpuCmd_Start(const GpuCmdOps* ops, GpuGeApi api, int device)
{
	memset(&CQ, 0, sizeof(CQ));
	CMD_MUTEX_INIT(&CQ.m);
	CMD_COND_INIT(&CQ.work);
	CMD_COND_INIT(&CQ.done);
	CQ.ops	  = ops;
	CQ.api	  = api;
	CQ.device = device;
	if (!CmdThreadStart(&CQ.th, CmdThreadMain, NULL))
		return false;
	CMD_MUTEX_LOCK(&CQ.m);
	while (!CQ.inited)
		CMD_COND_WAIT(&CQ.done, &CQ.m);
	CMD_MUTEX_UNLOCK(&CQ.m);
	if (!CQ.initOk)
	{
		CmdThreadJoin(CQ.th);
		memset(&CQ, 0, sizeof(CQ));
		return false;
	}
	CQ.open = true;
	return true;
}

static void GpuCmd_Close(void)
{
	if (!CQ.open)
		return;
	CmdSubmit();
	CMD_MUTEX_LOCK(&CQ.m);
	CQ.quit = true;
	CMD_COND_BROADCAST(&CQ.work);
	CMD_MUTEX_UNLOCK(&CQ.m);
	CmdThreadJoin(CQ.th);
	for (int i = 0; i < CQ.nfree; i++)
		free(CQ.freeBuf[i].p);
	free(CQ.cur.p);
	memset(&CQ, 0, sizeof(CQ));
}

static bool GpuCmd_IsOpen(void)
{
	return CQ.open;
}

static void GpuCmd_Flush(void)
{
	if (CQ.open)
		CmdSubmit();
}

static void GpuCmd_Sync(void)
{
	if (!CQ.open)
		return;
	CmdSubmit();
	CMD_MUTEX_LOCK(&CQ.m);
	while (CQ.finished < CQ.submitted)
		CMD_COND_WAIT(&CQ.done, &CQ.m);
	CMD_MUTEX_UNLOCK(&CQ.m);
}

static bool GpuCmd_SetScale(int scale)
{
	int* d;

	if (!CQ.open)
		return false;
	d = (int*)CmdEmit(CMD_SCALE, sizeof(int));
	if (!d)
		return false;
	*d = scale;
	GpuCmd_Sync();
	return CQ.ready && CQ.scale == scale;
}

static void GpuCmd_ClearSlot(int slot)
{
	int* d;

	if (!CQ.open || !(d = (int*)CmdEmit(CMD_CLEARSLOT, sizeof(int))))
		return;
	*d = slot;
	CmdMaybeSubmit();
}

static void GpuCmd_ClearPlanes(void)
{
	if (!CQ.open)
		return;
	CmdEmit(CMD_CLEARPLANES, 0);
}

static void GpuCmd_Texture(int id, int w, int h, const uint8_t* rgba)
{
	uint8_t* d;
	int hdr[3] = {id, w, h};

	if (!CQ.open || !(d = (uint8_t*)CmdEmit(CMD_TEXTURE, sizeof(hdr) + (size_t)w * (size_t)h * 4)))
		return;
	memcpy(d, hdr, sizeof(hdr));
	memcpy(d + sizeof(hdr), rgba, (size_t)w * (size_t)h * 4);
	CmdMaybeSubmit();
}

static void GpuCmd_Backdrop(int x0, int y0, int w, int h, const uint16_t* px)
{
	uint8_t* d;
	int hdr[4] = {x0, y0, w, h};

	if (!CQ.open || w <= 0 || h <= 0 || !(d = (uint8_t*)CmdEmit(CMD_BACKDROP, sizeof(hdr) + (size_t)w * (size_t)h * 2)))
		return;
	memcpy(d, hdr, sizeof(hdr));
	memcpy(d + sizeof(hdr), px, (size_t)w * (size_t)h * 2);
	CmdMaybeSubmit();
}

static void GpuCmd_Fill(const GpuFill* f)
{
	void* d;

	if (!CQ.open || !(d = CmdEmit(CMD_FILL, sizeof(*f))))
		return;
	memcpy(d, f, sizeof(*f));
	CmdMaybeSubmit();
}

static void GpuCmd_DepthFill(int x0, int y0, int x1, int y1, float depth)
{
	struct
	{
		int x0, y0, x1, y1;
		float z;
	} a = {x0, y0, x1, y1, depth};
	void* d;

	if (!CQ.open || !(d = CmdEmit(CMD_DEPTHFILL, sizeof(a))))
		return;
	memcpy(d, &a, sizeof(a));
	CmdMaybeSubmit();
}

static void GpuCmd_Sprite(const GpuSprite* s)
{
	void* d;

	if (!CQ.open || !(d = CmdEmit(CMD_SPRITE, sizeof(*s))))
		return;
	memcpy(d, s, sizeof(*s));
	CmdMaybeSubmit();
}

static void GpuCmd_Tris(const GpuTriState* st, const float* tris, int count)
{
	uint8_t* d;
	size_t bytes = (size_t)count * GPUGE_TRI_FLOATS * sizeof(float);
	int hdr[2]	 = {count, 0};

	if (!CQ.open || count <= 0 || !(d = (uint8_t*)CmdEmit(CMD_TRIS, sizeof(*st) + 8 + bytes)))
		return;
	memcpy(d, st, sizeof(*st));
	memcpy(d + sizeof(*st), hdr, sizeof(hdr));
	memcpy(d + sizeof(*st) + 8, tris, bytes);
	CmdMaybeSubmit();
}

static void GpuCmd_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1)
{
	struct
	{
		int slot, r0, r1, c0, c1;
		uint16_t* dst;
	} a = {slot, row0, row1, col0, col1, dst};
	void* d;

	if (!CQ.open || !(d = CmdEmit(CMD_READ, sizeof(a))))
		return;
	memcpy(d, &a, sizeof(a));
	GpuCmd_Sync();
}

/* Matches a name from a "one adapter per line" list to its index, -1 when it is not there. */
static int GpuCmd_FindAdapter(const char* list, int count, const char* adapter)
{
	const char* at = list;

	if (!adapter || !adapter[0])
		return -1;
	for (int i = 0; i < count && at && *at; i++)
	{
		const char* nl = strchr(at, '\n');
		size_t len	   = nl ? (size_t)(nl - at) : strlen(at);

		if (len == strlen(adapter) && !strncmp(at, adapter, len))
			return i;
		at = nl ? nl + 1 : NULL;
	}
	return -1;
}

#endif
