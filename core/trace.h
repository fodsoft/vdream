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

#define TRACE(channel, ...)                                                                                            \
	do                                                                                                                 \
	{                                                                                                                  \
		if (__builtin_expect(TRACE_ENABLED(channel), 0))                                                               \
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
