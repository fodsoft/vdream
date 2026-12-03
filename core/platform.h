// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>
#include <string.h>

/* Host CPU family. Only used to decide where the JITs can run. */
#if defined(__x86_64__) || defined(_M_X64)
#	define HOST_X64 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#	define HOST_ARM64 1
#elif defined(__i386__) || defined(_M_IX86)
#	define HOST_X86 1
#elif defined(__arm__) || defined(_M_ARM)
#	define HOST_ARM32 1
#endif

#if defined(HOST_X64) || defined(HOST_X86) || defined(HOST_ARM64)
#	define HOST_CAN_JIT 1
#else
#	define HOST_CAN_JIT 0
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#	define THREAD_LOCAL __declspec(thread)
#else
#	define THREAD_LOCAL _Thread_local
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#	include <intrin.h>
#	define strcasecmp _stricmp
#	define strncasecmp _strnicmp
#	define strtok_r strtok_s
#	define LIKELY(x) (x)
#	define UNLIKELY(x) (x)

static inline int PopCount(uint32_t v)
{
	return ((int)__popcnt(v));
}

static inline int CountTrailingZeros(uint32_t v)
{
	unsigned long idx;
	if (!_BitScanForward(&idx, v))
		return (32);
	return ((int)idx);
}

static inline int CountLeadingZeros(uint32_t v)
{
	unsigned long idx;
	if (!_BitScanReverse(&idx, v))
		return (32);
	return (31 - (int)idx);
}

typedef volatile long SpinLock;

static inline void SpinLock_Lock(SpinLock* lock)
{
	while (_InterlockedExchange(lock, 1))
		;
}

static inline void SpinLock_Unlock(SpinLock* lock)
{
	_InterlockedExchange(lock, 0);
}

static inline uint32_t AtomicLoad(const volatile uint32_t* p)
{
	return ((uint32_t)_InterlockedOr((volatile long*)(uintptr_t)p, 0));
}

static inline void AtomicStore(volatile uint32_t* p, uint32_t v)
{
	_InterlockedExchange((volatile long*)p, (long)v);
}
#else
#	include <strings.h>
#	define LIKELY(x) __builtin_expect(!!(x), 1)
#	define UNLIKELY(x) __builtin_expect(!!(x), 0)

static inline int PopCount(uint32_t v)
{
	return (__builtin_popcount(v));
}

static inline int CountTrailingZeros(uint32_t v)
{
	return (v ? __builtin_ctz(v) : 32);
}

static inline int CountLeadingZeros(uint32_t v)
{
	return (v ? __builtin_clz(v) : 32);
}

typedef volatile int SpinLock;

static inline void SpinLock_Lock(SpinLock* lock)
{
	while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE))
		;
}

static inline void SpinLock_Unlock(SpinLock* lock)
{
	__atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

static inline uint32_t AtomicLoad(const volatile uint32_t* p)
{
	return (__atomic_load_n(p, __ATOMIC_ACQUIRE));
}

static inline void AtomicStore(volatile uint32_t* p, uint32_t v)
{
	__atomic_store_n(p, v, __ATOMIC_RELEASE);
}
#endif

#endif
