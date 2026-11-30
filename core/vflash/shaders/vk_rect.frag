#version 450
#extension GL_GOOGLE_include_directive : require
#include "vk_ubo.glsl"
#include "vk_frag.glsl"

void main()
{
	oC = uColor;
	oA = 0u;
	gl_FragDepth = zmap(uDepth);
}
