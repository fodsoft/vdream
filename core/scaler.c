// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "threads.h"
#include "scaler.h"
#include "filter.h"
#include <stdlib.h>
#include <string.h>

struct Tap
{
	uint32_t i0, i1, w;
};

struct Scaler
{
	uint32_t* stage;	/* after the pixel-art / antialiasing pass */
	uint32_t* stageAux; /* second buffer for passes that cannot work in place */
	uint32_t* out;		/* final resolution */
	size_t stageCap, auxCap, outCap;
	uint32_t* rows; /* two horizontally interpolated source rows for bilinear */
	size_t rowsCap;
	struct Tap* taps; /* per output column: the two source columns and the weight */
	size_t tapsCap;
	uint32_t tapsSrc, tapsOut;
};

Scaler* Scaler_Create(void)
{
	return ((Scaler*)calloc(1, sizeof(Scaler)));
}

void Scaler_Destroy(Scaler* scaler)
{
	if (!scaler)
		return;
	free(scaler->stage);
	free(scaler->stageAux);
	free(scaler->out);
	free(scaler->rows);
	free(scaler->taps);
	free(scaler);
}

static uint32_t* Reserve(uint32_t** buf, size_t* cap, size_t pixels)
{
	if (*cap < pixels)
	{
		uint32_t* grown = (uint32_t*)realloc(*buf, pixels * sizeof(uint32_t));

		if (!grown)
			return (NULL);
		*buf = grown;
		*cap = pixels;
	}
	return (*buf);
}

/* Integer replication, row by row: a row is built once and copied for the
 * remaining repeats. */
typedef struct
{
	const uint32_t* src;
	uint32_t w, h, k;
	uint32_t* out;
} ReplicateJob;

static void ReplicateRows(uint32_t rowBegin, uint32_t rowEnd, void* user)
{
	const ReplicateJob* j = (const ReplicateJob*)user;
	const uint32_t* src	  = j->src;
	const uint32_t w = j->w, k = j->k;
	uint32_t* out	  = j->out;
	const size_t outW = (size_t)w * k;

	for (uint32_t y = rowBegin; y < rowEnd; y++)
	{
		uint32_t* first = out + (size_t)y * k * outW;

		for (uint32_t x = 0; x < w; x++)
		{
			const uint32_t px = src[(size_t)y * w + x];

			for (uint32_t i = 0; i < k; i++)
				first[(size_t)x * k + i] = px;
		}
		for (uint32_t i = 1; i < k; i++)
			memcpy(first + (size_t)i * outW, first, outW * sizeof(uint32_t));
	}
}

static void Replicate(const uint32_t* src, uint32_t w, uint32_t h, uint32_t k, uint32_t* out)
{
	ReplicateJob job = {src, w, h, k, out};

	Threads_ParallelFor(h, 16, ReplicateRows, &job);
}

/* a * (256 - w) + b * w, per 8-bit channel, two channels per multiply. */
static inline uint32_t Lerp(uint32_t a, uint32_t b, uint32_t w)
{
	const uint32_t iw = 256 - w;
	const uint32_t rb = (((a & 0x00ff00ffu) * iw + (b & 0x00ff00ffu) * w) >> 8) & 0x00ff00ffu;
	const uint32_t ag = (((a >> 8) & 0x00ff00ffu) * iw + ((b >> 8) & 0x00ff00ffu) * w) & 0xff00ff00u;

	return (rb | ag);
}

/* Where output sample `i` of `outN` lands in a source of `srcN` samples, with
 * pixel centres aligned: (i + 0.5) * srcN / outN - 0.5 in 8.8 fixed point. */
static struct Tap MakeTap(uint32_t i, uint32_t srcN, uint32_t outN)
{
	const int64_t pos = (((int64_t)(2 * i + 1) * srcN * 256) / (2 * (int64_t)outN)) - 128;
	struct Tap tap;
	int64_t i0 = pos >> 8, i1;

	tap.w = (uint32_t)(pos & 255);
	if (pos < 0)
	{
		i0	  = 0;
		tap.w = 0;
	}
	i1 = i0 + 1;
	if (i1 >= (int64_t)srcN)
		i1 = (int64_t)srcN - 1;
	if (i0 >= (int64_t)srcN)
		i0 = (int64_t)srcN - 1;
	tap.i0 = (uint32_t)i0;
	tap.i1 = (uint32_t)i1;
	return (tap);
}

/* The column table only depends on the two widths, so it is built once. */
static const struct Tap* ColumnTaps(Scaler* s, uint32_t srcW, uint32_t outW)
{
	if (s->tapsSrc != srcW || s->tapsOut != outW)
	{
		struct Tap* t = s->taps;

		if (s->tapsCap < outW)
		{
			t = (struct Tap*)realloc(s->taps, (size_t)outW * sizeof(struct Tap));
			if (!t)
				return (NULL);
			s->taps	   = t;
			s->tapsCap = outW;
		}
		for (uint32_t x = 0; x < outW; x++)
			t[x] = MakeTap(x, srcW, outW);
		s->tapsSrc = srcW;
		s->tapsOut = outW;
	}
	return (s->taps);
}

/* Horizontal pass of the bilinear resampler for one source row. */
static void InterpolateRow(const uint32_t* src, const struct Tap* taps, uint32_t* dst, uint32_t outW)
{
	for (uint32_t x = 0; x < outW; x++)
		dst[x] = Lerp(src[taps[x].i0], src[taps[x].i1], taps[x].w);
}

typedef struct
{
	const uint32_t* src;
	uint32_t srcW, srcH;
	uint32_t* out;
	uint32_t outW, outH;
	const struct Tap* cols;
	volatile int failed;
} BilinearJob;

/* Output rows [yBegin, yEnd). Each range keeps its own pair of interpolated
 * source rows, so ranges are independent and the result is the same as one
 * pass over the whole image. */
static void BilinearRows(uint32_t yBegin, uint32_t yEnd, void* user)
{
	BilinearJob* j	  = (BilinearJob*)user;
	const uint32_t* src = j->src;
	const uint32_t srcW = j->srcW, srcH = j->srcH, outW = j->outW, outH = j->outH;
	int64_t cachedA = -1, cachedB = -1; /* source rows currently held in rowA / rowB */
	uint32_t *rowA, *rowB, *mem;
	const struct Tap* cols = j->cols;

	mem = (uint32_t*)malloc((size_t)outW * 2 * sizeof(uint32_t));
	if (!mem)
	{
		j->failed = 1;
		return;
	}
	rowA = mem;
	rowB = mem + outW;

	for (uint32_t y = yBegin; y < yEnd; y++)
	{
		const struct Tap row = MakeTap(y, srcH, outH);
		uint32_t* dst		 = j->out + (size_t)y * outW;

		/* Rows advance monotonically, so each source row is interpolated once. */
		if (cachedA != row.i0)
		{
			if (cachedB == row.i0)
			{
				uint32_t* t = rowA;

				rowA	= rowB;
				rowB	= t;
				cachedA = cachedB;
				cachedB = -1;
			}
			else
			{
				InterpolateRow(src + (size_t)row.i0 * srcW, cols, rowA, outW);
				cachedA = row.i0;
			}
		}
		if (row.i1 == row.i0 || row.w == 0)
		{
			memcpy(dst, rowA, outW * sizeof(uint32_t));
			continue;
		}
		if (cachedB != row.i1)
		{
			InterpolateRow(src + (size_t)row.i1 * srcW, cols, rowB, outW);
			cachedB = row.i1;
		}
		for (uint32_t x = 0; x < outW; x++)
			dst[x] = Lerp(rowA[x], rowB[x], row.w);
	}
	free(mem);
}

static bool Bilinear(Scaler* s, const uint32_t* src, uint32_t srcW, uint32_t srcH, uint32_t* out, uint32_t outW,
					 uint32_t outH)
{
	BilinearJob job;
	const struct Tap* cols = ColumnTaps(s, srcW, outW);

	if (!cols)
		return (false);
	job = (BilinearJob){src, srcW, srcH, out, outW, outH, cols, 0};
	Threads_ParallelFor(outH, 16, BilinearRows, &job);
	return (!job.failed);
}

uint32_t Scaler_FilterFactor(ScreenFilter filter)
{
	switch (filter)
	{
		case FILTER_XBRZ2:
			return (2);
		case FILTER_XBRZ3:
			return (3);
		case FILTER_XBRZ4:
			return (4);
		default:
			return (1);
	}
}

Frame Scaler_Process(Scaler* s, Frame in, ScreenFilter filter, uint32_t resolution)
{
	const uint32_t w = in.width, h = in.height;
	const uint32_t* image;
	uint32_t factor = 1; /* how far the first pass took the picture */
	uint32_t n		= resolution < 1 ? 1 : resolution;
	Frame result	= in;
	uint32_t sw, sh;
	size_t outPixels;

	if (!s || !in.pixels || w == 0 || h == 0)
		return (in);
	if (n == 1 && (filter == FILTER_NEAREST || filter == FILTER_LINEAR))
		return (in);

	image = in.pixels;
	switch (filter)
	{
		case FILTER_XBRZ2:
			factor = 2;
			break;
		case FILTER_XBRZ3:
			factor = 3;
			break;
		case FILTER_XBRZ4:
			factor = 4;
			break;
		case FILTER_FXAA:
			factor = n < 4 ? n : 4;
			break;
		default:
			factor = 1;
			break;
	}
	if (factor > n)
		factor = n;

	/* ---- first pass ---- */
	if (factor > 1 || filter == FILTER_FXAA)
	{
		const size_t px = (size_t)w * factor * (size_t)h * factor;
		uint32_t* a		= Reserve(&s->stage, &s->stageCap, px);

		if (!a)
			return (in);
		if (filter == FILTER_FXAA)
		{
			uint32_t* b = Reserve(&s->stageAux, &s->auxCap, px);

			if (!b)
				return (in);
			if (factor > 1)
				Replicate(in.pixels, w, h, factor, a);
			else
				memcpy(a, in.pixels, px * sizeof(uint32_t));
			Filter_Fxaa(a, b, w * factor, h * factor);
			image = b;
		}
		else
		{
			if (factor == 2)
				Filter_Scale2x(in.pixels, a, w, h);
			else if (factor == 3)
				Filter_Scale3x(in.pixels, a, w, h);
			else
				Filter_Scale4x(in.pixels, a, w, h);
			image = a;
		}
	}
	sw = w * factor;
	sh = h * factor;

	/* ---- second pass: the rest of the way to the output resolution ---- */
	if (n == factor)
	{
		result.pixels = image;
		result.width  = sw;
		result.height = sh;
		return (result);
	}
	outPixels = (size_t)w * n * (size_t)h * n;
	if (!Reserve(&s->out, &s->outCap, outPixels))
		return (in);

	/* Pixel-art filters keep their hard edges when the remaining ratio is a
	 * whole number; everything else is interpolated. */
	if ((n % factor) == 0 && (filter == FILTER_NEAREST || filter >= FILTER_XBRZ2))
		Replicate(image, sw, sh, n / factor, s->out);
	else if (!Bilinear(s, image, sw, sh, s->out, w * n, h * n))
		return (in);

	result.pixels = s->out;
	result.width  = w * n;
	result.height = h * n;
	return (result);
}
