// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "debugger.h"
#include "platform.h"
#include "trace.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#	define WIN32_LEAN_AND_MEAN
#	include <process.h>
#	include <windows.h>
#else
#	include <pthread.h>
#endif

#define QUEUE_LINES 16
#define LINE_LEN 256

static char s_queue[QUEUE_LINES][LINE_LEN];
static volatile uint32_t s_head; /* written by the reader thread */
static volatile uint32_t s_tail; /* written by Debugger_Poll */
static volatile uint32_t s_quit;
static volatile uint32_t s_running;

static void ToStdout(const char* text, void* user)
{
	(void)user;
	fputs(text, stdout);
}

/* Machine diagnostics reach the terminal only while a channel is switched on. */
static void TraceToStderr(TraceChannel channel, const char* text, void* user)
{
	(void)channel;
	(void)user;
	fputs(text, stderr);
}

static void ReadLoop(void)
{
	char line[LINE_LEN];

	while (AtomicLoad(&s_running) && fgets(line, sizeof(line), stdin))
	{
		uint32_t head = AtomicLoad(&s_head);

		if (head - AtomicLoad(&s_tail) >= QUEUE_LINES)
			continue; /* a flood of input is dropped, not buffered forever */
		memcpy(s_queue[head % QUEUE_LINES], line, LINE_LEN);
		AtomicStore(&s_head, head + 1);
	}
	/* End of input closes the debugger session, not the emulator. */
}

#ifdef _WIN32
static unsigned __stdcall ThreadMain(void* arg)
{
	(void)arg;
	ReadLoop();
	return (0);
}
#else
static void* ThreadMain(void* arg)
{
	(void)arg;
	ReadLoop();
	return (NULL);
}
#endif

bool Debugger_TerminalStart(void)
{
#ifdef _WIN32
	uintptr_t thread;
#else
	pthread_t thread;
#endif

	s_head = s_tail = s_quit = 0;
	AtomicStore(&s_running, 1);
	Trace_SetSink(TraceToStderr, NULL);
#ifdef _WIN32
	thread = _beginthreadex(NULL, 0, ThreadMain, NULL, 0, NULL);
	if (!thread)
		return (false);
	CloseHandle((HANDLE)thread);
#else
	if (pthread_create(&thread, NULL, ThreadMain, NULL) != 0)
		return (false);
	pthread_detach(thread);
#endif
	fputs("V.Dream debugger. Type 'help' for commands.\n(vdbg) ", stdout);
	fflush(stdout);
	return (true);
}

void Debugger_TerminalStop(void)
{
	AtomicStore(&s_running, 0);
}

bool Debugger_Poll(void)
{
	while (AtomicLoad(&s_tail) != AtomicLoad(&s_head))
	{
		uint32_t tail = AtomicLoad(&s_tail);

		if (!Debugger_Execute(s_queue[tail % QUEUE_LINES], ToStdout, NULL))
			s_quit = 1;
		AtomicStore(&s_tail, tail + 1);
		fputs("(vdbg) ", stdout);
		fflush(stdout);
	}
	return (!s_quit);
}
