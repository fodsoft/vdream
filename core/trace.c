// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "trace.h"
#include "platform.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

volatile uint32_t g_traceMask;

static TraceSink s_sink;
static void* s_user;

static const char* const s_names[TRACE_COUNT] = {"cpu", "mmu", "hw", "gfx", "disc", "dsp", "audio"};

const char* Trace_ChannelName(TraceChannel channel)
{
	return ((unsigned)channel < TRACE_COUNT ? s_names[channel] : "?");
}

int Trace_ChannelFromName(const char* name)
{
	if (!name)
		return (-1);
	for (int i = 0; i < TRACE_COUNT; i++)
	{
		if (!strcasecmp(name, s_names[i]))
			return (i);
	}
	return (-1);
}

void Trace_SetMask(uint32_t mask)
{
	g_traceMask = mask & ((1u << TRACE_COUNT) - 1);
}

int Trace_IsEnabled(TraceChannel channel)
{
	return ((unsigned)channel < TRACE_COUNT && TRACE_ENABLED(channel));
}

void Trace_SetChannel(TraceChannel channel, int enabled)
{
	if ((unsigned)channel >= TRACE_COUNT)
		return;
	if (enabled)
		g_traceMask |= 1u << channel;
	else
		g_traceMask &= ~(1u << channel);
}

void Trace_SetSink(TraceSink sink, void* user)
{
	s_sink = sink;
	s_user = user;
}

void Trace_Write(TraceChannel channel, const char* format, ...)
{
	char text[1024];
	va_list args;

	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	if (s_sink)
		s_sink(channel, text, s_user);
	else
		fputs(text, stderr);
}
