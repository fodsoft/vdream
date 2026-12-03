// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef LOG_H
#define LOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	typedef enum LogLevel
	{
		LOG_DEBUG = 0,
		LOG_INFO,
		LOG_WARN,
		LOG_ERROR
	} LogLevel;

	typedef struct LogEntry
	{
		LogLevel level;
		uint64_t timeMs;
		char tag[32];
		char text[512];
	} LogEntry;

	/* Frontends register a sink to get lines as they happen. The default sink
	 * writes to stderr, so standalone runs print everything to the terminal. */
	typedef void (*LogSink)(const LogEntry* entry, void* user);

	void Log_Init(void);
	void Log_Shutdown(void);
	void Log_AddSink(LogSink sink, void* user);
	void Log_RemoveSink(LogSink sink, void* user);
	void Log_Write(LogLevel level, const char* tag, const char* format, ...);

#define Log_Debug(tag, ...) Log_Write(LOG_DEBUG, tag, __VA_ARGS__)
#define Log_Info(tag, ...) Log_Write(LOG_INFO, tag, __VA_ARGS__)
#define Log_Warn(tag, ...) Log_Write(LOG_WARN, tag, __VA_ARGS__)
#define Log_Error(tag, ...) Log_Write(LOG_ERROR, tag, __VA_ARGS__)

	/* Oldest first; lets a log panel opened late catch up. */
	uint32_t Log_GetRecent(LogEntry* out, uint32_t max);

#ifdef __cplusplus
}
#endif

#endif
