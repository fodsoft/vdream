// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "log.h"
#include "platform.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#	define WIN32_LEAN_AND_MEAN
#	include <windows.h>
#endif

#define RING_SIZE 2048
#define MAX_SINKS 8

typedef struct
{
	LogSink sink;
	void* user;
	bool used;
} SinkSlot;

static LogEntry s_ring[RING_SIZE];
static uint32_t s_head;
static uint32_t s_count;
static SpinLock s_lock;
static SinkSlot s_sinks[MAX_SINKS];
static bool s_ready;

/* Wall-clock milliseconds. timespec_get is missing from older MinGW and from
 * Android before API 29, so each platform uses its own native clock. */
static uint64_t NowMs(void)
{
#ifdef _WIN32
	FILETIME ft;
	ULARGE_INTEGER ticks;

	GetSystemTimeAsFileTime(&ft);
	ticks.LowPart  = ft.dwLowDateTime;
	ticks.HighPart = ft.dwHighDateTime;
	/* 100 ns units since 1601 -> ms since 1970. */
	return ((ticks.QuadPart - 116444736000000000ull) / 10000ull);
#else
	struct timespec ts;

	clock_gettime(CLOCK_REALTIME, &ts);
	return ((uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000));
#endif
}

static void StderrSink(const LogEntry* entry, void* user)
{
	static const char* names[] = {"DEBUG", "INFO", "WARN", "ERROR"};

	(void)user;
	fprintf(stderr, "[%s][%s] %s\n", names[entry->level], entry->tag, entry->text);
}

void Log_Init(void)
{
	if (s_ready)
		return;
	memset(s_sinks, 0, sizeof(s_sinks));
	s_head	= 0;
	s_count = 0;
	s_ready = true;
	Log_AddSink(StderrSink, NULL);
}

void Log_Shutdown(void)
{
	memset(s_sinks, 0, sizeof(s_sinks));
	s_ready = false;
}

void Log_AddSink(LogSink sink, void* user)
{
	for (int i = 0; i < MAX_SINKS; i++)
	{
		if (!s_sinks[i].used)
		{
			s_sinks[i].sink = sink;
			s_sinks[i].user = user;
			s_sinks[i].used = true;
			return;
		}
	}
}

void Log_RemoveSink(LogSink sink, void* user)
{
	for (int i = 0; i < MAX_SINKS; i++)
	{
		if (s_sinks[i].used && s_sinks[i].sink == sink && s_sinks[i].user == user)
			s_sinks[i].used = false;
	}
}

void Log_Write(LogLevel level, const char* tag, const char* format, ...)
{
	LogEntry entry;
	va_list args;

	entry.level	 = level;
	entry.timeMs = NowMs();
	snprintf(entry.tag, sizeof(entry.tag), "%s", tag ? tag : "Core");
	va_start(args, format);
	vsnprintf(entry.text, sizeof(entry.text), format, args);
	va_end(args);

	SpinLock_Lock(&s_lock);
	s_ring[s_head] = entry;
	s_head		   = (s_head + 1) % RING_SIZE;
	if (s_count < RING_SIZE)
		s_count++;
	SpinLock_Unlock(&s_lock);

	for (int i = 0; i < MAX_SINKS; i++)
	{
		if (s_sinks[i].used)
			s_sinks[i].sink(&entry, s_sinks[i].user);
	}
}

uint32_t Log_GetRecent(LogEntry* out, uint32_t max)
{
	SpinLock_Lock(&s_lock);
	uint32_t count = s_count < max ? s_count : max;
	uint32_t start = (s_head + RING_SIZE - count) % RING_SIZE;
	for (uint32_t i = 0; i < count; i++)
		out[i] = s_ring[(start + i) % RING_SIZE];
	SpinLock_Unlock(&s_lock);
	return (count);
}
