// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef VFLASH_GPU_GE_H
#define VFLASH_GPU_GE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What the graphics engine's finer (internal resolution) pass needs from a GPU
 * back end. The caller (ge.c) works out every number the software rasterizer
 * would use and hands them over; the back end only draws.
 *
 * Targets: three colour surfaces (one per draw target the engine uses), each
 * 1024 * scale square, 16 bits a pixel (BGR555, bit 15 = not drawn yet, as in
 * ge.c's shadow), plus one depth plane and one destination alpha plane shared
 * by all of them, exactly as the software pass shares hz / ha.
 *
 * Calls are queued and run by the back end's own thread; only GpuGe_Read and
 * GpuGe_Sync wait for it. */

#define GPUGE_SLOTS 3

typedef enum
{
	GPUGE_API_OPENGL = 0, /* desktop OpenGL 3.3 core */
	GPUGE_API_GLES	 = 1, /* OpenGL ES 3.0 */
	GPUGE_API_VULKAN = 2,
	GPUGE_API_D3D11	 = 3,
	GPUGE_API_D3D12	 = 4,
	GPUGE_API_COUNT
} GpuGeApi;

/* Names of the graphics cards that can run `api`, one per line (returns how many). */
int GpuGe_ListAdapters(GpuGeApi api, char* out, size_t size);

/* Starts the back end on the card called `adapter` ("" or NULL = the first one).
 * False when no context or shader could be made. */
bool GpuGe_Open(GpuGeApi api, const char* adapter);
void GpuGe_Close(void);
bool GpuGe_IsOpen(void);
/* Name of the card in use, for the log and the overlay. */
const char* GpuGe_DeviceName(void);

/* (Re)creates the targets for `scale` (1..4) and clears them. */
bool GpuGe_SetScale(int scale);
/* Colour of one target back to "not drawn". */
void GpuGe_ClearSlot(int slot);
/* Depth to far, destination alpha to 0. */
void GpuGe_ClearPlanes(void);

/* A decoded texture (w, h powers of two, at most 1024): RGBA8, one byte a channel = r5, g5, b5 and the
 * alpha 0..16 (all zero = transparent). `id` is 0..GPUGE_TEXTURES-1. */
#define GPUGE_TEXTURES 48
void GpuGe_Texture(int id, int w, int h, const uint8_t* rgba);

/* The guest's own pixels under a region (native resolution, BGR555 raw): what a
 * blend onto a pixel nothing has drawn yet mixes with. */
void GpuGe_Backdrop(int x0, int y0, int w, int h, const uint16_t* px);

typedef struct
{
	int slot;
	int x0, y0, x1, y1; /* pixels of the target, x1 / y1 exclusive, already clipped */
	int top;			/* rows above it are not drawn */
	uint32_t color;		/* the 16 bits written */
} GpuFill;
void GpuGe_Fill(const GpuFill* f);

/* A depth-only rectangle: `depth` is the camera distance every pixel gets. */
void GpuGe_DepthFill(int x0, int y0, int x1, int y1, float depth);

typedef struct
{
	int slot, scale, top;
	int x0, y0, x1, y1; /* rectangle of target pixels to draw, x1 / y1 exclusive, clipped */
	int ox, oy;			/* target pixel of the sprite's texel (0, 0) */
	int tex, wm, hm;	/* texture id (-1 = flat colour) and its size - 1 */
	int u0, v0;			/* texel at the sprite's top-left */
	int w, h;			/* sprite size in texels (for the smoothing's edge clamp) */
	int smooth, tint, t4444, da, sdepth, zenable;
	uint32_t flat, cw;
	float sz;
	int blend_on, need_dst;
	uint32_t blend_k;
} GpuSprite;
void GpuGe_Sprite(const GpuSprite* s);

typedef struct
{
	int slot, scale, top;
	int x0, y0, x1, y1; /* union of the triangles' boxes, x1 / y1 exclusive */
	int tex, wm, hm;	/* texture id (-1 = vertex colour) */
	int filter;			/* 0 nearest, 1 bilinear */
	int litfog, fog;
	float fs, fe;
	uint32_t fogcol;
	int ztest, zwrite, a4444;
	int blend_on, need_dst;
	uint32_t blend_k;
} GpuTriState;

/* Per triangle: 8 vec4 = 32 floats, see gpu_gl.c. */
#define GPUGE_TRI_FLOATS 32
void GpuGe_Tris(const GpuTriState* st, const float* tris, int count);

/* Hands everything queued so far to the back end's thread without waiting, so the card draws while
 * the emulation goes on. */
void GpuGe_Flush(void);
/* Waits for everything queued so far to have been drawn. */
void GpuGe_Sync(void);
/* Rows [row0, row1) and columns [col0, col1) (target pixels) of one target into dst (side 1024 * scale,
 * 16 bit, row stride = side). A back end may write more than the rectangle, never less. */
void GpuGe_Read(int slot, uint16_t* dst, int row0, int row1, int col0, int col1);

/* One graphics API. Every function follows the GpuGe_ function of the same name. */
typedef struct GpuGeBackend
{
	int (*list_adapters)(GpuGeApi api, char* out, size_t size);
	bool (*open)(GpuGeApi api, const char* adapter);
	void (*close)(void);
	bool (*is_open)(void);
	const char* (*device_name)(void);
	bool (*set_scale)(int scale);
	void (*clear_slot)(int slot);
	void (*clear_planes)(void);
	void (*texture)(int id, int w, int h, const uint8_t* rgba);
	void (*backdrop)(int x0, int y0, int w, int h, const uint16_t* px);
	void (*fill)(const GpuFill* f);
	void (*depth_fill)(int x0, int y0, int x1, int y1, float depth);
	void (*sprite)(const GpuSprite* s);
	void (*tris)(const GpuTriState* st, const float* tris, int count);
	void (*sync)(void);
	void (*read)(int slot, uint16_t* dst, int row0, int row1, int col0, int col1);
	void (*flush)(void);
} GpuGeBackend;

const GpuGeBackend* GpuGl_Backend(void);
const GpuGeBackend* GpuVk_Backend(void);
const GpuGeBackend* GpuD3d11_Backend(void);
const GpuGeBackend* GpuD3d12_Backend(void);

#endif
