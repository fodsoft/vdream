// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

/* The constants of every shader: the Cb struct of gpu_vk.c, 144 bytes, std140. */
layout(std140, set = 0, binding = 0) uniform Cb
{
	vec4 uRect;
	vec2 uDim;
	uint uColor;
	float uDepth;
	int uWm;
	int uHm;
	int uScale;
	int uBlendOn;
	uint uBlendK;
	int uNeedDst;
	int uFilter;
	int uTextured;
	int uLitFog;
	int uFog;
	float uFs;
	float uFe;
	uint uFogCol;
	int uA4444;
	int uK;
	int uSmooth;
	ivec2 uOrg;
	ivec2 uUV;
	ivec2 uSize;
	int uTint;
	uint uCw;
	int uT4444;
	int uDa;
	uint uFlat;
	float uSz;
};
