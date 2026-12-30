// SPDX-License-Identifier: 0BSD
// A rock, or the moon: each pixel looks for the place where it hits it. This is
// rock_row() of space.c.
#version 450

layout(push_constant) uniform Push {
	vec4 box;
	vec4 at;		// x, y, radius; the planet's radius
	vec4 r0, r1, r2;	// how it's turned; the last is where light is
	vec2 planet;
	uint how;		// 1: the moon, 2: behind the planet, 4: sunrise
	uint shape;		// where its numbers begin, and how many
};
layout(std430, set = 0, binding = 3) readonly buffer High {
	float high[];
};
layout(std430, set = 0, binding = 4) readonly buffer Skin {
	vec4 skin[];		// which way it faces, and how bright it is
};
layout(location = 0) out vec4 color;

// Where a direction is on the square, and how far between two points
uint
place(vec3 d, out vec4 k)
{
	uint n = shape >> 24;
	vec2 p, f;
	uvec2 i;

	d /= abs(d.x) + abs(d.y) + abs(d.z);
	p = d.xy;
	if (d.z < 0)
		p = (1 - abs(d.yx)) * mix(vec2(-1), vec2(1),
		    greaterThanEqual(d.xy, vec2(0)));
	p = (p + 1) * 0.5 * float(n) + 0.5;
	i = uvec2(p);
	f = p - vec2(i);
	k = vec4((1 - f.x) * (1 - f.y), f.x * (1 - f.y), (1 - f.x) * f.y,
	    f.x * f.y);
	return (shape & 0xffffffu) + i.y * (n + 2) + i.x;
}

void
main()
{
	vec2 p = (gl_FragCoord.xy - at.xy) / at.z;
	bool moon = (how & 1) != 0, sunrise = (how & 4) != 0;
	float dd = dot(p, p), h = moon ? 0.96 : 0.85, cover, sun, glow, g;
	mat3 turned = mat3(r0.xyz, r1.xyz, r2.xyz);	// its columns are rows
	vec3 d = vec3(0, 0, 1), n, c, light = vec3(r0.w, r1.w, r2.w);
	uint i, row = (shape >> 24) + 2;
	vec4 k, b;
	int times;

	if (dd > 1.3)
		discard;
	for (times = moon ? 1 : 0; times < 3; times++) {
		vec3 q = vec3(p, sqrt(max(h * h - dd, 0)));

		d = turned * q / (length(q) + 1e-6);
		i = place(d, k);
		h = dot(vec4(high[i], high[i + 1], high[i + row], high[i + row +
		    1]), k);
	}
	cover = clamp((h - sqrt(dd)) * at.z + 0.5, 0, 1);
	if ((how & 2) != 0)
		cover *= clamp(length(gl_FragCoord.xy - planet) - at.w + 0.5,
		    0, 1);
	if (cover <= 0)
		discard;
	i = place(d, k);
	b = skin[i] * k.x + skin[i + 1] * k.y + skin[i + row] * k.z +
	    skin[i + row + 1] * k.w;
	n = b.xyz * turned;
	sun = max(dot(n, light), 0);
	sun *= 1.16 - 0.16 * sun;
	// From below comes what the planet throws back.
	glow = max(n.y + 0.2, 0) * 0.8;
	d.z = 0.05 + 0.05 * n.z;
	g = b.w * (moon ? 1.08 : 0.86);
	if (sunrise)
		c = vec3(300, 205, 160) * sun + vec3(60, 26, 44) * glow +
		    vec3(200, 130, 190) * d.z;
	else
		c = vec3(250, 246, moon ? 246 : 232) * sun + vec3(22, 66,
		    150) * glow + vec3(120, 190, 330) * d.z;
	c = floor(min(g * c, 255)) / 255;
	color = vec4(c * cover, cover);
}
