// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef SCALER_H
#define SCALER_H

#include "core.h"

#ifdef __cplusplus
extern "C"
{
#endif

	/* Post-process filters over the finished frame. They are separate from the
	 * internal resolution (Core_SetInternalResolution), which makes the console
	 * draw more pixels; here `resolution` is the size multiplier the filter's
	 * output is brought to, and hosts pass Scaler_FilterFactor() so the frame
	 * only grows when the chosen filter is an upscaler:
	 *
	 *   nearest      pixel replication, perfectly sharp
	 *   linear       bilinear
	 *   fxaa         replicated up to 4x, then edge-aware antialiasing at that size
	 *   xbrz2..4     pixel-art edge upscaler (up to the factor named, never more
	 *                than `resolution`), then replicated or interpolated the rest
	 *                of the way
	 *
	 * Resolution 1 with nearest or linear returns the input untouched; the
	 * display then does the stretching. The returned frame stays valid until the
	 * next call. One Scaler per output; not thread safe. */
	typedef struct Scaler Scaler;

	Scaler* Scaler_Create(void);
	void Scaler_Destroy(Scaler* scaler);
	/* The scale a filter produces by itself (xbrz2 = 2, fxaa/linear/nearest = 1).
	 * This, not the internal resolution, is what the frame grows by. */
	uint32_t Scaler_FilterFactor(ScreenFilter filter);
	Frame Scaler_Process(Scaler* scaler, Frame input, ScreenFilter filter, uint32_t resolution);

#ifdef __cplusplus
}
#endif

#endif
