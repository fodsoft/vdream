// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#version 450
#extension GL_GOOGLE_include_directive : require
#include "vk_ubo.glsl"
#include "vk_frag.glsl"

uint texel(int x, int y)
{
	return fetchTex(uUV.x + x, uUV.y + y);
}

void main()
{
	ivec2 q = ivec2(gl_FragCoord.xy);
	ivec2 h = q - uOrg;
	ivec2 t = h / uK;
	uint c;

	oC = 0u;
	oA = 0u;
	gl_FragDepth = zmap(uSz);
	if (uTextured == 0)
		c = uFlat;
	else
	{
		c = texel(t.x, t.y);
		if (uSmooth != 0 && c != 0u)
		{
			float fx = (float(h.x % uK) + 0.5) / float(uK) - 0.5;
			float fy = (float(h.y % uK) + 0.5) / float(uK) - 0.5;
			int ox = fx < 0.0 ? 0 : 1, oy = fy < 0.0 ? 0 : 1;
			int x0 = clamp(t.x + ox - 1, 0, uSize.x - 1), x1 = clamp(t.x + ox, 0, uSize.x - 1);
			int y0 = clamp(t.y + oy - 1, 0, uSize.y - 1), y1 = clamp(t.y + oy, 0, uSize.y - 1);
			c = mix4(texel(x0, y0), texel(x1, y0), texel(x0, y1), texel(x1, y1), fx < 0.0 ? fx + 1.0 : fx,
					 fy < 0.0 ? fy + 1.0 : fy);
		}
	}
	if (c == 0u)
		discard;
	uint dstraw = 0u;
	uint a = 0u;
	if (uDa != 0)
	{
		dstraw = texelFetch(uDst, q, 0).r;
		a = texelFetch(uAcp, q, 0).r;
		if (a == 0u)
		{
			oC = dstraw;
			oA = 0u;
			return;
		}
		c = (c & 0x7FFFu) | (a << 16);
	}
	if (uTint != 0)
	{
		uint tc = c & ~0x7FFFu;
		for (int k = 0; k < 3; k++)
			tc |= (chan(c, k) * ((uCw >> uint(8 * k)) & 255u) / 255u) << uint(5 * k);
		c = tc;
	}
	oC = uNeedDst != 0 ? blendpx(dstpx(q), c) : (c & 0xFFFFu);
	oA = uDa != 0 ? a : (uT4444 != 0 ? ((c >> 16) & 31u) : 0u);
}
