// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#include "ppu.h"
#include "video.h"
#include "sound.h"

static PPU_t this;

bool PPU_Init()
{
	memset(&this, 0, sizeof(PPU_t));
	this.layerEnabled[0] = true;
	this.layerEnabled[1] = true;
	this.layerEnabled[2] = true;
	return (true);
}

void PPU_Cleanup()
{
}

bool PPU_Reset()
{
	this.irqCtrl = 0xffff;
	this.irqStat = 0xffff;
	return (true);
}

void PPU_SaveState(SaveStateWriter write)
{
	write(&this, sizeof(PPU_t));
}

bool PPU_LoadState(SaveStateReader read)
{
	uint32_t* scanlineBuffer = this.scanlineBuffer;
	if (!read(&this, sizeof(PPU_t)))
		return (false);
	this.scanlineBuffer = scanlineBuffer;
	return (true);
}

void PPU_UpdateScreen()
{
}

bool PPU_RenderLine()
{
	if (this.currLine < 240)
	{
		if (Video_ShouldRender() && (this.scanlineBuffer = Video_GetLine(this.currLine)) != NULL)
		{
			this.isFirstLayer = true;
			for (int32_t i = 0; i < 4; i++)
			{
				PPU_RenderLayerStrip(0, i, this.currLine);
				PPU_RenderLayerStrip(1, i, this.currLine);
				PPU_RenderSpriteStrips(i, this.currLine);
			}
		}
	}
	if (this.currLine == this.vCompare)
		PPU_SetIRQFlags(0x0002);
	if (this.currLine == 240)
		PPU_SetIRQFlags(0x0001);
	this.currLine++;
	if (this.currLine >= LINES_PER_FIELD)
	{
		this.currLine = 0;
		return (true);
	}
	return (false);
}

uint32_t* PPU_GetPixelBuffer()
{
	return (uint32_t*)&this.pixelBuffer;
}

uint16_t PPU_Read(uint16_t addr)
{
	if (addr < 0x2900)
	{
		switch (addr)
		{
			case 0x2810:
				return (this.layers[0].xPos);
			case 0x2811:
				return (this.layers[0].yPos);
			case 0x2812:
				return (this.layers[0].attr.raw);
			case 0x2813:
				return (this.layers[0].ctrl.raw);
			case 0x2814:
				return (this.layers[0].tilemapAddr);
			case 0x2815:
				return (this.layers[0].attribAddr);
			case 0x2816:
				return (this.layers[1].xPos);
			case 0x2817:
				return (this.layers[1].yPos);
			case 0x2818:
				return (this.layers[1].attr.raw);
			case 0x2819:
				return (this.layers[1].ctrl.raw);
			case 0x281a:
				return (this.layers[1].tilemapAddr);
			case 0x281b:
				return (this.layers[1].attribAddr);
			case 0x281c:
				return (this.vertScale);
			case 0x281d:
				return (this.vertMovement);
			case 0x2820:
				return (this.segmentPtr[0]);
			case 0x2821:
				return (this.segmentPtr[1]);
			case 0x2822:
				return (this.spriteSegment);
			case 0x282a:
				return (this.blendLevel);
			case 0x2830:
				return (this.fadeLevel);
			case 0x2836:
				return (this.vCompare);
			case 0x2837:
				return (this.hCompare);
			case 0x2838:
				return (this.currLine);
			case 0x283c:
				return (this.hueSatAdjust);
			case 0x283d:
				return (this.LFPInterlace);
			case 0x283e:
				return (this.lightpenX);
			case 0x283f:
				return (this.lightpenY);
			case 0x2842:
				return (this.spriteEnable);
			case 0x2854:
				return (this.lcdCtrl);
			case 0x2862:
				return (this.irqCtrl);
			case 0x2863:
				return (this.irqStat);
			case 0x2870:
				return (this.dmaSrc);
			case 0x2871:
				return (this.dmaDst);
			case 0x2872:
				return (this.dmaSize);
		}
		return (0x0000);
	}
	else if (addr < 0x2a00)
		return (this.scroll[addr - 0x2900]);
	else if (addr < 0x2b00)
		return (this.hScale[addr - 0x2a00]);
	else if (addr < 0x2c00)
		return (this.palette[addr - 0x2b00]);
	else if (addr < 0x3000)
		return (this.sprData[addr - 0x2c00]);
	return (0x0000);
}

void PPU_Write(uint16_t addr, uint16_t data)
{
	if (addr < 0x2900)
	{
		switch (addr)
		{
			case 0x2810:
				this.layers[0].xPos = data & 0x1ff;
				return;
			case 0x2811:
				this.layers[0].yPos = data & 0xff;
				return;
			case 0x2812:
				this.layers[0].attr.raw = data;
				return;
			case 0x2813:
				this.layers[0].ctrl.raw = data;
				return;
			case 0x2814:
				this.layers[0].tilemapAddr = data;
				return;
			case 0x2815:
				this.layers[0].attribAddr = data;
				return;
			case 0x2816:
				this.layers[1].xPos = data & 0x1ff;
				return;
			case 0x2817:
				this.layers[1].yPos = data & 0xff;
				return;
			case 0x2818:
				this.layers[1].attr.raw = data;
				return;
			case 0x2819:
				this.layers[1].ctrl.raw = data;
				return;
			case 0x281a:
				this.layers[1].tilemapAddr = data;
				return;
			case 0x281b:
				this.layers[1].attribAddr = data;
				return;
			case 0x281c:
				this.vertScale = data & 0xff;
				return;
			case 0x281d:
				this.vertMovement = data & 0x1ff;
				return;
			case 0x2820:
				this.segmentPtr[0] = data;
				return;
			case 0x2821:
				this.segmentPtr[1] = data;
				return;
			case 0x2822:
				this.spriteSegment = data;
				return;
			case 0x282a:
				this.blendLevel = data & 3;
				return;
			case 0x2830:
				this.fadeLevel = data & 0xff;
				return;
			case 0x2836:
				this.vCompare = data & 0x1ff;
				return;
			case 0x2837:
				this.hCompare = data & 0x1ff;
				return;
			case 0x283c:
				this.hueSatAdjust = data & 0xff;
				return;
			case 0x283d:
				this.LFPInterlace = data & 0x5;
				return;
			case 0x283e:
				this.lightpenX = data & 0x1ff;
				return;
			case 0x283f:
				this.lightpenY = data & 0x1ff;
				return;
			case 0x2842:
				this.spriteEnable = data & 1;
				return;
			case 0x2854:
				this.lcdCtrl = data & 0x3f;
				return;
			case 0x2862:
				this.irqCtrl = data;
				return;
			case 0x2863:
				this.irqStat &= ~data;
				return;
			case 0x2870:
				this.dmaSrc = data & 0x3fff;
				return;
			case 0x2871:
				this.dmaDst = data & 0x3ff;
				return;
			case 0x2872:
				PPU_DoDMA(data);
				return;
		}
		return;
	}
	else if (addr < 0x2a00)
	{
		this.scroll[addr - 0x2900] = data;
		return;
	}
	else if (addr < 0x2b00)
	{
		this.hScale[addr - 0x2a00] = data;
		return;
	}
	else if (addr < 0x2c00)
	{
		this.palette[addr - 0x2b00] = data;
		return;
	}
	else if (addr < 0x3000)
	{
		this.sprData[addr - 0x2c00] = data;
		return;
	}
}

void PPU_RenderTileStrip(int16_t xPos, int16_t tileWidth, uint16_t nc, uint16_t palOffset, uint32_t tileData,
						 bool hFlip, bool vFlip)
{
	uint32_t m	   = tileData;
	uint32_t bits  = 0;
	uint32_t nbits = 0;
	int32_t start, end, step;
	if (hFlip)
	{
		start = xPos + (tileWidth - 1);
		end	  = xPos - 1;
		step  = -1;
	}
	else
	{
		start = xPos;
		end	  = xPos + tileWidth;
		step  = 1;
	}
	for (int32_t x = start; x != end; x += step)
	{
		bits <<= nc;
		if (nbits < nc)
		{
			uint16_t b = Bus_Load(m++ & 0x3fffff);
			b		   = (b << 8) | (b >> 8);
			bits |= b << (nc - nbits);
			nbits += 16;
		}
		nbits -= nc;
		uint16_t color = this.palette[palOffset + (bits >> 16)];
		if (x >= 0 && x < 320)
		{
			if (!(color & 0x8000))
				this.scanlineBuffer[x] = RGB5A1_TO_RGBA8(color & 0x7fff);
			if (this.flipVisualEnabled)
			{
				uint16_t color = 0x0000;
				if (hFlip)
					color |= 0xf800;
				if (vFlip)
					color |= 0x001f;
				if ((x & 1) == (this.currLine & 1) && (hFlip || vFlip))
					this.scanlineBuffer[x] = RGB5A1_TO_RGBA8(color);
			}
		}
		bits &= 0xffff;
	}
}

/* Free camera: the whole picture is shifted by (x, y) screen pixels. The
 * scroll registers are not touched, so the game never notices. */
static int s_camX, s_camY;

void PPU_SetFreeCam(int x, int y)
{
	s_camX = x;
	s_camY = y;
}

void PPU_RenderLayerStrip(int32_t layer, int32_t depth, int32_t line)
{
	TileAttr_t attr;
	TileCtrl_t ctrl;
	uint16_t xOffset	= (uint16_t)(this.layers[layer].xPos + s_camX);
	uint16_t yOffset	= (uint16_t)(this.layers[layer].yPos + s_camY);
	ctrl				= this.layers[layer].ctrl;
	attr				= this.layers[layer].attr;
	int16_t y			= (line + yOffset) & 0xff;
	uint16_t tileWidth	= 8 << (attr.width);
	uint16_t tileHeight = 8 << (attr.height);
	uint16_t nc			= (attr.bpp + 1) << 1;
	uint16_t palOffset	= attr.palBank << 4;
	palOffset >>= nc;
	palOffset <<= nc;
	if (this.isFirstLayer)
	{
		memset(this.scanlineBuffer, 0, 320 * sizeof(uint32_t));
		this.isFirstLayer = false;
	}
	if (!this.layerEnabled[layer] || !ctrl.pageEnable || attr.depth != depth)
		return;
	if (ctrl.bitMap)
	{
		PPU_RenderBitmapStrip(layer);
		return;
	}
	uint16_t hOffset	  = this.scroll[((line + yOffset) & 0xff)] * ctrl.rowScroll;
	int32_t screenTilesW  = (320 / tileWidth) + 1;
	int32_t numTilesW	  = 512 / tileWidth;
	uint16_t tileRow	  = this.layers[layer].tilemapAddr;
	uint16_t attributeRow = this.layers[layer].attribAddr;
	uint16_t t			  = 0;
	if (!ctrl.wallPaper)
	{
		tileRow += (numTilesW * (y / tileHeight));
		attributeRow += ((numTilesW / 2) * (y / tileHeight));
		t = (xOffset / tileWidth) - 1;
		t += (hOffset / tileWidth);
		t &= (numTilesW - 1);
	}
	for (int16_t x = -1; x < screenTilesW + 1; x++)
	{
		uint16_t tile			 = Bus_Load(tileRow + t);
		int32_t tileHeightOffset = (y & (tileHeight - 1));
		if (attr.vFlip && ctrl.regSet)
			tileHeightOffset = tileHeight - tileHeightOffset - 1;
		if (!ctrl.regSet)
		{
			uint16_t attrData = Bus_Load(attributeRow + (t >> 1));
			if (t & 1)
				attrData >>= 8;
			else
				attrData &= 0xff;
			attr.raw &= ~0x000c;
			attr.raw |= ((attrData >> 2) & 0x000c);
			attr.raw &= ~0x0f00;
			attr.raw |= ((attrData << 8) & 0x0f00);
			ctrl.raw &= ~0x0100;
			ctrl.raw |= ((attrData << 2) & 0x0100);
			if (attr.vFlip)
				tileHeightOffset = tileHeight - tileHeightOffset - 1;
			palOffset = attr.palBank << 4;
			palOffset >>= nc;
			palOffset <<= nc;
		}
		int32_t tileSize = tileWidth * tileHeight * nc / 16 * tile;
		if (tile)
		{
			uint32_t tileData = (this.segmentPtr[layer] << 6) + tileSize + (tileHeightOffset * (tileWidth * nc / 16));
			PPU_RenderTileStrip((x * tileWidth) - (xOffset & (tileWidth - 1)) - (hOffset & (tileWidth - 1)), tileWidth,
								nc, palOffset, tileData, attr.hFlip, attr.vFlip);
		}
		if (!ctrl.wallPaper)
		{
			t++;
			t &= (numTilesW - 1);
		}
	}
}

void PPU_RenderSpriteStrips(int32_t depth, int32_t line)
{
	if (!this.layerEnabled[2])
		return;
	if (!this.spriteEnable)
		return;
	for (int32_t i = 0; i < 256; i++)
	{
		uint16_t tile = this.sprites[i].tileID;
		if (tile == 0)
			continue;
		TileAttr_t attr = this.sprites[i].attr;
		if (attr.depth != depth)
			continue;
		uint8_t spriteWidth	 = 8 << attr.width;
		uint8_t spriteHeight = 8 << attr.height;
		uint8_t nc			 = (attr.bpp + 1) << 1;
		uint16_t palOffset	 = attr.palBank << 4;
		uint16_t x			 = this.sprites[i].xPos;
		uint16_t y			 = this.sprites[i].yPos;
		int16_t xPos		 = 160 + x - (spriteWidth / 2) - s_camX;
		int16_t yPos		 = 120 - y - (spriteHeight / 2) + 8 - s_camY;
		if (line < yPos || line >= yPos + spriteHeight)
			continue;
		int32_t spriteSize		   = spriteWidth * spriteHeight * nc / 16 * tile;
		int32_t spriteHeightOffset = ((line - yPos) % spriteHeight);
		if (attr.vFlip)
			spriteHeightOffset = spriteHeight - spriteHeightOffset - 1;
		uint32_t tileData = (this.spriteSegment << 6) + spriteSize + (spriteHeightOffset * (spriteWidth * nc / 16));
		PPU_RenderTileStrip(xPos, spriteWidth, nc, palOffset, tileData, attr.hFlip, attr.vFlip);
		if (this.spriteOutlinesEnabled)
		{
			if (line < 240)
			{
				if (line == yPos || line == yPos + spriteHeight - 1)
				{
					for (int32_t i = xPos; i < xPos + spriteWidth; i++)
					{
						if (i >= 0 && i < 320)
							this.scanlineBuffer[i] = RGB5A1_TO_RGBA8(0xf800);
					}
				}
				else
				{
					if (xPos >= 0 && xPos < 320)
						this.scanlineBuffer[xPos] = RGB5A1_TO_RGBA8(0xf800);
					if (xPos + spriteWidth - 1 >= 0 && xPos + spriteWidth - 1 < 320)
						this.scanlineBuffer[xPos + spriteWidth - 1] = RGB5A1_TO_RGBA8(0xf800);
				}
			}
		}
	}
}

void PPU_RenderBitmapStrip(int32_t layer)
{
	uint32_t line	 = this.currLine + this.layers[layer].yPos;
	uint32_t tileMap = this.layers[layer].tilemapAddr;
	uint32_t palMap	 = this.layers[layer].attribAddr;
	uint32_t tile	 = Bus_Load(tileMap + line);
	uint16_t palette = Bus_Load(palMap + (line >> 1));
	if (this.currLine & 1)
		palette >>= 8;
	else
		palette &= 0xff;
	uint32_t start = (palette << 16) | tile;
	if (this.layers[layer].ctrl.directColor)
	{
		uint16_t data;
		for (int32_t i = 0; i < 320; i++)
		{
			data = Bus_Load(start + i);
			if (!(data & 0x8000))
				this.scanlineBuffer[i] = RGB5A1_TO_RGBA8(data & 0x7fff);
		}
	}
	else
	{
		uint8_t p;
		uint16_t color;
		uint16_t data;
		for (int32_t i = 0; i < 160; i++)
		{
			data  = Bus_Load(start + i);
			p	  = (data & 0x00ff);
			color = this.palette[p];
			if (!(color & 0x8000))
				this.scanlineBuffer[(i << 1)] = RGB5A1_TO_RGBA8(color & 0x7fff);
			data >>= 8;
			p	  = (data & 0x00ff);
			color = this.palette[p];
			if (!(color & 0x8000))
				this.scanlineBuffer[(i << 1) + 1] = RGB5A1_TO_RGBA8(color & 0x7fff);
		}
	}
}

uint16_t PPU_GetCurrLine()
{
	return (this.currLine);
}

void PPU_DoDMA(uint16_t data)
{
	data &= 0x03ff;
	if (data == 0)
		data = 0x0400;
	uint32_t src = this.dmaSrc;
	uint32_t dst = this.dmaDst;
	for (uint32_t i = 0; i < data; i++)
	{
		uint16_t transfer				= Bus_Load(src + i);
		this.sprData[(dst + i) & 0x3ff] = transfer;
	}
	this.dmaSize = 0;
	PPU_SetIRQFlags(0x0004);
}

void PPU_SetIRQFlags(uint16_t data)
{
	this.irqStat |= data;
	CPU_ActivatePendingIRQs();
}

bool PPU_GetSpriteOutlines()
{
	return (this.spriteOutlinesEnabled);
}

void PPU_SetSpriteOutlines(bool isEnabled)
{
	this.spriteOutlinesEnabled = isEnabled;
}

bool PPU_GetFlipVisual()
{
	return (this.flipVisualEnabled);
}

void PPU_SetFlipVisual(bool isEnabled)
{
	this.flipVisualEnabled = isEnabled;
}

bool PPU_GetLayerVisibility(uint8_t layer)
{
	return (this.layerEnabled[layer]);
}

void PPU_SetLayerVisibility(uint8_t layer, bool isEnabled)
{
	this.layerEnabled[layer] = isEnabled;
}
// FODSOFT(TM). Neo Fodere de Frutos.
/* ---- debugger views -----------------------------------------------------
 * Pictures of what the PPU has in memory right now, for the debugger's
 * Sprites / Tiles tab. Pixels are ARGB (alpha 0 = transparent), the caller
 * draws them over a checkerboard. Nothing here touches the emulation. */

/* One row of `width` tile pixels, decoded exactly like PPU_RenderTileStrip. */
static void DebugTileRow(uint32_t* dst, int16_t width, uint16_t nc, uint16_t palOffset, uint32_t tileData, bool hFlip)
{
	uint32_t m	   = tileData;
	uint32_t bits  = 0;
	uint32_t nbits = 0;
	int32_t	 start = hFlip ? width - 1 : 0;
	int32_t	 end   = hFlip ? -1 : width;
	int32_t	 step  = hFlip ? -1 : 1;

	for (int32_t x = start; x != end; x += step)
	{
		bits <<= nc;
		if (nbits < nc)
		{
			uint16_t b = Bus_Load(m++ & 0x3fffff);
			b		   = (b << 8) | (b >> 8);
			bits |= b << (nc - nbits);
			nbits += 16;
		}
		nbits -= nc;
		{
			uint16_t color = this.palette[(palOffset + (bits >> 16)) & 0xff];
			dst[x]		   = (color & 0x8000) ? 0 : (RGB5A1_TO_RGBA8(color & 0x7fff) | 0xFF000000u);
		}
		bits &= 0xffff;
	}
}

/* view: 0 sprites (16x16 cells of 64x64), 1/2 layer 0/1 tilemap (512x256),
 * 3 palette (256x256), 4/5 raw tile memory of layer 0/1 from tile `param`
 * (1024x1024). Returns false if the view cannot be drawn; `info` gets a
 * line of text about it. */
bool PPU_DebugRender(int view, uint32_t param, uint32_t* out, uint32_t cap, uint32_t* outW, uint32_t* outH,
					 char* info, size_t infoSize)
{
	uint32_t row[512];

	info[0] = 0;
	if (view == 0)
	{
		int active = 0;

		if (cap < 1024u * 1024u)
			return false;
		memset(out, 0, 1024u * 1024u * 4);
		for (int i = 0; i < 256; i++)
		{
			Sprite_t spr  = this.sprites[i];
			uint16_t tile = spr.tileID;
			uint8_t	 sw	  = 8 << spr.attr.width, sh = 8 << spr.attr.height;
			uint8_t	 nc	  = (spr.attr.bpp + 1) << 1;
			uint16_t pal  = spr.attr.palBank << 4;

			if (!tile)
				continue;
			active++;
			for (int y = 0; y < sh; y++)
			{
				int		 yy		= spr.attr.vFlip ? sh - y - 1 : y;
				uint32_t size	= (uint32_t)sw * sh * nc / 16 * tile;
				uint32_t data	= ((uint32_t)this.spriteSegment << 6) + size + (uint32_t)yy * (sw * nc / 16);
				uint32_t* dst	= out + (size_t)((i / 16) * 64 + y) * 1024 + (i % 16) * 64;

				DebugTileRow(dst, sw, nc, pal, data, spr.attr.hFlip);
			}
		}
		*outW = *outH = 1024;
		snprintf(info, infoSize, "%d of 256 sprites in use, sprite segment %04X, sprites %s", active,
				 this.spriteSegment, this.spriteEnable ? "enabled" : "disabled");
		return true;
	}
	if (view == 1 || view == 2)
	{
		int		layer = view - 1;
		Layer_t L	  = this.layers[layer];
		uint16_t tw	  = 8 << L.attr.width, th = 8 << L.attr.height;
		uint16_t nc	  = (L.attr.bpp + 1) << 1;
		int		numTilesW = 512 / tw;

		if (cap < 512u * 256u)
			return false;
		memset(out, 0, 512u * 256u * 4);
		*outW = 512;
		*outH = 256;
		if (L.ctrl.bitMap)
		{
			snprintf(info, infoSize, "Layer %d is in bitmap mode (no tilemap)", layer);
			return true;
		}
		for (int y = 0; y < 256; y++)
		{
			int tileRowIdx = y / th, tyOff = y & (th - 1);

			for (int t = 0; t < numTilesW; t++)
			{
				TileAttr_t attr = L.attr;
				uint16_t   tile = Bus_Load((L.tilemapAddr + numTilesW * tileRowIdx + t) & 0xffff);
				int		   yo	= tyOff;
				uint16_t   pal;

				if (!L.ctrl.regSet)
				{
					uint16_t a = Bus_Load((L.attribAddr + (numTilesW / 2) * tileRowIdx + (t >> 1)) & 0xffff);

					if (t & 1)
						a >>= 8;
					else
						a &= 0xff;
					attr.raw &= ~0x000c;
					attr.raw |= ((a >> 2) & 0x000c);
					attr.raw &= ~0x0f00;
					attr.raw |= ((a << 8) & 0x0f00);
				}
				if (attr.vFlip)
					yo = th - yo - 1;
				pal = (uint16_t)((attr.palBank << 4) >> nc << nc);
				if (!tile)
					continue;
				DebugTileRow(row, tw, nc, pal,
							 ((uint32_t)this.segmentPtr[layer] << 6) + (uint32_t)tw * th * nc / 16 * tile +
								 (uint32_t)yo * (tw * nc / 16),
							 attr.hFlip);
				memcpy(out + (size_t)y * 512 + t * tw, row, tw * 4);
			}
		}
		snprintf(info, infoSize, "Layer %d: %dx%d tiles of %dx%d, %d colours, tilemap %04X, segment %04X, %s", layer,
				 numTilesW, 256 / th, tw, th, 1 << nc, L.tilemapAddr, this.segmentPtr[layer],
				 (L.ctrl.pageEnable && this.layerEnabled[layer]) ? "visible" : "hidden");
		return true;
	}
	if (view == 3)
	{
		if (cap < 256u * 256u)
			return false;
		for (int i = 0; i < 256; i++)
		{
			uint16_t c	= this.palette[i];
			uint32_t px = (c & 0x8000) ? 0 : (RGB5A1_TO_RGBA8(c & 0x7fff) | 0xFF000000u);

			for (int y = 0; y < 16; y++)
				for (int x = 0; x < 16; x++)
					out[(size_t)((i / 16) * 16 + y) * 256 + (i % 16) * 16 + x] = px;
		}
		*outW = *outH = 256;
		snprintf(info, infoSize, "Palette: 256 colours (a transparent entry is drawn empty)");
		return true;
	}
	if (view == 4 || view == 5)
	{
		int		layer = view - 4;
		Layer_t L	  = this.layers[layer];
		uint16_t tw	  = 8 << L.attr.width, th = 8 << L.attr.height;
		uint16_t nc	  = (L.attr.bpp + 1) << 1;
		uint16_t pal  = (uint16_t)((L.attr.palBank << 4) >> nc << nc);
		int		cols  = 1024 / tw, rows = 1024 / th;

		if (cap < 1024u * 1024u)
			return false;
		memset(out, 0, 1024u * 1024u * 4);
		for (int i = 0; i < cols * rows; i++)
		{
			uint32_t tile = param + (uint32_t)i;

			if (!tile)
				continue;
			for (int y = 0; y < th; y++)
				DebugTileRow(out + (size_t)((i / cols) * th + y) * 1024 + (i % cols) * tw, tw, nc, pal,
							 ((uint32_t)this.segmentPtr[layer] << 6) + (uint32_t)tw * th * nc / 16 * tile +
								 (uint32_t)y * (tw * nc / 16),
							 false);
		}
		*outW = *outH = 1024;
		snprintf(info, infoSize, "Raw tiles %u-%u of layer %d's segment %04X (%dx%d, %d colours)", param,
				 param + (uint32_t)(cols * rows) - 1, layer, this.segmentPtr[layer], tw, th, 1 << nc);
		return true;
	}
	return false;
}
