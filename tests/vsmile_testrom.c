// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* Generates tests/roms/vsmile_testrom.bin: a V.Smile cartridge image that
 * bounces a picture around a black screen.
 *
 *   usage: vsmile_testrom [picture.bmp] [output.bin]
 *
 * The picture is a 24 or 32-bit uncompressed BMP no larger than 192x128.
 * A 32-bit BMP with an alpha channel (V4/V5 header) keeps its transparency
 * and blends soft edges over black; any other BMP treats pure black as
 * transparent. It is cut into 64x64 sprites (8 bits
 * per pixel, palette built from the picture's colours). The program is a
 * few dozen unSP instructions assembled by the helpers below: wait for the
 * vertical blank, move, bounce off the screen edges, update the sprites.
 * It runs unchanged on V.Smile and V.Smile Baby.
 *
 * Build and run with `make testvsmile`. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCREEN_W 320
#define SCREEN_H 240
#define TILE 64
#define MAX_COLS 3
#define MAX_ROWS 2
#define ROM_WORDS 0x10000  /* 128 KB: the reset vector sits at word 0xFFF7 */
#define CODE_BASE 0x4000   /* the cartridge window starts at word 0x4000 */
#define SPRITE_BASE 0x4800 /* sprite pixels: tile n (n >= 1) lives at base + n * 2048 */
#define SPRITE_SEG (SPRITE_BASE >> 6)
#define TILE_WORDS (TILE * TILE / 2)
#define MAX_COLORS 256
#define SPEED_X 2
#define SPEED_Y 1

#define PPU_SPRITE_ENABLE 0x2842
#define PPU_SPRITE_SEG 0x2822
#define PPU_IRQ_STATUS 0x2863
#define PPU_PALETTE 0x2b00
#define PPU_SPRITES 0x2c00

/* ------------------------------------------------------------------ BMP */

typedef struct
{
	int width, height;
	uint16_t* rgb555; /* width * height, top row first */
	uint8_t* opaque;
} Picture;

static uint32_t Le32(const uint8_t* p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int LoadBmp(const char* path, Picture* out)
{
	FILE* f = fopen(path, "rb");
	uint8_t* file;
	long size;
	uint32_t dataOffset, headerSize, bpp, compression;
	int w, h, topDown, stride, hasAlpha;

	if (!f)
		return (0);
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fseek(f, 0, SEEK_SET);
	file = (uint8_t*)malloc((size_t)size);
	if (!file || fread(file, 1, (size_t)size, f) != (size_t)size)
	{
		fclose(f);
		free(file);
		return (0);
	}
	fclose(f);
	if (size < 54 || file[0] != 'B' || file[1] != 'M')
	{
		free(file);
		return (0);
	}
	dataOffset	= Le32(file + 10);
	headerSize	= Le32(file + 14);
	w			= (int)Le32(file + 18);
	h			= (int)Le32(file + 22);
	bpp			= file[28] | (uint32_t)file[29] << 8;
	compression = Le32(file + 30);
	topDown		= h < 0;
	h			= topDown ? -h : h;
	if ((bpp != 24 && bpp != 32) || (compression != 0 && compression != 3) || w <= 0 || h <= 0 ||
		(long)dataOffset + (long)((w * (int)bpp / 8 + 3) & ~3) * h > size)
	{
		free(file);
		return (0);
	}
	stride		= (w * (int)bpp / 8 + 3) & ~3;
	hasAlpha	= bpp == 32 && headerSize >= 108 && compression == 3 && Le32(file + 66) == 0xFF000000u;
	out->width	= w;
	out->height = h;
	out->rgb555 = (uint16_t*)malloc((size_t)w * (size_t)h * sizeof(uint16_t));
	out->opaque = (uint8_t*)malloc((size_t)w * (size_t)h);
	for (int y = 0; y < h; y++)
	{
		const uint8_t* row = file + dataOffset + (size_t)(topDown ? y : h - 1 - y) * (size_t)stride;

		for (int x = 0; x < w; x++)
		{
			const uint8_t* px = row + x * (int)bpp / 8;
			const unsigned alpha = hasAlpha ? px[3] : 255;
			const unsigned r = px[2] * alpha / 255, g = px[1] * alpha / 255, b = px[0] * alpha / 255;
			const uint16_t color = (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));

			out->rgb555[y * w + x] = color;
			out->opaque[y * w + x] = hasAlpha ? alpha != 0 : color != 0;
		}
	}
	free(file);
	return (1);
}

/* ------------------------------------------------------------ assembler */

/* unSP 1.2 encodings, the few this program needs. Registers are R1..R5. */
static uint16_t s_rom[ROM_WORDS];
static int s_pc = CODE_BASE;

static void Emit(uint16_t word)
{
	s_rom[s_pc++] = word;
}

static void LdImm(int rd, uint16_t value)
{
	Emit((uint16_t)(0x9108 | rd << 9));
	Emit(value);
}
static void LdReg(int rd, int rs)
{
	Emit((uint16_t)(0x9100 | rd << 9 | rs));
}
static void LdMem(int rd, uint16_t address)
{
	Emit((uint16_t)(0x9110 | rd << 9));
	Emit(address);
}
static void StMem(int rs, uint16_t address)
{
	Emit((uint16_t)(0x9118 | rs << 9));
	Emit(address);
}
static void AddImm(int rd, uint16_t value)
{
	Emit((uint16_t)(0x0108 | rd << 9 | rd));
	Emit(value);
}
static void AddReg(int rd, int rs)
{
	Emit((uint16_t)(0x0100 | rd << 9 | rs));
}
static void SubReg(int rd, int rs)
{
	Emit((uint16_t)(0x2100 | rd << 9 | rs));
}
static void CmpImm(int rd, uint16_t value)
{
	Emit((uint16_t)(0x4108 | rd << 9 | rd));
	Emit(value);
}
static void AndSmall(int rd, int value)
{
	Emit((uint16_t)(0xB040 | rd << 9 | value));
}
static void Jmpf(uint16_t address)
{
	Emit(0xFE80);
	Emit(address);
}

enum
{
	JCC = 0x0,
	JE	= 0x5
};

static void Branch(int condition, int forward, int distance)
{
	Emit((uint16_t)(condition << 12 | 7 << 9 | (forward ? 0 : 1 << 6) | distance));
}

static void StoreImm(uint16_t address, uint16_t value)
{
	LdImm(1, value);
	StMem(1, address);
}

/* R4 = -R4 (or R5), as a two's complement 16-bit step. */
static void Negate(int reg)
{
	LdImm(1, 0);
	SubReg(1, reg);
	LdReg(reg, 1);
}

/* position += speed; if it ran past [0, limit) turn around and step back. */
static void Bounce(int pos, int speed, uint16_t limit)
{
	int before;

	AddReg(pos, speed);
	CmpImm(pos, limit);
	before = s_pc;
	Branch(JCC, 1, 0); /* patched below */
	Negate(speed);
	AddReg(pos, speed);
	AddReg(pos, speed);
	s_rom[before] = (uint16_t)(JCC << 12 | 7 << 9 | (s_pc - before - 1));
}

int main(int argc, char** argv)
{
	const char* inPath	= argc > 1 ? argv[1] : "assets/img/vritxy.bmp";
	const char* outPath = argc > 2 ? argv[2] : "tests/roms/vsmile_testrom.bin";
	Picture pic;
	int cols, rows, padX, padY, palCount = 1;
	uint16_t palette[MAX_COLORS] = {0x8000}; /* index 0: transparent */
	uint8_t* indices;						 /* grid pixels, one byte each */
	int gridW, gridH, tile = 1;
	uint16_t wait, entry;
	FILE* out;

	if (!LoadBmp(inPath, &pic))
	{
		fprintf(stderr, "vsmile_testrom: cannot read %s (need a 24/32-bit BMP)\n", inPath);
		return (1);
	}
	if (pic.width > MAX_COLS * TILE || pic.height > MAX_ROWS * TILE)
	{
		fprintf(stderr, "vsmile_testrom: %s is %dx%d, the limit is %dx%d\n", inPath, pic.width, pic.height,
				MAX_COLS * TILE, MAX_ROWS * TILE);
		return (1);
	}
	cols	= (pic.width + TILE - 1) / TILE;
	rows	= (pic.height + TILE - 1) / TILE;
	gridW	= cols * TILE;
	gridH	= rows * TILE;
	padX	= (gridW - pic.width) / 2;
	padY	= (gridH - pic.height) / 2;
	indices = (uint8_t*)calloc((size_t)gridW * (size_t)gridH, 1);

	for (int y = 0; y < pic.height; y++)
	{
		for (int x = 0; x < pic.width; x++)
		{
			uint16_t color = pic.rgb555[y * pic.width + x];
			int index	   = 0;

			if (pic.opaque[y * pic.width + x])
			{
				for (index = 1; index < palCount && palette[index] != color; index++)
					;
				if (index == palCount)
				{
					if (palCount == MAX_COLORS)
					{
						fprintf(stderr, "vsmile_testrom: more than %d colours\n", MAX_COLORS - 1);
						return (1);
					}
					palette[palCount++] = color;
				}
			}
			indices[(y + padY) * gridW + x + padX] = (uint8_t)index;
		}
	}

	/* Pixel data: tile n at SPRITE_BASE + n * 2048 words, rows of 32 words, the
	 * first pixel of a word in its low byte. */
	for (int r = 0; r < rows; r++)
	{
		for (int c = 0; c < cols; c++, tile++)
		{
			uint16_t* dst = &s_rom[SPRITE_BASE + tile * TILE_WORDS];

			for (int y = 0; y < TILE; y++)
			{
				for (int x = 0; x < TILE; x += 2)
				{
					const uint8_t* src = &indices[(r * TILE + y) * gridW + c * TILE + x];

					dst[y * (TILE / 2) + x / 2] = (uint16_t)(src[0] | src[1] << 8);
				}
			}
		}
	}

	/* ---- program ---- */
	entry = (uint16_t)s_pc;
	StoreImm(PPU_SPRITE_SEG, SPRITE_SEG);
	StoreImm(PPU_SPRITE_ENABLE, 1);
	for (int i = 0; i < palCount; i++)
		StoreImm((uint16_t)(PPU_PALETTE + i), palette[i]);
	tile = 1;
	for (int r = 0; r < rows; r++)
	{
		for (int c = 0; c < cols; c++, tile++)
		{
			int slot = tile - 1;

			StoreImm((uint16_t)(PPU_SPRITES + slot * 4), (uint16_t)tile);
			StoreImm((uint16_t)(PPU_SPRITES + slot * 4 + 3), 0x00f3); /* 8 bpp, 64x64 */
		}
	}
	LdImm(2, (uint16_t)((SCREEN_W - pic.width) / 2)); /* x of the picture's left edge */
	LdImm(3, (uint16_t)((SCREEN_H - pic.height) / 2));
	LdImm(4, SPEED_X);
	LdImm(5, SPEED_Y);

	wait = (uint16_t)s_pc;
	LdMem(1, PPU_IRQ_STATUS);
	AndSmall(1, 1);
	Branch(JE, 0, 4); /* back to `wait` while the vertical blank flag is clear */
	StoreImm(PPU_IRQ_STATUS, 1);

	Bounce(2, 4, (uint16_t)(SCREEN_W - pic.width + 1));
	Bounce(3, 5, (uint16_t)(SCREEN_H - pic.height + 1));

	/* Sprite centres are relative to the screen centre; y grows upwards. */
	tile = 1;
	for (int r = 0; r < rows; r++)
	{
		for (int c = 0; c < cols; c++, tile++)
		{
			int slot = tile - 1;

			LdReg(1, 2);
			AddImm(1, (uint16_t)(-padX + c * TILE - 128));
			StMem(1, (uint16_t)(PPU_SPRITES + slot * 4 + 1));
			LdImm(1, (uint16_t)(96 + padY - r * TILE));
			SubReg(1, 3);
			StMem(1, (uint16_t)(PPU_SPRITES + slot * 4 + 2));
		}
	}
	Jmpf(wait);

	/* Reset vector at word 0xFFF7. */
	s_rom[0xFFF7] = entry;

	if (s_pc >= SPRITE_BASE)
	{
		fprintf(stderr, "vsmile_testrom: program overflows its area\n");
		return (1);
	}
	out = fopen(outPath, "wb");
	if (!out)
	{
		fprintf(stderr, "vsmile_testrom: cannot write %s\n", outPath);
		return (1);
	}
	for (int i = 0; i < ROM_WORDS; i++)
	{
		fputc(s_rom[i] & 0xff, out); /* the console reads little-endian words */
		fputc(s_rom[i] >> 8, out);
	}
	fclose(out);
	printf("%s: %dx%d picture, %d sprites, %d colours, %d words of code\n", outPath, pic.width, pic.height, cols * rows,
		   palCount, s_pc - CODE_BASE);
	free(indices);
	free(pic.rgb555);
	free(pic.opaque);
	return (0);
}
