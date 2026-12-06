// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "threads.h"
#include "filter.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static float LumaOf(uint32_t rgba)
{
	float r = (float)((rgba >> 0) & 0xFF);
	float g = (float)((rgba >> 8) & 0xFF);
	float b = (float)((rgba >> 16) & 0xFF);
	return (0.299f * r + 0.587f * g + 0.114f * b);
}

static uint32_t MixRgba(uint32_t a, uint32_t b, float t)
{
	uint32_t out = 0;
	for (int shift = 0; shift <= 16; shift += 8)
	{
		float ca  = (float)((a >> shift) & 0xFF);
		float cb  = (float)((b >> shift) & 0xFF);
		uint8_t c = (uint8_t)(ca + (cb - ca) * t);
		out |= ((uint32_t)c << shift);
	}
	out |= (a & 0xFF000000u); /* keep alpha from 'a' */
	return (out);
}

static uint32_t Clamped(const uint32_t* buf, uint32_t w, uint32_t h, int32_t x, int32_t y)
{
	if (x < 0)
		x = 0;
	if (y < 0)
		y = 0;
	if (x >= (int32_t)w)
		x = (int32_t)w - 1;
	if (y >= (int32_t)h)
		y = (int32_t)h - 1;
	return (buf[(uint32_t)y * w + (uint32_t)x]);
}

typedef struct
{
	const uint32_t* src;
	uint32_t* out;
	float* luma;
	uint32_t width, height;
} FxaaJob;

static void FxaaLuma(uint32_t y0, uint32_t y1, void* user)
{
	const FxaaJob* j = (const FxaaJob*)user;

	for (size_t i = (size_t)y0 * j->width; i < (size_t)y1 * j->width; i++)
		j->luma[i] = LumaOf(j->src[i]);
}

static void FxaaRows(uint32_t rowBegin, uint32_t rowEnd, void* user)
{
	const FxaaJob* j	= (const FxaaJob*)user;
	const uint32_t* src = j->src;
	uint32_t* out		= j->out;
	const float* luma	= j->luma;
	const uint32_t width = j->width, height = j->height;

	for (uint32_t y = rowBegin; y < rowEnd; y++)
	{
		const uint32_t yUp = y > 0 ? y - 1 : 0, yDown = y + 1 < height ? y + 1 : height - 1;

		for (uint32_t x = 0; x < width; x++)
		{
			const uint32_t xLeft = x > 0 ? x - 1 : 0, xRight = x + 1 < width ? x + 1 : width - 1;
			const size_t i = (size_t)y * width + x;
			const float lC = luma[i], lU = luma[(size_t)yUp * width + x], lD = luma[(size_t)yDown * width + x];
			const float lL = luma[(size_t)y * width + xLeft], lR = luma[(size_t)y * width + xRight];
			float lMin = lC, lMax = lC;

			if (lU < lMin)
				lMin = lU;
			if (lD < lMin)
				lMin = lD;
			if (lL < lMin)
				lMin = lL;
			if (lR < lMin)
				lMin = lR;
			if (lU > lMax)
				lMax = lU;
			if (lD > lMax)
				lMax = lD;
			if (lL > lMax)
				lMax = lL;
			if (lR > lMax)
				lMax = lR;

			const float contrast = lMax - lMin;

			if (contrast < 0.05f * 255.0f)
			{
				out[i] = src[i];
				continue;
			}

			float edgeH = lL + lR - 2.0f * lC;
			float edgeV = lU + lD - 2.0f * lC;

			if (edgeH < 0)
				edgeH = -edgeH;
			if (edgeV < 0)
				edgeV = -edgeV;

			const bool horizontal  = edgeH >= edgeV;
			const uint32_t center  = src[i];
			const uint32_t blendA  = horizontal ? src[(size_t)y * width + xLeft] : src[(size_t)yUp * width + x];
			const uint32_t blendB  = horizontal ? src[(size_t)y * width + xRight] : src[(size_t)yDown * width + x];
			const uint32_t blended = MixRgba(MixRgba(center, blendA, 0.5f), blendB, 1.0f / 3.0f);
			float amount		   = (contrast / 255.0f) * 2.0f;

			if (amount > 0.75f)
				amount = 0.75f;
			out[i] = MixRgba(center, blended, amount);
		}
	}
}

void Filter_Fxaa(const uint32_t* src, uint32_t* out, uint32_t width, uint32_t height)
{
	/* Luma is computed once per pixel instead of five times. */
	float* luma = (float*)malloc((size_t)width * height * sizeof(float));
	FxaaJob job;

	if (!luma)
	{
		memcpy(out, src, (size_t)width * height * sizeof(uint32_t));
		return;
	}
	job = (FxaaJob){src, out, luma, width, height};
	Threads_ParallelFor(height, 16, FxaaLuma, &job);
	Threads_ParallelFor(height, 16, FxaaRows, &job);
	free(luma);
}

/*
 * EPX / Scale2x, applied per source pixel P with 4-neighborhood:
 *        A
 *      C P B
 *        D
 * Output 2x2 block (1=top-left, 2=top-right, 3=bottom-left, 4=bottom-right):
 *   1 = A if (C==A && C!=D && A!=B) else P
 *   2 = B if (A==B && A!=C && B!=D) else P
 *   3 = C if (D==C && D!=B && C!=A) else P
 *   4 = D if (B==D && B!=A && D!=C) else P
 * This is the standard, well-documented EPX rule set (used by Scale2x /
 * AdvMAME2x); it only ever copies existing source colors, never blends,
 * so it can never introduce new colors into a palette-restricted image.
 */
typedef struct
{
	const uint32_t* src;
	uint32_t* out;
	uint32_t w, h;
} ScaleJob;

static void Scale2xRows(uint32_t rowBegin, uint32_t rowEnd, void* user)
{
	const ScaleJob* j	= (const ScaleJob*)user;
	const uint32_t* src = j->src;
	uint32_t* out		= j->out;
	const uint32_t srcWidth = j->w, srcHeight = j->h;
	uint32_t outWidth = srcWidth * 2;

	for (uint32_t y = rowBegin; y < rowEnd; y++)
	{
		for (uint32_t x = 0; x < srcWidth; x++)
		{
			uint32_t p = Clamped(src, srcWidth, srcHeight, (int32_t)x, (int32_t)y);
			uint32_t a = Clamped(src, srcWidth, srcHeight, (int32_t)x, (int32_t)y - 1);
			uint32_t b = Clamped(src, srcWidth, srcHeight, (int32_t)x + 1, (int32_t)y);
			uint32_t c = Clamped(src, srcWidth, srcHeight, (int32_t)x - 1, (int32_t)y);
			uint32_t d = Clamped(src, srcWidth, srcHeight, (int32_t)x, (int32_t)y + 1);

			uint32_t r1 = (c == a && c != d && a != b) ? a : p;
			uint32_t r2 = (a == b && a != c && b != d) ? b : p;
			uint32_t r3 = (d == c && d != b && c != a) ? c : p;
			uint32_t r4 = (b == d && b != a && d != c) ? d : p;

			uint32_t ox						  = x * 2;
			uint32_t oy						  = y * 2;
			out[oy * outWidth + ox]			  = r1;
			out[oy * outWidth + ox + 1]		  = r2;
			out[(oy + 1) * outWidth + ox]	  = r3;
			out[(oy + 1) * outWidth + ox + 1] = r4;
		}
	}
}

void Filter_Scale2x(const uint32_t* src, uint32_t* out, uint32_t srcWidth, uint32_t srcHeight)
{
	ScaleJob job = {src, out, srcWidth, srcHeight};

	Threads_ParallelFor(srcHeight, 16, Scale2xRows, &job);
}

/* Nearest-neighbor resample, used to derive non-power-of-two scales
 * (3x) from the verified 2x primitive above without guessing at
 * separate, more elaborate 3x-specific corner-case rules. */
typedef struct
{
	const uint32_t* src;
	uint32_t srcW, srcH;
	uint32_t* out;
	uint32_t outW, outH;
} NearestJob;

static void NearestRows(uint32_t rowBegin, uint32_t rowEnd, void* user)
{
	const NearestJob* j = (const NearestJob*)user;
	const uint32_t *src = j->src, srcW = j->srcW, srcH = j->srcH, outW = j->outW, outH = j->outH;
	uint32_t* out		= j->out;

	for (uint32_t y = rowBegin; y < rowEnd; y++)
	{
		uint32_t sy = (y * srcH) / outH;
		for (uint32_t x = 0; x < outW; x++)
		{
			uint32_t sx		  = (x * srcW) / outW;
			out[y * outW + x] = src[sy * srcW + sx];
		}
	}
}

static void ResampleNearest(const uint32_t* src, uint32_t srcW, uint32_t srcH, uint32_t* out, uint32_t outW,
							uint32_t outH)
{
	NearestJob job = {src, srcW, srcH, out, outW, outH};

	Threads_ParallelFor(outH, 16, NearestRows, &job);
}

void Filter_Scale3x(const uint32_t* src, uint32_t* out, uint32_t srcWidth, uint32_t srcHeight)
{
	uint32_t* temp2x = (uint32_t*)malloc((size_t)srcWidth * 2 * srcHeight * 2 * sizeof(uint32_t));
	if (!temp2x)
	{
		ResampleNearest(src, srcWidth, srcHeight, out, srcWidth * 3, srcHeight * 3);
		return;
	}
	Filter_Scale2x(src, temp2x, srcWidth, srcHeight);
	ResampleNearest(temp2x, srcWidth * 2, srcHeight * 2, out, srcWidth * 3, srcHeight * 3);
	free(temp2x);
}

void Filter_Scale4x(const uint32_t* src, uint32_t* out, uint32_t srcWidth, uint32_t srcHeight)
{
	uint32_t* temp2x = (uint32_t*)malloc((size_t)srcWidth * 2 * srcHeight * 2 * sizeof(uint32_t));
	if (!temp2x)
	{
		ResampleNearest(src, srcWidth, srcHeight, out, srcWidth * 4, srcHeight * 4);
		return;
	}
	Filter_Scale2x(src, temp2x, srcWidth, srcHeight);
	Filter_Scale2x(temp2x, out, srcWidth * 2, srcHeight * 2); /* 2x of 2x = 4x, same verified rule both times */
	free(temp2x);
}
