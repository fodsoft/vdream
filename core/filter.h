// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef FILTER_H
#define FILTER_H

#include <stdint.h>

/* CPU image filters over RGBA8 buffers. `out` must hold the scaled size. */

/* Edge-aware antialiasing in the FXAA family, same size in and out. */
void Filter_Fxaa(const uint32_t* src, uint32_t* out, uint32_t width, uint32_t height);

/* EPX/Scale2x edge upscaler. It only copies existing colors, so it never
 * invents new ones. 3x and 4x are derived from it. */
void Filter_Scale2x(const uint32_t* src, uint32_t* out, uint32_t width, uint32_t height);
void Filter_Scale3x(const uint32_t* src, uint32_t* out, uint32_t width, uint32_t height);
void Filter_Scale4x(const uint32_t* src, uint32_t* out, uint32_t width, uint32_t height);

#endif
