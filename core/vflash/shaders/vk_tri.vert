// SPDX-FileCopyrightText: 2025-2026 FODSOFT. Neo Fodere de Frutos
// SPDX-License-Identifier: GPL-3.0+

#version 450
#extension GL_GOOGLE_include_directive : require
#include "vk_ubo.glsl"

layout(location = 0) in vec4 a0;
layout(location = 1) in vec4 a1;
layout(location = 2) in vec4 a2;
layout(location = 3) in vec4 a3;
layout(location = 4) in vec4 a4;
layout(location = 5) in vec4 a5;
layout(location = 6) in vec4 a6;
layout(location = 7) in vec4 a7;

layout(location = 0) flat out vec4 v0;
layout(location = 1) flat out vec4 v1;
layout(location = 2) flat out vec4 v2;
layout(location = 3) flat out vec4 v3;
layout(location = 4) flat out vec4 v4;
layout(location = 5) flat out vec4 v5;
layout(location = 6) flat out vec4 v6;

void main()
{
	vec2 c = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
	vec2 px = mix(a7.xy, a7.zw, c);
	vec2 n = px / uDim * 2.0 - 1.0;
	gl_Position = vec4(n.x, n.y, 0.0, 1.0);
	v0 = a0;
	v1 = a1;
	v2 = a2;
	v3 = a3;
	v4 = a4;
	v5 = a5;
	v6 = a6;
}
