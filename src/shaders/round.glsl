// SPDX-License-Identifier: 0BSD
// How far a point is outside of a rounded rectangle, in pixels. The corners at
// the top and at the bottom have their own radius. It's what gfx.c does.
float
round_distance(vec4 r, vec2 radii, vec2 at)
{
	vec2 p = at - r.xy;
	float radius = p.y < r.w / 2 ? radii.x : radii.y;
	vec2 d = abs(p - r.zw / 2) - (r.zw / 2 - radius);

	return length(max(d, 0)) + min(max(d.x, d.y), 0) - radius;
}

float
coverage(float distance)
{
	return clamp(0.5 - distance, 0, 1);
}
