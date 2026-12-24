#version 410 core

// A chunk's ground on the round planet (docs/technical/world-coordinates.md section 4). The chunk is flat in its own frame,
// and the camera looks along lines through the planet's centre, so w is how far a corner is along the camera's up, in radii.
// Dividing by it is what makes v_flat right between corners too.

layout(location = 0) in vec2 a_flat;	// metres in the chunk's frame, x east and y south
layout(location = 1) in vec2 a_outward; // a unit vector on the chunk's border

uniform vec3  u_viewRight; // the camera's x in metres: dot(u_viewRight, vec3(a_flat, 1))
uniform vec3  u_viewDown;
uniform vec3  u_viewDepth;	 // and w
uniform vec2  u_clipPerMeter;
uniform float u_overlapMeters; // past the border, so that rounding leaves no crack between two chunks

out vec2 v_flat;

void main() {
	vec3 at		= vec3(a_flat + a_outward * u_overlapMeters, 1.0);
	v_flat		= at.xy;
	gl_Position = vec4(dot(u_viewRight, at) * u_clipPerMeter.x, -dot(u_viewDown, at) * u_clipPerMeter.y, 0.0, dot(u_viewDepth, at));
}
