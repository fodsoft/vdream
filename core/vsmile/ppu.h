// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#ifndef PPU_H
#	define PPU_H
#	include "vsmile.h"
#	include "defs.h"

typedef union
{
	uint16_t raw;
	struct
	{
		uint16_t bpp : 2;
		uint16_t hFlip : 1;
		uint16_t vFlip : 1;
		uint16_t width : 2;
		uint16_t height : 2;
		uint16_t palBank : 4;
		uint16_t depth : 2;
		uint16_t : 2;
	};
} TileAttr_t;

typedef union
{
	uint16_t raw;
	struct
	{
		uint16_t bitMap : 1;
		uint16_t regSet : 1;
		uint16_t wallPaper : 1;
		uint16_t pageEnable : 1;
		uint16_t rowScroll : 1;
		uint16_t hCompression : 1;
		uint16_t vCompression : 1;
		uint16_t directColor : 1;
		uint16_t blendEnable : 1;
		uint16_t : 7;
	};
} TileCtrl_t;

typedef union
{
	uint16_t regs[5];
	struct
	{
		uint16_t xPos, yPos;
		TileAttr_t attr;
		TileCtrl_t ctrl;
		uint16_t tilemapAddr;
		uint16_t attribAddr;
	};
} Layer_t;

typedef union
{
	uint16_t regs[4];
	struct
	{
		uint16_t tileID;
		uint16_t xPos, yPos;
		TileAttr_t attr;
	};
} Sprite_t;

typedef struct PPU_t
{
	uint32_t* scanlineBuffer;
	bool spriteOutlinesEnabled;
	bool flipVisualEnabled;
	bool isFirstLayer;
	bool layerEnabled[3];
	Layer_t layers[2];
	uint16_t vertScale;
	uint16_t vertMovement;
	uint16_t segmentPtr[2];
	uint16_t spriteSegment;
	uint16_t blendLevel;
	uint16_t fadeLevel;
	uint16_t vCompare;
	uint16_t hCompare;
	uint16_t currLine;
	uint16_t hueSatAdjust;
	uint16_t LFPInterlace;
	uint16_t lightpenX;
	uint16_t lightpenY;
	uint16_t spriteEnable;
	uint16_t lcdCtrl;
	uint16_t irqCtrl;
	uint16_t irqStat;
	uint16_t dmaSrc;
	uint16_t dmaDst;
	uint16_t dmaSize;
	uint16_t scroll[0x100];
	uint16_t hScale[0x100];
	uint16_t palette[0x100];
	union
	{
		uint16_t sprData[0x400];
		Sprite_t sprites[0x100];
	};
	uint32_t pixelBuffer[320 * 240];
} PPU_t;

bool PPU_Init();
void PPU_Cleanup();
bool PPU_Reset();
void PPU_UpdateScreen();
void PPU_SaveState(SaveStateWriter write);
bool PPU_LoadState(SaveStateReader read);
uint16_t PPU_Read(uint16_t addr);
void PPU_Write(uint16_t addr, uint16_t data);
bool PPU_RenderLine();
void PPU_SetFreeCam(int x, int y);
uint32_t* PPU_GetPixelBuffer();
void PPU_RenderTileStrip(int16_t xPos, int16_t tileWidth, uint16_t nc, uint16_t palOffset, uint32_t tileData,
						 bool hFlip, bool vFlip);
void PPU_RenderLayerStrip(int32_t layer, int32_t depth, int32_t line);
void PPU_RenderSpriteStrips(int32_t depth, int32_t line);
void PPU_RenderBitmapStrip(int32_t layer);
uint16_t PPU_GetCurrLine();
void PPU_IncrementCurrLine();
void PPU_DoDMA(uint16_t data);
void PPU_SetIRQFlags(uint16_t data);
void PPU_SetSpriteOutlines(bool enabled);
void PPU_SetFlipVisual(bool enabled);
void PPU_SetLayerVisibility(uint8_t layer, bool enabled);
bool PPU_DebugRender(int view, uint32_t param, uint32_t* out, uint32_t cap, uint32_t* outW, uint32_t* outH,
					 char* info, size_t infoSize);

#endif
// FODSOFT(TM). Neo Fodere de Frutos.