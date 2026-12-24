// globe_lattice.glsl - the triangles the ground's cells and noises are laid out on, the faces of an icosahedron cut into steps
// (GlobeLattice.h). A place's steps come from its metres in the chunk's flat frame, with nothing read, and every number that
// is looked at in floats is small: the large ones stay whole.

const int kMaxFaces = 5;

uniform int	  u_faceCount;			 // nearly always 1
uniform vec4  u_facePerMeter[kMaxFaces]; // steps for each metre: u and v east, u and v south
uniform vec4  u_faceGrow[kMaxFaces];	 // xy: what the metres are divided by grows by this much; zw: the origin's part of a step
uniform vec4  u_faceMeters[kMaxFaces];	 // metres for each step: x and y along u, x and y along v
uniform ivec2 u_faceOrigin[kMaxFaces];	 // the whole steps at the frame's origin
uniform uvec2 u_faceFirst[kMaxFaces];	 // a corner's name: first * steps + u * stepU + v * stepV, wrapping
uniform uvec2 u_faceName[kMaxFaces];	 // of the corner at the whole steps
uniform uvec2 u_faceStepU[kMaxFaces];
uniform uvec2 u_faceStepV[kMaxFaces];
uniform int	  u_latticeSteps; // on a face's side

struct LatticePlace {
	int	 face;
	vec2 steps; // past u_faceOrigin
};

vec2 stepsOnFace(int face, vec2 flatMeters) {
	vec4 perMeter = u_facePerMeter[face];
	vec4 grow	  = u_faceGrow[face];
	return grow.zw + (perMeter.xy * flatMeters.x + perMeter.zw * flatMeters.y) / (1.0 + dot(grow.xy, flatMeters));
}

bool faceHas(int face, vec2 steps) {
	vec2  whole = floor(steps);
	ivec2 at	= u_faceOrigin[face] + ivec2(whole);
	vec2  part	= steps - whole;
	int	  left	= u_latticeSteps - at.x - at.y; // of the third corner's steps
	return at.x >= 0 && at.y >= 0 && (left > 1 || float(left) - part.x - part.y >= 0.0);
}

LatticePlace latticePlace(vec2 flatMeters) {
	LatticePlace place = LatticePlace(0, stepsOnFace(0, flatMeters));
	if (u_faceCount > 1 && !faceHas(0, place.steps)) {
		for (int face = 1; face < u_faceCount; ++face) {
			vec2 steps = stepsOnFace(face, flatMeters);
			if (faceHas(face, steps)) {
				return LatticePlace(face, steps);
			}
		}
	}
	return place;
}

// The triangle round a place on the lattice with its steps halved `finer` times, or doubled where that is below 0. Its corners
// are (0, 0), or (1, 1) in the far half of a square, then (1, 0) and (0, 1), in steps from the square's first. They are never in
// an array: one looked up at run time is copied to memory for every pixel.
struct LatticeTriangle {
	vec2  part; // of a step, from the square's first corner
	bool  isFar;
	vec3  weight;
	uvec2 name; // of that corner
};

LatticeTriangle latticeTriangle(LatticePlace place, int finer) {
	int	  face = place.face;
	uvec2 name;
	vec2  at;
	if (finer >= 0) {
		name = u_faceName[face] << uint(finer);
		at	 = place.steps * float(1 << finer);
	} else {
		int	  coarser = -finer;
		ivec2 origin  = u_faceOrigin[face];
		uvec2 whole	  = uvec2(origin >> coarser);
		name = u_faceFirst[face] * uint(u_latticeSteps >> coarser) + whole.x * u_faceStepU[face] + whole.y * u_faceStepV[face];
		at	 = (place.steps + vec2(origin & ((1 << coarser) - 1))) / float(1 << coarser);
	}
	vec2			first = floor(at);
	vec2			part  = at - first;
	LatticeTriangle triangle;
	triangle.part	= part;
	triangle.isFar	= part.x + part.y >= 1.0;
	triangle.weight = triangle.isFar ? vec3(part.x + part.y - 1.0, 1.0 - part.y, 1.0 - part.x) : vec3(1.0 - part.x - part.y, part.x, part.y);
	triangle.name	= name + uint(int(first.x)) * u_faceStepU[face] + uint(int(first.y)) * u_faceStepV[face];
	return triangle;
}

// GlobeLattice.cpp's latticeHash.
uint latticeHash(uvec2 name, uint seed) {
	uint hash = (name.x ^ seed) * 0xBF58476Du;
	hash ^= hash >> 16u;
	hash = (hash ^ name.y) * 0x94D049BBu;
	hash ^= hash >> 15u;
	hash *= 0x85EBCA77u;
	hash ^= hash >> 13u;
	hash *= 0xC2B2AE3Du;
	return hash ^ (hash >> 16u);
}

// The hash of each of a triangle's corners.
uvec3 cornerHashes(int face, LatticeTriangle triangle, uint seed) {
	uvec2 stepU = u_faceStepU[face];
	uvec2 stepV = u_faceStepV[face];
	return uvec3(
		latticeHash(triangle.isFar ? triangle.name + stepU + stepV : triangle.name, seed),
		latticeHash(triangle.name + stepU, seed),
		latticeHash(triangle.name + stepV, seed)
	);
}

vec3 smoothWeights(vec3 weight) {
	vec3 smoothed = weight * weight * (3.0 - 2.0 * weight);
	return smoothed / (smoothed.x + smoothed.y + smoothed.z);
}

// Four smooth noises in [-1, 1] that have nothing to do with each other, waves about 4 m halved `finer` times long.
vec4 latticeNoise(LatticePlace place, int finer, uint seed) {
	LatticeTriangle triangle = latticeTriangle(place, finer);
	vec3			weight	 = smoothWeights(triangle.weight);
	uvec3			hash	 = cornerHashes(place.face, triangle, seed);
	return (weight.x * unpackUnorm4x8(hash.x) + weight.y * unpackUnorm4x8(hash.y) + weight.z * unpackUnorm4x8(hash.z)) * 2.0 - 1.0;
}

// `octaves` of them, each half as long and half as strong as the one before.
vec4 latticeWaves(LatticePlace place, int finer, int octaves, uint seed) {
	vec4  sum	   = vec4(0.0);
	float strength = 1.0;
	float total	   = 0.0;
	for (int octave = 0; octave < octaves; ++octave) {
		sum += strength * latticeNoise(place, finer + octave, seed + uint(octave) * 101u);
		total += strength;
		strength *= 0.5;
	}
	return sum / total;
}
