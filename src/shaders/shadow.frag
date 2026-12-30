// SPDX-License-Identifier: 0BSD
// The soft shadow of a rectangle: one blurred edge times the other
#version 450

layout(push_constant) uniform Push {
	vec4 box;
	vec4 at;
	vec4 tint;
	float blur;
};
layout(location = 0) out vec4 color;

// The error function, after Abramowitz and Stegun, 7.1.26
vec4
erf(vec4 x)
{
	vec4 t = 1 / (1 + 0.3275911 * abs(x));

	return sign(x) * (1 - ((((1.061405429 * t - 1.453152027) * t +
	    1.421413741) * t - 0.284496736) * t + 0.254829592) * t *
	    exp(-x * x));
}

void
main()
{
	vec2 p = gl_FragCoord.xy - at.xy;
	vec4 e = erf(vec4(p, p - at.zw) / blur);
	float a = tint.a * 0.25 * (e.x - e.z) * (e.y - e.w);

	color = vec4(tint.rgb * a, a);
}
