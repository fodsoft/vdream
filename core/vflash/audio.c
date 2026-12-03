// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "trace.h"
#include "audio.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

Audio* Audio_Create(void)
{
	Audio* a	 = calloc(1, sizeof(Audio));
	a->buf_size	 = AUDIO_BUF_SAMPLES * 64; /* large buffer for MJP audio */
	a->buf		 = calloc(a->buf_size, sizeof(int16_t));
	a->read_pos	 = 0;
	a->write_pos = 0;
	a->volume	 = 200;
	return a;
}

void Audio_Destroy(Audio* a)
{
	if (!a)
		return;
	free(a->buf);
	free(a);
}

/* The host drains the ring itself, so there is no device to open. Anything
 * that gates on "output is running" (WAV playback) needs this flag set. */
void Audio_InitExternal(Audio* a)
{
	if (a)
		a->initialized = 1;
}

void Audio_Clear(Audio* a)
{
	if (!a)
		return;
	AtomicStore(&a->read_pos, AtomicLoad(&a->write_pos));
}

void Audio_SetDiscard(Audio* a, int discard)
{
	if (!a)
		return;
	discard = !!discard;
	if (a->discard != discard)
		Audio_Clear(a);
	a->discard = discard;
}

uint32_t Audio_Available(const Audio* a)
{
	if (!a || !a->buf)
		return 0;
	uint32_t read = AtomicLoad(&a->read_pos), write = AtomicLoad(&a->write_pos);
	return write >= read ? write - read : a->buf_size - read + write;
}

uint32_t Audio_PullSamples(Audio* a, int16_t* out, uint32_t max)
{
	if (!a || !a->buf || !out)
		return 0;
	uint32_t n = Audio_Available(a), read = AtomicLoad(&a->read_pos), volume = AtomicLoad(&a->volume);
	if (n > max)
		n = max;
	n &= ~1u;
	for (uint32_t i = 0; i < n; i++)
	{
		out[i] = (int16_t)((int32_t)a->buf[read] * (int32_t)volume / 256);
		read   = (read + 1) % a->buf_size;
	}
	AtomicStore(&a->read_pos, read);
	return n;
}

void Audio_PushSamples(Audio* a, const int16_t* samples, uint32_t count)
{
	if (!a || !a->buf || !samples || a->buf_size < 2 || a->discard)
		return;
	uint32_t space = a->buf_size - 1 - Audio_Available(a), write = AtomicLoad(&a->write_pos);
	if (count > space)
		count = space;
	count &= ~1u;
	for (uint32_t i = 0; i < count; i++)
	{
		a->buf[write] = samples[i];
		write		  = (write + 1) % a->buf_size;
	}
	AtomicStore(&a->write_pos, write);
}

void Audio_SetVolume(Audio* a, uint32_t vol)
{
	a->volume = vol > 256 ? 256 : vol;
}

/* ---- .snd / WAV decoder ---- */
int SndDecode(const uint8_t* data, uint32_t size, int16_t** out_samples, uint32_t* out_count, uint32_t* out_rate)
{
	if (!data || size < 44)
		return 0;

	/* Check for RIFF WAV header */
	if (data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' && data[8] == 'W' && data[9] == 'A' &&
		data[10] == 'V' && data[11] == 'E')
	{

		/* Parse fmt chunk */
		uint32_t off	  = 12;
		uint32_t data_off = 0, data_size = 0;
		uint16_t channels = 1, bits = 16;
		uint32_t sample_rate = 44100;

		while (off + 8 <= size)
		{
			uint32_t chunk_id	= *(uint32_t*)(data + off);
			uint32_t chunk_size = *(uint32_t*)(data + off + 4);
			off += 8;
			if (chunk_id == 0x20746D66)
			{ /* "fmt " */
				channels	= *(uint16_t*)(data + off + 2);
				sample_rate = *(uint32_t*)(data + off + 4);
				bits		= *(uint16_t*)(data + off + 14);
			}
			else if (chunk_id == 0x61746164)
			{ /* "data" */
				data_off  = off;
				data_size = chunk_size;
				break;
			}
			off += chunk_size;
		}

		if (!data_off)
			return 0;

		uint32_t samples = data_size / (bits / 8);
		*out_samples	 = malloc(samples * sizeof(int16_t));
		*out_count		 = samples;
		*out_rate		 = sample_rate;

		if (bits == 16)
		{
			memcpy(*out_samples, data + data_off, samples * sizeof(int16_t));
		}
		else if (bits == 8)
		{
			for (uint32_t i = 0; i < samples; i++)
				(*out_samples)[i] = ((int16_t)data[data_off + i] - 128) * 256;
		}
		(void)channels;
		TRACE(TRACE_AUDIO, "[Audio] WAV: %uHz %uch %ubit %u samples\n", sample_rate, channels, bits, samples);
		return 1;
	}

	/* Raw PCM fallback — assume 16-bit stereo 44100Hz */
	uint32_t samples = size / sizeof(int16_t);
	*out_samples	 = malloc(size);
	*out_count		 = samples;
	*out_rate		 = 44100;
	memcpy(*out_samples, data, size);
	TRACE(TRACE_AUDIO, "[Audio] Raw PCM: %u samples\n", samples);
	return 1;
}

/* ---- IMA ADPCM decoder (V.Flash MJP audio) ---- */
static const int16_t ima_step_table[89] = {
	7,	  8,	 9,		10,	   11,	  12,	 13,	14,	   16,	  17,	 19,	21,	   23,	  25,	28,
	31,	  34,	 37,	41,	   45,	  50,	 55,	60,	   66,	  73,	 80,	88,	   97,	  107,	118,
	130,  143,	 157,	173,   190,	  209,	 230,	253,   279,	  307,	 337,	371,   408,	  449,	494,
	544,  598,	 658,	724,   796,	  876,	 963,	1060,  1166,  1282,	 1411,	1552,  1707,  1878, 2066,
	2272, 2499,	 2749,	3024,  3327,  3660,	 4026,	4428,  4871,  5358,	 5894,	6484,  7132,  7845, 8630,
	9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t ima_index_table[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

void Audio_DecodeImaAdpcm(Audio* a, const uint8_t* data, uint32_t size)
{
	if (!a || !data || size < 4)
		return;

	/* 4-byte header: predictor(2) + step_index(1) + reserved(1) */
	int32_t predictor = (int16_t)(data[0] | (data[1] << 8));
	int step_idx	  = data[2];
	if (step_idx > 88)
		step_idx = 88;

	/* Decode nibbles → 16-bit PCM, push as mono (auto-upmixed to stereo) */
	/* 22050 -> 44100: each sample is preceded by the midpoint with the last one */
	int32_t previous = predictor;
	for (uint32_t i = 4; i < size; i++)
	{
		uint8_t byte = data[i];
		for (int n = 0; n < 2; n++)
		{
			uint8_t nibble = (n == 0) ? (byte & 0xF) : ((byte >> 4) & 0xF);
			int step	   = ima_step_table[step_idx];
			int diff	   = step >> 3;
			if (nibble & 1)
				diff += step >> 2;
			if (nibble & 2)
				diff += step >> 1;
			if (nibble & 4)
				diff += step;
			if (nibble & 8)
				diff = -diff;
			predictor += diff;
			if (predictor > 32767)
				predictor = 32767;
			if (predictor < -32768)
				predictor = -32768;
			step_idx += ima_index_table[nibble];
			if (step_idx < 0)
				step_idx = 0;
			if (step_idx > 88)
				step_idx = 88;
			int16_t middle	  = (int16_t)((previous + predictor) / 2);
			int16_t stereo[4] = {middle, middle, (int16_t)predictor, (int16_t)predictor};

			previous = predictor;
			Audio_PushSamples(a, stereo, 4);
		}
	}
}

/* Queue raw PCM from RAM (called from DMA write handler) */
void Audio_QueuePcm(Audio* a, const uint8_t* data, uint32_t size, int stereo, int s16)
{
	if (!a || !data || size == 0)
		return;

	int16_t* tmp   = NULL;
	uint32_t count = 0;

	if (s16)
	{
		count = size / sizeof(int16_t);
		tmp	  = malloc(count * sizeof(int16_t));
		if (!tmp)
			return;
		memcpy(tmp, data, count * sizeof(int16_t));
	}
	else
	{
		/* 8-bit unsigned → 16-bit signed */
		count = size;
		tmp	  = malloc(count * sizeof(int16_t));
		if (!tmp)
			return;
		for (uint32_t i = 0; i < count; i++)
			tmp[i] = ((int16_t)data[i] - 128) * 256;
	}

	/* Upmix mono → stereo if needed */
	if (!stereo)
	{
		int16_t* stereo_buf = malloc(count * 2 * sizeof(int16_t));
		if (stereo_buf)
		{
			for (uint32_t i = 0; i < count; i++)
			{
				stereo_buf[i * 2]	  = tmp[i];
				stereo_buf[i * 2 + 1] = tmp[i];
			}
			free(tmp);
			tmp = stereo_buf;
			count *= 2;
		}
	}

	Audio_PushSamples(a, tmp, count);
	free(tmp);
}
