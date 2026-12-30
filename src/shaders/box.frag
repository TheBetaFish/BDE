// SPDX-License-Identifier: 0BSD
// A rounded rectangle, or only its edge
#version 450
#extension GL_GOOGLE_include_directive : require
#include "round.glsl"

layout(push_constant) uniform Push {
	vec4 box;
	vec4 at;
	vec4 top, bottom;	// not multiplied by alpha
	vec2 radii;
	float line;		// how wide the edge is; 0 fills it
};
layout(location = 0) out vec4 color;

void
main()
{
	float d = round_distance(at, radii, gl_FragCoord.xy);
	float t = at.w > 1 ? floor(gl_FragCoord.y - at.y) / (at.w - 1) : 0;

	if (line > 0)
		d = abs(d + line / 2) - line / 2;
	color = mix(top, bottom, t);
	color.a *= coverage(d);
	color.rgb *= color.a;
}
