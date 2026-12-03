// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "threads.h"
#include "platform.h"
#include <stdlib.h>

#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#	define NO_THREADS 1
#endif

#ifdef NO_THREADS

void Threads_Init(uint32_t count)
{
	(void)count;
}

void Threads_Shutdown(void)
{
}

uint32_t Threads_Count(void)
{
	return 1;
}

uint32_t Threads_HostCount(void)
{
	return 1;
}

void Threads_ParallelFor(uint32_t count, uint32_t minChunk, ThreadsRangeFn fn, void* user)
{
	(void)minChunk;
	fn(0, count, user);
}

#else

#	ifdef _WIN32
#		define WIN32_LEAN_AND_MEAN
#		include <windows.h>
typedef HANDLE ThreadHandle;
typedef CRITICAL_SECTION Mutex;
typedef CONDITION_VARIABLE Cond;
#		define MUTEX_INIT(m) InitializeCriticalSection(m)
#		define MUTEX_DESTROY(m) DeleteCriticalSection(m)
#		define MUTEX_LOCK(m) EnterCriticalSection(m)
#		define MUTEX_UNLOCK(m) LeaveCriticalSection(m)
#		define COND_INIT(c) InitializeConditionVariable(c)
#		define COND_DESTROY(c) ((void)0)
#		define COND_WAIT(c, m) SleepConditionVariableCS(c, m, INFINITE)
#		define COND_WAKE_ALL(c) WakeAllConditionVariable(c)
#	else
#		include <pthread.h>
#		include <unistd.h>
typedef pthread_t ThreadHandle;
typedef pthread_mutex_t Mutex;
typedef pthread_cond_t Cond;
#		define MUTEX_INIT(m) pthread_mutex_init(m, NULL)
#		define MUTEX_DESTROY(m) pthread_mutex_destroy(m)
#		define MUTEX_LOCK(m) pthread_mutex_lock(m)
#		define MUTEX_UNLOCK(m) pthread_mutex_unlock(m)
#		define COND_INIT(c) pthread_cond_init(c, NULL)
#		define COND_DESTROY(c) pthread_cond_destroy(c)
#		define COND_WAIT(c, m) pthread_cond_wait(c, m)
#		define COND_WAKE_ALL(c) pthread_cond_broadcast(c)
#	endif

#	define MAX_WORKERS 63
#	define SPIN_ITERATIONS 6000
#	define CHUNKS_PER_THREAD 4

static inline void CpuRelax(void)
{
#	if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#		if defined(_MSC_VER) && !defined(__clang__)
	_mm_pause();
#		else
	__builtin_ia32_pause();
#		endif
#	elif defined(__aarch64__) || defined(_M_ARM64)
#		if defined(_MSC_VER) && !defined(__clang__)
	__yield();
#		else
	__asm__ volatile("yield");
#		endif
#	endif
}

typedef struct
{
	Mutex lock;
	Cond wake, done;
	ThreadHandle threads[MAX_WORKERS];
	uint32_t workers;
	volatile uint32_t generation;
	volatile uint32_t quit;
	ThreadsRangeFn fn;
	void* user;
	uint32_t count, chunk, next, pending;
} Pool;

static Pool s_pool;
static int s_started;

static uint32_t HostCount(void)
{
#	ifdef _WIN32
	SYSTEM_INFO info;

	GetSystemInfo(&info);
	return info.dwNumberOfProcessors ? info.dwNumberOfProcessors : 1;
#	else
	long n = sysconf(_SC_NPROCESSORS_ONLN);

	return n > 0 ? (uint32_t)n : 1;
#	endif
}

uint32_t Threads_HostCount(void)
{
	return HostCount();
}

static void Drain(Pool* p)
{
	for (;;)
	{
		uint32_t begin, end;

		MUTEX_LOCK(&p->lock);
		begin = p->next;
		if (begin >= p->count)
		{
			MUTEX_UNLOCK(&p->lock);
			return;
		}
		end = begin + p->chunk;
		if (end > p->count)
			end = p->count;
		p->next = end;
		MUTEX_UNLOCK(&p->lock);
		p->fn(begin, end, p->user);
		MUTEX_LOCK(&p->lock);
		if (--p->pending == 0)
			COND_WAKE_ALL(&p->done);
		MUTEX_UNLOCK(&p->lock);
	}
}

#	ifdef _WIN32
static DWORD WINAPI Worker(LPVOID arg)
#	else
static void* Worker(void* arg)
#	endif
{
	Pool* p			= (Pool*)arg;
	uint32_t seen	= 0;

	for (;;)
	{
		for (uint32_t i = 0; i < SPIN_ITERATIONS && AtomicLoad(&p->generation) == seen && !AtomicLoad(&p->quit); i++)
			CpuRelax();
		MUTEX_LOCK(&p->lock);
		while (!p->quit && p->generation == seen)
			COND_WAIT(&p->wake, &p->lock);
		if (p->quit)
			break;
		seen = p->generation;
		MUTEX_UNLOCK(&p->lock);
		Drain(p);
	}
	MUTEX_UNLOCK(&p->lock);
	return 0;
}

void Threads_Shutdown(void)
{
	Pool* p = &s_pool;

	if (!s_started)
		return;
	MUTEX_LOCK(&p->lock);
	p->quit = 1;
	COND_WAKE_ALL(&p->wake);
	MUTEX_UNLOCK(&p->lock);
	for (uint32_t i = 0; i < p->workers; i++)
	{
#	ifdef _WIN32
		WaitForSingleObject(p->threads[i], INFINITE);
		CloseHandle(p->threads[i]);
#	else
		pthread_join(p->threads[i], NULL);
#	endif
	}
	COND_DESTROY(&p->wake);
	COND_DESTROY(&p->done);
	MUTEX_DESTROY(&p->lock);
	s_started = 0;
	p->workers = 0;
}

void Threads_Init(uint32_t count)
{
	Pool* p = &s_pool;

	Threads_Shutdown();
	if (count == 0)
		count = HostCount();
	if (count > MAX_WORKERS + 1)
		count = MAX_WORKERS + 1;
	p->quit		  = 0;
	p->generation = 0;
	p->workers	  = 0;
	MUTEX_INIT(&p->lock);
	COND_INIT(&p->wake);
	COND_INIT(&p->done);
	s_started = 1;
	for (uint32_t i = 1; i < count; i++)
	{
#	ifdef _WIN32
		p->threads[p->workers] = CreateThread(NULL, 0, Worker, p, 0, NULL);
		if (!p->threads[p->workers])
			break;
#	else
		if (pthread_create(&p->threads[p->workers], NULL, Worker, p) != 0)
			break;
#	endif
		p->workers++;
	}
}

uint32_t Threads_Count(void)
{
	return s_started ? s_pool.workers + 1 : 1;
}

void Threads_ParallelFor(uint32_t count, uint32_t minChunk, ThreadsRangeFn fn, void* user)
{
	Pool* p = &s_pool;
	uint32_t parts;

	if (!s_started || p->workers == 0 || count == 0 || count <= minChunk)
	{
		fn(0, count, user);
		return;
	}
	parts = p->workers + 1;
	if (minChunk < 1)
		minChunk = 1;
	if (parts > count / minChunk)
		parts = count / minChunk;
	if (parts < 2)
	{
		fn(0, count, user);
		return;
	}
	MUTEX_LOCK(&p->lock);
	p->fn		= fn;
	p->user		= user;
	p->count	= count;
	p->chunk	= (count + parts * CHUNKS_PER_THREAD - 1) / (parts * CHUNKS_PER_THREAD);
	if (p->chunk < minChunk)
		p->chunk = minChunk;
	p->next		= 0;
	p->pending	= (count + p->chunk - 1) / p->chunk;
	p->generation++;
	COND_WAKE_ALL(&p->wake);
	MUTEX_UNLOCK(&p->lock);
	Drain(p);
	MUTEX_LOCK(&p->lock);
	while (p->pending)
		COND_WAIT(&p->done, &p->lock);
	MUTEX_UNLOCK(&p->lock);
}

#endif
