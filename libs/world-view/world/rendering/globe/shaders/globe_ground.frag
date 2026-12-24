#version 410 core

// A chunk's ground on the round planet: one read tells what is in a square of 2 m, and only where an edge or a shore may be
// near is any more read to find it.
//
// Reads: 1 for the square, 1 for the large-scale colour, 1 to 3 for a ground's texture. Near an edge 2 or 3 more to find it
// and another 1 to 3 for the ground across it. Near a shore 3, or 4 where it is a river's; out in a river 2. None for ground that
// is all under water.

#include "includes/globe_lattice.glsl"
#include "includes/globe_land.glsl"
#include "includes/globe_water.glsl"

uniform usampler2D u_squares; // ChunkPicture::squares
uniform vec2	   u_squaresOrigin;
uniform vec2	   u_squaresShare; // 1 over how many there are

in vec2 v_flat;

out vec4 FragColor;

const float kSquareMeters = 2.0;

void main() {
	vec2		 square = (v_flat - u_squaresOrigin) * (1.0 / kSquareMeters);
	// Read at the square's middle: right by its side a share can round into the next square, which may be near water where
	// this place's own tile of shore isn't.
	uint		 inside = textureLod(u_squares, (floor(square) + 0.5) * u_squaresShare, 0.0).r;
	LatticePlace place	= latticePlace(v_flat);

	WaterPixel water = waterPixel(inside >> 4u, v_flat, place);
	vec3	   ground = water.cover < 1.0 ? landColor(inside & 15u, v_flat, place, square) : vec3(0.0);
	FragColor		 = vec4(water.shows ? waterColor(water, ground, place) : ground, 1.0);
}
