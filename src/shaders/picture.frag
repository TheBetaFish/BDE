// SPDX-License-Identifier: 0BSD
// A picture, stretched to a rectangle if it has another size.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "round.glsl"

layout(push_constant) uniform Push {
	vec4 box;
	vec4 at;		// where all of it goes: x, y, w, h
	vec4 mask;		// it's cut off outside of this rounded one
	vec2 radii;
	float alpha;
	uint how;		// 1: as big as it is, 2: opaque, 4: masked
};
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(location = 0) out vec4 color;

void
main()
{
	vec2 p = gl_FragCoord.xy - at.xy;

	color = (how & 1) != 0 ? texelFetch(picture, ivec2(p), 0) :
	    textureLod(picture, p / at.zw, 0);
	if ((how & 2) != 0)
		color.a = 1;
	color *= alpha;
	if ((how & 4) != 0)
		color *= coverage(round_distance(mask, radii,
		    gl_FragCoord.xy));
}
