// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#version 450
#extension GL_GOOGLE_include_directive : require
#include "vk_ubo.glsl"

void main()
{
	vec2 c = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
	vec2 px = mix(uRect.xy, uRect.zw, c);
	vec2 n = px / uDim * 2.0 - 1.0;
	gl_Position = vec4(n.x, n.y, 0.0, 1.0);
}
