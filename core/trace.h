// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef TRACE_H
#define TRACE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Internal diagnostics of the emulated machines. Nothing is printed unless a
	 * channel is switched on, which only the debugger (terminal or GUI) does. */
	typedef enum TraceChannel
	{
		TRACE_CPU = 0,
		TRACE_MMU,
		TRACE_HW,
		TRACE_GFX,
		TRACE_DISC,
		TRACE_DSP,
		TRACE_AUDIO,
		TRACE_COUNT
	} TraceChannel;

	typedef void (*TraceSink)(TraceChannel channel, const char* text, void* user);

	extern volatile uint32_t g_traceMask;

#define TRACE_ENABLED(channel) ((g_traceMask & (1u << (channel))) != 0)

#if defined(__GNUC__)
#	define TRACE_UNLIKELY(x) __builtin_expect((x), 0)
#else
#	define TRACE_UNLIKELY(x) (x)
#endif

#define TRACE(channel, ...)                                                                                            \
	do                                                                                                                 \
	{                                                                                                                  \
		if (TRACE_UNLIKELY(TRACE_ENABLED(channel)))                                                               \
			Trace_Write((channel), __VA_ARGS__);                                                                       \
	} while (0)

	void Trace_Write(TraceChannel channel, const char* format, ...);
	void Trace_SetMask(uint32_t mask);
	int Trace_IsEnabled(TraceChannel channel);
	void Trace_SetChannel(TraceChannel channel, int enabled);
	void Trace_SetSink(TraceSink sink, void* user);
	const char* Trace_ChannelName(TraceChannel channel);
	int Trace_ChannelFromName(const char* name);

#ifdef __cplusplus
}
#endif

#endif
