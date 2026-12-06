// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Generates tests/roms/vflash_testrom.bin: a boot image for the V.Flash that
 * spins the V.Dream mascot (assets/models/vritxy.glb) in the middle of the screen
 * for as long as it runs.
 *
 *   usage: vflash_testrom [output.bin]
 *
 * The image is not a game: the emulator boots it where the BIOS goes, with no
 * disc. The program is 50 ARM instructions listed below with their assembly.
 * Once started it copies a ready-made graphics-engine command list into RAM
 * (the engine reads lists from RAM only), sets up the display, and then, once per
 * vertical blank, overwrites the list's model matrix with the next entry of a
 * 360-step table, runs the list and waits for it to finish. The list itself is
 * built here: a gradient made of colour fills (they also clear the depth buffer),
 * the camera registers and the model's triangles (tests/vflash_model.h, made by
 * tools/glb_to_vflash.py).
 *
 * Image layout (physical address 0, where the reset vector lands):
 *   0x000  code and its constants      0x0E0  parameter block, 4 words
 *   0x100  matrix table                then the list image
 *
 * Build and run with `make testvflash`. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vflash_model.h"

#define STEPS 360 /* matrices per turn: one degree each */
#define MATRIX_WORDS 5
#define PARAMS 0x0E0
#define TABLE 0x100
#define LIST_RAM 0x10010000u /* where the program copies the list to */
#define SCREEN_W 320
#define SCREEN_H 240
#define BANDS 12

#define F16_ONE 0x3E00
#define DISTANCE 3.0f
#define FOCAL 300.0f
#define NEAR_PLANE 0x3200
#define PITCH 0.16f

/* ------------------------------------------------------------- the program */

static const uint32_t code[] = {
	0xE28FC0D8,				/* 000 add r12, pc, #216          r12 = parameter block */
	0xE89C000F,				/* 004 ldm r12, {r0-r3}           list image, its words, table, table end */
	0xE59F90B8,				/* 008 ldr r9, =0x10010000    the list's place in RAM */
	0xE1A04009,				/* 00C mov r4, r9 */
	0xE4905004,				/* 010 ldr r5, [r0], #4           copy the list image into RAM */
	0xE4845004,				/* 014 str r5, [r4], #4 */
	0xE2511001,				/* 018 subs r1, r1, #1 */
	0x1AFFFFFB,				/* 01C bne 0x10 */
	0xE1A0A003,				/* 020 mov r10, r3                end of the table */
	0xE1A04002,				/* 024 mov r4, r2                 first matrix */
	0xE3A0832A,				/* 028 mov r8, #0xA8000000    display controller */
	0xE3A01C02,				/* 02C mov r1, #512             the surface starts at row 0, 512 pixels a row */
	0xE5881090,				/* 030 str r1, [r8, #0x90] */
	0xE59F1090,				/* 034 ldr r1, =240<<16|512 */
	0xE5881094,				/* 038 str r1, [r8, #0x94] */
	0xE3A01542,				/* 03C mov r1, #0x10800000    the drawing surface */
	0xE5881098,				/* 040 str r1, [r8, #0x98] */
	0xE3A0732E,				/* 044 mov r7, #0xB8000000    video engine */
	0xE59F1080,				/* 048 ldr r1, =0x00EF013F    320x240 */
	0xE587100C,				/* 04C str r1, [r7, #0xc] */
	0xE5871134,				/* 050 str r1, [r7, #0x134] */
	0xE3A01000,				/* 054 mov r1, #0 */
	0xE5871130,				/* 058 str r1, [r7, #0x130] */
	0xE3A01B1F,				/* 05C mov r1, #0x7C00 */
	0xE587110C,				/* 060 str r1, [r7, #0x10c]       background behind the surface */
	0xE3A01004,				/* 064 mov r1, #4                 tiled */
	0xE5871108,				/* 068 str r1, [r7, #0x108] */
	0xE3A01542,				/* 06C mov r1, #0x10800000 */
	0xE5871160,				/* 070 str r1, [r7, #0x160]       show the surface */
	0xE3A01010,				/* 074 mov r1, #16 */
	0xE5871100,				/* 078 str r1, [r7, #0x100]       layer 0 on */
	0xE5971000,				/* 07C ldr r1, [r7]               frame: wait for the vertical blank */
	0xE3110002,				/* 080 tst r1, #2 */
	0x0AFFFFFC,				/* 084 beq 0x7C */
	0xE3A01002,				/* 088 mov r1, #2 */
	0xE5871000,				/* 08C str r1, [r7]               acknowledge it */
	0xE8B4002F,				/* 090 ldm r4!, {r0-r3, r5}       this frame's matrix */
	0xE2896010,				/* 094 add r6, r9, #16 */
	0xE886002F,				/* 098 stm r6, {r0-r3, r5}        into the list */
	0xE154000A,				/* 09C cmp r4, r10 */
	0x259C4008,				/* 0A0 ldrhs r4, [r12, #8]        past the last one: back to the first */
	0xE5889028,				/* 0A4 str r9, [r8, #0x28]        list address */
	0xE3A01001,				/* 0A8 mov r1, #1 */
	0xE5881000,				/* 0AC str r1, [r8]               run it */
	0xE5981014,				/* 0B0 ldr r1, [r8, #0x14]        wait for "done" */
	0xE3110008,				/* 0B4 tst r1, #8 */
	0x0AFFFFFC,				/* 0B8 beq 0xB0 */
	0xE3A0103F,				/* 0BC mov r1, #63 */
	0xE5881014,				/* 0C0 str r1, [r8, #0x14]        clear the status */
	0xEAFFFFEC,				/* 0C4 b 0x7C */
	LIST_RAM,				/* 0C8 */
	(SCREEN_H << 16) | 512, /* 0CC */
	0x00EF013F,				/* 0D0 */
};

/* ------------------------------------------------------------------- data */

static void Put(uint8_t* rom, uint32_t at, uint32_t v)
{
	rom[at]		= (uint8_t)v;
	rom[at + 1] = (uint8_t)(v >> 8);
	rom[at + 2] = (uint8_t)(v >> 16);
	rom[at + 3] = (uint8_t)(v >> 24);
}

/* The engine's 16-bit float: sign, 6 exponent bits (bias 31), 9 mantissa bits */
static uint32_t Half(float v)
{
	uint32_t sign = v < 0 ? 0x8000 : 0;
	int e;
	float m;
	int mm;

	v = fabsf(v);
	if (!(v > 0))
		return sign;
	m  = frexpf(v, &e);
	mm = (int)lroundf((m * 2 - 1) * 512);
	e += 30;
	if (mm == 512)
	{
		mm = 0;
		e++;
	}
	if (e < 0)
		return sign;
	if (e > 63)
		return sign | 0x7FFF;
	return sign | (uint32_t)e << 9 | (uint32_t)mm;
}

/* Rotation about the vertical axis by a, tilted back and forth by PITCH once a turn:
 * row-major, as registers 0x40-0x48 hold it. */
static void Matrix(int step, float m[9])
{
	float a = (float)step * 6.2831853f / STEPS;
	float p = PITCH * sinf(a);
	float c = cosf(a), s = sinf(a), cp = cosf(p), sp = sinf(p);

	m[0] = c;
	m[1] = 0;
	m[2] = s;
	m[3] = sp * s;
	m[4] = cp;
	m[5] = -sp * c;
	m[6] = -cp * s;
	m[7] = sp;
	m[8] = cp * c;
}

/* Register writes are 0x20rrnnnn then the n halves, two to a word, low first */
static uint32_t* Regs(uint32_t* w, uint32_t reg, uint32_t n, const uint32_t* halves)
{
	*w++ = 0x20000000u | reg << 16 | n;
	for (uint32_t i = 0; i < n; i += 2)
		*w++ = halves[i] | (i + 1 < n ? halves[i + 1] << 16 : 0);
	return w;
}

static uint32_t* Band(uint32_t* w, int y, int h, uint32_t color)
{
	*w++ = 0xD3000003u;
	*w++ = (uint32_t)y << 16;
	*w++ = (uint32_t)h << 16 | SCREEN_W;
	*w++ = color;
	return w;
}

static uint32_t Blend(int i)
{
	/* light blue, a little paler towards the bottom: BGR555 */
	int r = 15 + i * 11 / BANDS, g = 22 + i * 8 / BANDS, b = 31;
	return (uint32_t)(r | g << 5 | b << 10);
}

/* The list: camera and light-free flat colours, then everything the model has */
static uint32_t BuildList(uint32_t* w0)
{
	uint32_t* w = w0;
	uint32_t half[16];
	int i;

	half[0] = half[1] = half[2] = F16_ONE;
	w							= Regs(w, 0x3C, 3, half); /* model scale */
	/* the model matrix, patched every frame: words 4 to 8 */
	memset(half, 0, sizeof half);
	w		= Regs(w, 0x40, 9, half);
	w		= Regs(w, 0x4C, 3, half); /* model translation */
	half[0] = half[4] = half[8] = F16_ONE;
	w							= Regs(w, 0x50, 9, half); /* view: identity */
	memset(half, 0, sizeof half);
	half[2] = Half(DISTANCE);
	w		= Regs(w, 0x5C, 3, half); /* view translation: the model sits in front of the eye */
	half[0] = NEAR_PLANE;
	w		= Regs(w, 0x74, 1, half);
	half[0] = Half(FOCAL);
	half[1] = Half(-FOCAL); /* a negative vertical focal turns the picture upright */
	w		= Regs(w, 0x78, 2, half);
	*w++	= 0x81000000u | (SCREEN_H / 2) << 12 | SCREEN_W / 2; /* origin */
	*w++	= 0x82000000u;										 /* clip */
	*w++	= 0x83000000u | (SCREEN_H - 1) << 12 | (SCREEN_W - 1);
	for (i = 0; i < BANDS; i++)
		w = Band(w, i * (SCREEN_H / BANDS), SCREEN_H / BANDS, Blend(i));
	*w++ = 0x44080000u | VFLASH_MODEL_VERTICES; /* triangle list, x|y z colour */
	memcpy(w, vflash_model, sizeof vflash_model);
	w += sizeof vflash_model / 4;
	*w++ = 0x04000000u;
	return (uint32_t)(w - w0);
}

int main(int argc, char** argv)
{
	const char* out = argc > 1 ? argv[1] : "vflash_testrom.bin";
	static uint8_t rom[0x20000];
	static uint32_t list[16384];
	uint32_t words, listAt, tableEnd, size, step;
	FILE* f;

	if (sizeof code > PARAMS)
		return 1;
	for (step = 0; step < sizeof code / 4; step++)
		Put(rom, step * 4, code[step]);

	words	 = BuildList(list);
	tableEnd = TABLE + STEPS * MATRIX_WORDS * 4;
	listAt	 = (tableEnd + 15) & ~15u;
	size	 = listAt + words * 4;
	if (size > sizeof rom)
	{
		fprintf(stderr, "image too big\n");
		return 1;
	}
	Put(rom, PARAMS, listAt);
	Put(rom, PARAMS + 4, words);
	Put(rom, PARAMS + 8, TABLE);
	Put(rom, PARAMS + 12, tableEnd);

	for (step = 0; step < STEPS; step++)
	{
		float m[9];
		uint32_t h[9], i;

		Matrix((int)step, m);
		for (i = 0; i < 9; i++)
			h[i] = Half(m[i]);
		for (i = 0; i < MATRIX_WORDS; i++)
			Put(rom, TABLE + (step * MATRIX_WORDS + i) * 4, h[2 * i] | (2 * i + 1 < 9 ? h[2 * i + 1] << 16 : 0));
	}
	for (step = 0; step < words; step++)
		Put(rom, listAt + step * 4, list[step]);

	f = fopen(out, "wb");
	if (!f || fwrite(rom, 1, size, f) != size)
	{
		fprintf(stderr, "could not write %s\n", out);
		return 1;
	}
	fclose(f);
	printf("%s: %u bytes\n", out, size);
	return 0;
}
