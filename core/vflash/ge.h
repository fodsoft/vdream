// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include <stddef.h>
#include <stdint.h>

/* The ZEVIO 1020's graphics engine (the 3D core co-developed with KOTO),
 * driven through the 0xA8000000 block by command lists in SDRAM. See ge.c
 * for what is known of the list format. */

typedef struct GE
{
	uint8_t* ram; /* SDRAM, based at 0x10000000 */
	uint32_t ram_size;
	uint32_t surface;						/* where the surface's row y = 0 would be (A8 +0x98 holds
											 * the address of row +0x90 >> 16); may lie below RAM */
	int top;								/* +0x90 >> 16: rows above it are not the surface's */
	uint32_t reg[256];						/* registers set by 0x20 commands */
	int clip_x0, clip_y0, clip_x1, clip_y1; /* 0x82 / 0x83 */
	int org_x, org_y;						/* 0x81 */
	int tex_x, tex_y, tex_bpp;				/* 0x87 */
	int pal_x, pal_y, pal_pending;			/* 0x8F-0x94 */
	uint32_t tex_fmt;						/* 0x86 */
	uint32_t unknown[256];					/* opcode (top byte) seen but not handled: count */
	int log;
	int trace;							/* print every command (VFLASH_GETRACE=<frame>) */
	uint32_t sprites, pixels;			/* statistics for VFLASH_GELOG */
	uint32_t lists, fills, calls, tris; /* per-report statistics */
	uint32_t vb;						/* 0x0A vertex buffer */
	int nodepth;						/* VFLASH_NODEPTH: no depth test */
	int no3d;							/* VFLASH_NO3D: skip triangles */
} GE;

void Ge_Run(GE* g, uint32_t list);

/* The engine's 16-bit float: sign (bit 15), exponent (bits 14-9, bias 31),
 * mantissa (bits 8-0, leading 1 implied); 0x0000 reads as 0. The game
 * kernels decode it in software at 0x10A6E658 (Disney Princess), the
 * inverse of the math unit's 20.12 -> 16 converter. VFLASH_HALF=1 goes
 * back to reading it as an IEEE half (for comparison). */
double Ge_F16To(uint16_t h);
uint16_t Ge_F16From(double v);

/* Internal resolution (see ge.c): the engine also draws into a k-times larger
 * shadow of its draw target. k = 1 turns it off and frees the memory. */
void Ge_SetScale(int k);
int Ge_GetScale(void);
/* How the finer pass samples textures: 0 nearest, 1 bilinear, 2 bilinear plus
 * smoothed sprites. The native pass is unchanged: the game reads it back. */
void Ge_SetTextureFilter(int mode);
/* VFLASH_PROF: formats how the triangle batches were dispatched since the last call. */
void Ge_ProfReport(char* out, size_t size);

/* Where the surface at RAM address `addr` (the video engine's layer base, in
 * the engine's 8x8-tile layout) would sit in each shadow: the hi-res pixel
 * array (side 1024 * Ge_GetScale(), BGR555, bit 15 set where the engine has
 * not drawn) and the position of that address in it, in native pixels. */
typedef struct
{
	const uint16_t* px;
	const uint16_t* nat; /* 1024^2: value the engine wrote natively, bit 15 set = written */
	int				x, y;
} GeShadowView;

int Ge_ShadowViews(uint32_t addr, GeShadowView out[3]);

/* Who draws the finer pass: 0 the CPU, 1 the GPU (gpu_ge.h's back end must be open), 2 both,
 * compared. Returns whether the GPU is in use. */
int Ge_SetGpu(int mode);
int Ge_GpuActive(void);
void Ge_GpuCheckReport(char* out, size_t size);

/* ---- free camera (Tools > Free camera) ---- */
void Ge_FreeCamEnable(int on);
int Ge_FreeCamEnabled(void);
void Ge_FreeCamReset(void);
void Ge_FreeCamGet(float* pos3, float* yaw, float* pitch);
void Ge_FreeCamSet(const float* pos3, float yaw, float pitch);
void Ge_FreeCamRotate(float yaw, float pitch);
void Ge_FreeCamMove(float x, float y, float z);

/* ---- geometry capture (debugger) ---- */
typedef struct
{
	float	 p[3]; /* model space: the vertex as stored, times the scale registers */
	float	 w[3]; /* the same carried through the model matrix and translation */
	float	 u, v; /* texture coordinates, 0-1 across the texture */
	uint16_t c;	   /* BGR555 vertex colour */
} GeCapVert;

typedef struct
{
	uint32_t first, tris; /* triangles in the vertex list: 3 vertices each */
	uint8_t	 op;		  /* 0x44 list, 0x40 strip, 0x6F fan */
	int		 tex_x, tex_y, tex_bpp, pal_x, pal_y;
	uint32_t tex_fmt, surface;
	int		 top;
	float	 ysign; /* +1 when the view's y axis points down the screen, -1 when the focal length flips it */
} GeCapDraw;

void Ge_CaptureEnable(int on);
int Ge_CaptureEnabled(void);
void Ge_CaptureFrameStart(void);
uint32_t Ge_CaptureDrawCount(void);
const GeCapDraw* Ge_CaptureDraw(uint32_t i);
const GeCapVert* Ge_CaptureVerts(uint32_t first);
int Ge_CaptureTexture(const GeCapDraw* d, uint32_t* rgba, uint32_t maxPixels, uint32_t* w, uint32_t* h);
