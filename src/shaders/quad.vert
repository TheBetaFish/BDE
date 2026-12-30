// SPDX-License-Identifier: 0BSD
// A rectangle. Its corners are given in the way that Vulkan counts, -1 to 1.
#version 450

layout(push_constant) uniform Push {
	vec4 box;
};

void
main()
{
	vec2 at = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);

	gl_Position = vec4(mix(box.xy, box.zw, at), 0, 1);
}
