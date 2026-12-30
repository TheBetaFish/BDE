// SPDX-License-Identifier: 0BSD
// The sky, and the planet as far as it has turned. This is planet_row() of
// space.c, with the same whole numbers, so it's the same picture.
#version 450

layout(push_constant) uniform Push {
	vec4 box;
	uint turn, shift;
	int first;		// the row where the planet begins
};
layout(set = 0, binding = 0) uniform sampler2D still;
layout(set = 0, binding = 1) uniform usampler2D spots;
layout(set = 0, binding = 2) uniform sampler2D map;
layout(location = 0) out vec4 color;

uvec4
ground(uint x, uint y)
{
	return uvec4(texelFetch(map, ivec2(x, y), 0) * 255 + 0.5);
}

void
main()
{
	ivec2 at = ivec2(gl_FragCoord.xy), size = textureSize(map, 0);
	uvec4 spot, v;
	uint lon, lat, x0, x1, y, fx, fy, k1, k2, k3, a;

	color = vec4(texelFetch(still, at, 0).rgb, 1);
	if (at.y < first)
		return;
	spot = texelFetch(spots, at - ivec2(0, first), 0);
	if (spot.z == 0)
		return;
	lon = spot.x + turn & 0xffffu;
	lat = spot.y * uint(size.y - 1);
	x0 = lon >> shift;
	x1 = x0 + 1 & uint(size.x - 1);
	y = lat >> 16;
	fx = lon << 8 >> shift & 255u;
	fy = lat >> 8 & 255u;
	k3 = fx * fy >> 8;
	k2 = fy - k3;
	k1 = fx - k3;
	v = ground(x0, y) * (256 - fx - k2) + ground(x1, y) * k1 +
	    ground(x0, y + 1) * k2 + ground(x1, y + 1) * k3;
	v = (v >> 8) * (spot.z + (spot.z >> 7)) >> 8;
	a = v.a;
	v = v * (spot.w + (spot.w >> 7)) + uvec4(color * 255 + 0.5) * (256 - a -
	    (a >> 7)) >> 8;
	color = vec4(vec3(v.rgb) / 255, 1);
}
