// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#extension GL_EXT_samplerless_texture_functions : require

/* The maths shared by the fragment shaders; the same as k_hlsl_common in gpu_hlsl.h
 * and the GLSL of gpu_gl.c. Depth is kept as log2(1 + z) / 128. */
layout(set = 0, binding = 1) uniform utexture2D uTex;
layout(set = 0, binding = 2) uniform utexture2D uDst;
layout(set = 0, binding = 3) uniform utexture2D uBack;
layout(set = 0, binding = 4) uniform utexture2D uAcp;

layout(location = 0) out uint oC;
layout(location = 1) out uint oA;

float zmap(float z)
{
	return z >= 1e29 ? 1.0 : log2(1.0 + max(z, 0.0)) * (1.0 / 128.0);
}

uint chan(uint c, int k)
{
	return (c >> uint(5 * k)) & 31u;
}

uint fetchTex(int u, int v)
{
	uvec4 t = texelFetch(uTex, ivec2(u & uWm, v & uHm), 0);
	return t.r | (t.g << 5) | (t.b << 10) | (t.a << 16);
}

uint mix4(uint c0, uint c1, uint c2, uint c3, float du, float dv)
{
	if (c0 == 0u || c1 == 0u || c2 == 0u || c3 == 0u)
	{
		int i = (du >= 0.5 ? 1 : 0) + 2 * (dv >= 0.5 ? 1 : 0);
		return i == 0 ? c0 : (i == 1 ? c1 : (i == 2 ? c2 : c3));
	}
	float w0 = (1.0 - du) * (1.0 - dv), w1 = du * (1.0 - dv), w2 = (1.0 - du) * dv, w3 = du * dv;
	uint o = 0u;
	for (int k = 0; k < 3; k++)
	{
		float acc = w0 * float(chan(c0, k));
		acc += w1 * float(chan(c1, k));
		acc += w2 * float(chan(c2, k));
		acc += w3 * float(chan(c3, k));
		o |= uint(acc + 0.5) << uint(5 * k);
	}
	float al = w0 * float((c0 >> 16) & 31u);
	al += w1 * float((c1 >> 16) & 31u);
	al += w2 * float((c2 >> 16) & 31u);
	al += w3 * float((c3 >> 16) & 31u);
	return o | (uint(al + 0.5) << 16);
}

uint blendpx(uint dst, uint c)
{
	int al = int((c >> 16) & 31u);
	if (al == 0 || al > 16)
		al = 16;
	bool on = uBlendOn != 0;
	if (al == 16 && (!on || uBlendK == 0xFFFFFFu))
		return c & 0xFFFFu;
	uint r = 0u;
	for (int k = 0; k < 3; k++)
	{
		int f = al * 255 * 16;
		if (on)
			f = al * int((uBlendK >> uint(8 * k)) & 255u) * 16;
		int a = int((dst >> uint(5 * k)) & 31u), b = int((c >> uint(5 * k)) & 31u);
		r |= uint((b * f + a * (16 * 255 * 16 - f)) / (16 * 255 * 16)) << uint(5 * k);
	}
	return r;
}

uint dstpx(ivec2 p)
{
	uint d = texelFetch(uDst, p, 0).r;
	if ((d & 0x8000u) != 0u)
		d = texelFetch(uBack, p / uScale, 0).r;
	return d;
}
