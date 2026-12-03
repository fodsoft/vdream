// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "core.h"
#include "core_internal.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

/* One raw copy of the newest snapshot plus a ring of packed XOR deltas going
 * back in time: delta[n] = snapshot[n] ^ snapshot[n-1]. Stepping back applies
 * the newest delta to the raw copy. Only the newest copy is ever raw, so a
 * 16 MB V.Flash state costs a few hundred KB per step instead of 16 MB. */
typedef struct Delta
{
	uint8_t* data;
	size_t size;
} Delta;

static Delta* s_ring;
static uint32_t s_cap;
static uint32_t s_head; /* next slot to write */
static uint32_t s_count;
static uint8_t* s_cur;
static size_t s_curSize;
static uint8_t* s_work;
static uint32_t s_interval = 1;
static uint32_t s_tick;
static size_t s_bytes;
static size_t s_budget = (size_t)256 << 20;
static bool s_first	   = true; /* next step restores the newest capture itself */

void Core_RewindDisable(void)
{
	for (uint32_t i = 0; i < s_cap; i++)
		free(s_ring[i].data);
	free(s_ring);
	free(s_cur);
	free(s_work);
	s_ring = NULL;
	s_cur = s_work = NULL;
	s_cap = s_head = s_count = 0;
	s_curSize				 = 0;
	s_bytes					 = 0;
	s_tick					 = 0;
	s_first					 = true;
}

bool Core_RewindEnable(uint32_t seconds, uint32_t interval)
{
	Core_RewindDisable();
	if (seconds == 0 || !Core_IsRomLoaded())
		return (false);
	s_interval = interval ? interval : 1;
	/* Enough slots for `seconds` of play at the native rate. */
	s_cap  = (uint32_t)(seconds * Core_GetFrameRate() / s_interval) + 1;
	s_ring = (Delta*)calloc(s_cap, sizeof(Delta));
	if (!s_ring)
	{
		s_cap = 0;
		return (false);
	}
	Log_Info("Rewind", "History: %u s, one step every %u frame(s)", seconds, s_interval);
	return (true);
}

static void Drop(Delta* d)
{
	s_bytes -= d->size;
	free(d->data);
	d->data = NULL;
	d->size = 0;
}

void Core_RewindCapture(void)
{
	uint8_t* snap;
	size_t size;

	if (!s_cap || ++s_tick < s_interval)
		return;
	s_tick = 0;
	if (!Core_CaptureSnapshot(&snap, &size))
		return;
	if (s_cur && size == s_curSize)
	{
		uint8_t* packed;
		Delta* slot = &s_ring[s_head];

		for (size_t i = 0; i < size; i++)
			s_cur[i] ^= snap[i]; /* s_cur now holds the delta */
		packed = (uint8_t*)malloc(State_PackBound(size));
		if (packed)
		{
			size_t packedSize = State_Pack(s_cur, size, packed);
			uint8_t* trimmed  = (uint8_t*)realloc(packed, packedSize ? packedSize : 1);

			if (slot->data)
				Drop(slot);
			slot->data = trimmed ? trimmed : packed;
			slot->size = packedSize;
			s_bytes += slot->size;
			s_head = (s_head + 1) % s_cap;
			if (s_count < s_cap)
				s_count++;
			/* Over budget: forget the oldest steps. */
			while (s_bytes > s_budget && s_count > 1)
			{
				Delta* oldest = &s_ring[(s_head + s_cap - s_count) % s_cap];

				Drop(oldest);
				s_count--;
			}
		}
		memcpy(s_cur, snap, size);
		free(snap);
		s_first = true;
		return;
	}
	free(s_cur);
	s_cur	  = snap;
	s_curSize = size;
	s_count	  = 0;
	s_first	  = true;
}

bool Core_RewindStep(void)
{
	if (!s_cur)
		return (false);
	/* The first step back restores the newest capture itself; the ones
	 * after it walk further into the past. */
	if (s_first)
	{
		s_first = false;
		return (Core_ApplySnapshot(s_cur, s_curSize));
	}
	if (s_count == 0)
		return (false);
	{
		uint32_t idx = (s_head + s_cap - 1) % s_cap;
		Delta* d	 = &s_ring[idx];

		if (!s_work)
			s_work = (uint8_t*)malloc(s_curSize);
		if (!s_work || !State_Unpack(d->data, d->size, s_work, s_curSize))
			return (false);
		for (size_t i = 0; i < s_curSize; i++)
			s_cur[i] ^= s_work[i];
		Drop(d);
		s_head = idx;
		s_count--;
		return (Core_ApplySnapshot(s_cur, s_curSize));
	}
}

uint32_t Core_RewindDepth(void)
{
	return (s_count);
}
