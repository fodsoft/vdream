// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Graphics engine command lists: see ge.h.
 *
 * A list is a Run of 32-bit words; the top byte is the opcode. Worked out
 * so far from the lists a BOOT.BIN kernel builds (its list builders sit at
 * 0x10A35xxx in Dingo Rallye's kernel):
 *   0x08000000 a b   a chunk: its commands Run from a (the next word) up to
 *                    b, where the next chunk's header is
 *   0x1400FD01       end of list (reported to the CPU as status 0xFD08)
 *   0x20RRnnnn v...  set n 16-bit registers from RR, two to a word, low first
 *   0x81yyyxxx       drawing origin (12-bit y, 12-bit x)
 *   0x82yyyxxx       Clip rectangle top-left
 *   0x83yyyxxx       Clip rectangle bottom-right
 *   0xD3000003 p s c Fill a rectangle at p = y << 16 | x, size s = h << 16 | w,
 *                    with colour c (BGR555)
 * The surface is 1024 pixels wide, 16 bits a pixel, stored in 8x8 tiles of
 * 128 bytes (16 KB per row of tiles) - so the video engine's three display
 * buffers at (0,480), (512,480) and (512,240) sit at 0x100C0000, 0x100C2000
 * and 0x1004A000. A8 +0x98 is the address of row +0x90 >> 16 (the kernel
 * sets row 240 = 0x10048000, a game row 128 = 0x10010000: the same layout);
 * g->surface is where row 0 would be. That row is the surface's top Edge:
 * the kernel's first list fills (0,0) 512x240, which must not reach the
 * RAM below 0x10048000. */
#include "envcache.h"
#include "platform.h"
#include "threads.h"
#include "trace.h"
#include "ge.h"
#include "jit.h"
#include "gpu_ge.h"
#include "log.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

#define RAM_BASE 0x10000000u

static uint32_t rd(GE* g, uint32_t a)
{
	uint32_t o = a - RAM_BASE, v = 0;
	if (o < g->ram_size - 3)
		memcpy(&v, g->ram + o, 4);
	return v;
}

static void wr(GE* g, uint32_t a, uint32_t v)
{
	uint32_t o = a - RAM_BASE;
	if (o < g->ram_size - 3)
		memcpy(g->ram + o, &v, 4);
}

/* ---- internal resolution ------------------------------------------------
 * With a scale k > 1 every Fill, Sprite and triangle is drawn twice: into the
 * guest's RAM as always (the game reads that surface back, so it must stay
 * exactly what the real engine would leave there) and again into a "shadow"
 * of the draw target that is k times larger in each direction. Triangles go
 * through the same rasterizer with their projected vertices multiplied by k,
 * so edges, depth and texture sampling are resolved on the finer grid: this
 * is what an emulator's internal resolution is, as opposed to stretching the
 * finished frame. The video engine then takes the shadow wherever it agrees
 * with the native picture (Ge_ShadowFor / Ge_BlockMatches) and the native
 * pixel everywhere else, so anything the game did to the surface behind the
 * engine's back (CPU writes, copies) simply stays at native detail. */
#define SHADOW_SLOTS 3
static int hk = 1; /* scale requested by the front-end */
/* per thread: workers draw different passes of different bands at once */
static THREAD_LOCAL int pk = 1; /* scale of the pass being drawn: 1 = guest RAM */
static struct
{
	uint32_t surface; /* the draw target's row-0 address (GE.surface) */
	uint16_t* px;	  /* (1024*hk)^2 BGR555 */
	uint16_t* nat;	  /* 1024^2: the value the engine itself last wrote into the native surface at each pixel */
	uint64_t used;	  /* LRU stamp */
		uint8_t dirty[1024]; /* native rows whose px / nat differ from the blank state */
} shadow[SHADOW_SLOTS];
static THREAD_LOCAL int natslot = -1; /* slot NatMark records into during the native pass, -1 = none */
static THREAD_LOCAL int cur = -1;	  /* slot of the draw target the hi-res pass writes */
static float* hz;	 /* hi-res depth, same layout as zbuf */
static uint8_t* ha;
static uint64_t stamp;

/* ---- GPU finer pass ---------------------------------------------------------
 * With a GPU renderer open (Ge_SetGpu) the finer pass of fills, sprites and
 * triangles is recorded for gpu_ge.h's back end instead of being rasterized
 * here; the shadow's pixels are read back when the video engine asks for them
 * (Ge_ShadowViews). The native pass is untouched. gpu_check (VFLASH_GPUCHECK=1)
 * runs both and compares them. */
static int gpu_on, gpu_check, gpu_scale;
static struct
{
	int dirty, r0, r1, c0, c1; /* native rows and columns drawn since the last read-back */
} gpu_slot[3];
static struct
{
	uint64_t both, covered, off1, offN, reads;
} gpu_stat;
static void GpuReset(void);
static void GeGpuFill(GE* g, int slot, int x0, int y0, int w, int h, uint16_t c);
static void GpuDepthFill(GE* g, int x0, int y0, int w, int h, float depth);
static void GpuFlush(int slot);
static void GpuTouch(int slot, int x0, int x1, int y0, int y1);

static void ShadowFree(void)
{
	for (int i = 0; i < SHADOW_SLOTS; i++)
	{
		free(shadow[i].px);
		free(shadow[i].nat);
		shadow[i].px  = NULL;
		shadow[i].nat = NULL;
	}
	free(hz);
	free(ha);
	hz = NULL;
	ha = NULL;
	cur = -1;
	GpuReset();
}

static int hiFilter = 1; /* hi-res pass: 0 nearest, 1 bilinear, 2 bilinear and smoothed sprites */


void Ge_SetTextureFilter(int mode)
{
	hiFilter = mode < 0 ? 0 : mode > 2 ? 2 : mode;
}



void Ge_SetScale(int k)
{
	if (k < 1)
		k = 1;
	if (k > 4)
		k = 4;
	if (k == hk)
		return;
	ShadowFree();
	hk = k;
}

int Ge_GetScale(void)
{
	return hk;
}

/* Picks (allocating if needed) the shadow of the draw target `g` points at. */
static int ShadowSelect(GE* g)
{
	size_t dim = 1024u * (size_t)hk, count = dim * dim;
	int	   best = 0;

	if (gpu_on && gpu_scale != hk)
	{
		if (GpuGe_SetScale(hk))
			gpu_scale = hk;
		else
		{
			Log_Warn("Gpu", "The GPU could not make its x%d targets, drawing the finer pass on the CPU", hk);
			gpu_on = 0;
		}
	}
	if (!hz && (!gpu_on || gpu_check))
	{
		hz = (float*)malloc(count * sizeof(float));
		ha = (uint8_t*)calloc(count, 1);
		if (!hz || !ha)
		{
			ShadowFree();
			hk = 1;
			return -1;
		}
		for (size_t i = 0; i < count; i++)
			hz[i] = 1e30f;
	}
	for (int i = 0; i < SHADOW_SLOTS; i++)
	{
		if (shadow[i].px && shadow[i].surface == g->surface)
		{
			shadow[i].used = ++stamp;
			return i;
		}
	}
	for (int i = 1; i < SHADOW_SLOTS; i++)
	{
		/* an unused slot first, then the least recently drawn one */
		if (!shadow[best].px)
			break;
		if (!shadow[i].px || shadow[i].used < shadow[best].used)
			best = i;
	}
	if (!shadow[best].px)
	{
		shadow[best].px	 = (uint16_t*)malloc(count * sizeof(uint16_t));
		shadow[best].nat = (uint16_t*)calloc(1024u * 1024u, sizeof(uint16_t));
		if (shadow[best].px && shadow[best].nat)
			for (size_t i = 0; i < count; i++)
				shadow[best].px[i] = 0x8000; /* bit 15 = not drawn by the engine */
		else
		{
			free(shadow[best].px);
			free(shadow[best].nat);
			shadow[best].px = shadow[best].nat = NULL;
		}
	}
	if (!shadow[best].px)
		return -1;
	if (shadow[best].surface != g->surface)
	{
		/* a different draw target takes the slot over: nothing in it is valid */
		/* only the rows the previous target touched differ from the blank state */
		uint64_t t0 = PROF_BEGIN();

		for (int r = 0; r < 1024; r++)
			if (shadow[best].dirty[r])
			{
				uint16_t* row = shadow[best].px + (size_t)r * (size_t)hk * dim;

				for (size_t i = 0; i < (size_t)hk * dim; i++)
					row[i] = 0x8000;
				memset(shadow[best].nat + (size_t)r * 1024, 0, 1024u * sizeof(uint16_t));
				shadow[best].dirty[r] = 0;
			}
		PROF_END(PROF_GE_SHADOW, t0);
		if (gpu_on)
		{
			GpuGe_ClearSlot(best);
			gpu_slot[best].dirty = 0;
		}
	}
	shadow[best].surface = g->surface;
	shadow[best].used	 = ++stamp;
	return best;
}

/* Native pass: remember what the engine wrote at (x, y). The video engine only
 * trusts the hi-res shadow of a pixel while the surface still holds exactly
 * that value; anything else (the CPU, a DMA, a copy) has replaced it. */
static inline void NatMark(int x, int y, uint16_t c)
{
	if (natslot >= 0 && pk == 1 && x >= 0 && x < 1024 && y >= 0 && y < 1024)
	{
		shadow[natslot].nat[(size_t)y * 1024 + (size_t)x] = (uint16_t)((c & 0x7FFF) | 0x8000);
		shadow[natslot].dirty[y] = 1;
	}
}

static uint16_t* NatPx(GE* g, int x, int y);

/* A shadow pixel nothing has drawn yet starts as the guest's pixel it covers
 * (the hi-res pass runs before the native one, so that is still the backdrop):
 * blended draws then mix with the real background instead of with black. */
static uint16_t* HiPx(GE* g, int x, int y)
{
	size_t dim = 1024u * (size_t)pk;
	uint16_t* p;

	if (cur < 0 || x < 0 || (size_t)x >= dim || y < g->top * pk || (size_t)y >= dim)
		return NULL;
	p = shadow[cur].px + (size_t)y * dim + (size_t)x;
	if (*p & 0x8000)
	{
		const uint16_t* backdrop = NatPx(g, x / pk, y / pk);

		shadow[cur].dirty[y / pk] = 1;

		if (backdrop)
		{
			uint16_t* stamp_ = &shadow[cur].nat[(size_t)(y / pk) * 1024 + (size_t)(x / pk)];

			*p = *backdrop;
			/* the guest pixel stays as it is where the native pass draws
			 * nothing: the block is still the engine's, edges included */
			if (!*stamp_)
				*stamp_ = (uint16_t)((*backdrop & 0x7FFF) | 0x8000);
		}
	}
	return p;
}

/* Depth / destination alpha of the pass in progress. */
#define ZDIM (1024 * pk)
#define ZAT(x, y) (pk > 1 ? &hz[(size_t)(y) * (size_t)ZDIM + (size_t)(x)] : &zbuf[(y) * 1024 + (x)])
#define AAT(x, y) (pk > 1 ? &ha[(size_t)(y) * (size_t)ZDIM + (size_t)(x)] : &abuf[(y) * 1024 + (x)])

/* The guest's surface in RAM, whichever pass is running. Textures and
 * palettes are always read from here: they are guest data, and the shadow
 * (which has no palette rows and no uploaded textures) is only a draw target. */
static uint16_t* NatPx(GE* g, int x, int y)
{
	if (x < 0 || x > 1023 || y < g->top)
		return NULL;
	uint32_t a = g->surface + (uint32_t)(y >> 3) * 16384 + (uint32_t)(x >> 5) * 512 + (uint32_t)(y & 7) * 64 +
				 (uint32_t)(x & 31) * 2;
	uint32_t o = a - RAM_BASE;
	return o < g->ram_size - 1 ? (uint16_t*)(g->ram + o) : NULL;
}

static uint16_t* Px(GE* g, int x, int y)
{
	return pk > 1 ? HiPx(g, x, y) : NatPx(g, x, y);
}

/* VFLASH_GEWATCH=x,y: report every write to that surface pixel. */
static int watch_x = -1, watch_y = -1;
static const char* watch_what;
static uint32_t watch_pc;
/* for the unknown-op log: the list being Run and the previous command word */
static uint32_t cur_list, prev_w, prev_pc;

static void Watch(GE* g, int x, int y, uint16_t c)
{
	if (x == watch_x && y == watch_y)
		TRACE(TRACE_GFX, "[GEW] (%d,%d) = %04X by %s at %08X\n", x, y, c, watch_what, watch_pc);
	(void)g;
}

/* Depth of what the 3D path last drew at each surface pixel;
 * a Fill clears it. Where the engine keeps its own depth is not known. */
static float zbuf[1024 * 1024];
static uint8_t abuf[1024 * 1024]; /* destination alpha, see C555(); fills clear it */
/* Sprite depth. A Sprite's attribute word (the f16 after its header) is its
 * depth as 1/z - bigger is nearer - in the same buffer as the 3D: every Sprite
 * pixel writes z = 1/attr there, and with depth testing on (0x1E bit 15) is only
 * drawn if that is not farther than what is there. Found 2026-09-27:
 *   Multisports' menu draws its labels (512, 170.5) and then glass bars (170.5,
 *   palette alpha 0xE) over them - the bars now stay behind;
 *   Cars' timer (25.1 -> z 0.04) is drawn with depth off before a checkered
 *   banner at z 0.98, which the hardware video shows behind the timer;
 *   the Cars help panel (0x4738) no longer covers its text (0x474D), and Bratz's
 *   "Confirm" button (hardware video) appears.
 * Dingo's title backgrounds (512/1024) do not hide its 3D characters (a depth
 * clear follows them). VFLASH_SPRD=0 turns Sprite depth off. */
static int sprd = -1;
/* 0x88000000 | m: m = 2 turns blending on; 0x8D000000 | k: the blend factor
 * per channel (0xFFFFFF Opaque). Cars fades its logos with a full-screen
 * white Sprite under 88000002 + 8D000000..8DFFFFFF; Disney Princess draws its
 * text with 8DFCFCFC. The texture's own alpha (4444 formats) applies on top. */
static uint32_t blend, blend_k = 0xFFFFFF;

/* Write a Texel/colour: c = BGR555 | alpha << 16, alpha 1-16 (16 = Opaque). */
static uint16_t BlendPx(uint16_t dst, uint32_t c)
{
	int al = (int)(c >> 16 & 31);
	if (al == 0 || al > 16)
		al = 16;
	int on = (blend & 3) == 2;
	if (al == 16 && (!on || blend_k == 0xFFFFFF))
		return (uint16_t)c;
	int r = 0;
	for (int k = 0; k < 3; k++)
	{
		int f = al * 255 * 16; /* weight, of 16*255*16 */
		if (on)
			f = al * (int)(blend_k >> (8 * k) & 255) * 16;
		int a = dst >> (5 * k) & 31, b = (int)(c >> (5 * k)) & 31;
		r |= ((b * f + a * (16 * 255 * 16 - f)) / (16 * 255 * 16)) << (5 * k);
	}
	return (uint16_t)r;
}

/* 0x1E000000 | m: bit 15 turns depth testing (and writing) on. Dingo
 * Rallye's race draws its sky dome round the camera with it off (0x4230)
 * and the world with it on (0xE230); the menus' 3D uses 0x8030. */
static int zenable = 1;
/* 0x1C: render mode (EXPERIMENT, VFLASH_CULL) */
static uint32_t reg1c = 0x6760;
/* 0x85 ... 0x96 around a 0xD3 Fill: the Fill clears the depth buffer over
 * the viewport instead (its rectangle is relative to the Clip's top-left).
 * Both Dingo Rallye's menus and race do 85078100, D3 (0,0) 512x240 with
 * 0x3A00/0x38E8 (a far depth), 96000000 once a frame. */
static int zfill;

/* Clipped like everything else: Dingo Rallye's menu frame fills (0,0) 512x240
 * with 0x38E8 under a (512,480)-(1023,719) Clip, and once it moves the
 * surface's top up to row 128 (+0x98 = 0x10010000) that Fill would land on
 * the ROM kernel's RAM. */
static void FillPass(GE* g, int x0, int y0, int w, int h, uint16_t c);

static void Fill(GE* g, int x0, int y0, int w, int h, uint16_t c)
{
	int slot = hk > 1 ? ShadowSelect(g) : -1;

	if (slot >= 0 && gpu_on)
		GeGpuFill(g, slot, x0, y0, w, h, c);
	if (slot >= 0 && (!gpu_on || gpu_check))
	{
		cur = slot;
		pk	= hk;
		FillPass(g, x0 * pk, y0 * pk, w * pk, h * pk, c);
	}
	pk		= 1;
	natslot = slot;
	FillPass(g, x0, y0, w, h, c);
	natslot = -1;
}

static void FillRowSlow(GE* g, int y, int xa, int xb, uint16_t c)
{
	for (int x = xa; x < xb; x++)
	{
		uint16_t* p = Px(g, x, y);
		if (p)
		{
			*p = c;
			if (y < ZDIM)
			{
				*ZAT(x, y) = 1e30f;
				*AAT(x, y) = 0;
			}
			if (pk == 1)
			{
				Watch(g, x, y, c);
				NatMark(x, y, c);
			}
		}
	}
}

/* Unaligned 64-bit store. memcpy of a constant size is what portable code would use, but the
 * fortified libc turns it into a checked call when the target is a known array. */
#if defined(__GNUC__)
typedef uint64_t __attribute__((may_alias, aligned(1))) Store64;
#	define STORE64(p, v) (*(Store64*)(p) = (v))
#else
#	define STORE64(p, v) memcpy((p), &(v), 8)
#endif

/* n 16-bit pixels of colour c, four to a store (dst may be unaligned). */
static inline void FillU16(uint8_t* dst, uint16_t c, int n)
{
	const uint64_t pat = (uint64_t)c * 0x0001000100010001ull;
	int i			   = 0;

	for (; i + 4 <= n; i += 4)
		STORE64(dst + 2 * i, pat);
	for (; i < n; i++)
		memcpy(dst + 2 * i, &c, 2);
}

/* n depths of value v, four to two stores. */
static inline void FillF32(float* z, int n, float v)
{
	uint32_t bits;
	uint64_t pat;
	int i = 0;

	memcpy(&bits, &v, 4);
	pat = (uint64_t)bits | (uint64_t)bits << 32;
	for (; i + 4 <= n; i += 4)
	{
		STORE64(z + i, pat);
		STORE64(z + i + 2, pat);
	}
	for (; i < n; i++)
		z[i] = v;
}

/* Native pass: a surface row is made of 32-pixel runs that are contiguous in
 * memory, so each run is written at once. A run that is not entirely inside
 * RAM goes through the per-pixel path, which decides pixel by pixel. */
static void FillRow(GE* g, int y, int xa, int xb, uint16_t c)
{
	if (pk != 1 || watch_x >= 0 || y < 0 || y >= 1024)
	{
		FillRowSlow(g, y, xa, xb, c);
		return;
	}
	if (y < g->top)
		return;
	if (xa < 0)
		xa = 0;
	if (xb > 1024)
		xb = 1024;
	for (int x = xa; x < xb;)
	{
		int n		= ((x | 31) + 1 < xb ? (x | 31) + 1 : xb) - x;
		uint32_t a	= g->surface + (uint32_t)(y >> 3) * 16384 + (uint32_t)(x >> 5) * 512 + (uint32_t)(y & 7) * 64 +
					 (uint32_t)(x & 31) * 2;
		uint32_t o	= a - RAM_BASE;

		if (o < g->ram_size && (uint64_t)o + 2u * (uint64_t)(n - 1) < (uint64_t)g->ram_size - 1)
		{
			FillU16(g->ram + o, c, n);
			FillF32(&zbuf[y * 1024 + x], n, 1e30f);
			memset(&abuf[y * 1024 + x], 0, (size_t)n);
			if (natslot >= 0)
			{
				uint16_t mark = (uint16_t)((c & 0x7FFF) | 0x8000);

				for (int i = 0; i < n; i++)
					shadow[natslot].nat[(size_t)y * 1024 + (size_t)(x + i)] = mark;
				shadow[natslot].dirty[y] = 1;
			}
		}
		else
			FillRowSlow(g, y, x, x + n, c);
		x += n;
	}
}

static void FillPass(GE* g, int x0, int y0, int w, int h, uint16_t c)
{
	int x1 = x0 + w, y1 = y0 + h;
	if (g->clip_x1 || g->clip_y1)
	{
		if (x0 < g->clip_x0 * pk)
			x0 = g->clip_x0 * pk;
		if (y0 < g->clip_y0 * pk)
			y0 = g->clip_y0 * pk;
		if (x1 > (g->clip_x1 + 1) * pk)
			x1 = (g->clip_x1 + 1) * pk;
		if (y1 > (g->clip_y1 + 1) * pk)
			y1 = (g->clip_y1 + 1) * pk;
	}
	for (int y = y0; y < y1; y++)
		FillRow(g, y, x0, x1, c);
}

/* A Texel of the current texture as a BGR555 colour; returns 0 for a
 * transparent one, else colour | 0x10000. Transparent is bit 15 set (as for
 * the video engine's palette) or 0x0000: Dingo Rallye's menu icons sit in
 * 0xFFFF, its banner's outside is index 0 = 0x968D, while other palettes
 * hold real colours at index 0. A texture is a
 * region of the (tiled) surface itself, from the 0x87 position: 16 bpp
 * texels are surface pixels, 8 bpp pack two and 4 bpp four to a pixel (low
 * bits first) - so a 512-wide 8 bpp texture spans 256 surface pixels. Its
 * size is 0x86 bits 2-0 / 5-3 (log2(size / 8)); coordinates wrap. The
 * palette is a row of surface pixels at the last 0x8F-0x94 position. */
/* A BGR555 Texel: bit 15 is transparent. 0x0000 is opaque black: the Dingo
 * family's menu labels and Bratz's title are drawn in it and vanished when it
 * counted as transparent. */
static uint32_t C555(uint16_t p)
{
	return !(p & 0x8000) ? p | 0x100000u : 0;
}

/* Destination alpha. Every Sprite / triangle pixel leaves the alpha of what it
 * drew (1-16) when that came from a 4444 texture, 0 otherwise; fills clear it.
 * Under 0x88 = 0x42 (blending + bit 6) a Sprite with a non-4444 texture takes
 * its alpha from there instead of the Texel: Bratz's menu draws white 4444
 * swirls, then a grey gradient "glint" over the same 128x128 - on hardware the
 * glint only shows inside the swirls, tinted by its colour word (gold -> purple,
 * animating; video). Kept apart from the pixels because bit 15 of the surface is
 * the video engine's transparency. VFLASH_DSTA=0 disables. */

static uint32_t Opaque(uint16_t* c)
{
	return c ? C555(*c) : 0;
}

/* Texture format 0x86 bit 8: palette entries (or 16 bpp texels) are 4444
 * with alpha in the top nibble (Disney Princess's text: white with an alpha
 * ramp; Dingo Rallye's blob shadow: black with one) instead of BGR555 with
 * bit 15 = transparent. Returns BGR555 | alpha (1-16) << 16, 0 = invisible. */
static int argb_order = -1;
static int filter_on  = -1;
static void WarmOptions(void);

static uint32_t Argb4444(uint16_t v)
{
	if (argb_order < 0)
		WarmOptions();
	int order = argb_order;
	int a	  = v >> 12;
	if (!a)
		return 0;
	/* Not inverted under 0x88 bit 6: that bit is set on nearly every draw (0x40 is
	 * the normal state, 0x42 = blending on) - reading the nibble as transparency
	 * there made Bratz's parchment menu and clothes display see-through. Open:
	 * Multisports' menu bars (4 bpp, palette 0FFF..EFFF, mostly E, 0x42) cover
	 * their labels, which are drawn before them. */
	int c0 = v & 15, c1 = v >> 4 & 15, c2 = v >> 8 & 15; /* low nibble first */
	int r = order ? c2 : c0, b = order ? c0 : c2;
	uint32_t bgr = (uint32_t)((r << 1 | r >> 3) | (c1 << 1 | c1 >> 3) << 5 | (b << 1 | b >> 3) << 10);
	return bgr | (uint32_t)(a + 1) << 16;
}

static uint32_t TexColour(GE* g, uint16_t* p)
{
	if (!p)
		return 0;
	if (g->tex_fmt & 0x100)
		return Argb4444(*p);
	return Opaque(p);
}

static uint32_t PalColour(GE* g, int i)
{
	return TexColour(g, NatPx(g, g->pal_x + i, g->pal_y));
}

static uint32_t Texel(GE* g, int u, int v)
{
	int w = 8 << (g->tex_fmt & 7), h = 8 << (g->tex_fmt >> 3 & 7);
	u &= w - 1;
	v &= h - 1;
	uint16_t* p;
	switch (g->tex_bpp)
	{
		case 4:
			p = NatPx(g, g->tex_x + (u >> 2), g->tex_y + v);
			return p ? PalColour(g, *p >> ((u & 3) * 4) & 15) : 0;
		case 8:
			p = NatPx(g, g->tex_x + (u >> 1), g->tex_y + v);
			return p ? PalColour(g, *p >> ((u & 1) * 8) & 255) : 0;
		default:
			return TexColour(g, NatPx(g, g->tex_x + u, g->tex_y + v));
	}
}

/* 0xC8ffnnnn: a Sprite. f bit 0 = texture coordinates follow, bit 2 = a
 * colour follows (0x10A34A10). Words: attributes, y << 16 | x (signed,
 * from the origin), h << 16 | w, [v << 16 | u], [colour]. */
/* Bilinear mix of four Texels (c[0] c[1] / c[2] c[3]) at fraction (du, dv);
 * next to a transparent one the nearest Texel is taken instead. */
static uint32_t Mix4(const uint32_t c[4], float du, float dv)
{
	if (!c[0] || !c[1] || !c[2] || !c[3])
		return c[(du >= 0.5f) + 2 * (dv >= 0.5f)];
	float wt[4]	 = {(1 - du) * (1 - dv), du * (1 - dv), (1 - du) * dv, du * dv};
	uint32_t out = 0;
	float al	 = 0;
	for (int k = 0; k < 3; k++)
	{
		float acc = 0;
		for (int i = 0; i < 4; i++)
			acc += wt[i] * (float)(c[i] >> (5 * k) & 31);
		out |= (uint32_t)(acc + 0.5f) << (5 * k);
	}
	for (int i = 0; i < 4; i++)
		al += wt[i] * (float)(c[i] >> 16 & 31);
	return out | (uint32_t)(al + 0.5f) << 16;
}

static void TexSetup(GE* g);
static void TexOff(void);
static uint32_t TexGet(GE* g, int u, int v);

#define PARALLEL_MIN_PIXELS 12000
static int TextureTouched(GE* g, int x0, int y0, int x1, int y1);

typedef struct
{
	GE* g;
	uint32_t f, cw, pc;
	int x0, y0, w, h, xs, ys, u0, v0;
	int sdepth, tint, t4444, da, slot;
	float sz;
	uint32_t pixels;
	SpinLock lock;
	int gpu; /* the finer pass is drawn by the GPU */
} SpriteJob;
static void GeGpuSprite(const SpriteJob* j);

static uint32_t SpriteNative(SpriteJob* j, int ya, int yb);

/* Native rows ya..yb-1 of the sprite, finer pass first. */
static void SpriteRows(SpriteJob* j, int ya, int yb)
{
	GE* g			   = j->g;
	const uint32_t f   = j->f, cw = j->cw;
	const int x0 = j->x0, y0 = j->y0, w = j->w, h = j->h, xs = j->xs, u0 = j->u0, v0 = j->v0;
	const int sdepth = j->sdepth, tint = j->tint, t4444 = j->t4444, da = j->da, slot = j->slot;
	const float sz	 = j->sz;
	uint32_t counted = 0;

	for (int pass = 0; pass < (slot >= 0 ? 2 : 1); pass++)
	{
		const int hiPass = slot >= 0 && pass == 0;
		if (hiPass && j->gpu)
			continue;
		int K;
		int lx = -1, ly = -1;
		uint32_t texel = 0;
		uint32_t near_[3][3];
		const int smooth = hiPass && (f & 1) && hiFilter == 2;

		pk		= hiPass ? hk : 1;
		cur		= hiPass ? slot : cur;
		natslot = hiPass ? -1 : slot;
		K		= pk;
		if (!hiPass)
		{
			counted += SpriteNative(j, ya, yb);
			continue;
		}
	for (int hy = ya * K; hy < yb * K; hy++)
		for (int hx = xs * K; hx < w * K; hx++)
		{
			int x = hx / K, y = hy / K;
			uint32_t c;
			uint16_t* p;
			if (x != lx || y != ly)
			{
				texel = (f & 1) ? TexGet(g, u0 + x, v0 + y) : (rd(g, j->pc + 16) & 0xFFFF) | 0x100000u;
				lx	  = x;
				ly	  = y;
				if (smooth)
					for (int j = 0; j < 3; j++)
						for (int i = 0; i < 3; i++)
						{
							int tx = x + i - 1, ty = y + j - 1;

							tx			= tx < 0 ? 0 : tx >= w ? w - 1 : tx;
							ty			= ty < 0 ? 0 : ty >= h ? h - 1 : ty;
							near_[j][i] = TexGet(g, u0 + tx, v0 + ty);
						}
			}
			c = texel;
			if (smooth && c)
			{
				/* where inside the Texel this sub-pixel sits, from -0.5 to 0.5 */
				float fx = ((float)(hx % K) + 0.5f) / (float)K - 0.5f, fy = ((float)(hy % K) + 0.5f) / (float)K - 0.5f;
				int ox = fx < 0 ? 0 : 1, oy = fy < 0 ? 0 : 1;
				uint32_t q[4] = {near_[oy][ox], near_[oy][ox + 1], near_[oy + 1][ox], near_[oy + 1][ox + 1]};

				c = Mix4(q, fx < 0 ? fx + 1.0f : fx, fy < 0 ? fy + 1.0f : fy);
			}
			if (c && (p = Px(g, x0 * K + hx, y0 * K + hy)))
			{
				int yy = y0 * K + hy, xx = x0 * K + hx;
				int in = yy >= 0 && yy < ZDIM && xx >= 0 && xx < ZDIM;
				if (sdepth && in)
				{
					float* zp = ZAT(xx, yy);
					if (zenable && sz > *zp)
						continue;
					*zp = sz;
				}
				if (da)
				{
					int a = in ? *AAT(xx, yy) : 0;
					if (!a)
						continue;
					c = (c & 0x7FFFu) | (uint32_t)a << 16;
				}
				if (tint)
				{
					uint32_t o = c & ~0x7FFFu;
					for (int k = 0; k < 3; k++)
						o |= ((c >> (5 * k) & 31) * (cw >> (8 * k) & 255) / 255) << (5 * k);
					c = o;
				}
				if (in && !da)
					*AAT(xx, yy) = t4444 ? (uint8_t)(c >> 16 & 31) : 0;
				*p = BlendPx(*p, c);
				if (pk == 1)
				{
					counted++;
					Watch(g, x0 + x, y0 + y, *p);
					NatMark(xx, yy, *p);
				}
			}
		}
	}
	pk		= 1;
	natslot = -1;
	SpinLock_Lock(&j->lock);
	j->pixels += counted;
	SpinLock_Unlock(&j->lock);
}

static void SpriteChunk(uint32_t begin, uint32_t end, void* user)
{
	SpriteJob* j = (SpriteJob*)user;

	SpriteRows(j, j->ys + (int)begin, j->ys + (int)end);
}

/* ---- depth drawn as colour ----
 *
 * The depth buffer is a region of the surface, the one the 0x85 depth clear
 * (0,0) 512x240 under a display buffer's clip fills, and a game can draw
 * colour into it. The Dingo family's and Bratz's loading screens draw the
 * "Loading" lettering (opaque around transparent letters) with the clip at
 * (0,0)-(511,239), then the scrolling rainbow strip into the display buffer
 * with the depth test on: the lettering's texels are very near as depths, so
 * the rainbow shows only through the letters. Without this the rainbow
 * covered the whole box. Our depth is the float zbuf in display-buffer
 * coordinates, and the region lies above the surface's top (no colour memory
 * behind it), so a Sprite drawn with the clip inside the last depth clear's
 * rectangle sets zbuf at (x, y) + the origin that clear was made under, each
 * Texel taken as the f16 inverse depth it is. From FlashEm. VFLASH_ZALIAS=0
 * turns it off. */
static int zal_ox = -1, zal_oy, zal_w, zal_h;

static int ZalOn(void)
{
	static int on = -1;

	if (on < 0)
		on = !getenv("VFLASH_ZALIAS") || atoi(getenv("VFLASH_ZALIAS"));
	return on;
}

static int ZalActive(const GE* g)
{
	return zal_ox >= 0 && (zal_ox | zal_oy) && !g->clip_x0 && !g->clip_y0 && g->clip_x1 < zal_w &&
		   g->clip_y1 < zal_h && g->clip_y1 < g->top && ZalOn();
}

static void ZalSprite(GE* g, uint32_t f, uint32_t pc, int x0, int y0, int w, int h, int xs, int ys, int u0, int v0)
{
	const uint32_t flat = (rd(g, pc + 16) & 0xFFFF) | 0x100000u;
	const int slot		= hk > 1 ? ShadowSelect(g) : -1;
	const int dim		= 1024 * hk;
	uint32_t last_c		= 0;
	float z				= 1e30f;
	uint32_t pixels		= 0;

	for (int y = ys; y < h; y++)
	{
		int run_x = 0, run_n = 0, Y = y0 + y + zal_oy;
		float run_z = 0;

		for (int x = xs; x < w; x++)
		{
			int X;
			uint32_t c = (f & 1) ? TexGet(g, u0 + x, v0 + y) : flat;

			if (!c || x0 + x < 0 || y0 + y < 0 || x0 + x >= zal_w || y0 + y >= zal_h)
				continue;
			X = x0 + x + zal_ox;
			if (X >= 1024 || Y >= 1024)
				continue;
			if (c != last_c)
			{
				double inverse = Ge_F16To((uint16_t)c);

				z	   = inverse > 0 ? (float)(1.0 / inverse) : 1e30f;
				last_c = c;
			}
			zbuf[Y * 1024 + X] = z;
			pixels++;
			if (slot >= 0 && hz)
				for (int j = 0; j < hk; j++)
					FillF32(&hz[(size_t)(Y * hk + j) * (size_t)dim + (size_t)(X * hk)], hk, z);
			if (slot >= 0 && gpu_on)
			{
				/* runs of one depth along a row: one rectangle each */
				if (run_n && run_x + run_n == X && run_z == z)
					run_n++;
				else
				{
					if (run_n)
						GpuDepthFill(g, run_x, Y, run_n, 1, run_z);
					run_x = X;
					run_n = 1;
					run_z = z;
				}
			}
		}
		if (run_n)
			GpuDepthFill(g, run_x, Y, run_n, 1, run_z);
	}
	g->pixels += pixels;
}

static void Sprite(GE* g, uint32_t hdr, uint32_t pc)
{
	g->sprites++;
	uint32_t f	 = hdr >> 16 & 0xFF;
	uint32_t pos = rd(g, pc + 8), size = rd(g, pc + 12);
	uint32_t uv = (f & 1) ? rd(g, pc + 16) : 0;
	int x0 = g->org_x + (int16_t)(pos & 0xFFFF), y0 = g->org_y + (int16_t)(pos >> 16);
	int w = (int)(size & 0xFFFF), h = (int)(size >> 16);
	int u0 = (int)(uv & 0xFFFF), v0 = (int)(uv >> 16);
	if (g->trace)
		TRACE(
			TRACE_GFX,
			"[GET]   sprite at (%d,%d) %dx%d uv (%d,%d) tex (%d,%d) %d bpp fmt %03X pal (%d,%d) clip (%d,%d)-(%d,%d)\n",
			x0, y0, w, h, u0, v0, g->tex_x, g->tex_y, g->tex_bpp, g->tex_fmt & 0xFFF, g->pal_x, g->pal_y, g->clip_x0,
			g->clip_y0, g->clip_x1, g->clip_y1);
	/* only the part inside the Clip rectangle */
	int xs = g->clip_x0 > x0 ? g->clip_x0 - x0 : 0, ys = g->clip_y0 > y0 ? g->clip_y0 - y0 : 0;
	if (x0 + w - 1 > g->clip_x1)
		w = g->clip_x1 - x0 + 1;
	if (y0 + h - 1 > g->clip_y1)
		h = g->clip_y1 - y0 + 1;
	if (f & 1)
	{
		if ((w - xs) * (h - ys) >= 256)
			TexSetup(g);
		else
			TexOff();
	}
	if (sprd < 0)
		sprd = !getenv("VFLASH_SPRD") || atoi(getenv("VFLASH_SPRD")) != 0;
	float sa = (float)Ge_F16To((uint16_t)rd(g, pc + 4)), sz = sa > 0 ? 1.0f / sa : 1e30f;
	int sdepth = sprd && !g->nodepth;
	if (w > xs && h > ys && ZalActive(g))
	{
		ZalSprite(g, f, pc, x0, y0, w, h, xs, ys, u0, v0);
		return;
	}
	/* colour word (flag bit 2), 00BBGGRR: tints the texels; normally 00FFFFFF */
	static int dsta = -1;
	if (dsta < 0)
		dsta = !getenv("VFLASH_DSTA") || atoi(getenv("VFLASH_DSTA"));
	uint32_t cw = (f & 4) ? rd(g, pc + ((f & 1) ? 20 : 16)) : 0xFFFFFFu;
	int tint	= (f & 1) && (cw & 0xFFFFFF) != 0xFFFFFF;
	int t4444	= (f & 1) && (g->tex_fmt & 0x100);
	int da		= dsta && (f & 1) && !t4444 && (blend & 0x43) == 0x42;
	int slot	= hk > 1 ? ShadowSelect(g) : -1;
	SpriteJob job = {g, f, cw, pc, x0, y0, w, h, xs, ys, u0, v0, sdepth, tint, t4444, da, slot, sz, 0, 0, 0};
	uint64_t pixels = (uint64_t)(w - xs > 0 ? w - xs : 0) * (uint64_t)(h - ys > 0 ? h - ys : 0);

	if (slot >= 0 && gpu_on && w > xs && h > ys)
	{
		GeGpuSprite(&job);
		job.gpu = !gpu_check;
	}
	if (slot >= 0 && !job.gpu)
		pixels *= 1 + (uint64_t)hk * (uint64_t)hk;
	if (h > ys && pixels >= PARALLEL_MIN_PIXELS && Threads_Count() > 1 &&
		!((f & 1) && TextureTouched(g, x0 + xs, y0 + ys, x0 + w - 1, y0 + h - 1)))
		Threads_ParallelFor((uint32_t)(h - ys), 4, SpriteChunk, &job);
	else
		SpriteRows(&job, ys, h);
	g->pixels += job.pixels;
}

/* ---- 3D models (first pass) ----
 *
 * 0x09000000 a calls the model at a, a list of:
 *   0x0A000000 b      vertex buffer at b
 *   0x40ffnnnn v...   n vertices inline, a triangle strip
 *   0x44ffnnnn i...   n indices, two to a word (low first): word offsets of
 *                     vertices in the buffer, a triangle list
 *   0x04000000        return
 * A vertex is five words: halves x y z, three more (a normal?), u v, then a
 * colour word (BGR555 in the low half). Transform, from the registers:
 *   0x3C-0x3E scale, 0x40-0x48 3x3 matrix, 0x4C-0x4E translation (4.12),
 *   0x50-0x58 a second 3x3 matrix and 0x5C-0x5E its translation (the view),
 *   0x78 / 0x79 x / y focal lengths in pixels (halves), about the origin
 *   set by 0x81. */
static int UseHalf(void);

/* Workers must never be the first to read an environment variable. */
static void WarmOptions(void)
{
	argb_order = getenv("VFLASH_4444") ? atoi(getenv("VFLASH_4444")) : 0;
	filter_on  = !getenv("VFLASH_FILTER") || atoi(getenv("VFLASH_FILTER"));
	UseHalf();
}

static int UseHalf(void)
{
	static int on = -1;
	if (on < 0)
		on = getenv("VFLASH_HALF") && atoi(getenv("VFLASH_HALF"));
	return on;
}

double Ge_F16To(uint16_t h)
{
	uint64_t bits;
	double v;

	if (!(h & 0x7FFF))
		return 0;
	bits = (uint64_t)(h & 0x8000) << 48 | (uint64_t)((h >> 9 & 63) + 992) << 52 | (uint64_t)(h & 511) << 43;
	memcpy(&v, &bits, sizeof v);
	return v;
}

uint16_t Ge_F16From(double v)
{
	uint16_t s = v < 0 ? 0x8000 : 0;
	v		   = fabs(v);
	if (!(v > 0))
		return s;
	int e;
	double m = frexp(v, &e);			  /* v = m * 2^e, 0.5 <= m < 1 */
	long mm	 = lround((m * 2 - 1) * 512); /* 9 mantissa bits, rounded */
	e += 30;							  /* biased exponent of 1.m */
	if (mm == 512)
	{
		mm = 0;
		e++;
	}
	if (e < 0)
		return s;
	if (e > 63)
		return (uint16_t)(s | 0x7FFF);
	return (uint16_t)(s | e << 9 | mm);
}

/* (float)Ge_F16To(h) without the double: nine mantissa bits always fit a float
 * and the exponent range is well inside it, so the bits can be built directly. */
static inline float F16f(uint16_t h)
{
	uint32_t bits;
	float v;

	if (!(h & 0x7FFF))
		return 0;
	bits = (uint32_t)(h & 0x8000) << 16 | (uint32_t)((h >> 9 & 63) + 96) << 23 | (uint32_t)(h & 511) << 14;
	memcpy(&v, &bits, sizeof v);
	return v;
}

static float half(uint16_t h)
{
	if (!UseHalf())
		return F16f(h);
	int s = h >> 15, e = h >> 10 & 31, m = h & 1023;
	float v;
	if (e == 0)
		v = (float)m / 1024.0f / 16384.0f;
	else if (e == 31)
		v = 65504.0f;
	else
	{
		v	  = 1.0f + (float)m / 1024.0f;
		int k = e - 15;
		while (k > 0)
		{
			v *= 2;
			k--;
		}
		while (k < 0)
		{
			v /= 2;
			k++;
		}
	}
	return s ? -v : v;
}

/* Matrix and translation registers: 16-bit floats made by the math unit's
 * 20.12 converter (4.12 fixed under VFLASH_HALF). */
static float Fx(uint16_t r)
{
	return UseHalf() ? (float)(int16_t)r / 4096.0f : F16f(r);
}

typedef struct
{
	float x, y, z, u, v;
	uint16_t c;
	int ok;
	float vx, vy;
	float l[3];
} V3;

/* Render state from the game kernel's renderer (Dingo Rallye 0x10A7A6xx-0x10A7AB6C,
 * setters in class order; emitters 0x10A34C58-0x10A34E58):
 *   0x84 f   flags, default 0x17: bits 0|1 lighting (a material flag; bit 1 off
 *            when the kernel's global light switch is), bits 2/4 a two-boolean
 *            setter (meaning unknown), bit 3 fog on, bit 5 fog mode.
 *   0x8A c   fog colour; 0x8B / 0x8C fog start / end (engine floats).
 *   Registers 0x60/0x64/0x68: light 0-2 direction (x y z floats), 0x6C-0x6E
 *   their colours (BGR555), 0x70 ambient colour. No retail frame seen so far
 *   turns fog on (0x8A-0x8C are all zero); Dingo's race lights with ambient only. */
static uint32_t rflags = 0x17, fog_col, fog_start, fog_end;
static int up_x, up_y, up_w, up_h; /* 0xD0 upload rectangle */

static void BgrF(uint32_t c, float o[3])
{
	for (int k = 0; k < 3; k++)
		o[k] = (float)(c >> (5 * k) & 31) / 31.0f;
}

static void LightVertex(GE* g, V3* o, float nx, float ny, float nz)
{
	static int off = -1;
	if (off < 0)
		off = getenv("VFLASH_NOLIGHT") != NULL;
	o->l[0] = o->l[1] = o->l[2] = 1.0f;
	if (off || !(rflags & 1))
		return;
	float m[9];
	for (int i = 0; i < 9; i++)
		m[i] = Fx((uint16_t)g->reg[0x40 + i]);
	float wx = m[0] * nx + m[1] * ny + m[2] * nz, wy = m[3] * nx + m[4] * ny + m[5] * nz,
		  wz  = m[6] * nx + m[7] * ny + m[8] * nz;
	float len = sqrtf(wx * wx + wy * wy + wz * wz);
	if (len > 0)
	{
		wx /= len;
		wy /= len;
		wz /= len;
	}
	float acc[3];
	BgrF(g->reg[0x70], acc);
	for (int i = 0; i < 3; i++)
	{
		float lx = half((uint16_t)g->reg[0x60 + 4 * i]), ly = half((uint16_t)g->reg[0x61 + 4 * i]),
			  lz = half((uint16_t)g->reg[0x62 + 4 * i]);
		float ll = sqrtf(lx * lx + ly * ly + lz * lz);
		if (ll == 0)
			continue;
		float d = (wx * lx + wy * ly + wz * lz) / ll;
		if (d <= 0)
			continue;
		float col[3];
		BgrF(g->reg[0x6C + i], col);
		for (int k = 0; k < 3; k++)
			acc[k] += d * col[k];
	}
	for (int k = 0; k < 3; k++)
		o->l[k] = acc[k] > 1 ? 1 : acc[k];
}

/* Light and fog one pixel's colour (BGR555 | alpha << 16). */
static uint32_t Shade(uint32_t col, const float l[3], float z)
{
	float f = 0;
	if ((rflags & 8) && fog_end != fog_start)
	{
		float fs = half((uint16_t)fog_start), fe = half((uint16_t)fog_end);
		f = (z - fs) / (fe - fs);
		f = f < 0 ? 0 : f > 1 ? 1 : f;
	}
	if (l[0] >= 1 && l[1] >= 1 && l[2] >= 1 && f == 0)
		return col;
	uint32_t out = col & ~0x7FFFu;
	for (int k = 0; k < 3; k++)
	{
		float c = (float)(col >> (5 * k) & 31) * l[k];
		float fc =
			fog_col > 0xFFFF ? (float)(fog_col >> (8 * k) & 255) / 255.0f * 31 : (float)(fog_col >> (5 * k) & 31);
		c = c * (1 - f) + fc * f;
		out |= (uint32_t)(c + 0.5f) << (5 * k);
	}
	return out;
}

/* A vertex's words, by the record's flags byte f: x|y, z (and the normal's
 * first half), then bit 3: the rest of the normal, bit 4: u|v, bit 5: a
 * colour. Dingo Rallye's 0x38 is five words, Bratz's 0x10 quads three. */
static uint32_t VtxWords(uint32_t f)
{
	return 2 + (f >> 3 & 1) + (f >> 4 & 1) + (f >> 5 & 1);
}

/* The near plane: register 0x74 (0x3200 = 1/64 in Dingo Rallye; 0x75 looks
 * like the far plane). Triangles crossing it are clipped, not dropped. */
static float NearZ(GE* g)
{
	float n = half((uint16_t)g->reg[0x74]);
	return n > 0 ? n : 0.01f;
}

static void Project(GE* g, V3* o)
{
	float f_x = half((uint16_t)g->reg[0x78]), f_y = half((uint16_t)g->reg[0x79]);
	o->ok = o->z >= NearZ(g) * 0.999f;
	o->x  = o->ok ? (float)g->org_x + o->vx * f_x / o->z : 0;
	o->y  = o->ok ? (float)g->org_y + o->vy * f_y / o->z : 0;
}

/* ---- free camera ----------------------------------------------------------
 * An extra camera transform applied to every vertex right after the game's own
 * view: v' = R^T (v - P), with P and R the free camera's position and
 * orientation in the game camera's space. The step of a move is a fraction of
 * the average depth of what is being drawn, so it feels the same in a scene
 * built in metres and in one built in thousands of units. */
static struct
{
	int on;
	float pos[3], yaw, pitch;
	double zsum;
	uint32_t zn;
	float sgn; /* direction of the view's y axis, learnt while drawing */
} fc = {.sgn = 1.0f};

void Ge_FreeCamEnable(int on)
{
	fc.on = on != 0;
	if (!fc.on)
		Ge_FreeCamReset();
}

int Ge_FreeCamEnabled(void)
{
	return fc.on;
}

void Ge_FreeCamReset(void)
{
	fc.pos[0] = fc.pos[1] = fc.pos[2] = 0;
	fc.yaw = fc.pitch = 0;
}

void Ge_FreeCamGet(float* pos3, float* yaw, float* pitch)
{
	if (pos3)
		memcpy(pos3, fc.pos, sizeof(fc.pos));
	if (yaw)
		*yaw = fc.yaw;
	if (pitch)
		*pitch = fc.pitch;
}

void Ge_FreeCamSet(const float* pos3, float yaw, float pitch)
{
	if (pos3)
		memcpy(fc.pos, pos3, sizeof(fc.pos));
	fc.yaw	 = yaw;
	fc.pitch = pitch > 1.55f ? 1.55f : pitch < -1.55f ? -1.55f : pitch;
}

void Ge_FreeCamRotate(float yaw, float pitch)
{
	Ge_FreeCamSet(NULL, fc.yaw + yaw * 0.025f, fc.pitch + pitch * 0.025f);
}

/* Which way the view's y axis points on screen: the focal length's sign. */
static float FcSignY(GE* g)
{
	return half((uint16_t)g->reg[0x79]) < 0 ? -1.0f : 1.0f;
}

void Ge_FreeCamMove(float x, float y, float z)
{
	float step = fc.zn ? (float)(fc.zsum / fc.zn) * 0.02f : 0.05f;
	float s	   = fc.sgn;
	float cx = x * step, cy = -s * y * step, cz = z * step;
	float sp = sinf(fc.pitch), cp = cosf(fc.pitch), sy = sinf(fc.yaw), cy2 = cosf(fc.yaw);
	/* camera space -> game view space: pitch first, then yaw */
	float py = cp * cy - s * sp * cz, pz = s * sp * cy + cp * cz;
	float vx = cy2 * cx + sy * pz, vz = -sy * cx + cy2 * pz;

	fc.pos[0] += vx;
	fc.pos[1] += py;
	fc.pos[2] += vz;
}

static void FreeCamApply(GE* g, float* vx, float* vy, float* vz)
{
	float s = fc.sgn = FcSignY(g);
	float x = *vx - fc.pos[0], y = *vy - fc.pos[1], z = *vz - fc.pos[2];
	float sy = sinf(fc.yaw), cy = cosf(fc.yaw), sp = sinf(fc.pitch), cp = cosf(fc.pitch);
	float x2 = cy * x - sy * z, z2 = sy * x + cy * z;
	float y3 = cp * y + s * sp * z2, z3 = -s * sp * y + cp * z2;

	*vx = x2;
	*vy = y3;
	*vz = z3;
}

static V3 Xform(GE* g, uint32_t a, uint32_t f)
{
	V3 o;
	/* x|y, z|nx, then ny|nz (flags bit 5), u|v (bit 4), colour (bit 3) */
	uint32_t uvo = 2 + (f >> 5 & 1);
	uint32_t w0 = rd(g, a), w1 = rd(g, a + 4);
	uint32_t w3 = (f & 0x10) ? rd(g, a + 4 * uvo) : 0;
	uint32_t w4 = (f & 0x08) ? rd(g, a + 4 * (uvo + (f >> 4 & 1))) : 0x7FFF;
	float x = half((uint16_t)w0), y = half((uint16_t)(w0 >> 16)), z = half((uint16_t)w1);
	uint16_t* R = (uint16_t*)g->reg;
	(void)R;
	x *= Fx((uint16_t)g->reg[0x3C]);
	y *= Fx((uint16_t)g->reg[0x3D]);
	z *= Fx((uint16_t)g->reg[0x3E]);
	float m[9], v[9];
	for (int i = 0; i < 9; i++)
	{
		m[i] = Fx((uint16_t)g->reg[0x40 + i]);
		v[i] = Fx((uint16_t)g->reg[0x50 + i]);
	}
	float wx = m[0] * x + m[1] * y + m[2] * z + Fx((uint16_t)g->reg[0x4C]);
	float wy = m[3] * x + m[4] * y + m[5] * z + Fx((uint16_t)g->reg[0x4D]);
	float wz = m[6] * x + m[7] * y + m[8] * z + Fx((uint16_t)g->reg[0x4E]);
	float vx = v[0] * wx + v[1] * wy + v[2] * wz + Fx((uint16_t)g->reg[0x5C]);
	float vy = v[3] * wx + v[4] * wy + v[5] * wz + Fx((uint16_t)g->reg[0x5D]);
	float vz = v[6] * wx + v[7] * wy + v[8] * wz + Fx((uint16_t)g->reg[0x5E]);
	if (fc.on)
	{
		/* depth of the game's own view, to size the camera's steps */
		if (vz > 0)
		{
			fc.zsum += vz;
			if (++fc.zn > 400000)
			{
				fc.zsum *= 0.5;
				fc.zn >>= 1;
			}
		}
		FreeCamApply(g, &vx, &vy, &vz);
	}
	o.vx	 = vx;
	o.vy	 = vy;
	o.z		 = vz;
	Project(g, &o);
	o.u = half((uint16_t)w3);
	o.v = half((uint16_t)(w3 >> 16));
	o.c = (uint16_t)w4;
	if (f & 0x20)
		LightVertex(g, &o, half((uint16_t)(w1 >> 16)), half((uint16_t)rd(g, a + 8)),
					half((uint16_t)(rd(g, a + 8) >> 16)));
	else
		LightVertex(g, &o, 0, 0, 0), o.l[0] = o.l[1] = o.l[2] = 1.0f;
	return o;
}

/* The triangle rasteriser's texture, set up once per triangle (TexSetup):
 * the palette decoded, and the region checked to lie inside RAM and the
 * surface, so a Texel is an address, a load and a table lookup - the same
 * result as Texel(), which it falls back to otherwise. Textured pixels
 * dominate (SpongeBob's loading screen: ~770k a frame, 4 texels each). */
typedef struct
{
	int ok, bpp, wm, hm, tx, ty, a4444;
	int32_t soff; /* surface row 0 relative to RAM_BASE (may be < 0) */
	const uint8_t* ram;
	uint32_t pal[256];
} TexCtx;
static TexCtx tc;

static void TexSetup(GE* g)
{
	int w = 8 << (g->tex_fmt & 7), h = 8 << (g->tex_fmt >> 3 & 7);
	int bpp = g->tex_bpp == 4 || g->tex_bpp == 8 ? g->tex_bpp : 16;
	int sw	= bpp == 4 ? w >> 2 : bpp == 8 ? w >> 1 : w; /* surface pixels wide */
	tc.ok	= 0;
	if (g->tex_x < 0 || g->tex_x + sw > 1024 || g->tex_y < g->top || g->tex_y + h > 4096)
		return;
	int64_t first = (int64_t)(int32_t)(g->surface - RAM_BASE) + (int64_t)(g->tex_y >> 3) * 16384;
	int64_t last  = (int64_t)(int32_t)(g->surface - RAM_BASE) + (int64_t)((g->tex_y + h - 1) >> 3) * 16384 + 16384;
	if (first < 0 || last > (int64_t)g->ram_size)
		return;
	tc.bpp	 = bpp;
	tc.wm	 = w - 1;
	tc.hm	 = h - 1;
	tc.tx	 = g->tex_x;
	tc.ty	 = g->tex_y;
	tc.a4444 = (g->tex_fmt & 0x100) != 0;
	tc.soff	 = (int32_t)(g->surface - RAM_BASE);
	tc.ram	 = g->ram;
	int n	 = bpp == 4 ? 16 : bpp == 8 ? 256 : 0;
	for (int i = 0; i < n; i++)
		tc.pal[i] = PalColour(g, i);
	tc.ok = 1;
}

static inline uint32_t Tfetch(int u, int v)
{
	u &= tc.wm;
	v &= tc.hm;
	int y = tc.ty + v, x = tc.tx + (tc.bpp == 4 ? u >> 2 : tc.bpp == 8 ? u >> 1 : u);
	uint16_t p;
	memcpy(&p, tc.ram + tc.soff + (y >> 3) * 16384 + (x >> 5) * 512 + (y & 7) * 64 + (x & 31) * 2, 2);
	if (tc.bpp == 4)
		return tc.pal[p >> ((u & 3) * 4) & 15];
	if (tc.bpp == 8)
		return tc.pal[p >> ((u & 1) * 8) & 255];
	if (tc.a4444)
		return Argb4444(p);
	return C555(p);
}

#define TEXEL(g, u, v) (tc.ok ? Tfetch(u, v) : Texel(g, u, v))

#if defined(__GNUC__)
#	define GE_INLINE static inline __attribute__((always_inline))
#else
#	define GE_INLINE static inline
#endif

/* Row part of a Texel address: the same as Tfetch, split so a run of Texels
 * on one row computes it once. */
GE_INLINE int32_t TexRowOffset(int v)
{
	int y = tc.ty + (v & tc.hm);

	return tc.soff + (y >> 3) * 16384 + (y & 7) * 64;
}

GE_INLINE uint32_t TfetchRow(int32_t row, int u)
{
	uint16_t p;
	int x;

	u &= tc.wm;
	x = tc.tx + (tc.bpp == 4 ? u >> 2 : tc.bpp == 8 ? u >> 1 : u);
	memcpy(&p, tc.ram + row + (x >> 5) * 512 + (x & 31) * 2, 2);
	if (tc.bpp == 4)
		return tc.pal[p >> ((u & 3) * 4) & 15];
	if (tc.bpp == 8)
		return tc.pal[p >> ((u & 1) * 8) & 255];
	if (tc.a4444)
		return Argb4444(p);
	return C555(p);
}


/* Sprites use the context too when big enough to pay for the palette decode
 * (per-Texel PalColour was ~930M calls in a Dingo boot + menus + race). */
static void TexOff(void)
{
	tc.ok = 0;
}
static uint32_t TexGet(GE* g, int u, int v)
{
	return TEXEL(g, u, v);
}

/* The native pass of SpriteRows (scale 1, guest RAM) without the work the
 * finer pass needs: every pixel does exactly what the general loop does. */
static uint32_t SpriteNativeGeneric(SpriteJob* j, int ya, int yb)
{
	GE* g			   = j->g;
	const uint32_t cw  = j->cw;
	const int x0 = j->x0, y0 = j->y0, w = j->w, xs = j->xs, u0 = j->u0, v0 = j->v0;
	const int sdepth = j->sdepth, tint = j->tint, t4444 = j->t4444, da = j->da;
	const int textured = (int)(j->f & 1);
	const float sz	   = j->sz;
	const int opaque   = (blend & 3) != 2 || blend_k == 0xFFFFFF;
	const int marking  = natslot >= 0;
	const uint32_t flat = textured ? 0 : (rd(g, j->pc + 16) & 0xFFFF) | 0x100000u;
	uint32_t counted   = 0;

	for (int y = ya; y < yb; y++)
	{
		int yy = y0 + y;
		uint32_t row;
		int32_t trow;
		int in_rows = yy >= 0 && yy < 1024;

		if (yy < g->top)
			continue;
		row = g->surface + (uint32_t)(yy >> 3) * 16384 + (uint32_t)(yy & 7) * 64 - RAM_BASE;
		trow = tc.ok ? TexRowOffset(v0 + y) : 0;
		for (int x = xs; x < w; x++)
		{
			uint32_t c = !textured ? flat : tc.ok ? TfetchRow(trow, u0 + x) : Texel(g, u0 + x, v0 + y);
			int xx	   = x0 + x;
			uint32_t o;
			uint16_t* p;
			int al;

			if (!c || xx < 0 || xx > 1023)
				continue;
			o = row + (uint32_t)(xx >> 5) * 512 + (uint32_t)(xx & 31) * 2;
			if (!(o < g->ram_size - 1))
				continue;
			p = (uint16_t*)(g->ram + o);
			if (sdepth && in_rows)
			{
				float* zp = &zbuf[yy * 1024 + xx];

				if (zenable && sz > *zp)
					continue;
				*zp = sz;
			}
			if (da)
			{
				int a = in_rows ? abuf[yy * 1024 + xx] : 0;

				if (!a)
					continue;
				c = (c & 0x7FFFu) | (uint32_t)a << 16;
			}
			if (tint)
			{
				uint32_t t = c & ~0x7FFFu;

				for (int k = 0; k < 3; k++)
					t |= ((c >> (5 * k) & 31) * (cw >> (8 * k) & 255) / 255) << (5 * k);
				c = t;
			}
			if (in_rows && !da)
				abuf[yy * 1024 + xx] = t4444 ? (uint8_t)(c >> 16 & 31) : 0;
			al = (int)(c >> 16 & 31);
			if (opaque && (al == 0 || al >= 16))
				*p = (uint16_t)c;
			else
				*p = BlendPx(*p, c);
			counted++;
			if (watch_x >= 0)
				Watch(g, x0 + x, y0 + y, *p);
			if (marking)
				NatMark(xx, yy, *p);
		}
	}
	return counted;
}


/* floor to int without a libm call (plain x86-64 has no SSE4.1 round) */
static inline int Ifloor(float f)
{
	int i = (int)f;
	return (float)i > f ? i - 1 : i;
}

/* The 2x2 texels at (iu, iv)..(iu+1, iv+1) for the bilinear filter: two row
 * and two column addresses instead of four full lookups, one depth switch. */
static inline uint32_t Tsurf(int x)
{
	return (uint32_t)((x >> 5) * 512 + (x & 31) * 2);
}
static inline uint16_t Tload(int32_t o)
{
	uint16_t p;
	memcpy(&p, tc.ram + o, 2);
	return p;
}
static inline uint32_t Tdirect(uint16_t p)
{
	if (tc.a4444)
		return Argb4444(p);
	return C555(p);
}

static inline void Tquad(int iu, int iv, uint32_t c[4])
{
	int u0 = iu & tc.wm, u1 = (iu + 1) & tc.wm;
	int y0 = tc.ty + (iv & tc.hm), y1 = tc.ty + ((iv + 1) & tc.hm);
	int32_t r0 = tc.soff + (y0 >> 3) * 16384 + (y0 & 7) * 64, r1 = tc.soff + (y1 >> 3) * 16384 + (y1 & 7) * 64;
	switch (tc.bpp)
	{
		case 4:
		{
			uint32_t a = Tsurf(tc.tx + (u0 >> 2)), b = Tsurf(tc.tx + (u1 >> 2));
			int s0 = (u0 & 3) * 4, s1 = (u1 & 3) * 4;
			c[0] = tc.pal[Tload(r0 + a) >> s0 & 15];
			c[1] = tc.pal[Tload(r0 + b) >> s1 & 15];
			c[2] = tc.pal[Tload(r1 + a) >> s0 & 15];
			c[3] = tc.pal[Tload(r1 + b) >> s1 & 15];
			break;
		}
		case 8:
		{
			uint32_t a = Tsurf(tc.tx + (u0 >> 1)), b = Tsurf(tc.tx + (u1 >> 1));
			int s0 = (u0 & 1) * 8, s1 = (u1 & 1) * 8;
			c[0] = tc.pal[Tload(r0 + a) >> s0 & 255];
			c[1] = tc.pal[Tload(r0 + b) >> s1 & 255];
			c[2] = tc.pal[Tload(r1 + a) >> s0 & 255];
			c[3] = tc.pal[Tload(r1 + b) >> s1 & 255];
			break;
		}
		default:
		{
			uint32_t a = Tsurf(tc.tx + u0), b = Tsurf(tc.tx + u1);
			c[0] = Tdirect(Tload(r0 + a));
			c[1] = Tdirect(Tload(r0 + b));
			c[2] = Tdirect(Tload(r1 + a));
			c[3] = Tdirect(Tload(r1 + b));
		}
	}
}

/* Bilinear texture lookup for triangles (VFLASH_FILTER=0 turns it off):
 * point sampling left detailed textures, like Dingo Rallye's race ground,
 * as speckle. Falls back to the nearest Texel next to transparent ones. */
static uint32_t Filtered(GE* g, float fu, float fv)
{
	if (filter_on < 0)
		WarmOptions();
	if (!filter_on || (pk > 1 && hiFilter == 0))
		return TEXEL(g, (int)floorf(fu), (int)floorf(fv));
	fu -= 0.5f;
	fv -= 0.5f;
	int iu = Ifloor(fu), iv = Ifloor(fv);
	float du = fu - (float)iu, dv = fv - (float)iv;
	uint32_t c[4];
	if (tc.ok)
		Tquad(iu, iv, c);
	else
	{
		c[0] = Texel(g, iu, iv);
		c[1] = Texel(g, iu + 1, iv);
		c[2] = Texel(g, iu, iv + 1);
		c[3] = Texel(g, iu + 1, iv + 1);
	}
	return Mix4(c, du, dv);
}

static float Edge(float ax, float ay, float bx, float by, float cx, float cy)
{
	return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

typedef struct
{
	V3 a, b, c;
	int x0, x1, y0, y1;
	int lit, fog, ztest;
	float ra, rb, rc;
	float ua, ub, uc, va, vb, vc;
	float la[3], lb[3], lc[3];
	float rarea, s0, s1;
	int valid;
} TriPrep;

static int cull_mode = -1;

static void RasterPrep(GE* g, V3 a, V3 b, V3 c, TriPrep* t)
{
	t->valid = 0;
	if (!a.ok || !b.ok || !c.ok || g->no3d)
		return;
	float area = Edge(a.x, a.y, b.x, b.y, c.x, c.y);
	if (cull_mode < 0)
		cull_mode = getenv("VFLASH_CULL") ? atoi(getenv("VFLASH_CULL")) : 0;
	if (cull_mode && (reg1c & (1u << (cull_mode >> 4 ? cull_mode >> 4 : 6))))
	{
		if ((cull_mode & 15) == 1 && area < 0)
			return;
		if ((cull_mode & 15) == 2 && area > 0)
			return;
	}
	if (area == 0)
		return;
	int x0 = (int)fminf(a.x, fminf(b.x, c.x)), x1 = (int)fmaxf(a.x, fmaxf(b.x, c.x)) + 1;
	int y0 = (int)fminf(a.y, fminf(b.y, c.y)), y1 = (int)fmaxf(a.y, fmaxf(b.y, c.y)) + 1;
	if (x0 < g->clip_x0 * pk)
		x0 = g->clip_x0 * pk;
	if (y0 < g->clip_y0 * pk)
		y0 = g->clip_y0 * pk;
	if (x1 > g->clip_x1 * pk + pk - 1)
		x1 = g->clip_x1 * pk + pk - 1;
	if (y1 > g->clip_y1 * pk + pk - 1)
		y1 = g->clip_y1 * pk + pk - 1;
	if (x1 - x0 > 1024 * pk || y1 - y0 > 1024 * pk)
		return;
	if (y0 < 0)
		y0 = 0;
	if (y1 > ZDIM - 1)
		y1 = ZDIM - 1;
	int tw = 8 << (g->tex_fmt & 7), th = 8 << (g->tex_fmt >> 3 & 7);
	t->a = a;
	t->b = b;
	t->c = c;
	t->x0 = x0;
	t->x1 = x1;
	t->y0 = y0;
	t->y1 = y1;
	t->ra = 1.0f / a.z;
	t->rb = 1.0f / b.z;
	t->rc = 1.0f / c.z;
	t->ua = a.u * t->ra * (float)tw;
	t->ub = b.u * t->rb * (float)tw;
	t->uc = c.u * t->rc * (float)tw;
	t->va = a.v * t->ra * (float)th;
	t->vb = b.v * t->rb * (float)th;
	t->vc = c.v * t->rc * (float)th;
	t->lit = 0;
	for (int k = 0; k < 3; k++)
	{
		t->la[k] = a.l[k] * t->ra;
		t->lb[k] = b.l[k] * t->rb;
		t->lc[k] = c.l[k] * t->rc;
		t->lit |= a.l[k] < 1 || b.l[k] < 1 || c.l[k] < 1;
	}
	t->fog	  = (rflags & 8) && fog_end != fog_start;
	t->rarea  = 1.0f / area;
	t->s0	  = -(c.y - b.y) * t->rarea;
	t->s1	  = -(a.y - c.y) * t->rarea;
	t->ztest  = zenable && !g->nodepth;


	t->valid  = 1;
}


/* ---- the native pass of a triangle, specialised -------------------------------
 * RasterRows below does everything per pixel through generic helpers. For the
 * pass into guest RAM (scale 1, no per-pixel watch / marking) the same work is
 * done here with what only changes per triangle or per row taken out of the
 * pixel loop and the texture kind fixed at compile time; on x86-64 with AVX2
 * eight pixels go through the coverage, depth and texture-coordinate arithmetic
 * and the bilinear filter together. Every float operation is the one
 * RasterRows does, in the same order and without fused multiply-adds, so the
 * picture is the same bit for bit (VFLASH_SIMD=0 turns the vector path off). */
#define NAT_FLAT 0
#define NAT_PAL4 1
#define NAT_PAL8 2
#define NAT_C555 3
#define NAT_4444 4

#if defined(__GNUC__) && defined(__x86_64__) && !defined(__EMSCRIPTEN__)
#	include <immintrin.h>
#	define GE_AVX2 1
#	define GE_ALIGN32 __attribute__((aligned(32)))
#	define GE_VEC __attribute__((target("avx2"), always_inline)) static inline
#endif

typedef struct
{
	GE* g;
	float ra, rb, rc, ua, ub, uc, va, vb, vc, rarea;
	const float *la, *lb, *lc;
	float bx, cx, e0y, e1y, t0, t1;
	float* zrow;
	uint8_t* arow;
	uint32_t rowo, ram_limit;
	int run_ok, ztest, zwrite, opaque, fog;
	uint8_t a4444;
	uint32_t flat;
	float fs, fe, fcol[3];
	uint32_t counted;
} NatCtx;

GE_INLINE uint32_t NatTexel(uint16_t p, int mode, int shift)
{
	switch (mode)
	{
		case NAT_PAL4:
			return tc.pal[p >> shift & 15];
		case NAT_PAL8:
			return tc.pal[p >> shift & 255];
		case NAT_4444:
			return Argb4444(p);
		default:
			return C555(p);
	}
}

/* The bilinear lookup of Filtered/Tquad/Mix4 for one pixel. */
GE_INLINE uint32_t NatSample(float fu, float fv, int mode)
{
	fu -= 0.5f;
	fv -= 0.5f;
	int iu = Ifloor(fu), iv = Ifloor(fv);
	float du = fu - (float)iu, dv = fv - (float)iv;
	int u0 = iu & tc.wm, u1 = (iu + 1) & tc.wm;
	int y0 = tc.ty + (iv & tc.hm), y1 = tc.ty + ((iv + 1) & tc.hm);
	int32_t r0 = tc.soff + (y0 >> 3) * 16384 + (y0 & 7) * 64, r1 = tc.soff + (y1 >> 3) * 16384 + (y1 & 7) * 64;
	uint32_t c[4];
	uint32_t a, b;
	int s0 = 0, s1 = 0;

	switch (mode)
	{
		case NAT_PAL4:
			a  = Tsurf(tc.tx + (u0 >> 2));
			b  = Tsurf(tc.tx + (u1 >> 2));
			s0 = (u0 & 3) * 4;
			s1 = (u1 & 3) * 4;
			break;
		case NAT_PAL8:
			a  = Tsurf(tc.tx + (u0 >> 1));
			b  = Tsurf(tc.tx + (u1 >> 1));
			s0 = (u0 & 1) * 8;
			s1 = (u1 & 1) * 8;
			break;
		default:
			a = Tsurf(tc.tx + u0);
			b = Tsurf(tc.tx + u1);
	}
	c[0] = NatTexel(Tload(r0 + (int32_t)a), mode, s0);
	c[1] = NatTexel(Tload(r0 + (int32_t)b), mode, s1);
	c[2] = NatTexel(Tload(r1 + (int32_t)a), mode, s0);
	c[3] = NatTexel(Tload(r1 + (int32_t)b), mode, s1);
	return Mix4(c, du, dv);
}

/* Lights, fogs and writes one pixel whose depth test and texel have passed. */
GE_INLINE void NatPlot(NatCtx* k, int x, uint32_t col, float z, float w0, float w1, float w2, const int shaded)
{
	if (shaded)
	{
		float l[3];
		for (int i = 0; i < 3; i++)
			l[i] = (w0 * k->la[i] + w1 * k->lb[i] + w2 * k->lc[i]) * z;
		float f = 0;
		if (k->fog)
		{
			f = (z - k->fs) / (k->fe - k->fs);
			f = f < 0 ? 0 : f > 1 ? 1 : f;
		}
		if (!(l[0] >= 1 && l[1] >= 1 && l[2] >= 1 && f == 0))
		{
			uint32_t out = col & ~0x7FFFu;
			for (int i = 0; i < 3; i++)
			{
				float cc = (float)(col >> (5 * i) & 31) * l[i];
				cc		 = cc * (1 - f) + k->fcol[i] * f;
				out |= (uint32_t)(cc + 0.5f) << (5 * i);
			}
			col = out;
		}
	}
	uint32_t o = k->rowo + (uint32_t)(x >> 5) * 512 + (uint32_t)(x & 31) * 2;
	if (!k->run_ok && o >= k->ram_limit)
		return;
	uint16_t* p = (uint16_t*)(k->g->ram + o);
	uint32_t al = col >> 16 & 31;
	if (k->opaque && (al == 0 || al >= 16))
		*p = (uint16_t)col;
	else
		*p = BlendPx(*p, col);
	if (k->zwrite)
		k->zrow[x] = z;
	k->counted++;
	k->arow[x] = k->a4444 ? (uint8_t)(col >> 16 & 31) : 0;
}

GE_INLINE void NatPix(NatCtx* k, int x, const int mode, const int shaded)
{
	float px_ = (float)x + 0.5f;
	float w0  = (k->t0 - k->e0y * (px_ - k->bx)) * k->rarea;
	float w1  = (k->t1 - k->e1y * (px_ - k->cx)) * k->rarea;
	float w2  = 1.0f - w0 - w1;
	if (w0 < 0 || w1 < 0 || w2 < 0)
		return;
	float z = 1.0f / (w0 * k->ra + w1 * k->rb + w2 * k->rc);
	if (k->ztest && z >= k->zrow[x])
		return;
	uint32_t col;
	if (mode != NAT_FLAT)
	{
		col = NatSample((w0 * k->ua + w1 * k->ub + w2 * k->uc) * z, (w0 * k->va + w1 * k->vb + w2 * k->vc) * z, mode);
		if (!col)
			return;
	}
	else
		col = k->flat;
	NatPlot(k, x, col, z, w0, w1, w2, shaded);
}

#ifdef GE_AVX2
/* Eight pixels x .. x+7 of a row, lane for lane what NatPix does. */
GE_VEC void NatGroup8(NatCtx* k, int x, const int mode, const int shaded)
{
	const __m256 zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1.0f), half_ = _mm256_set1_ps(0.5f);
	__m256 px = _mm256_add_ps(
		_mm256_cvtepi32_ps(_mm256_add_epi32(_mm256_set1_epi32(x), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7))), half_);
	__m256 w0 = _mm256_mul_ps(
		_mm256_sub_ps(_mm256_set1_ps(k->t0), _mm256_mul_ps(_mm256_set1_ps(k->e0y), _mm256_sub_ps(px, _mm256_set1_ps(k->bx)))),
		_mm256_set1_ps(k->rarea));
	__m256 w1 = _mm256_mul_ps(
		_mm256_sub_ps(_mm256_set1_ps(k->t1), _mm256_mul_ps(_mm256_set1_ps(k->e1y), _mm256_sub_ps(px, _mm256_set1_ps(k->cx)))),
		_mm256_set1_ps(k->rarea));
	__m256 w2  = _mm256_sub_ps(_mm256_sub_ps(one, w0), w1);
	__m256 neg = _mm256_or_ps(_mm256_or_ps(_mm256_cmp_ps(w0, zero, _CMP_LT_OQ), _mm256_cmp_ps(w1, zero, _CMP_LT_OQ)),
							  _mm256_cmp_ps(w2, zero, _CMP_LT_OQ));
	unsigned cov = ~(unsigned)_mm256_movemask_ps(neg) & 0xFFu;
	if (!cov)
		return;
	__m256 den = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(w0, _mm256_set1_ps(k->ra)), _mm256_mul_ps(w1, _mm256_set1_ps(k->rb))),
							   _mm256_mul_ps(w2, _mm256_set1_ps(k->rc)));
	__m256 z   = _mm256_div_ps(one, den);
	if (k->ztest)
	{
		__m256 rej = _mm256_cmp_ps(z, _mm256_loadu_ps(k->zrow + x), _CMP_GE_OQ);
		cov &= ~(unsigned)_mm256_movemask_ps(rej) & 0xFFu;
		if (!cov)
			return;
	}
	float fw0[8] GE_ALIGN32, fw1[8] GE_ALIGN32, fw2[8] GE_ALIGN32, fz[8] GE_ALIGN32;
	uint32_t fcol[8] GE_ALIGN32;

	if (mode == NAT_FLAT)
	{
		for (int i = 0; i < 8; i++)
			fcol[i] = k->flat;
	}
	else
	{
		__m256 nu = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(w0, _mm256_set1_ps(k->ua)), _mm256_mul_ps(w1, _mm256_set1_ps(k->ub))),
												_mm256_mul_ps(w2, _mm256_set1_ps(k->uc))),
								  z);
		__m256 nv = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(w0, _mm256_set1_ps(k->va)), _mm256_mul_ps(w1, _mm256_set1_ps(k->vb))),
												_mm256_mul_ps(w2, _mm256_set1_ps(k->vc))),
								  z);
		__m256 fu  = _mm256_sub_ps(nu, half_), fv = _mm256_sub_ps(nv, half_);
		__m256i iu = _mm256_cvttps_epi32(fu), iv = _mm256_cvttps_epi32(fv);
		/* floor: one less where the truncation went up */
		iu = _mm256_add_epi32(iu, _mm256_castps_si256(_mm256_cmp_ps(_mm256_cvtepi32_ps(iu), fu, _CMP_GT_OQ)));
		iv = _mm256_add_epi32(iv, _mm256_castps_si256(_mm256_cmp_ps(_mm256_cvtepi32_ps(iv), fv, _CMP_GT_OQ)));
		__m256 du = _mm256_sub_ps(fu, _mm256_cvtepi32_ps(iu)), dv = _mm256_sub_ps(fv, _mm256_cvtepi32_ps(iv));
		const __m256i wm = _mm256_set1_epi32(tc.wm), hm = _mm256_set1_epi32(tc.hm), ty = _mm256_set1_epi32(tc.ty),
					  tx = _mm256_set1_epi32(tc.tx), onei = _mm256_set1_epi32(1), m31 = _mm256_set1_epi32(31),
					  m7 = _mm256_set1_epi32(7);
		__m256i u0 = _mm256_and_si256(iu, wm), u1 = _mm256_and_si256(_mm256_add_epi32(iu, onei), wm);
		__m256i y0 = _mm256_add_epi32(ty, _mm256_and_si256(iv, hm)),
				y1 = _mm256_add_epi32(ty, _mm256_and_si256(_mm256_add_epi32(iv, onei), hm));
		const __m256i soff = _mm256_set1_epi32(tc.soff);
		__m256i r0 = _mm256_add_epi32(soff, _mm256_add_epi32(_mm256_slli_epi32(_mm256_srai_epi32(y0, 3), 14),
															 _mm256_slli_epi32(_mm256_and_si256(y0, m7), 6)));
		__m256i r1 = _mm256_add_epi32(soff, _mm256_add_epi32(_mm256_slli_epi32(_mm256_srai_epi32(y1, 3), 14),
															 _mm256_slli_epi32(_mm256_and_si256(y1, m7), 6)));
		__m256i xa, xb, s0 = _mm256_setzero_si256(), s1 = _mm256_setzero_si256();

		if (mode == NAT_PAL4)
		{
			xa = _mm256_add_epi32(tx, _mm256_srli_epi32(u0, 2));
			xb = _mm256_add_epi32(tx, _mm256_srli_epi32(u1, 2));
			s0 = _mm256_slli_epi32(_mm256_and_si256(u0, _mm256_set1_epi32(3)), 2);
			s1 = _mm256_slli_epi32(_mm256_and_si256(u1, _mm256_set1_epi32(3)), 2);
		}
		else if (mode == NAT_PAL8)
		{
			xa = _mm256_add_epi32(tx, _mm256_srli_epi32(u0, 1));
			xb = _mm256_add_epi32(tx, _mm256_srli_epi32(u1, 1));
			s0 = _mm256_slli_epi32(_mm256_and_si256(u0, onei), 3);
			s1 = _mm256_slli_epi32(_mm256_and_si256(u1, onei), 3);
		}
		else
		{
			xa = _mm256_add_epi32(tx, u0);
			xb = _mm256_add_epi32(tx, u1);
		}
		/* Tsurf: (x >> 5) * 512 + (x & 31) * 2 */
		__m256i a = _mm256_add_epi32(_mm256_slli_epi32(_mm256_srli_epi32(xa, 5), 9),
									 _mm256_slli_epi32(_mm256_and_si256(xa, m31), 1));
		__m256i b = _mm256_add_epi32(_mm256_slli_epi32(_mm256_srli_epi32(xb, 5), 9),
									 _mm256_slli_epi32(_mm256_and_si256(xb, m31), 1));
		int32_t off[4][8] GE_ALIGN32, sh[2][8] GE_ALIGN32;
		_mm256_store_si256((__m256i*)off[0], _mm256_add_epi32(r0, a));
		_mm256_store_si256((__m256i*)off[1], _mm256_add_epi32(r0, b));
		_mm256_store_si256((__m256i*)off[2], _mm256_add_epi32(r1, a));
		_mm256_store_si256((__m256i*)off[3], _mm256_add_epi32(r1, b));
		_mm256_store_si256((__m256i*)sh[0], s0);
		_mm256_store_si256((__m256i*)sh[1], s1);

		uint32_t tex[4][8] GE_ALIGN32;
		for (int i = 0; i < 8; i++)
		{
			if (!(cov >> i & 1))
			{
				tex[0][i] = tex[1][i] = tex[2][i] = tex[3][i] = 1;
				continue;
			}
			tex[0][i] = NatTexel(Tload(off[0][i]), mode, sh[0][i]);
			tex[1][i] = NatTexel(Tload(off[1][i]), mode, sh[1][i]);
			tex[2][i] = NatTexel(Tload(off[2][i]), mode, sh[0][i]);
			tex[3][i] = NatTexel(Tload(off[3][i]), mode, sh[1][i]);
		}
		__m256i c0 = _mm256_load_si256((const __m256i*)tex[0]), c1 = _mm256_load_si256((const __m256i*)tex[1]),
				c2 = _mm256_load_si256((const __m256i*)tex[2]), c3 = _mm256_load_si256((const __m256i*)tex[3]);
		/* Mix4 */
		const __m256 odu = _mm256_sub_ps(one, du), odv = _mm256_sub_ps(one, dv);
		__m256 wt0 = _mm256_mul_ps(odu, odv), wt1 = _mm256_mul_ps(du, odv), wt2 = _mm256_mul_ps(odu, dv),
			   wt3 = _mm256_mul_ps(du, dv);
		__m256i out = _mm256_setzero_si256();
		const __m256i m31i = m31;

		for (int ch = 0; ch < 4; ch++)
		{
			const int shift = ch < 3 ? 5 * ch : 16;
			__m256 acc		= zero;

#	define NAT_ACC(c, wt) \
		acc = _mm256_add_ps(acc, _mm256_mul_ps(wt, _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(c, shift), m31i))))
			NAT_ACC(c0, wt0);
			NAT_ACC(c1, wt1);
			NAT_ACC(c2, wt2);
			NAT_ACC(c3, wt3);
#	undef NAT_ACC
			out = _mm256_or_si256(out, _mm256_slli_epi32(_mm256_cvttps_epi32(_mm256_add_ps(acc, half_)), shift));
		}
		/* next to a transparent Texel the nearest one is taken instead */
		__m256i anyz = _mm256_or_si256(_mm256_or_si256(_mm256_cmpeq_epi32(c0, _mm256_setzero_si256()),
													   _mm256_cmpeq_epi32(c1, _mm256_setzero_si256())),
									   _mm256_or_si256(_mm256_cmpeq_epi32(c2, _mm256_setzero_si256()),
													   _mm256_cmpeq_epi32(c3, _mm256_setzero_si256())));
		__m256 right  = _mm256_cmp_ps(du, half_, _CMP_GE_OQ), lower = _mm256_cmp_ps(dv, half_, _CMP_GE_OQ);
		__m256i top	  = _mm256_blendv_epi8(c0, c1, _mm256_castps_si256(right));
		__m256i bot	  = _mm256_blendv_epi8(c2, c3, _mm256_castps_si256(right));
		__m256i near_ = _mm256_blendv_epi8(top, bot, _mm256_castps_si256(lower));
		__m256i colv  = _mm256_blendv_epi8(out, near_, anyz);
		cov &= ~(unsigned)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(colv, _mm256_setzero_si256()))) & 0xFFu;
		if (!cov)
			return;
		_mm256_store_si256((__m256i*)fcol, colv);
	}
	_mm256_store_ps(fw0, w0);
	_mm256_store_ps(fw1, w1);
	_mm256_store_ps(fw2, w2);
	_mm256_store_ps(fz, z);
	for (int i = 0; i < 8; i++)
		if (cov >> i & 1)
			NatPlot(k, x + i, fcol[i], fz[i], fw0[i], fw1[i], fw2[i], shaded);
}
#endif

typedef void (*NatGroupFn)(NatCtx*, int);

GE_INLINE uint32_t NatRows(GE* g, const TriPrep* t, int yb, int ye, const int mode, const int shaded, const NatGroupFn grp)
{
	const V3 a = t->a, b = t->b, c = t->c;
	const float s0 = t->s0, s1 = t->s1, rarea = t->rarea;
	const int x0 = t->x0, x1 = t->x1;
	NatCtx k;

	k.g		   = g;
	k.ra	   = t->ra;
	k.rb	   = t->rb;
	k.rc	   = t->rc;
	k.ua	   = t->ua;
	k.ub	   = t->ub;
	k.uc	   = t->uc;
	k.va	   = t->va;
	k.vb	   = t->vb;
	k.vc	   = t->vc;
	k.rarea	   = rarea;
	k.la	   = t->la;
	k.lb	   = t->lb;
	k.lc	   = t->lc;
	k.bx	   = b.x;
	k.cx	   = c.x;
	k.e0y	   = c.y - b.y;
	k.e1y	   = a.y - c.y;
	k.fog	   = t->fog;
	k.ztest	   = t->ztest;
	k.zwrite   = zenable;
	k.opaque   = (blend & 3) != 2 || blend_k == 0xFFFFFF;
	k.a4444	   = (uint8_t)(g->tex_bpp && (g->tex_fmt & 0x100));
	k.flat	   = a.c | 0x100000u;
	k.ram_limit = g->ram_size - 1;
	k.counted  = 0;
	k.fs = 0;
	k.fe = 1;
	k.fcol[0] = k.fcol[1] = k.fcol[2] = 0;
	/* what Shade works out again for every pixel */
	if (t->fog)
	{
		k.fs = half((uint16_t)fog_start);
		k.fe = half((uint16_t)fog_end);
		for (int i = 0; i < 3; i++)
			k.fcol[i] = fog_col > 0xFFFF ? (float)(fog_col >> (8 * i) & 255) / 255.0f * 31
										 : (float)(fog_col >> (5 * i) & 31);
	}
	const float e0x = c.x - b.x, e1x = a.x - c.x;

	if (yb < t->y0)
		yb = t->y0;
	if (ye > t->y1)
		ye = t->y1;
	for (int y = yb; y <= ye; y++)
	{
		if (y < g->top)
			continue;
		float py_ = (float)y + 0.5f;
		float w0x = ((c.x - b.x) * (py_ - b.y) + (c.y - b.y) * b.x) * rarea;
		float w1x = ((a.x - c.x) * (py_ - c.y) + (a.y - c.y) * c.x) * rarea;
		float lo = (float)x0, hi = (float)x1 + 1;
		float ss[3] = {s0, s1, -s0 - s1}, ww[3] = {w0x, w1x, 1.0f - w0x - w1x};
		for (int i = 0; i < 3; i++)
		{
			if (ss[i] > 0)
			{
				float tt = -ww[i] / ss[i];
				if (tt > lo)
					lo = tt;
			}
			else if (ss[i] < 0)
			{
				float tt = -ww[i] / ss[i];
				if (tt < hi)
					hi = tt;
			}
			else if (ww[i] < -1e-4f)
			{
				lo = hi + 1;
				break;
			}
		}
		int xs = (int)floorf(lo - 0.5f) - 1, xe = (int)ceilf(hi - 0.5f) + 1;
		if (xs < x0)
			xs = x0;
		if (xe > x1)
			xe = x1;
		/* the surface holds pixels 0..1023; nothing outside it is ever written */
		if (xs < 0)
			xs = 0;
		if (xe > 1023)
			xe = 1023;
		if (xs > xe)
			continue;

		k.t0   = e0x * (py_ - b.y);
		k.t1   = e1x * (py_ - c.y);
		k.zrow = &zbuf[y * 1024];
		k.arow = &abuf[y * 1024];
		k.rowo = g->surface + (uint32_t)(y >> 3) * 16384 + (uint32_t)(y & 7) * 64 - RAM_BASE;
		{
			const uint32_t o_first = k.rowo + (uint32_t)(xs >> 5) * 512 + (uint32_t)(xs & 31) * 2;
			const uint32_t o_last  = k.rowo + (uint32_t)(xe >> 5) * 512 + (uint32_t)(xe & 31) * 2;

			k.run_ok = o_first < k.ram_limit && o_last < k.ram_limit;
		}
		int x = xs;
		if (grp)
			for (; x + 7 <= xe; x += 8)
				grp(&k, x);
		for (; x <= xe; x++)
			NatPix(&k, x, mode, shaded);
	}
	return k.counted;
}

#ifdef GE_AVX2
#	define NAT_GROUP_FN(NAME, MODE, SHADED) \
		__attribute__((target("avx2"))) static void NAME##_g(NatCtx* k, int x) \
		{ \
			NatGroup8(k, x, MODE, SHADED); \
		}
#	define NAT_GROUP_REF(NAME) NAME##_g
#else
#	define NAT_GROUP_FN(NAME, MODE, SHADED)
#	define NAT_GROUP_REF(NAME) NULL
#endif

#define NAT_VARIANTS(NAME, MODE) \
	NAT_GROUP_FN(NAME##_plain, MODE, 0) \
	NAT_GROUP_FN(NAME##_shaded, MODE, 1) \
	static uint32_t NAME##_plain(GE* g, const TriPrep* t, int yb, int ye) \
	{ \
		return NatRows(g, t, yb, ye, MODE, 0, NULL); \
	} \
	static uint32_t NAME##_shaded(GE* g, const TriPrep* t, int yb, int ye) \
	{ \
		return NatRows(g, t, yb, ye, MODE, 1, NULL); \
	} \
	static uint32_t NAME##_plain_v(GE* g, const TriPrep* t, int yb, int ye) \
	{ \
		return NatRows(g, t, yb, ye, MODE, 0, NAT_GROUP_REF(NAME##_plain)); \
	} \
	static uint32_t NAME##_shaded_v(GE* g, const TriPrep* t, int yb, int ye) \
	{ \
		return NatRows(g, t, yb, ye, MODE, 1, NAT_GROUP_REF(NAME##_shaded)); \
	}
NAT_VARIANTS(NatFlat, NAT_FLAT)
NAT_VARIANTS(NatPal4, NAT_PAL4)
NAT_VARIANTS(NatPal8, NAT_PAL8)
NAT_VARIANTS(NatC555, NAT_C555)
NAT_VARIANTS(Nat4444, NAT_4444)

static int nat_vec = -1;

static int NatVecOn(void)
{
	if (nat_vec < 0)
	{
		const char* e = getenv("VFLASH_SIMD");

		nat_vec = 0;
#ifdef GE_AVX2
		nat_vec = __builtin_cpu_supports("avx2") && !(e && atoi(e) == 0);
#else
		(void)e;
#endif
	}
	return nat_vec;
}

/* ---- sprites, native pass, fast rows ---------------------------------------
 * A row of a plain sprite (no tint, no destination-alpha rule, guest RAM, no
 * watch) is the same per-pixel sequence as SpriteNativeGeneric above; here the
 * row-constant work is hoisted, and with AVX2 eight pixels at a time are
 * fetched (a run of texels is contiguous in the tiled surface), depth tested
 * and written. Rows or groups that do not fit (texture wrapping, tile edges,
 * the end of RAM, texels that blend) take the scalar or generic route. */
GE_INLINE int SpScalar(SpriteJob* j, int x, int yy, int in_rows, uint32_t rowo, int32_t trow, uint32_t flat,
					   const int textured, const int opaque)
{
	GE* g		= j->g;
	uint32_t c	= !textured ? flat : TfetchRow(trow, j->u0 + x);
	int xx		= j->x0 + x;

	if (!c)
		return 0;
	uint32_t o = rowo + (uint32_t)(xx >> 5) * 512 + (uint32_t)(xx & 31) * 2;
	if (!(o < g->ram_size - 1))
		return 0;
	uint16_t* p = (uint16_t*)(g->ram + o);
	if (j->sdepth && in_rows)
	{
		float* zp = &zbuf[yy * 1024 + xx];

		if (zenable && j->sz > *zp)
			return 0;
		*zp = j->sz;
	}
	if (in_rows)
		abuf[yy * 1024 + xx] = j->t4444 ? (uint8_t)(c >> 16 & 31) : 0;
	uint32_t al = c >> 16 & 31;
	if (opaque && (al == 0 || al >= 16))
		*p = (uint16_t)c;
	else
		*p = BlendPx(*p, c);
	return 1;
}

#ifdef GE_AVX2
/* Eight pixels x .. x+7 (their destination xx = x0 + x is a multiple of 8, so
 * they sit in one 32-pixel run). */
GE_VEC int SpGroup8(SpriteJob* j, int x, int yy, uint32_t rowo, int32_t trow, uint32_t flat, const int mode,
					const int opaque)
{
	GE* g		= j->g;
	int xx		= j->x0 + x;
	uint32_t o	= rowo + (uint32_t)(xx >> 5) * 512 + (uint32_t)(xx & 31) * 2;
	uint32_t colbuf[8] GE_ALIGN32;
	__m256i col;

	if (mode == NAT_FLAT)
		col = _mm256_set1_epi32((int)flat);
	else
	{
		const int uq = (j->u0 + x) & tc.wm;
		int done	 = 0;

		if (uq + 7 <= tc.wm)
		{
			if (mode == NAT_PAL8)
			{
				int xs_ = tc.tx + (uq >> 1);
				int pos = (xs_ & 31) * 2 + (uq & 1);

				if (pos + 8 <= 64)
				{
					const uint8_t* src = tc.ram + trow + (xs_ >> 5) * 512 + pos;
					__m128i bytes	   = _mm_loadl_epi64((const __m128i*)src);

					col	 = _mm256_i32gather_epi32((const int*)tc.pal, _mm256_cvtepu8_epi32(bytes), 4);
					done = 1;
				}
			}
			else if (mode == NAT_C555)
			{
				int xs_ = tc.tx + uq;

				if ((xs_ & 31) + 8 <= 32)
				{
					const uint8_t* src = tc.ram + trow + (xs_ >> 5) * 512 + (xs_ & 31) * 2;
					__m256i pw		   = _mm256_cvtepu16_epi32(_mm_loadu_si128((const __m128i*)src));
					__m256i bad		   = _mm256_xor_si256(
						   _mm256_cmpeq_epi32(_mm256_and_si256(pw, _mm256_set1_epi32(0x8000)), _mm256_setzero_si256()),
						   _mm256_set1_epi32(-1));

					col	 = _mm256_andnot_si256(bad, _mm256_or_si256(pw, _mm256_set1_epi32(0x100000)));
					done = 1;
				}
			}
		}
		if (!done)
		{
			for (int i = 0; i < 8; i++)
				colbuf[i] = TfetchRow(trow, j->u0 + x + i);
			col = _mm256_load_si256((const __m256i*)colbuf);
		}
	}
	__m256i m = _mm256_xor_si256(_mm256_cmpeq_epi32(col, _mm256_setzero_si256()), _mm256_set1_epi32(-1));
	if (j->sdepth)
	{
		float* zp  = &zbuf[yy * 1024 + xx];
		__m256 zv  = _mm256_loadu_ps(zp);
		__m256 szv = _mm256_set1_ps(j->sz);

		if (zenable)
			m = _mm256_andnot_si256(_mm256_castps_si256(_mm256_cmp_ps(szv, zv, _CMP_GT_OQ)), m);
		if (!_mm256_movemask_epi8(m))
			return 0;
		_mm256_storeu_ps(zp, _mm256_blendv_ps(zv, szv, _mm256_castsi256_ps(m)));
	}
	unsigned bits = (unsigned)_mm256_movemask_ps(_mm256_castsi256_ps(m));
	if (!bits)
		return 0;
	/* texels that blend are done one by one below, the rest in one store */
	__m256i al = _mm256_and_si256(_mm256_srli_epi32(col, 16), _mm256_set1_epi32(31));
	__m256i solid = _mm256_or_si256(_mm256_cmpeq_epi32(al, _mm256_setzero_si256()),
									_mm256_cmpgt_epi32(al, _mm256_set1_epi32(15)));
	unsigned blendbits = 0;

	if (!opaque)
		solid = _mm256_setzero_si256();
	{
		__m256i bm = _mm256_andnot_si256(solid, m);

		blendbits = (unsigned)_mm256_movemask_ps(_mm256_castsi256_ps(bm));
	}
	uint8_t* dst = g->ram + o;
	__m256i sm	 = _mm256_and_si256(solid, m);

	if (_mm256_movemask_epi8(sm))
	{
		/* 8 x 16 bit: pack the low halves of the colours, then merge where solid */
		__m256i lo16	   = _mm256_and_si256(col, _mm256_set1_epi32(0xFFFF));
		__m256i packed = _mm256_permute4x64_epi64(_mm256_packus_epi32(lo16, lo16), 0xD8);
		__m128i pix	   = _mm256_castsi256_si128(packed);
		__m128i old	   = _mm_loadu_si128((const __m128i*)dst);
		__m128i mask16 = _mm_packs_epi32(_mm256_castsi256_si128(sm), _mm256_extracti128_si256(sm, 1));

		_mm_storeu_si128((__m128i*)dst, _mm_blendv_epi8(old, pix, mask16));
	}
	uint32_t cb[8] GE_ALIGN32;
	if (blendbits || j->t4444)
		_mm256_store_si256((__m256i*)cb, col);
	for (unsigned bb = blendbits; bb; bb &= bb - 1)
	{
		int i		= __builtin_ctz(bb);
		uint16_t* p = (uint16_t*)(dst + 2 * i);

		*p = BlendPx(*p, cb[i]);
	}
	/* destination alpha plane */
	{
		uint8_t* ab = &abuf[yy * 1024 + xx];

		if (!j->t4444)
		{
			__m128i mb	= _mm_packs_epi16(_mm_packs_epi32(_mm256_castsi256_si128(m), _mm256_extracti128_si256(m, 1)),
										  _mm_setzero_si128());
			__m128i old = _mm_loadl_epi64((const __m128i*)ab);

			_mm_storel_epi64((__m128i*)ab, _mm_andnot_si128(mb, old));
		}
		else
			for (unsigned bb = bits; bb; bb &= bb - 1)
			{
				int i = __builtin_ctz(bb);

				ab[i] = (uint8_t)(cb[i] >> 16 & 31);
			}
	}
	return __builtin_popcount(bits);
}
#endif

typedef int (*SpGroupFn)(SpriteJob*, int, int, uint32_t, int32_t, uint32_t, int);

GE_INLINE uint32_t SpRows(SpriteJob* j, int ya, int yb, const int mode, SpGroupFn grp)
{
	GE* g			   = j->g;
	const int x0 = j->x0, y0 = j->y0, w = j->w, xs = j->xs, v0 = j->v0;
	const int textured = mode != NAT_FLAT;
	const int opaque   = (blend & 3) != 2 || blend_k == 0xFFFFFF;
	const uint32_t flat = textured ? 0 : (rd(g, j->pc + 16) & 0xFFFF) | 0x100000u;
	uint32_t counted   = 0;

	for (int y = ya; y < yb; y++)
	{
		int yy = y0 + y;
		int xa = xs < -x0 ? -x0 : xs, xb = w > 1024 - x0 ? 1024 - x0 : w;
		uint32_t rowo;
		int32_t trow;

		if (yy < g->top)
			continue;
		if (yy < 0 || yy >= 1024 || xa >= xb)
		{
			counted += SpriteNativeGeneric(j, y, y + 1);
			continue;
		}
		rowo = g->surface + (uint32_t)(yy >> 3) * 16384 + (uint32_t)(yy & 7) * 64 - RAM_BASE;
		{
			uint32_t xx0 = (uint32_t)(x0 + xa), xx1 = (uint32_t)(x0 + xb - 1);
			uint32_t of	 = rowo + (xx0 >> 5) * 512 + (xx0 & 31) * 2, ol = rowo + (xx1 >> 5) * 512 + (xx1 & 31) * 2;

			if (!(of < g->ram_size - 1 && ol < g->ram_size - 1))
			{
				counted += SpriteNativeGeneric(j, y, y + 1);
				continue;
			}
		}
		trow = textured ? TexRowOffset(v0 + y) : 0;
		int x = xa;
		for (; x < xb && ((x0 + x) & 7); x++)
			counted += (uint32_t)SpScalar(j, x, yy, 1, rowo, trow, flat, textured, opaque);
		if (grp)
			for (; x + 8 <= xb; x += 8)
				counted += (uint32_t)grp(j, x, yy, rowo, trow, flat, opaque);
		for (; x < xb; x++)
			counted += (uint32_t)SpScalar(j, x, yy, 1, rowo, trow, flat, textured, opaque);
	}
	return counted;
}

#ifdef GE_AVX2
#	define SP_VARIANT(NAME, MODE) \
		__attribute__((target("avx2"))) static int NAME##_g(SpriteJob* j, int x, int yy, uint32_t rowo, int32_t trow, \
															uint32_t flat, int opaque) \
		{ \
			return SpGroup8(j, x, yy, rowo, trow, flat, MODE, opaque); \
		} \
		__attribute__((target("avx2"))) static uint32_t NAME##_v(SpriteJob* j, int ya, int yb) \
		{ \
			return SpRows(j, ya, yb, MODE, NAME##_g); \
		} \
		static uint32_t NAME(SpriteJob* j, int ya, int yb) \
		{ \
			return SpRows(j, ya, yb, MODE, NULL); \
		}
#else
#	define SP_VARIANT(NAME, MODE) \
		static uint32_t NAME(SpriteJob* j, int ya, int yb) \
		{ \
			return SpRows(j, ya, yb, MODE, NULL); \
		} \
		static uint32_t NAME##_v(SpriteJob* j, int ya, int yb) \
		{ \
			return SpRows(j, ya, yb, MODE, NULL); \
		}
#endif
SP_VARIANT(SpFlat, NAT_FLAT)
SP_VARIANT(SpPal4, NAT_PAL4)
SP_VARIANT(SpPal8, NAT_PAL8)
SP_VARIANT(SpC555, NAT_C555)
SP_VARIANT(Sp4444, NAT_4444)

static uint32_t SpriteNative(SpriteJob* j, int ya, int yb)
{
	const int vec = NatVecOn();

	if (j->tint || j->da || natslot >= 0 || watch_x >= 0 || j->g->ram_size < 4)
		return SpriteNativeGeneric(j, ya, yb);
	if (!(j->f & 1))
		return vec ? SpFlat_v(j, ya, yb) : SpFlat(j, ya, yb);
	if (!tc.ok)
		return SpriteNativeGeneric(j, ya, yb);
	switch (tc.bpp)
	{
		case 4:
			return vec ? SpPal4_v(j, ya, yb) : SpPal4(j, ya, yb);
		case 8:
			return vec ? SpPal8_v(j, ya, yb) : SpPal8(j, ya, yb);
		default:
			if (tc.a4444)
				return vec ? Sp4444_v(j, ya, yb) : Sp4444(j, ya, yb);
			return vec ? SpC555_v(j, ya, yb) : SpC555(j, ya, yb);
	}
}

typedef uint32_t (*NatFn)(GE*, const TriPrep*, int, int);

/* NULL when the generic RasterRows has to do it. */
static NatFn NatPick(GE* g, const TriPrep* t)
{
	const int shaded = t->lit || t->fog;
	const int vec	 = NatVecOn();

	if (pk != 1 || natslot >= 0 || watch_x >= 0 || g->ram_size < 4)
		return NULL;
#define NAT_CHOOSE(NAME) (vec ? (shaded ? NAME##_shaded_v : NAME##_plain_v) : (shaded ? NAME##_shaded : NAME##_plain))
	if (!g->tex_bpp)
		return NAT_CHOOSE(NatFlat);
	if (!tc.ok || filter_on <= 0)
		return NULL;
	switch (tc.bpp)
	{
		case 4:
			return NAT_CHOOSE(NatPal4);
		case 8:
			return NAT_CHOOSE(NatPal8);
		default:
			return tc.a4444 ? NAT_CHOOSE(Nat4444) : NAT_CHOOSE(NatC555);
	}
#undef NAT_CHOOSE
}

/* Rows yb..ye of one prepared triangle; returns the pixels it counted. */
static uint32_t RasterRows(GE* g, const TriPrep* t, int yb, int ye)
{
	NatFn nat = NatPick(g, t);

	if (nat)
		return nat(g, t, yb, ye);
	const V3 a = t->a, b = t->b, c = t->c;
	const float ra = t->ra, rb = t->rb, rc = t->rc, ua = t->ua, ub = t->ub, uc = t->uc, va = t->va, vb = t->vb,
				vc = t->vc, rarea = t->rarea, s0 = t->s0, s1 = t->s1;
	const float *la = t->la, *lb = t->lb, *lc = t->lc;
	const int lit = t->lit, fog = t->fog, ztest = t->ztest;
	const int x0 = t->x0, x1 = t->x1;
	uint32_t counted = 0;

	if (yb < t->y0)
		yb = t->y0;
	if (ye > t->y1)
		ye = t->y1;
	for (int y = yb; y <= ye; y++)
	{
		float py_ = (float)y + 0.5f;
		/* the span where w0, w1, w2 >= 0 on this row (one pixel of slack each
		 * side; the exact test below still decides) */
		float w0x = ((c.x - b.x) * (py_ - b.y) + (c.y - b.y) * b.x) * rarea; /* w0 at Px = 0 */
		float w1x = ((a.x - c.x) * (py_ - c.y) + (a.y - c.y) * c.x) * rarea;
		float lo = (float)x0, hi = (float)x1 + 1;
		/* w = s * Px + w_at_0 >= 0 */
		float ss[3] = {s0, s1, -s0 - s1}, ww[3] = {w0x, w1x, 1.0f - w0x - w1x};
		for (int i = 0; i < 3; i++)
		{
			if (ss[i] > 0)
			{
				float tt = -ww[i] / ss[i];
				if (tt > lo)
					lo = tt;
			}
			else if (ss[i] < 0)
			{
				float tt = -ww[i] / ss[i];
				if (tt < hi)
					hi = tt;
			}
			else if (ww[i] < -1e-4f)
			{
				lo = hi + 1;
				break;
			}
		}
		int xs = (int)floorf(lo - 0.5f) - 1, xe = (int)ceilf(hi - 0.5f) + 1;
		if (xs < x0)
			xs = x0;
		if (xe > x1)
			xe = x1;
		for (int x = xs; x <= xe; x++)
		{
			float px_ = (float)x + 0.5f;
			float w0  = Edge(b.x, b.y, c.x, c.y, px_, py_) * rarea;
			float w1  = Edge(c.x, c.y, a.x, a.y, px_, py_) * rarea;
			float w2  = 1.0f - w0 - w1;
			if (w0 < 0 || w1 < 0 || w2 < 0)
				continue;
			float z	  = 1.0f / (w0 * ra + w1 * rb + w2 * rc);
			float* zp = ZAT(x, y);
			if (ztest && z >= *zp)
				continue;
			uint32_t col;
			if (g->tex_bpp)
			{
				col = Filtered(g, (w0 * ua + w1 * ub + w2 * uc) * z, (w0 * va + w1 * vb + w2 * vc) * z);
				if (!col)
					continue;
			}
			else
				col = a.c | 0x100000u;
			if (lit || fog)
			{
				float l[3];
				for (int k = 0; k < 3; k++)
					l[k] = (w0 * la[k] + w1 * lb[k] + w2 * lc[k]) * z;
				col = Shade(col, l, z);
			}
			uint16_t* p = Px(g, x, y);
			if (p)
			{
				*p = BlendPx(*p, col);
				if (zenable)
					*zp = z;
				if (pk == 1)
				{
					counted++;
					Watch(g, x, y, *p);
					NatMark(x, y, *p);
				}
				*AAT(x, y) = g->tex_bpp && (g->tex_fmt & 0x100) ? (uint8_t)(col >> 16 & 31) : 0;
			}
		}
	}
	return counted;
}

/* ---- triangle batches ----------------------------------------------------
 * The triangles of one vertex record share every piece of render state, so
 * they are collected and drawn together. Each triangle is still drawn in
 * submission order (finer pass first, then native) within any one row of the
 * surface, and rows never share a pixel, so splitting the rows over threads
 * gives exactly the picture of drawing triangle after triangle. */
typedef struct
{
	V3 v[3];
} BatchTri;

#define BAND_ROWS 16

static struct
{
	BatchTri* tri;
	TriPrep* nat;
	TriPrep* hi;
	size_t count, cap, prep_cap;
	int active;
} bt;

typedef struct
{
	GE* g;
	const TriPrep *nat, *hi;
	size_t count;
	int slot, rmin;
	uint32_t pixels;
	SpinLock lock;
} BandJob;

static void BandRun(BandJob* job, int r0, int r1)
{
	GE* g			  = job->g;
	const int k		  = hk;
	uint32_t counted = 0;

	for (size_t i = 0; i < job->count; i++)
	{
		if (job->hi && job->hi[i].valid)
		{
			pk		= k;
			cur		= job->slot;
			natslot = -1;
			RasterRows(g, &job->hi[i], r0 * k, r1 * k + k - 1);
		}
		pk		= 1;
		natslot = job->slot;
		if (job->nat[i].valid)
			counted += RasterRows(g, &job->nat[i], r0, r1);
	}
	pk		= 1;
	natslot = -1;
	SpinLock_Lock(&job->lock);
	job->pixels += counted;
	SpinLock_Unlock(&job->lock);
}

static void BandChunk(uint32_t begin, uint32_t end, void* user)
{
	BandJob* job = (BandJob*)user;

	for (uint32_t b = begin; b < end; b++)
	{
		int r0 = job->rmin + (int)b * BAND_ROWS;

		BandRun(job, r0, r0 + BAND_ROWS - 1);
	}
}

static int RectsTouch(int ax0, int ay0, int ax1, int ay1, int bx0, int by0, int bx1, int by1)
{
	return ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1;
}

/* True when drawing could change the texels or the palette a later triangle
 * of the batch reads, which would make the order of the rows matter. */
static int TextureTouched(GE* g, int x0, int y0, int x1, int y1)
{
	int bpp = g->tex_bpp == 4 || g->tex_bpp == 8 ? g->tex_bpp : 16;
	int w = 8 << (g->tex_fmt & 7), h = 8 << (g->tex_fmt >> 3 & 7);
	int sw = bpp == 4 ? w >> 2 : bpp == 8 ? w >> 1 : w;

	if (RectsTouch(x0, y0, x1, y1, g->tex_x, g->tex_y, g->tex_x + sw - 1, g->tex_y + h - 1))
		return 1;
	return bpp != 16 && RectsTouch(x0, y0, x1, y1, g->pal_x, g->pal_y, g->pal_x + (bpp == 4 ? 15 : 255), g->pal_y);
}

/* VFLASH_PROF counters: how the triangle batches were dispatched. */
static struct
{
	uint64_t batches, parallel, small_batch, few_rows, fallback, tris, pixels;
} bstat;

void Ge_ProfReport(char* out, size_t size)
{
	snprintf(out, size,
			 "[PROF] ge batches: %llu (parallel %llu, serial small %llu, serial few rows %llu, texture fallback %llu), "
			 "%llu triangles, %llu estimated pixels, %u threads\n",
			 (unsigned long long)bstat.batches, (unsigned long long)bstat.parallel, (unsigned long long)bstat.small_batch,
			 (unsigned long long)bstat.few_rows, (unsigned long long)bstat.fallback, (unsigned long long)bstat.tris,
			 (unsigned long long)bstat.pixels, Threads_Count());
	memset(&bstat, 0, sizeof bstat);
}


/* ---- GPU recording --------------------------------------------------------------
 * Everything gpu_ge.h's back end draws is worked out here with the same numbers
 * the finer software pass uses. */
static void GpuReset(void)
{
	gpu_scale = 0;
	memset(gpu_slot, 0, sizeof(gpu_slot));
}

static void GpuTouch(int slot, int x0, int x1, int y0, int y1)
{
	if (y0 < 0)
		y0 = 0;
	if (y1 > 1023)
		y1 = 1023;
	if (x0 < 0)
		x0 = 0;
	if (x1 > 1023)
		x1 = 1023;
	if (y1 < y0 || x1 < x0)
		return;
	if (!gpu_slot[slot].dirty)
	{
		gpu_slot[slot].dirty = 1;
		gpu_slot[slot].r0	 = y0;
		gpu_slot[slot].r1	 = y1;
		gpu_slot[slot].c0	 = x0;
		gpu_slot[slot].c1	 = x1;
		return;
	}
	if (y0 < gpu_slot[slot].r0)
		gpu_slot[slot].r0 = y0;
	if (y1 > gpu_slot[slot].r1)
		gpu_slot[slot].r1 = y1;
	if (x0 < gpu_slot[slot].c0)
		gpu_slot[slot].c0 = x0;
	if (x1 > gpu_slot[slot].c1)
		gpu_slot[slot].c1 = x1;
}

static uint64_t HashMix(uint64_t h, uint64_t v)
{
	h ^= v;
	h *= 0x9E3779B97F4A7C15ull;
	return h ^ (h >> 29);
}

/* n pixels of surface row y from x (inside one 32-pixel run), or NULL when any is outside RAM */
static const uint8_t* SurfRun(GE* g, int x, int y, int n)
{
	const uint16_t* a = NatPx(g, x, y);
	const uint16_t* b = NatPx(g, x + n - 1, y);

	return a && b ? (const uint8_t*)a : NULL;
}

static uint64_t HashBytes(uint64_t h, const uint8_t* p, size_t n)
{
	for (; n >= 8; n -= 8, p += 8)
	{
		uint64_t q;

		memcpy(&q, p, 8);
		h = HashMix(h, q);
	}
	for (; n >= 2; n -= 2, p += 2)
	{
		uint16_t q;

		memcpy(&q, p, 2);
		h = HashMix(h, q);
	}
	return h;
}

/* Identity of the current texture: its place, format and what is in it and in its palette. */
static uint64_t GpuTexKey(GE* g, int* wo, int* ho)
{
	int w	= 8 << (g->tex_fmt & 7), h = 8 << (g->tex_fmt >> 3 & 7);
	int bpp = g->tex_bpp == 4 || g->tex_bpp == 8 ? g->tex_bpp : 16;
	int sw	= bpp == 4 ? w >> 2 : bpp == 8 ? w >> 1 : w;
	uint64_t k = HashMix(0x5EED, (uint64_t)(g->tex_fmt & 0xFFF) | (uint64_t)bpp << 16);
	int n	= bpp == 4 ? 16 : bpp == 8 ? 256 : 0;

	k = HashMix(k, (uint64_t)(uint32_t)g->tex_x | (uint64_t)(uint32_t)g->tex_y << 32);
	k = HashMix(k, (uint64_t)(uint32_t)g->pal_x | (uint64_t)(uint32_t)g->pal_y << 32);
	k = HashMix(k, (uint64_t)w | (uint64_t)h << 32);
	for (int v = 0; v < h; v++)
		for (int x = g->tex_x; x < g->tex_x + sw;)
		{
			int run			 = 32 - (x & 31) < g->tex_x + sw - x ? 32 - (x & 31) : g->tex_x + sw - x;
			const uint8_t* p = SurfRun(g, x, g->tex_y + v, run);

			k = p ? HashBytes(k, p, (size_t)run * 2) : HashMix(k, 0xDEAD);
			x += run;
		}
	for (int i = 0; i < n;)
	{
		int x = g->pal_x + i, run = 32 - (x & 31) < n - i ? 32 - (x & 31) : n - i;
		const uint8_t* p = SurfRun(g, x, g->pal_y, run);

		k = p ? HashBytes(k, p, (size_t)run * 2) : HashMix(k, 0xDEAD);
		i += run;
	}
	*wo = w;
	*ho = h;
	return k;
}

static struct
{
	uint64_t key, used;
	int w, h, valid;
} gtex[GPUGE_TEXTURES];
static uint64_t gtex_stamp;
static uint8_t* gtex_rgba;

/* The GPU's copy of the current texture (uploaded when it is new or has changed). */
static int GpuTexture(GE* g, int* wm, int* hm)
{
	int w, h, victim = 0;
	uint64_t t0	 = PROF_BEGIN();
	uint64_t key = GpuTexKey(g, &w, &h);

	PROF_END(PROF_GPU_KEY, t0);

	*wm = w - 1;
	*hm = h - 1;
	for (int i = 0; i < GPUGE_TEXTURES; i++)
		if (gtex[i].valid && gtex[i].key == key)
		{
			gtex[i].used = ++gtex_stamp;
			return i;
		}
	for (int i = 1; i < GPUGE_TEXTURES; i++)
	{
		if (!gtex[victim].valid)
			break;
		if (!gtex[i].valid || gtex[i].used < gtex[victim].used)
			victim = i;
	}
	if (!gtex_rgba)
		gtex_rgba = (uint8_t*)malloc(1024u * 1024u * 4u);
	if (!gtex_rgba)
		return -1;
	t0 = PROF_BEGIN();
	{
		TexCtx saved = tc;

		TexSetup(g);
		for (int v = 0; v < h; v++)
			for (int u = 0; u < w; u++)
			{
				uint32_t c	= tc.ok ? Tfetch(u, v) : Texel(g, u, v);
				uint8_t* o = gtex_rgba + ((size_t)v * (size_t)w + (size_t)u) * 4;

				o[0] = (uint8_t)(c & 31);
				o[1] = (uint8_t)(c >> 5 & 31);
				o[2] = (uint8_t)(c >> 10 & 31);
				o[3] = (uint8_t)(c >> 16 & 31);
			}
		tc = saved;
	}
	GpuGe_Texture(victim, w, h, gtex_rgba);
	PROF_END(PROF_GPU_PREP, t0);
	gtex[victim].key   = key;
	gtex[victim].w	   = w;
	gtex[victim].h	   = h;
	gtex[victim].valid = 1;
	gtex[victim].used  = ++gtex_stamp;
	return victim;
}

/* The rectangle of target pixels [hx0, hx1) x [hy0, hy1) as native pixels, clamped. */
static int NativeBox(GE* g, int hx0, int hy0, int hx1, int hy1, int* x0, int* y0, int* x1, int* y1)
{
	*x0 = hx0 / hk;
	*x1 = (hx1 - 1) / hk;
	*y0 = hy0 / hk;
	*y1 = (hy1 - 1) / hk;
	if (*x0 < 0)
		*x0 = 0;
	if (*x1 > 1023)
		*x1 = 1023;
	if (*y0 < g->top)
		*y0 = g->top;
	if (*y1 > 1023)
		*y1 = 1023;
	return *x1 >= *x0 && *y1 >= *y0;
}

static uint16_t* gpu_back;

/* What a blend onto a pixel nothing has drawn yet mixes with: the guest's pixels, as they are now. */
static void GpuBackdrop(GE* g, int hx0, int hy0, int hx1, int hy1)
{
	int x0, y0, x1, y1, w, h;

	uint64_t t0 = PROF_BEGIN();

	if (!NativeBox(g, hx0, hy0, hx1, hy1, &x0, &y0, &x1, &y1))
		return;
	w = x1 - x0 + 1;
	h = y1 - y0 + 1;
	if (!gpu_back)
		gpu_back = (uint16_t*)malloc(1024u * 1024u * 2u);
	if (!gpu_back)
		return;
	for (int y = y0; y <= y1; y++)
		for (int x = x0; x <= x1;)
		{
			int run			 = 32 - (x & 31) < x1 - x + 1 ? 32 - (x & 31) : x1 - x + 1;
			const uint8_t* p = SurfRun(g, x, y, run);
			uint16_t* d		 = gpu_back + (size_t)(y - y0) * (size_t)w + (size_t)(x - x0);

			if (p)
				memcpy(d, p, (size_t)run * 2);
			else
				for (int i = 0; i < run; i++)
					d[i] = 0x8000;
			x += run;
		}
	GpuGe_Backdrop(x0, y0, w, h, gpu_back);
	PROF_END(PROF_GPU_PREP, t0);
}

/* Pixels the video engine may take from the shadow are those whose stamp still matches the
 * surface: mark the guest's own pixel under the rectangle where nothing has been stamped. */
static void GpuStamp(GE* g, int slot, int hx0, int hy0, int hx1, int hy1)
{
	int x0, y0, x1, y1;
	uint64_t t0 = PROF_BEGIN();

	if (!NativeBox(g, hx0, hy0, hx1, hy1, &x0, &y0, &x1, &y1))
		return;
	for (int y = y0; y <= y1; y++)
	{
		uint16_t* nat = shadow[slot].nat + (size_t)y * 1024;

		for (int x = x0; x <= x1; x++)
			if (!nat[x])
			{
				const uint16_t* p = NatPx(g, x, y);

				if (p)
					nat[x] = (uint16_t)((*p & 0x7FFF) | 0x8000);
			}
		shadow[slot].dirty[y] = 1;
	}
	GpuTouch(slot, x0, x1, y0, y1);
	PROF_END(PROF_GPU_PREP, t0);
}

static void GeGpuFill(GE* g, int slot, int x0, int y0, int w, int h, uint16_t c)
{
	int K = hk, dim = 1024 * hk;
	int ax = x0 * K, ay = y0 * K, bx = ax + w * K, by = ay + h * K;
	GpuFill f;

	if (g->clip_x1 || g->clip_y1)
	{
		if (ax < g->clip_x0 * K)
			ax = g->clip_x0 * K;
		if (ay < g->clip_y0 * K)
			ay = g->clip_y0 * K;
		if (bx > (g->clip_x1 + 1) * K)
			bx = (g->clip_x1 + 1) * K;
		if (by > (g->clip_y1 + 1) * K)
			by = (g->clip_y1 + 1) * K;
	}
	if (ax < 0)
		ax = 0;
	if (ay < g->top * K)
		ay = g->top * K;
	if (bx > dim)
		bx = dim;
	if (by > dim)
		by = dim;
	if (bx <= ax || by <= ay)
		return;
	f.slot	= slot;
	f.x0	= ax;
	f.y0	= ay;
	f.x1	= bx;
	f.y1	= by;
	f.top	= g->top * K;
	f.color = c;
	GpuGe_Fill(&f);
	GpuTouch(slot, ax / K, (bx - 1) / K, ay / K, (by - 1) / K);
	for (int y = ay / K; y <= (by - 1) / K && y < 1024; y++)
		shadow[slot].dirty[y] = 1;
}

static void GpuDepthFill(GE* g, int x0, int y0, int w, int h, float depth)
{
	int K = hk, dim = 1024 * hk;
	int ax = x0 * K, ay = y0 * K, bx = (x0 + w) * K, by = (y0 + h) * K;

	(void)g;
	if (ax < 0)
		ax = 0;
	if (ay < 0)
		ay = 0;
	if (bx > dim)
		bx = dim;
	if (by > dim)
		by = dim;
	if (bx > ax && by > ay)
		GpuGe_DepthFill(ax, ay, bx, by, depth);
}

static void GeGpuSprite(const SpriteJob* j)
{
	GE* g = j->g;
	const int K = hk, dim = 1024 * hk, textured = (int)(j->f & 1);
	const int on = (blend & 3) == 2;
	GpuSprite s;
	int ax = (j->x0 + j->xs) * K, bx = (j->x0 + j->w) * K, ay = (j->y0 + j->ys) * K, by = (j->y0 + j->h) * K;

	if (ax < 0)
		ax = 0;
	if (ay < g->top * K)
		ay = g->top * K;
	if (bx > dim)
		bx = dim;
	if (by > dim)
		by = dim;
	if (bx <= ax || by <= ay)
		return;
	memset(&s, 0, sizeof(s));
	s.slot	  = j->slot;
	s.scale	  = K;
	s.top	  = g->top * K;
	s.x0	  = ax;
	s.y0	  = ay;
	s.x1	  = bx;
	s.y1	  = by;
	s.ox	  = j->x0 * K;
	s.oy	  = j->y0 * K;
	s.tex	  = -1;
	s.u0	  = j->u0;
	s.v0	  = j->v0;
	s.w		  = j->w;
	s.h		  = j->h;
	s.smooth  = textured && hiFilter == 2;
	s.tint	  = j->tint;
	s.t4444	  = j->t4444;
	s.da	  = j->da;
	s.sdepth  = j->sdepth;
	s.zenable = zenable;
	s.flat	  = (rd(g, j->pc + 16) & 0xFFFF) | 0x100000u;
	s.cw	  = j->cw;
	s.sz	  = j->sz;
	s.blend_on = on;
	s.blend_k  = blend_k;
	s.need_dst = (on && blend_k != 0xFFFFFF) || j->t4444;
	if (textured)
	{
		s.tex = GpuTexture(g, &s.wm, &s.hm);
		if (s.tex < 0)
			return;
	}
	if (s.need_dst || s.da)
		GpuBackdrop(g, ax, ay, bx, by);
	GpuStamp(g, j->slot, ax, ay, bx, by);
	GpuGe_Sprite(&s);
}

static void GpuTris(GE* g, int slot, size_t n)
{
	static float* buf;
	static size_t cap;
	const int on = (blend & 3) == 2, a4444 = g->tex_bpp && (g->tex_fmt & 0x100);
	int count = 0, bx0 = 0x7FFFFFFF, by0 = 0x7FFFFFFF, bx1 = -1, by1 = -1;
	GpuTriState st;
	const int dim = 1024 * hk;

	if (n > cap)
	{
		float* nb = (float*)realloc(buf, n * GPUGE_TRI_FLOATS * sizeof(float));

		if (!nb)
			return;
		buf = nb;
		cap = n;
	}
	for (size_t i = 0; i < n; i++)
	{
		const TriPrep* t = &bt.hi[i];
		float* o		 = buf + (size_t)count * GPUGE_TRI_FLOATS;
		int x1			 = t->x1 + 1 > dim ? dim : t->x1 + 1, y1 = t->y1 + 1 > dim ? dim : t->y1 + 1;

		if (!t->valid || x1 <= t->x0 || y1 <= t->y0)
			continue;
		o[0]  = t->a.x;
		o[1]  = t->a.y;
		o[2]  = t->b.x;
		o[3]  = t->b.y;
		o[4]  = t->c.x;
		o[5]  = t->c.y;
		o[6]  = t->ra;
		o[7]  = t->rb;
		o[8]  = t->rc;
		o[9]  = t->ua;
		o[10] = t->ub;
		o[11] = t->uc;
		o[12] = t->va;
		o[13] = t->vb;
		o[14] = t->vc;
		o[15] = t->rarea;
		for (int k = 0; k < 3; k++)
		{
			o[16 + k] = t->la[k];
			o[19 + k] = t->lb[k];
			o[22 + k] = t->lc[k];
		}
		o[25] = (float)t->a.c;
		o[26] = o[27] = 0;
		o[28] = (float)t->x0;
		o[29] = (float)t->y0;
		o[30] = (float)x1;
		o[31] = (float)y1;
		if (t->x0 < bx0)
			bx0 = t->x0;
		if (t->y0 < by0)
			by0 = t->y0;
		if (x1 > bx1)
			bx1 = x1;
		if (y1 > by1)
			by1 = y1;
		count++;
	}
	if (!count)
		return;
	memset(&st, 0, sizeof(st));
	if (filter_on < 0)
		WarmOptions();
	st.slot	  = slot;
	st.scale  = hk;
	st.top	  = g->top * hk;
	st.x0	  = bx0;
	st.y0	  = by0;
	st.x1	  = bx1;
	st.y1	  = by1;
	st.tex	  = -1;
	st.filter = filter_on && hiFilter != 0;
	st.litfog = bt.hi[0].lit || bt.hi[0].fog;
	st.fog	  = (rflags & 8) && fog_end != fog_start;
	st.fs	  = half((uint16_t)fog_start);
	st.fe	  = half((uint16_t)fog_end);
	st.fogcol = fog_col;
	st.ztest  = zenable && !g->nodepth;
	st.zwrite = zenable;
	st.a4444  = a4444;
	st.blend_on = on;
	st.blend_k	= blend_k;
	st.need_dst = (on && blend_k != 0xFFFFFF) || a4444;
	if (g->tex_bpp)
	{
		st.tex = GpuTexture(g, &st.wm, &st.hm);
		if (st.tex < 0)
			return;
	}
	if (st.need_dst)
		GpuBackdrop(g, bx0, by0, bx1, by1);
	GpuStamp(g, slot, bx0, by0, bx1, by1);
	GpuGe_Tris(&st, buf, count);
}

/* A TriPrep's lit / fog flags are per triangle: the batch shares the render state but lighting
 * can be off for some of its vertices. Any triangle needing it turns it on for the shader, which
 * is exact for the others because their light is 1 and fog is off. */

static void GpuFlush(int slot)
{
	static uint16_t* tmp;
	size_t dim = 1024u * (size_t)hk;
	int r0, r1, c0, c1;

	if (!gpu_on || !gpu_slot[slot].dirty || !shadow[slot].px)
		return;
	r0 = gpu_slot[slot].r0 * hk;
	r1 = (gpu_slot[slot].r1 + 1) * hk;
	c0 = (gpu_slot[slot].c0 * hk) & ~1;
	c1 = (gpu_slot[slot].c1 + 1) * hk;
	c1 = (c1 + 1) & ~1;
	gpu_slot[slot].dirty = 0;
	if (r1 > (int)dim)
		r1 = (int)dim;
	if (c1 > (int)dim)
		c1 = (int)dim;
	if (!gpu_check)
	{
		uint64_t t0 = PROF_BEGIN();

		GpuGe_Read(slot, shadow[slot].px, r0, r1, c0, c1);
		PROF_END(PROF_GPU_READ, t0);
		return;
	}
	if (!tmp)
		tmp = (uint16_t*)malloc(4096u * 4096u * 2u);
	if (!tmp)
		return;
	GpuGe_Read(slot, tmp, r0, r1, 0, (int)dim);
	for (int y = r0; y < r1; y++)
	{
		const uint16_t* a = tmp + (size_t)y * dim;
		const uint16_t* b = shadow[slot].px + (size_t)y * dim;

		for (size_t x = 0; x < dim; x++)
		{
			uint16_t ga = a[x], cb = b[x];

			if ((ga ^ cb) & 0x8000)
			{
				gpu_stat.covered++;
				continue;
			}
			if (ga & 0x8000)
				continue;
			gpu_stat.both++;
			if (ga != cb)
			{
				int m = 0;

				for (int k = 0; k < 3; k++)
				{
					int d = (ga >> (5 * k) & 31) - (cb >> (5 * k) & 31);

					d = d < 0 ? -d : d;
					m = d > m ? d : m;
				}
				if (m == 1)
					gpu_stat.off1++;
				else if (m > 1)
					gpu_stat.offN++;
			}
		}
	}
	if (++gpu_stat.reads % 120 == 0)
	{
		Log_Info("Gpu", "check: %llu pixels drawn by both, %llu off by one, %llu further off, %llu drawn by only one",
				 (unsigned long long)gpu_stat.both, (unsigned long long)gpu_stat.off1, (unsigned long long)gpu_stat.offN,
				 (unsigned long long)gpu_stat.covered);
	}
}

void Ge_GpuCheckReport(char* out, size_t size)
{
	snprintf(out, size, "[GPUCHECK] %llu drawn by both, %llu off by one, %llu further off, %llu by only one side\n",
			 (unsigned long long)gpu_stat.both, (unsigned long long)gpu_stat.off1, (unsigned long long)gpu_stat.offN,
			 (unsigned long long)gpu_stat.covered);
}

/* mode: 0 the CPU draws the finer pass, 1 the GPU does (a back end must be open), 2 both, compared
 * (also VFLASH_GPUCHECK=1). */
int Ge_SetGpu(int mode)
{
	if (getenv("VFLASH_GPUCHECK") && atoi(getenv("VFLASH_GPUCHECK")) && mode == 1)
		mode = 2;
	for (int i = 0; i < GPUGE_TEXTURES; i++)
		gtex[i].valid = 0;
	gpu_on	  = mode > 0 && GpuGe_IsOpen();
	gpu_check = gpu_on && mode == 2;
	ShadowFree();
	return gpu_on;
}

int Ge_GpuActive(void)
{
	return gpu_on;
}

static void BatchDraw(GE* g, const BatchTri* tris, size_t n)
{
	int slot = hk > 1 && !g->no3d ? ShadowSelect(g) : -1;
	size_t i;
	int rmin = 0x7FFFFFFF, rmax = -1;
	int bx0 = 0x7FFFFFFF, bx1 = -1;
	uint64_t estimate = 0;
	BandJob job;

	if (n > bt.prep_cap)
	{
		TriPrep* nat = (TriPrep*)realloc(bt.nat, n * sizeof(TriPrep));
		TriPrep* hi;

		if (!nat)
			return;
		bt.nat = nat;
		hi	   = (TriPrep*)realloc(bt.hi, n * sizeof(TriPrep));
		if (!hi)
			return;
		bt.hi		= hi;
		bt.prep_cap = n;
	}
	if (g->tex_bpp)
		TexSetup(g);
	for (i = 0; i < n; i++)
	{
		const V3 *v = tris[i].v;

		pk = 1;
		RasterPrep(g, v[0], v[1], v[2], &bt.nat[i]);
		if (bt.nat[i].valid)
		{
			const TriPrep* t = &bt.nat[i];
			uint64_t area	 = (uint64_t)(t->x1 - t->x0 + 1 > 0 ? t->x1 - t->x0 + 1 : 0) *
							   (uint64_t)(t->y1 - t->y0 + 1 > 0 ? t->y1 - t->y0 + 1 : 0);

			estimate += area;
			if (t->y0 < rmin)
				rmin = t->y0;
			if (t->y1 > rmax)
				rmax = t->y1;
			if (t->x0 < bx0)
				bx0 = t->x0;
			if (t->x1 > bx1)
				bx1 = t->x1;
		}
		bt.hi[i].valid = 0;
		if (slot >= 0)
		{
			V3 a = v[0], b = v[1], c = v[2];
			float kf = (float)hk;

			a.x *= kf;
			a.y *= kf;
			b.x *= kf;
			b.y *= kf;
			c.x *= kf;
			c.y *= kf;
			pk = hk;
			RasterPrep(g, a, b, c, &bt.hi[i]);
			pk = 1;
			if (bt.hi[i].valid)
			{
				const TriPrep* t = &bt.hi[i];

				if (t->y0 / hk < rmin)
					rmin = t->y0 / hk;
				if (t->y1 / hk > rmax)
					rmax = t->y1 / hk;
				if (t->x0 / hk < bx0)
					bx0 = t->x0 / hk;
				if (t->x1 / hk > bx1)
					bx1 = t->x1 / hk;
			}
		}
	}
	if (n > 1 && g->tex_bpp && rmax >= rmin && TextureTouched(g, bx0, rmin / BAND_ROWS * BAND_ROWS, bx1, rmax))
	{
		bstat.fallback++;
		for (i = 0; i < n; i++)
			BatchDraw(g, tris + i, 1);
		return;
	}
	for (i = 0; i < n; i++)
		g->tris += bt.nat[i].valid;
	if (rmax < rmin)
		return;
	job.g		= g;
	job.nat		= bt.nat;
	job.hi		= slot >= 0 ? bt.hi : NULL;
	if (slot >= 0 && gpu_on)
	{
		GpuTris(g, slot, n);
		if (!gpu_check)
			job.hi = NULL;
	}
	job.count	= n;
	job.slot	= slot;
	job.pixels	= 0;
	job.lock	= 0;
	rmin		= rmin / BAND_ROWS * BAND_ROWS;
	job.rmin	= rmin;
	if (slot >= 0 && !(gpu_on && !gpu_check))
		estimate *= 1 + (uint64_t)hk * (uint64_t)hk;
	bstat.batches++;
	bstat.tris += n;
	bstat.pixels += estimate;
	if (estimate >= PARALLEL_MIN_PIXELS && Threads_Count() > 1 && rmax - rmin >= BAND_ROWS)
	{
		bstat.parallel++;
		Threads_ParallelFor((uint32_t)((rmax - rmin) / BAND_ROWS + 1), 1, BandChunk, &job);
	}
	else
	{
		if (estimate < PARALLEL_MIN_PIXELS)
			bstat.small_batch++;
		else
			bstat.few_rows++;
		BandRun(&job, rmin, rmax);
	}
	g->pixels += job.pixels;
}

static void BatchFlush(GE* g)
{
	bt.active = 0;
	if (bt.count)
	{
		uint64_t t0 = PROF_BEGIN();

		BatchDraw(g, bt.tri, bt.count);
		PROF_END(PROF_GE_TRI, t0);
	}
	bt.count = 0;
}

static void Raster(GE* g, V3 a, V3 b, V3 c)
{
	BatchTri t = {{a, b, c}};

	if (!bt.active)
	{
		BatchDraw(g, &t, 1);
		return;
	}
	if (bt.count == bt.cap)
	{
		size_t cap	 = bt.cap ? bt.cap * 2 : 256;
		BatchTri* nt = (BatchTri*)realloc(bt.tri, cap * sizeof(BatchTri));

		if (!nt)
		{
			BatchFlush(g);
			bt.active = 1;
			BatchDraw(g, &t, 1);
			return;
		}
		bt.tri = nt;
		bt.cap = cap;
	}
	bt.tri[bt.count++] = t;
}

/* Near plane: triangles entirely in front are drawn; crossing ones are
 * rejected, or with VFLASH_CLIP=1 clipped in view space (Sutherland-Hodgman)
 * and rasterised as a fan. */
static V3 LerpV(GE* g, V3 p, V3 q, float nz)
{
	float t = (nz - p.z) / (q.z - p.z);
	V3 o	= p;
	o.vx	= p.vx + (q.vx - p.vx) * t;
	o.vy	= p.vy + (q.vy - p.vy) * t;
	o.z		= nz;
	o.u		= p.u + (q.u - p.u) * t;
	o.v		= p.v + (q.v - p.v) * t;
	for (int k = 0; k < 3; k++)
		o.l[k] = p.l[k] + (q.l[k] - p.l[k]) * t;
	Project(g, &o);
	return o;
}

/* Per model call, for the trace: triangles submitted, all behind the near plane,
 * crossing it, and the screen box of the ones in front. */
static int st_sub, st_behind, st_cross;
static float st_x0, st_y0, st_x1, st_y1, st_z0, st_z1;

static void Tri(GE* g, V3 a, V3 b, V3 c)
{
	if (g->trace)
	{
		st_sub++;
		if (!a.ok && !b.ok && !c.ok)
			st_behind++;
		else if (!a.ok || !b.ok || !c.ok)
			st_cross++;
		else
		{
			st_x0 = fminf(st_x0, fminf(a.x, fminf(b.x, c.x)));
			st_x1 = fmaxf(st_x1, fmaxf(a.x, fmaxf(b.x, c.x)));
			st_y0 = fminf(st_y0, fminf(a.y, fminf(b.y, c.y)));
			st_y1 = fmaxf(st_y1, fmaxf(a.y, fmaxf(b.y, c.y)));
			st_z0 = fminf(st_z0, fminf(a.z, fminf(b.z, c.z)));
			st_z1 = fmaxf(st_z1, fmaxf(a.z, fmaxf(b.z, c.z)));
		}
	}
	if (a.ok && b.ok && c.ok)
	{
		Raster(g, a, b, c);
		return;
	}
	/* Triangles crossing the near plane are clipped (VFLASH_CLIP=0 rejects them
	 * instead). Rejecting lost SpongeBob's loading-screen counter top (the lower
	 * fifth of the screen black) and the last road rows in Cars' race. It was the
	 * default until 2026-09-27 because clipping drew junk - Bratz stripes, a
	 * Dingo menu wedge, Shrek title particles - but the stripes were the then
	 * unwritten skinning buffer at 0x10D44060, and none of the junk reproduced
	 * with the skinning / vertex-layout fixes in. */
	static int Clip = -1;
	if (Clip < 0)
		Clip = !getenv("VFLASH_CLIP") || atoi(getenv("VFLASH_CLIP"));
	if ((!a.ok && !b.ok && !c.ok) || !Clip)
		return;
	float nz = NearZ(g);
	if (ENVC("VFLASH_CLIPLOG"))
	{
		static int n;
		if (n++ < 40)
			TRACE(TRACE_GFX, "[CLIP] z %.3f %.3f %.3f  vx %.2f %.2f %.2f  vy %.2f %.2f %.2f near %.4f c %04X\n", a.z,
				  b.z, c.z, a.vx, b.vx, c.vx, a.vy, b.vy, c.vy, nz, a.c);
	}
	V3 in[3] = {a, b, c}, out[4];
	int n	 = 0;
	for (int i = 0; i < 3; i++)
	{
		V3 p = in[i], q = in[(i + 1) % 3];
		if (p.ok)
			out[n++] = p;
		if (p.ok != q.ok)
			out[n++] = LerpV(g, p, q, nz);
	}
	for (int i = 2; i < n; i++)
		Raster(g, out[0], out[i - 1], out[i]);
}

/* Vertex records, which the command interpreter runs like any command:
 *   0x0A000000 b      vertex buffer at b
 *   0x40ffnnnn v...   n vertices inline, a triangle strip
 *   0x44ffnnnn ...    n vertices, a triangle list
 *   0x67ffnnnn v...   n vertices inline, a skinning store (below)
 *   0x6Fffnnnn v...   n vertices inline, a polygon (fan)
 * Flags ff bit 6 (0x78 rather than 0x38/0xB8): the record holds n 16-bit
 * indices into the buffer instead of the vertices (Spider-Man's 0x4438 has
 * inline vertices, every other 0x44 seen so far indices).
 * Returns the address after the record, or 0 if w is not one. */
static uint32_t VtxAt(GE* g, uint32_t a, uint32_t w, uint32_t i)
{
	if (w >> 16 & 0x40)
		return g->vb + 4 * (rd(g, a + 4 + 4 * (i >> 1)) >> (16 * (i & 1)) & 0xFFFF);
	return a + 4 + 4 * VtxWords(w >> 16 & 0xFF) * i;
}

/* 0x67 records and flags bit 7 (every 0x6F seen is 0x6FB8): the engine's
 * skinning. Multisports stores its figures with 0x67380006 (6 vertices per
 * bone, 0x0C destinations 0x78 apart); drawing those as triangles put the
 * figures' bones behind the camera and, clipped, smeared them over the
 * screen. Instead of drawing,
 * each vertex is put through the model stage (scale 0x3C-0x3E, matrix 0x40-0x48,
 * translation 0x4C-0x4E; the normal through the matrix) and stored as a 5-word
 * 0x38-layout vertex at the vertex buffer (0x0C000000 a), the i-th at a + 20 i.
 * The game then draws the whole body with indexed 0x4078 records over that
 * buffer and identity model registers. Spider-Man's player: one 0x0C + store per
 * bone into 0x10D44060...; nothing else writes that buffer. */
static void StoreVtx(GE* g, uint32_t src, uint32_t f, uint32_t dst)
{
	uint32_t uvo = 2 + (f >> 5 & 1);
	uint32_t w0 = rd(g, src), w1 = rd(g, src + 4);
	uint32_t uv	 = (f & 0x10) ? rd(g, src + 4 * uvo) : 0;
	uint32_t col = (f & 0x08) ? rd(g, src + 4 * (uvo + (f >> 4 & 1))) : 0x7FFF;
	float x		 = half((uint16_t)w0) * Fx((uint16_t)g->reg[0x3C]);
	float y		 = half((uint16_t)(w0 >> 16)) * Fx((uint16_t)g->reg[0x3D]);
	float z		 = half((uint16_t)w1) * Fx((uint16_t)g->reg[0x3E]);
	float n[3]	 = {0, 0, 0};
	if (f & 0x20)
	{
		uint32_t w2 = rd(g, src + 8);
		n[0]		= half((uint16_t)(w1 >> 16));
		n[1]		= half((uint16_t)w2);
		n[2]		= half((uint16_t)(w2 >> 16));
	}
	float m[9];
	for (int i = 0; i < 9; i++)
		m[i] = Fx((uint16_t)g->reg[0x40 + i]);
	float o[3], on[3];
	for (int r = 0; r < 3; r++)
	{
		o[r]  = m[3 * r] * x + m[3 * r + 1] * y + m[3 * r + 2] * z + Fx((uint16_t)g->reg[0x4C + r]);
		on[r] = m[3 * r] * n[0] + m[3 * r + 1] * n[1] + m[3 * r + 2] * n[2];
	}
	if (g->trace && dst == g->vb)
		TRACE(TRACE_GFX, "[GET]   store %08X: (%.3f %.3f %.3f) -> (%.3f %.3f %.3f)\n", dst, x, y, z, o[0], o[1], o[2]);
	wr(g, dst, Ge_F16From(o[0]) | (uint32_t)Ge_F16From(o[1]) << 16);
	wr(g, dst + 4, Ge_F16From(o[2]) | (uint32_t)Ge_F16From(on[0]) << 16);
	wr(g, dst + 8, Ge_F16From(on[1]) | (uint32_t)Ge_F16From(on[2]) << 16);
	wr(g, dst + 12, uv);
	wr(g, dst + 16, col);
}

/* ---- capture of the frame's geometry (debugger's 3D viewer) -------------
 * With capture on, every triangle list / strip / fan the engine is given is
 * kept: the vertices exactly as the game stored them (position scaled by
 * registers 0x3C-0x3E, so in the model's own space), the same carried
 * through the model matrix and translation (world space), the texture
 * coordinates, the colour and what the texture state was. Triangles are
 * expanded, three vertices each. The viewer shows them and exports OBJ. */
#define CAP_MAX_VERTS 900000
#define CAP_MAX_DRAWS 8192
static int		 cap_on;
static GeCapVert* cap_v;
static GeCapDraw* cap_d;
static uint32_t	 cap_nv, cap_nd;
static GE*		 cap_g;

void Ge_CaptureEnable(int on)
{
	cap_on = on;
	if (on && !cap_v)
	{
		cap_v = (GeCapVert*)malloc(sizeof(GeCapVert) * CAP_MAX_VERTS);
		cap_d = (GeCapDraw*)malloc(sizeof(GeCapDraw) * CAP_MAX_DRAWS);
		if (!cap_v || !cap_d)
		{
			free(cap_v);
			free(cap_d);
			cap_v = NULL;
			cap_d = NULL;
			cap_on = 0;
		}
	}
	if (!on)
	{
		free(cap_v);
		free(cap_d);
		cap_v = NULL;
		cap_d = NULL;
	}
	cap_nv = cap_nd = 0;
}

int Ge_CaptureEnabled(void)
{
	return cap_on;
}

/* A new frame: what is shown is the geometry of the last complete one. */
static GeCapVert* cap_show_v;
static GeCapDraw* cap_show_d;
static uint32_t	  cap_show_nv, cap_show_nd;

void Ge_CaptureFrameStart(void)
{
	if (!cap_on || !cap_nd)
		return;
	/* publish a copy, so the viewer never reads a frame in the middle of being built */
	free(cap_show_v);
	free(cap_show_d);
	cap_show_v	= (GeCapVert*)malloc(sizeof(GeCapVert) * (cap_nv ? cap_nv : 1));
	cap_show_d	= (GeCapDraw*)malloc(sizeof(GeCapDraw) * cap_nd);
	if (cap_show_v && cap_show_d)
	{
		memcpy(cap_show_v, cap_v, sizeof(GeCapVert) * cap_nv);
		memcpy(cap_show_d, cap_d, sizeof(GeCapDraw) * cap_nd);
		cap_show_nv = cap_nv;
		cap_show_nd = cap_nd;
	}
	else
		cap_show_nv = cap_show_nd = 0;
	cap_nv = cap_nd = 0;
}

uint32_t Ge_CaptureDrawCount(void)
{
	return cap_show_nd;
}

const GeCapDraw* Ge_CaptureDraw(uint32_t i)
{
	return i < cap_show_nd ? &cap_show_d[i] : NULL;
}

const GeCapVert* Ge_CaptureVerts(uint32_t first)
{
	return first < cap_show_nv ? &cap_show_v[first] : NULL;
}

static GeCapVert CapVertex(GE* g, uint32_t a, uint32_t f, const float* m, const float* t)
{
	GeCapVert v;
	uint32_t  uvo = 2 + (f >> 5 & 1);
	uint32_t  w0 = rd(g, a), w1 = rd(g, a + 4);
	uint32_t  w3 = (f & 0x10) ? rd(g, a + 4 * uvo) : 0;
	uint32_t  w4 = (f & 0x08) ? rd(g, a + 4 * (uvo + (f >> 4 & 1))) : 0x7FFF;
	float	  x = half((uint16_t)w0) * Fx((uint16_t)g->reg[0x3C]);
	float	  y = half((uint16_t)(w0 >> 16)) * Fx((uint16_t)g->reg[0x3D]);
	float	  z = half((uint16_t)w1) * Fx((uint16_t)g->reg[0x3E]);

	v.p[0] = x;
	v.p[1] = y;
	v.p[2] = z;
	v.w[0] = m[0] * x + m[1] * y + m[2] * z + t[0];
	v.w[1] = m[3] * x + m[4] * y + m[5] * z + t[1];
	v.w[2] = m[6] * x + m[7] * y + m[8] * z + t[2];
	v.u	   = half((uint16_t)w3);
	v.v	   = half((uint16_t)(w3 >> 16));
	v.c	   = (uint16_t)w4;
	return v;
}

static void CapDraw(GE* g, uint32_t a, uint32_t w)
{
	uint32_t	op = w >> 24, n = w & 0xFFFF, f = w >> 16 & 0xFF;
	GeCapDraw*	d;
	float		m[9], t[3];
	uint32_t	tri = 0;

	if (!cap_on || !cap_v || cap_nd >= CAP_MAX_DRAWS || n < 3 || n > 20000)
		return;
	for (int i = 0; i < 9; i++)
		m[i] = Fx((uint16_t)g->reg[0x40 + i]);
	for (int i = 0; i < 3; i++)
		t[i] = Fx((uint16_t)g->reg[0x4C + i]);
	d		   = &cap_d[cap_nd];
	d->first   = cap_nv;
	d->op	   = (uint8_t)op;
	d->tex_x   = g->tex_x;
	d->tex_y   = g->tex_y;
	d->tex_bpp = g->tex_bpp;
	d->tex_fmt = g->tex_fmt;
	d->pal_x   = g->pal_x;
	d->pal_y   = g->pal_y;
	d->surface = g->surface;
	d->top	   = g->top;
	d->ysign   = FcSignY(g);
	cap_g	   = g;
	for (uint32_t i = 0; i + 2 < n; i += (op == 0x44 ? 3 : 1))
	{
		uint32_t idx[3];

		if (op == 0x44)
		{
			idx[0] = i;
			idx[1] = i + 1;
			idx[2] = i + 2;
		}
		else if (op == 0x40)
		{
			/* strips alternate winding */
			idx[0] = (i & 1) ? i + 1 : i;
			idx[1] = (i & 1) ? i : i + 1;
			idx[2] = i + 2;
		}
		else /* 0x6F: a fan */
		{
			idx[0] = 0;
			idx[1] = i + 1;
			idx[2] = i + 2;
		}
		if (cap_nv + 3 > CAP_MAX_VERTS)
			break;
		for (int k = 0; k < 3; k++)
			cap_v[cap_nv++] = CapVertex(g, VtxAt(g, a, w, idx[k]), f, m, t);
		tri++;
	}
	d->tris = tri;
	if (tri)
		cap_nd++;
}

/* The texture a captured draw used, decoded to RGBA (0 where transparent). */
int Ge_CaptureTexture(const GeCapDraw* d, uint32_t* rgba, uint32_t maxPixels, uint32_t* w, uint32_t* h)
{
	GE	  saved;
	uint32_t tw, th;

	if (!d || !cap_g || !d->tex_bpp)
		return 0;
	tw = 8u << (d->tex_fmt & 7);
	th = 8u << (d->tex_fmt >> 3 & 7);
	if (tw * th > maxPixels)
		return 0;
	saved		   = *cap_g;
	cap_g->tex_x   = d->tex_x;
	cap_g->tex_y   = d->tex_y;
	cap_g->tex_bpp = d->tex_bpp;
	cap_g->tex_fmt = d->tex_fmt;
	cap_g->pal_x   = d->pal_x;
	cap_g->pal_y   = d->pal_y;
	cap_g->surface = d->surface;
	cap_g->top	   = d->top;
	TexOff();
	for (uint32_t y = 0; y < th; y++)
		for (uint32_t x = 0; x < tw; x++)
		{
			uint32_t c = TexGet(cap_g, (int)x, (int)y), o = 0;

			if (c)
			{
				uint32_t r = (c & 31) << 3, gr = (c >> 5 & 31) << 3, b = (c >> 10 & 31) << 3;
				o = 0xFF000000u | (r | r >> 5) | (gr | gr >> 5) << 8 | (b | b >> 5) << 16;
			}
			rgba[y * tw + x] = o;
		}
	*cap_g = saved;
	*w	   = tw;
	*h	   = th;
	return 1;
}

static uint32_t Prim(GE* g, uint32_t a, uint32_t w)
{
	uint32_t op = w >> 24, n = w & 0xFFFF;
	if (op == 0x0A)
	{
		g->vb = rd(g, a + 4);
		return a + 8;
	}
	if ((w >> 16 & 0x80) || op == 0x67)
	{
		uint32_t f = w >> 16 & 0xFF;
		for (uint32_t i = 0; i < n; i++)
			StoreVtx(g, VtxAt(g, a, w, i), f, g->vb + 20 * i);
		return w >> 16 & 0x40 ? a + 4 + 4 * ((n + 1) >> 1) : a + 4 + 4 * VtxWords(w >> 16 & 0xFF) * n;
	}
	/* Triangle lists, every 3 vertices one triangle: 0x44 (indexed with flags bit 6 as in
	 * every capture but Spider-Man's 0x4438 player model, inline without). */
	if (op == 0x44)
	{
		uint32_t f = w >> 16 & 0xFF;
		CapDraw(g, a, w);
		bt.active = 1;
		for (uint32_t i = 0; i + 2 < n; i += 3)
			Tri(g, Xform(g, VtxAt(g, a, w, i), f), Xform(g, VtxAt(g, a, w, i + 1), f),
				Xform(g, VtxAt(g, a, w, i + 2), f));
		BatchFlush(g);
		return w >> 16 & 0x40 ? a + 4 + 4 * ((n + 1) >> 1) : a + 4 + 4 * VtxWords(w >> 16 & 0xFF) * n;
	}
	if (op == 0x40 || op == 0x6F)
	{
		uint32_t f = w >> 16 & 0xFF;
		CapDraw(g, a, w);
		bt.active = 1;
		V3 p0 = Xform(g, VtxAt(g, a, w, 0), f), p1 = Xform(g, VtxAt(g, a, w, 1), f);
		for (uint32_t i = 2; i < n; i++)
		{
			V3 p2 = Xform(g, VtxAt(g, a, w, i), f);
			/* strips alternate winding: every second triangle is flipped back */
			if (op == 0x40 && (i & 1))
				Tri(g, p1, p0, p2);
			else
				Tri(g, p0, p1, p2);
			if (op == 0x40)
				p0 = p1;
			p1 = p2;
		}
		BatchFlush(g);
		return w >> 16 & 0x40 ? a + 4 + 4 * ((n + 1) >> 1) : a + 4 + 4 * VtxWords(w >> 16 & 0xFF) * n;
	}
	return 0;
}

static void Run(GE* g, uint32_t pc, uint32_t end, int depth)
{
	for (int steps = 0; steps < 100000; steps++)
	{
		if (end && pc >= end)
			return;
		/* A list that leaves RAM ends there. Bratz's particle lists end with
		 * 0x08 a 0 - Run a, then continue at 0 - i.e. nothing follows; running
		 * on through 100000 zero words cost 72 runaways per audit Run. */
		if (pc - RAM_BASE >= g->ram_size)
		{
			if (g->log)
				TRACE(TRACE_GFX, "[GE] list %08X left RAM at %08X (after %08X at %08X)\n", cur_list, pc, prev_w,
					  prev_pc);
			return;
		}
		uint32_t w = rd(g, pc), op = w >> 24;
		if (g->trace)
		{
			TRACE(TRACE_GFX, "[GET] %08X %08X", pc, w);
			if (op >= 0xC0 && op <= 0xDF)
				for (uint32_t k = 1; k <= (w & 0xFFFF) && k <= 8; k++)
					TRACE(TRACE_GFX, " %08X", rd(g, pc + 4 * k));
			if (op == 0x08)
				TRACE(TRACE_GFX, " %08X %08X", rd(g, pc + 4), rd(g, pc + 8));
			if (op == 0x0C || op == 0x0A || op == 0x09)
				TRACE(TRACE_GFX, " %08X (vb %08X)", rd(g, pc + 4), g->vb);
			if (op == 0x40 || op == 0x44 || op == 0x67 || op == 0x6F)
				for (uint32_t k = 1; k <= 5 * (w & 0xFFFF) + 3 && k <= 48; k++)
					TRACE(TRACE_GFX, " %08X", rd(g, pc + 4 * k));
			if (op == 0x20)
				for (uint32_t k = 1; k <= ((w & 0xFFFF) + 1) / 2 && k <= 8; k++)
					TRACE(TRACE_GFX, " %08X", rd(g, pc + 4 * k));
			TRACE(TRACE_GFX, "\n");
		}
		pc += 4;
		uint32_t pw = prev_w, ppc = prev_pc;
		prev_w	= w;
		prev_pc = pc - 4;
		switch (op)
		{
			case 0x08:
			{
				uint32_t a = rd(g, pc), b = rd(g, pc + 4);
				pc += 8;
				if (depth < 8)
					Run(g, a, b, depth + 1);
				pc = b;
				break;
			}
			case 0x09: /* call the list at the next word; it ends with 0x04 */
				g->calls++;
				if (g->trace)
				{
					TRACE(TRACE_GFX, "[GET]   regs:");
					for (int r = 0; r < 256; r++)
						if (g->reg[r])
							TRACE(TRACE_GFX, " %02X=%04X", r, g->reg[r]);
					TRACE(TRACE_GFX, "\n");
				}
				if (g->trace)
				{
					st_sub = st_behind = st_cross = 0;
					st_x0 = st_y0 = st_z0 = 1e9f;
					st_x1 = st_y1 = st_z1 = -1e9f;
				}
				/* a call outside RAM (Bratz calls address 0 while loading) would Run
				 * 100000 zero words; the ROM there is not a model either */
				if (depth < 8 && rd(g, pc) - RAM_BASE < g->ram_size)
					Run(g, rd(g, pc), 0, depth + 1);
				if (g->trace)
					TRACE(TRACE_GFX,
						  "[GET]   call %08X: %d tris, %d behind, %d crossing; box (%.0f,%.0f)-(%.0f,%.0f) z "
						  "%.3f..%.3f\n",
						  rd(g, pc), st_sub, st_behind, st_cross, st_x0, st_y0, st_x1, st_y1, st_z0, st_z1);
				pc += 4;
				break;
			case 0x04: /* return from a called list */
				return;
			case 0x0A:
			case 0x40:
			case 0x44:
			case 0x67:
			case 0x6F:
				watch_what = "triangle";
				watch_pc   = pc - 4;
				pc		   = Prim(g, pc - 4, w);
				break;
			case 0x00: /* padding in the USA-revision kernels' lists (millions a Run) */
				break;
			case 0x12: /* 12000000 opens some models' strip records (Spider-Man's sea,
						* Dingo's race track) - which render right without it; no effect
						* modelled (a vertex-cache reset / strip start?) */
				break;
			case 0x88:
				blend = w & 0xFFFFFF;
				break;
			case 0x84:
				rflags = w & 0xFFFFFF;
				break;
			case 0x8A:
				fog_col = w & 0xFFFFFF;
				break;
			case 0x8B:
				fog_start = w & 0xFFFF;
				break;
			case 0x8C:
				fog_end = w & 0xFFFF;
				break;
			case 0x95: /* sync: the Sprite builders end each Sprite (and each upload
						* strip) with it; nothing to do when drawing is immediate */
				break;
			case 0xD0: /* upload destination: D0000002 y<<16|x h<<16|w */
				up_x = (int)(rd(g, pc) & 0xFFFF);
				up_y = (int)(rd(g, pc) >> 16);
				up_w = (int)(rd(g, pc + 4) & 0xFFFF);
				up_h = (int)(rd(g, pc + 4) >> 16);
				pc += 4 * (w & 0xFFFF);
				break;
			case 0x0E:
			{ /* 0E00nnnn src: copy n words of 16-bit pixels from src into the
			   * D0 rectangle, row by row (0x10A333B4 splits big images) */
				uint32_t src = rd(g, pc), n = w & 0xFFFF;
				pc += 4;
				for (uint32_t i = 0; i < 2 * n && up_w > 0; i++)
				{
					uint16_t* d = Px(g, up_x + (int)(i % (uint32_t)up_w), up_y + (int)(i / (uint32_t)up_w));
					uint32_t v	= rd(g, src + 4 * (i >> 1));
					if (d)
						*d = (uint16_t)(v >> (16 * (i & 1)));
				}
				break;
			}
			case 0xD1:
			{ /* D1000002 y<<16|x h<<16|w: read a surface rectangle back into
			   * RAM at the 0x0C address, row by row, 2 pixels a word - the
			   * inverse of D0/0E. Bratz renders a 128x128 Sprite off-screen,
			   * reads it back (D1 to 0x10E39A2C) and uploads it (D0/0E from
			   * there) as a texture: render-to-texture through RAM. */
				int rx = (int)(rd(g, pc) & 0xFFFF), ry = (int)(rd(g, pc) >> 16);
				int rw = (int)(rd(g, pc + 4) & 0xFFFF), rh = (int)(rd(g, pc + 4) >> 16);
				for (int i = 0; i < rw * rh; i += 2)
				{
					uint16_t *s0 = Px(g, rx + i % rw, ry + i / rw), *s1 = Px(g, rx + (i + 1) % rw, ry + (i + 1) / rw);
					wr(g, g->vb + 2 * (uint32_t)i, (uint32_t)(s0 ? *s0 : 0) | (uint32_t)(s1 ? *s1 : 0) << 16);
				}
				pc += 4 * (w & 0xFFFF);
				break;
			}
			case 0xD2: /* D2000003 dst y<<16|x  h<<16|w  src y<<16|x: copy a surface
						* rectangle. Bratz rotates a 512-wide strip at row 992 with two
						* of these a frame (a scrolling texture). */
			case 0xD6:
			{ /* D6000003, the same words: copy, leaving the destination where the
			   * source is transparent (bit 15).
			   * Destination first (from FlashEm): Bratz's try-on room builds a top's
			   * texture with D2 (0,2272) <- (0,1504), the chosen colour, then D6 (192,2272)
			   * <- (576,2400) 128x64, the character's skin. Read source first, the D2 put
			   * the "Dummy texture" placeholder over the swatch and every top came out
			   * mint; it also kept the scrolling strips from moving. VFLASH_D2=0: the old
			   * order, no D6. */
				static int order = -1;
				if (order < 0)
					order = !getenv("VFLASH_D2") || atoi(getenv("VFLASH_D2"));
				uint32_t a_ = rd(g, pc), b_ = rd(g, pc + 8);
				uint32_t sp = order ? b_ : a_, dp = order ? a_ : b_;
				int Sx = (int)(sp & 0xFFFF), sy = (int)(sp >> 16);
				int cw_ = (int)(rd(g, pc + 4) & 0xFFFF), ch = (int)(rd(g, pc + 4) >> 16);
				int dx = (int)(dp & 0xFFFF), dy = (int)(dp >> 16);
				int key = op == 0xD6 && order;
				static uint16_t tmp[1024 * 64];
				if (cw_ > 0 && ch > 0 && cw_ * ch <= 1024 * 64 && (op == 0xD2 || order))
				{
					for (int y = 0; y < ch; y++)
						for (int x = 0; x < cw_; x++)
						{
							uint16_t* s		 = Px(g, Sx + x, sy + y);
							tmp[y * cw_ + x] = s ? *s : 0x8000;
						}
					for (int y = 0; y < ch; y++)
						for (int x = 0; x < cw_; x++)
						{
							uint16_t v = tmp[y * cw_ + x], *d = Px(g, dx + x, dy + y);
							if (d && !(key && (v & 0x8000)))
								*d = v;
						}
				}
				pc += 4 * (w & 0xFFFF);
				break;
			}
			case 0x89: /* alone after a D0/0E upload (Bratz): texture-cache sync */
				break;
			case 0x8D:
				blend_k = w & 0xFFFFFF;
				break;
			case 0x85:
				zfill = 1;
				break;
			case 0x96:
				zfill = 0;
				break;
			/* 0x1C: render mode, default 0x006760. Bits 15-23 a per-object counter
			 * (Cars / Bratz / SpongeBob world models, with 1E bit 2 = 0xE234), low bits
			 * flags: bit 3 with that counter, bit 6 clear on SpongeBob's blender glass,
			 * bits 6+9 clear on Dingo's title sky. Bit 6 is not plain backface culling
			 * (VFLASH_CULL tried it: it deleted Spider-Man's and Dingo's skies, drawn
			 * under 0x6760). No effect modelled yet. */
			case 0x1C:
				reg1c = w & 0xFFFFFF;
				break;
			/* 0x10000000 a: once a frame, alone in a list after the depth clear, with a
			 * RAM address (Spider-Man 0x10B40128: zeroed at boot, never read by the CPU)
			 * - a readback / fence destination. Two words; the address used to be Run
			 * as a command (the "unknown op 10" at 10Bxxxxx). */
			case 0x10:
				pc += 4;
				break;
			case 0x1E:
				zenable = (w & 0x8000) != 0;
				break;
			case 0x0C: /* 0x0C000000 a: the vertex buffer for the model called next
						* (like 0x0A inside a model; Bratz's indexed models rely on it) */
				g->vb = rd(g, pc);
				pc += 4;
				break;
			case 0x14:
				if ((w & 0xFF00) == 0xFD00)
					return;
				g->unknown[op]++;
				break;
			case 0x20:
			{
				uint32_t r = w >> 16 & 0xFF, n = w & 0xFFFF;
				/* 16-bit registers, two to a word, low half first */
				for (uint32_t i = 0; i < n && i < 256; i++)
					g->reg[(r + i) & 0xFF] = rd(g, pc + 4 * (i >> 1)) >> (16 * (i & 1)) & 0xFFFF;
				pc += 4 * ((n + 1) >> 1);
				break;
			}
			case 0x81:
				g->org_y = w >> 12 & 0xFFF;
				g->org_x = w & 0xFFF;
				break;
			case 0x82:
				g->clip_y0 = w >> 12 & 0xFFF;
				g->clip_x0 = w & 0xFFF;
				break;
			case 0x83:
				g->clip_y1 = w >> 12 & 0xFFF;
				g->clip_x1 = w & 0xFFF;
				break;
			case 0x86:
				g->tex_fmt = w & 0xFFFFFF;
				break;
			case 0x87:
				g->tex_y	   = w >> 12 & 0xFFF;
				g->tex_x	   = w & 0xFFF;
				g->tex_bpp	   = g->pal_pending ? g->pal_pending : 16;
				g->pal_pending = 0;
				break;
			case 0x8F:
			case 0x90:
			case 0x91: /* 8 bpp palette position */
			case 0x92:
			case 0x93:
			case 0x94: /* 4 bpp palette position */
				g->pal_y	   = w >> 12 & 0xFFF;
				g->pal_x	   = w & 0xFFF;
				g->pal_pending = op >= 0x92 ? 4 : 8;
				break;
			case 0xC8:
				watch_what = "sprite";
				watch_pc   = pc - 4;
				{
					uint64_t t0 = PROF_BEGIN();

					Sprite(g, w, pc - 4);
					PROF_END(PROF_GE_SPRITE, t0);
				}
				pc += 4 * (w & 0xFFFF);
				break;
			case 0xD3:
			{
				uint32_t p = rd(g, pc), s = rd(g, pc + 4), c = rd(g, pc + 8);
				pc += 12;
				g->fills++;
				watch_what = "fill";
				watch_pc   = pc - 16;
				/* SDK depth rectangles use viewport-local coordinates, while
				 * colour fills address the absolute tiled surface. SpongeBob
				 * clears (96,35) 320x160 to inverse depth 256 after making the
				 * corresponding colour rectangle transparent. Ignoring that
				 * Fill lets its farther background Sprite cover the movie.
				 * Only route a local rectangle when it fits the viewport and
				 * is disjoint from the colour Clip; ordinary colour fills keep
				 * their existing clipping and surface bounds. */
				int px0 = (int)(p & 0xFFFF), py0 = (int)(p >> 16);
				int fw = (int)(s & 0xFFFF), fh = (int)(s >> 16);
				int cw = g->clip_x1 - g->clip_x0 + 1, ch = g->clip_y1 - g->clip_y0 + 1;
				int local_depth =
					px0 + fw <= cw && py0 + fh <= ch && (px0 + fw <= g->clip_x0 || py0 + fh <= g->clip_y0);
				if (zfill || local_depth)
				{
					if (zfill)
					{
						zal_ox = g->clip_x0;
						zal_oy = g->clip_y0;
						zal_w  = px0 + fw;
						zal_h  = py0 + fh;
					}
					double inverse	  = Ge_F16To((uint16_t)c);
					float clear_depth = inverse > 0 ? (float)(1.0 / inverse) : 1e30f;
					int x0 = g->clip_x0 + (int)(p & 0xFFFF), y0 = g->clip_y0 + (int)(p >> 16);
					{
						int xa = x0 < 0 ? 0 : x0, xb = x0 + (int)(s & 0xFFFF) > 1024 ? 1024 : x0 + (int)(s & 0xFFFF);
						int ya = y0 < 0 ? 0 : y0, yb = y0 + (int)(s >> 16) > 1024 ? 1024 : y0 + (int)(s >> 16);

						for (int y = ya; y < yb && xb > xa; y++)
							FillF32(&zbuf[y * 1024 + xa], xb - xa, clear_depth);
					}
					if (hk > 1 && gpu_on)
						GpuDepthFill(g, x0, y0, (int)(s & 0xFFFF), (int)(s >> 16), clear_depth);
					if (hk > 1 && hz)
					{
						int dim = 1024 * hk;
						int xa = x0 * hk < 0 ? 0 : x0 * hk, xb = (x0 + (int)(s & 0xFFFF)) * hk;
						int ya = y0 * hk < 0 ? 0 : y0 * hk, yb = (y0 + (int)(s >> 16)) * hk;

						xb = xb > dim ? dim : xb;
						yb = yb > dim ? dim : yb;
						for (int y = ya; y < yb && xb > xa; y++)
							FillF32(&hz[(size_t)y * (size_t)dim + (size_t)xa], xb - xa, clear_depth);
					}
					break;
				}
				{
					uint64_t t0 = PROF_BEGIN();

					Fill(g, (int)(p & 0xFFFF), (int)(p >> 16), (int)(s & 0xFFFF), (int)(s >> 16), (uint16_t)c);
					PROF_END(PROF_GE_FILL, t0);
				}
				break;
			}
			default:
				if (op >= 0xC0 && op <= 0xDF)
				{ /* commands with a word count */
					if (g->log && !g->unknown[op])
						TRACE(TRACE_GFX, "[GE] unknown op %08X at %08X (list %08X, after %08X at %08X)\n", w, pc - 4,
							  cur_list, pw, ppc);
					g->unknown[op]++;
					pc += 4 * (w & 0xFFFF);
					break;
				}
				if (g->log && !g->unknown[op])
					TRACE(TRACE_GFX, "[GE] unknown op %08X at %08X (list %08X, after %08X at %08X)\n", w, pc - 4,
						  cur_list, pw, ppc);
				g->unknown[op]++;
				break;
		}
	}
	/* 100000 commands without a return: the engine is running through data (the audit
	 * greps this; a misparsed record length is the usual cause) */
	if (g->log)
		TRACE(TRACE_GFX, "[GE] runaway list %08X (depth %d, now at %08X)\n", cur_list, depth, pc);
}

void Ge_Run(GE* g, uint32_t list)
{
	static int init;
	if (!init)
	{
		init = 1;
		if (getenv("VFLASH_GEWATCH"))
			sscanf(getenv("VFLASH_GEWATCH"), "%d,%d", &watch_x, &watch_y);
		/* depth starts far, not 0: until a game's first depth clear reaches a
		 * region, a zeroed buffer failed every test there (replays starting
		 * mid-frame lost whole models, e.g. the Bratz room's girl) */
		for (int i = 0; i < 1024 * 1024; i++)
			zbuf[i] = 1e30f;
	}
	WarmOptions();
	g->lists++;
	cur_list = list;
	prev_w = prev_pc = 0;
	if (list - RAM_BASE >= g->ram_size)
		return; /* the ROM kicks list 0 at boot */
	Run(g, list, 0, 0);
	if (gpu_on)
		GpuGe_Flush();
}

int Ge_ShadowViews(uint32_t addr, GeShadowView out[SHADOW_SLOTS])
{
	int n = 0;

	for (int i = 0; i < SHADOW_SLOTS; i++)
	{
		int64_t d = (int64_t)addr - (int64_t)shadow[i].surface;
		int		rem, tileRow, x, y;

		if (!shadow[i].px || d < 0)
			continue;
		GpuFlush(i);
		tileRow = (int)(d >> 14);
		rem		= (int)(d & 16383);
		y		= tileRow * 8 + ((rem & 511) >> 6);
		x		= (rem >> 9) * 32 + (((rem & 511) & 63) >> 1);
		if (y >= 1024 || x >= 1024)
			continue;
		out[n].px  = shadow[i].px;
		out[n].nat = shadow[i].nat;
		out[n].x  = x;
		out[n].y  = y;
		n++;
	}
	return n;
}
