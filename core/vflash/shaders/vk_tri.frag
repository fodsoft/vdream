// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#version 450
#extension GL_GOOGLE_include_directive : require
#include "vk_ubo.glsl"
#include "vk_frag.glsl"

layout(location = 0) flat in vec4 v0;
layout(location = 1) flat in vec4 v1;
layout(location = 2) flat in vec4 v2;
layout(location = 3) flat in vec4 v3;
layout(location = 4) flat in vec4 v4;
layout(location = 5) flat in vec4 v5;
layout(location = 6) flat in vec4 v6;

float edgeFn(vec2 a, vec2 b, vec2 c)
{
	return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

uint shade(uint col, vec3 l, float z)
{
	float f = 0.0;
	if (uFog != 0)
		f = clamp((z - uFs) / (uFe - uFs), 0.0, 1.0);
	if (l.x >= 1.0 && l.y >= 1.0 && l.z >= 1.0 && f == 0.0)
		return col;
	uint o = col & ~0x7FFFu;
	for (int k = 0; k < 3; k++)
	{
		float lk = k == 0 ? l.x : (k == 1 ? l.y : l.z);
		float c = float(chan(col, k)) * lk;
		float fc = uFogCol > 0xFFFFu ? float((uFogCol >> uint(8 * k)) & 255u) / 255.0 * 31.0 : float(chan(uFogCol, k));
		c = c * (1.0 - f) + fc * f;
		o |= uint(c + 0.5) << uint(5 * k);
	}
	return o;
}

void main()
{
	vec2 p = gl_FragCoord.xy;
	vec2 A = v0.xy, B = v0.zw, C = v1.xy;
	float rarea = v3.w;
	float w0 = edgeFn(B, C, p) * rarea;
	float w1 = edgeFn(C, A, p) * rarea;
	float w2 = 1.0 - w0 - w1;

	oC = 0u;
	oA = 0u;
	gl_FragDepth = 0.0;
	if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0)
		discard;
	float z = 1.0 / (w0 * v1.z + w1 * v1.w + w2 * v2.x);
	uint col;
	if (uTextured != 0)
	{
		float fu = (w0 * v2.y + w1 * v2.z + w2 * v2.w) * z;
		float fv = (w0 * v3.x + w1 * v3.y + w2 * v3.z) * z;
		if (uFilter == 0)
			col = fetchTex(int(floor(fu)), int(floor(fv)));
		else
		{
			fu -= 0.5;
			fv -= 0.5;
			int iu = int(floor(fu)), iv = int(floor(fv));
			float du = fu - float(iu), dv = fv - float(iv);
			col = mix4(fetchTex(iu, iv), fetchTex(iu + 1, iv), fetchTex(iu, iv + 1), fetchTex(iu + 1, iv + 1), du, dv);
		}
		if (col == 0u)
			discard;
	}
	else
		col = uint(v6.y) | 0x100000u;
	if (uLitFog != 0)
	{
		vec3 l = vec3(w0 * v4.x + w1 * v4.w + w2 * v5.z, w0 * v4.y + w1 * v5.x + w2 * v5.w,
					  w0 * v4.z + w1 * v5.y + w2 * v6.x) * z;
		col = shade(col, l, z);
	}
	ivec2 q = ivec2(gl_FragCoord.xy);
	uint outc = col & 0xFFFFu;
	if (uNeedDst != 0)
		outc = blendpx(dstpx(q), col);
	oC = outc;
	oA = (uTextured != 0 && uA4444 != 0) ? ((col >> 16) & 31u) : 0u;
	gl_FragDepth = zmap(z);
}
