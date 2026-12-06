// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef SOUND_H
#define SOUND_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	/* Single-producer/single-consumer ring of interleaved 16-bit stereo. The
	 * emulation thread pushes as it runs; the host pulls at its own pace. */
	void Sound_Init(uint32_t rate, uint32_t capacityFrames);
	void Sound_Shutdown(void);

	/* Samples in [-1, 1]. Dropped when the ring is full so emulation never blocks. */
	void Sound_Push(float left, float right);

	/* Always fills `out`, padding with silence on underrun; returns real frames. */
	uint32_t Sound_Pull(int16_t* out, uint32_t maxFrames);

	/* Counters in frames since Sound_Init: what the machine produced, what the
	 * ring had to drop because the host was too slow, what the host consumed and
	 * how much silence it was given because the ring ran dry. */
	typedef struct SoundStats
	{
		uint64_t pushed, dropped, pulled, starved;
		uint32_t queued;
	} SoundStats;
	void Sound_GetStats(SoundStats* stats);

	/* How a machine's own sample rate is converted to the output rate (used by
	 * the V.Flash, whose audio runs at 44.1 kHz). */
	typedef enum
	{
		SOUND_INTERP_NEAREST,
		SOUND_INTERP_LINEAR,
		SOUND_INTERP_CUBIC
	} SoundInterpolation;
	void Sound_SetInterpolation(SoundInterpolation mode);
	SoundInterpolation Sound_GetInterpolation(void);

	/* A gentle low-pass in front of the output that rounds off the harsh
	 * edges of the old sound chips: 0 off, 1 soft, 2 medium, 3 strong. */
	void Sound_SetSmoothing(int level);
	int Sound_GetSmoothing(void);

	/* One resampled frame from four consecutive source frames (a..d, the
	 * position t lies between b and c) with the chosen interpolation. */
	float Sound_Interpolate(float a, float b, float c, float d, float t);

	uint32_t Sound_GetRate(void);
	void Sound_SetVolume(float volume);
	float Sound_GetVolume(void);
	void Sound_SetMuted(bool muted);
	bool Sound_GetMuted(void);

#ifdef __cplusplus
}
#endif

#endif
