// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "sound.h"
#include "platform.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int16_t* s_ring;
static uint32_t s_capacity;
static volatile uint32_t s_write;
static volatile uint32_t s_read;
static uint32_t s_rate;
/* The volume is kept as raw float bits so it can use the same portable
 * integer atomics as the ring positions. */
static volatile uint32_t s_volumeBits = 0x3f800000u;
static volatile uint32_t s_muted;
static uint64_t s_pushed, s_dropped, s_pulled, s_starved;
static SoundInterpolation s_interp = SOUND_INTERP_CUBIC;
static int s_smoothing;
static float s_smoothCoef = 1.0f;
static float s_smoothL, s_smoothR;

static const float s_smoothCutoff[4] = {0.0f, 14000.0f, 9000.0f, 5500.0f};

void Sound_SetInterpolation(SoundInterpolation mode)
{
	s_interp = mode;
}

SoundInterpolation Sound_GetInterpolation(void)
{
	return (s_interp);
}

void Sound_SetSmoothing(int level)
{
	level = level < 0 ? 0 : level > 3 ? 3 : level;
	if (level == s_smoothing)
		return;
	s_smoothing	 = level;
	s_smoothCoef = 1.0f;
	if (level > 0 && s_rate)
		s_smoothCoef = 1.0f - expf(-6.2831853f * s_smoothCutoff[level] / (float)s_rate);
	s_smoothL = s_smoothR = 0.0f;
}

int Sound_GetSmoothing(void)
{
	return (s_smoothing);
}

float Sound_Interpolate(float a, float b, float c, float d, float t)
{
	switch (s_interp)
	{
		case SOUND_INTERP_NEAREST:
			return (t < 0.5f ? b : c);
		case SOUND_INTERP_LINEAR:
			return (b + (c - b) * t);
		default:
			return (b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a))));
	}
}

static int16_t ToS16(float sample)
{
	if (sample > 1.0f)
		sample = 1.0f;
	if (sample < -1.0f)
		sample = -1.0f;
	return ((int16_t)(sample * 32767.0f));
}

void Sound_Init(uint32_t rate, uint32_t capacityFrames)
{
	Sound_Shutdown();
	s_rate	   = rate;
	{
		int level = s_smoothing;

		s_smoothing = -1;
		Sound_SetSmoothing(level);
	}
	s_capacity = capacityFrames > 1 ? capacityFrames : 2;
	s_ring	   = (int16_t*)calloc((size_t)s_capacity * 2, sizeof(int16_t));
	AtomicStore(&s_write, 0);
	AtomicStore(&s_read, 0);
}

void Sound_Shutdown(void)
{
	free(s_ring);
	s_ring	   = NULL;
	s_capacity = 0;
}

void Sound_Push(float left, float right)
{
	if (!s_ring)
		return;

	uint32_t w	  = AtomicLoad(&s_write);
	uint32_t next = (w + 1) % s_capacity;

	/* Only the consumer moves s_read, so a full ring drops the new sample
	 * instead of racing the reader by discarding the oldest one. */
	if (next == AtomicLoad(&s_read))
	{
		s_dropped++;
		return;
	}
	s_pushed++;

	float volume;
	uint32_t bits = AtomicLoad(&s_volumeBits);
	memcpy(&volume, &bits, sizeof(volume));
	if (AtomicLoad(&s_muted))
		volume = 0.0f;
	if (s_smoothing)
	{
		s_smoothL += (left - s_smoothL) * s_smoothCoef;
		s_smoothR += (right - s_smoothR) * s_smoothCoef;
		left  = s_smoothL;
		right = s_smoothR;
	}

	s_ring[w * 2 + 0] = ToS16(left * volume);
	s_ring[w * 2 + 1] = ToS16(right * volume);
	AtomicStore(&s_write, next);
}

uint32_t Sound_Pull(int16_t* out, uint32_t maxFrames)
{
	if (!s_ring)
	{
		memset(out, 0, (size_t)maxFrames * 2 * sizeof(int16_t));
		return (0);
	}

	uint32_t r	   = AtomicLoad(&s_read);
	uint32_t w	   = AtomicLoad(&s_write);
	uint32_t avail = (w + s_capacity - r) % s_capacity;
	uint32_t count = avail < maxFrames ? avail : maxFrames;

	for (uint32_t i = 0; i < count; i++)
	{
		uint32_t idx   = ((r + i) % s_capacity) * 2;
		out[i * 2 + 0] = s_ring[idx + 0];
		out[i * 2 + 1] = s_ring[idx + 1];
	}
	for (uint32_t i = count; i < maxFrames; i++)
	{
		out[i * 2 + 0] = 0;
		out[i * 2 + 1] = 0;
	}
	AtomicStore(&s_read, (r + count) % s_capacity);
	s_pulled += count;
	s_starved += maxFrames - count;
	return (count);
}

void Sound_GetStats(SoundStats* stats)
{
	stats->pushed  = s_pushed;
	stats->dropped = s_dropped;
	stats->pulled  = s_pulled;
	stats->starved = s_starved;
	stats->queued  = s_capacity ? (AtomicLoad(&s_write) + s_capacity - AtomicLoad(&s_read)) % s_capacity : 0;
}

uint32_t Sound_GetRate(void)
{
	return (s_rate);
}

void Sound_SetVolume(float volume)
{
	uint32_t bits;

	if (volume < 0.0f)
		volume = 0.0f;
	if (volume > 1.0f)
		volume = 1.0f;
	memcpy(&bits, &volume, sizeof(bits));
	AtomicStore(&s_volumeBits, bits);
}

float Sound_GetVolume(void)
{
	float volume;
	uint32_t bits = AtomicLoad(&s_volumeBits);

	memcpy(&volume, &bits, sizeof(volume));
	return (volume);
}

void Sound_SetMuted(bool muted)
{
	AtomicStore(&s_muted, muted ? 1u : 0u);
}

bool Sound_GetMuted(void)
{
	return (AtomicLoad(&s_muted) != 0);
}
