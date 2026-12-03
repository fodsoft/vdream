// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stdint.h>
#include "platform.h"

/* V.Flash Audio
 * .snd files are PCM WAV
 * ZEVIO 1020 dedicated MIDI/sample core feeds the hardware PCM stream
 * Output: 16-bit stereo, 44100Hz
 */

#define AUDIO_SAMPLE_RATE 44100
#define AUDIO_CHANNELS 2
#define AUDIO_BUF_SAMPLES 1024

typedef struct
{
	int16_t* buf;				 /* Ring buffer */
	uint32_t buf_size;			 /* In samples */
	volatile uint32_t write_pos; /* producer publishes complete stereo frames */
	volatile uint32_t read_pos;
	int initialized;
	int discard;			  /* producer-only: accelerated frames are inaudible */
	volatile uint32_t volume; /* 0-256 */
} Audio;

Audio* Audio_Create(void);
void Audio_Destroy(Audio* a);
void Audio_PushSamples(Audio* a, const int16_t* samples, uint32_t count);
void Audio_SetVolume(Audio* a, uint32_t vol);
/* Call from the producer thread. */
void Audio_Clear(Audio* a);
void Audio_SetDiscard(Audio* a, int discard);

/* The host drains the ring itself: mark the pipeline live, then pull.
 * Push/pull preserve stereo pairs; odd trailing input/capacity is ignored. */
void Audio_InitExternal(Audio* a);
uint32_t Audio_Available(const Audio* a);
uint32_t Audio_PullSamples(Audio* a, int16_t* out, uint32_t max);

/* .snd file decoder (PCM WAV) */
int SndDecode(const uint8_t* data, uint32_t size, int16_t** out_samples, uint32_t* out_count, uint32_t* out_rate);

/* Legacy WAV-style IMA helper (unused by the emulated hardware).
 * Actual MJP/effect Apple IMA4 decoding is in midi.c.
 * Data format: 4-byte header (predictor + step_index) + nibble-packed ADPCM.
 * Decodes to mono 22050Hz, auto-upsampled to 44100Hz stereo. */
void Audio_DecodeImaAdpcm(Audio* a, const uint8_t* data, uint32_t size);

/* DMA audio queue: raw PCM from RAM (called from I/O write handler)
 * stereo: 1=stereo, 0=mono
 * s16:    1=16-bit signed, 0=8-bit unsigned */
void Audio_QueuePcm(Audio* a, const uint8_t* data, uint32_t size, int stereo, int s16);
