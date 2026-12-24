// globe_land.glsl - the land of a chunk on the round planet: which grounds are here, how two of them meet, and their textures.
//
// A ground is a level here, its number in world::globe::kGroundSurfaces, from the lowest (mud, 0) to the highest (snow, 8).
// The look of an edge and of a texture is today's (docs/technical/ground-textures.md). What differs is where they come from:
// edges from amounts on the mesh's points, and the cells that mix the textures from the globe's lattice.

const int  kLevels	 = 9;
const uint kEdgeNear = 15u; // ChunkPicture.h

// ChunkPicture::points and rows.
uniform usampler2D u_points;
uniform vec2	   u_pointsShare; // 1 over its size
uniform sampler2D  u_rows;
uniform vec4	   u_rowFrame;	// sine and cosine of the origin's latitude, metres from it to the planet's axis, 1 / radius
uniform vec4	   u_rowStrips; // the origin's row, the first strip's metres, the last one's, and how many strips

// GroundTileBank, as tile.frag has it but by level.
uniform sampler2DArray u_groundTiles0;
uniform sampler2DArray u_groundTiles1;
uniform sampler2DArray u_groundTiles2;
uniform sampler2DArray u_groundTiles3;
uniform ivec4		   u_groundLayers[kLevels]; // array, first layer, layers, how it turns | the group it picks with << 2
uniform vec4		   u_groundParams[kLevels]; // 1 / period, mip level
uniform vec3		   u_groundTintBase[kLevels];
uniform vec3		   u_groundTintLush[kLevels];
uniform vec3		   u_groundFloorTint[kLevels];
uniform vec4		   u_groundWobble[kLevels]; // which way and how far, in metres, the noise moves a ground's edges
uniform vec4		   u_landPair[72];				// GroundPairs.h
uniform float		   u_groundEdgeReach[kLevels];	// further into a ground than this, no edge shows however it wobbles
uniform uint		   u_groundSeed;
uniform bool		   u_groundMixes; // cells are mixed where they meet
uniform float		   u_groundBlendContrast;
uniform float		   u_groundBlendGainK;
uniform vec3		   u_groundTintValue;
uniform int			   u_wobbleWaves;

// The textures' own pole, kTexturePoleMeters off the real one (GlobeGroundRenderer.cpp). The way to it, in metres, from a spot
// in the chunk's frame is u_textureNorth.xy - u_textureNorth.z * the spot.
uniform vec3 u_textureNorth;
uniform bool u_hasWhorl; // whether any of the chunk is within kWhorlMeters of it

uniform sampler2D u_tints; // ChunkPicture::tints
uniform vec2	  u_tintsShare; // 1 over its size

// ============================================================================
// EDGES
// ============================================================================

struct Ground {
	int	  level;
	int	  across;	// `level` where no other is near
	float distance; // metres to it
	float along;	// a noise in [-1, 1]
};

// Metres north of the frame's origin along the ground, and radians east of its meridian. The flat frame's lines go through the
// planet's centre, so both are exact, and small numbers are never the difference of large ones.
vec2 northAndEast(vec2 flatMeters) {
	float sine	  = u_rowFrame.x;
	float cosine  = u_rowFrame.y;
	float north	  = -flatMeters.y;
	float ahead	  = u_rowFrame.z - north * sine;
	float ring	  = length(vec2(ahead, flatMeters.x));
	float bow	  = flatMeters.x * flatMeters.x / (ring + ahead);
	float tangent = (north - bow * sine) / (1.0 + bow * cosine * u_rowFrame.w);
	float share	  = tangent * u_rowFrame.w;
	float ratio	  = flatMeters.x / ahead;
	float squared = ratio * ratio;
	float east	  = squared < 0.0025 ? ratio * (1.0 - squared * (1.0 / 3.0 - squared * 0.2)) : atan(flatMeters.x, ahead);
	return vec2(tangent * (1.0 - share * share * (1.0 / 3.0)), east);
}

// The mesh's triangle round a place: its three points' amounts, unpacked, and their weights.
struct MeshTriangle {
	uvec3 point;
	vec3  weight;
};

MeshTriangle meshTriangle(vec2 flatMeters) {
	vec2  at	 = northAndEast(flatMeters);
	float row	 = at.x + u_rowStrips.x;
	float strips = u_rowStrips.w;
	float strip	 = clamp(floor(row), 0.0, strips - 1.0);
	float share	 = row - strip;
	if (strip == 0.0) {
		share = 1.0 - (1.0 - share) / u_rowStrips.y;
	} else if (strip == strips - 1.0) {
		share /= u_rowStrips.z;
	}
	share = clamp(share, 0.0, 1.0);

	// How many columns each row has for a radian. A pole's row has one point, and every way leads to it.
	vec4 lines	  = texelFetch(u_rows, ivec2(int(strip), 0), 0);
	vec2 perEast  = lines.yw;
	vec2 column	  = lines.xz + at.y * max(perEast, vec2(0.0));
	vec2 spread	  = max(perEast, vec2(1.0e-3));

	// The mesh joins the points nearest any one meridian. Start with this place's own, and go on to the triangle that has it:
	// the next step along whichever row has its middle further west (GroundMesh::southStepsFirst).
	vec2  joined	= floor(column + 0.5);
	float eastOf	= (1.0 - share) * (column.x - joined.x) * spread.y + share * (column.y - joined.y) * spread.x;
	bool  eastward	= eastOf >= 0.0;
	float way		= eastward ? 1.0 : -1.0;
	bool  southern	= true;
	float past		= 0.0;
	for (int i = 0; i < 3; ++i) {
		vec2 middle = (joined + 0.5 * way - column) * spread.yx;
		if (perEast.x < 0.0) {
			southern = false;
		} else if (perEast.y < 0.0) {
			southern = true;
		} else {
			southern = eastward ? middle.x <= middle.y : middle.x > middle.y;
		}
		vec2 next = joined + (southern ? vec2(way, 0.0) : vec2(0.0, way));
		past	  = way * ((1.0 - share) * (column.x - next.x) * spread.y + share * (column.y - next.y) * spread.x);
		if (past <= 0.0 || i == 2) {
			break;
		}
		joined = next;
	}

	// Two of its points are in one row, `joined` and the next, and the third in the other.
	float along = southern ? (1.0 - share) * (column.x - joined.x) + share * (column.y - joined.y) * spread.x / spread.y
						   : share * (column.y - joined.y) + (1.0 - share) * (column.x - joined.x) * spread.y / spread.x;
	along *= way;
	float	   inRow = southern ? 1.0 - share : share;
	MeshTriangle triangle;
	triangle.weight = vec3(max(inRow - along, 0.0), max(along, 0.0), 1.0 - inRow);
	triangle.weight /= triangle.weight.x + triangle.weight.y + triangle.weight.z;

	// Both rows' points are nearly always in the same two columns, which is one read.
	vec2  west	= joined + min(vec2(way, way) * vec2(southern, !southern), vec2(0.0));
	// The row with one point may have it in either column, and goes along with the other row where it can.
	float first = southern ? west.x : west.y;
	float lone	= southern ? joined.y : joined.x;
	uvec4 quad	= textureGather(u_points, vec2(first + 1.0, strip + 1.0) * u_pointsShare); // (0, 1), (1, 1), (1, 0), (0, 0)
	uvec2 pair	= southern ? quad.wz : quad.xy;
	triangle.point.xy = way > 0.0 ? pair : pair.yx;
	float beside	  = lone - first;
	if (beside == 0.0 || beside == 1.0) {
		uvec2 other		 = southern ? quad.xy : quad.wz;
		triangle.point.z = beside == 0.0 ? other.x : other.y;
	} else {
		triangle.point.z = texelFetch(u_points, ivec2(int(lone), int(strip) + (southern ? 1 : 0)), 0).r;
	}
	return triangle;
}

// A ground that is neither of a point's nearest two is further off than they are.
const float kThirdMeters = 0.75;

// How far into ground `level` each of three points is, in metres, below 0 outside it.
vec3 metersInto(int level, ivec3 here, ivec3 other, vec3 meters) {
	vec3 into = max(-meters - kThirdMeters, vec3(-4.0));
	into	  = mix(into, -meters, vec3(equal(other, ivec3(level))));
	return mix(into, meters, vec3(equal(here, ivec3(level))));
}

// latticeWaves from the second lattice, with no loop: as many as a uniform says cost more in one.
vec4 wobbleNoise(LatticePlace place) {
	vec4 sum = vec4(0.0);
	if (u_wobbleWaves > 0) {
		sum = latticeNoise(place, 1, 0x1A7D0001u);
		if (u_wobbleWaves > 1) {
			sum += 0.5 * latticeNoise(place, 2, 0x1A7D0001u + 101u);
			if (u_wobbleWaves > 2) {
				sum += 0.25 * latticeNoise(place, 3, 0x1A7D0001u + 202u);
			}
		}
		sum *= u_wobbleWaves == 1 ? 1.0 : (u_wobbleWaves == 2 ? 1.0 / 1.5 : 1.0 / 1.75);
	}
	return sum;
}

Ground groundNearEdge(vec2 flatMeters, LatticePlace place) {
	MeshTriangle triangle = meshTriangle(flatMeters);
	ivec3		 here	  = ivec3(triangle.point & 15u);
	ivec3		 other	  = ivec3((triangle.point >> 4u) & 15u);
	vec3		 meters	  = (vec3((triangle.point >> 8u) & 127u) + 0.5) * (4.0 / 127.5);
	// Most of the ground that is marked as near an edge is still too far from it for one to show.
	if (here.x == here.y && here.x == here.z && dot(triangle.weight, meters) > u_groundEdgeReach[here.x]) {
		return Ground(here.x, here.x, 1.0e9, 0.0);
	}
	vec4 noise = wobbleNoise(place);

	Ground ground  = Ground(here.x, here.x, 1.0e9, noise.w);
	float  most	   = -1.0e9;
	float  second  = -1.0e9;
	int	   secondLevel = -1;
	for (int i = 0; i < 6; ++i) {
		int level = i < 3 ? here[i] : other[i - 3];
		if (level == ground.level && i > 0 || level == secondLevel) {
			continue;
		}
		vec4  wobble = u_groundWobble[level];
		float into	 = dot(triangle.weight, metersInto(level, here, other, meters)) + dot(wobble.xyz, noise.xyz);
		if (into > most) {
			second		 = most;
			secondLevel	 = i > 0 ? ground.level : -1;
			most		 = into;
			ground.level = level;
		} else if (into > second) {
			second		= into;
			secondLevel = level;
		}
	}
	ground.across	= secondLevel >= 0 ? secondLevel : ground.level;
	ground.distance = 0.5 * (most - second);
	return ground;
}

// ============================================================================
// TEXTURES
// ============================================================================

const float kGroundTopWeight = 0.98; // a cell holding this much takes the one sample

vec4 groundFetch(int array, vec3 at, float mip) {
	if (array == 0) {
		return textureLod(u_groundTiles0, at, mip);
	}
	if (array == 1) {
		return textureLod(u_groundTiles1, at, mip);
	}
	if (array == 2) {
		return textureLod(u_groundTiles2, at, mip);
	}
	return textureLod(u_groundTiles3, at, mip);
}

// Round the textures' pole every way is north, and ripples would circle it. This near, a noise with waves of 64 m turns them, so
// that they wander: by kWhorlRadians at most from the middle to half as far, and by less from there on out. No smooth turning
// does away with the whorl's own middle, so there each cell is also turned by a roll of its own.
const float kWhorlMeters  = 1500.0;
const float kMiddleMeters = 30.0;
const float kWhorlRadians = 4.0;

// A ground as one cell lays it, its height in alpha: which variant, how it is turned, and where it starts are rolled for the
// cell. The textures' north is up in every cell, as seen from the cell's own middle, so the same cell looks the same from every
// chunk. `corner` is the cell's middle, in steps as LatticeTriangle's corners are.
vec4 cellSample(int level, vec2 flatMeters, LatticePlace place, LatticeTriangle triangle, vec2 corner) {
	ivec4 layers  = u_groundLayers[level];
	vec4  params  = u_groundParams[level];
	int	  face	  = place.face;
	uvec2 name	  = triangle.name + (corner.x > 0.5 ? u_faceStepU[face] : uvec2(0u)) + (corner.y > 0.5 ? u_faceStepV[face] : uvec2(0u));
	uint  hash	  = latticeHash(name, u_groundSeed + uint(layers.w >> 2) * 0x9E3779B9u);
	vec2  steps	  = triangle.part - corner;
	vec4  perStep = u_faceMeters[face];
	vec2  offset  = perStep.xy * steps.x + perStep.zw * steps.y;
	vec2  north	  = u_textureNorth.xy - u_textureNorth.z * (flatMeters - offset);
	float away	  = dot(north, north);
	north *= inversesqrt(max(away, 1.0e-6));
	if (u_hasWhorl) {
		if (away < kWhorlMeters * kWhorlMeters) {
			float most	= kWhorlRadians * min((1.0 - away / (kWhorlMeters * kWhorlMeters)) * (4.0 / 3.0), 1.0);
			float aside = most * latticeNoise(LatticePlace(face, place.steps - steps), -4, 0x1A7D0002u).x;
			aside += max(1.0 - away / (kMiddleMeters * kMiddleMeters), 0.0) * (float((hash >> 9u) & 0x7Fu) * (6.2831853 / 127.0) - 3.1415927);
			north		= cos(aside) * north + sin(aside) * vec2(-north.y, north.x);
		}
	}
	vec2 at = vec2(dot(offset, vec2(-north.y, north.x)), -dot(offset, north)) * params.x;

	int	 turns = layers.w & 3;
	vec2 turn  = vec2(1.0, 0.0);
	if (turns == 0) {
		float angle = float((hash >> 8u) & 0xFFu) * (6.2831853 / 256.0);
		turn		= vec2(cos(angle), sin(angle));
	} else if (turns == 1) {
		uint quarter = (hash >> 8u) & 3u;
		turn		 = quarter == 0u ? vec2(1.0, 0.0) : (quarter == 1u ? vec2(0.0, 1.0) : (quarter == 2u ? vec2(-1.0, 0.0) : vec2(0.0, -1.0)));
	} else if (turns == 3 && (hash & 0x100u) != 0u) {
		at.x = -at.x;
	}
	vec2  start = vec2(float((hash >> 16u) & 0xFFu), float(hash >> 24u)) * (1.0 / 256.0);
	vec2  uv	= vec2(turn.x * at.x - turn.y * at.y, turn.y * at.x + turn.x * at.y) + start;
	// The first layer and one of so many after it: byte * layers / 256, rounded down.
	float layer = float(uint(layers.y) + ((hash & 0xFFu) * uint(layers.z) >> 8u));
	return groundFetch(layers.x, vec3(uv, layer), params.y);
}

vec3 blendGain(vec3 weight, float k) {
	vec3 upper = 2.0 * step(0.5, weight);
	vec3 slope = 2.0 * (1.0 - upper);
	vec3 gained = 0.5 * upper + 0.25 * slope * pow(max(vec3(0.0), upper + weight * slope), vec3(k));
	return gained / (gained.x + gained.y + gained.z);
}

// A ground's linear colour, its height in alpha.
vec4 groundTexture(int level, vec2 flatMeters, LatticePlace place, LatticeTriangle triangle) {
	// The heaviest of the three cells, then the other two in their order.
	vec3 weight	   = triangle.weight;
	bool isFirst   = weight.x >= weight.y && weight.x >= weight.z;
	bool isSecond  = !isFirst && weight.y >= weight.z;
	vec2 firstMid  = triangle.isFar ? vec2(1.0) : vec2(0.0);
	vec2 secondMid = vec2(1.0, 0.0);
	vec2 thirdMid  = vec2(0.0, 1.0);
	vec4 most	   = cellSample(level, flatMeters, place, triangle, isFirst ? firstMid : (isSecond ? secondMid : thirdMid));
	if (!u_groundMixes) {
		return most;
	}
	weight = pow(weight, vec3(u_groundBlendContrast));
	weight /= weight.x + weight.y + weight.z;
	vec3 ordered = isFirst ? weight : (isSecond ? weight.yxz : weight.zxy);
	if (ordered.x >= kGroundTopWeight) {
		return most;
	}
	float least		= 1.0 - kGroundTopWeight;
	vec4  nextColor = ordered.y > least ? cellSample(level, flatMeters, place, triangle, isFirst ? secondMid : firstMid) : vec4(0.0);
	vec4  lastColor = ordered.z > least ? cellSample(level, flatMeters, place, triangle, isFirst || isSecond ? thirdMid : secondMid) : vec4(0.0);
	ordered *= vec3(greaterThan(ordered, vec3(least))) * (0.4 + 0.6 * vec3(most.a, nextColor.a, lastColor.a));
	ordered /= ordered.x + ordered.y + ordered.z;
	if (u_groundBlendGainK != 1.0) {
		ordered = blendGain(ordered, u_groundBlendGainK);
	}
	return ordered.x * most + ordered.y * nextColor + ordered.z * lastColor;
}

vec3 encodeSrgb(vec3 linear) {
	vec3 low  = linear * 12.92;
	vec3 high = 1.055 * pow(max(linear, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
	return mix(low, high, step(vec3(0.0031308), linear));
}

// The forest floor's share, its edge broken up by the two value noises.
float forestFloor(vec4 tints) {
	float noise = tints.b - 0.5 + 0.5 * (tints.g - 0.5);
	return clamp(tints.a + 3.2 * noise * tints.a * (1.0 - tints.a), 0.0, 1.0);
}

vec3 groundTint(int level, vec4 tints, float floorShare) {
	vec3  tint	= u_groundTintBase[level] + u_groundTintLush[level] * tints.r;
	float value = u_groundTintValue.x + tints.g * u_groundTintValue.y + tints.b * u_groundTintValue.z;
	return tint * value * mix(vec3(1.0), u_groundFloorTint[level], floorShare);
}

// The ground's colour, in sRGB. `inside` is what its square holds, and `square` where in the squares it is.
vec3 landColor(uint inside, vec2 flatMeters, LatticePlace place, vec2 square) {
	Ground ground = Ground(int(inside), int(inside), 1.0e9, 0.0);
	if (inside == kEdgeNear) {
		ground = groundNearEdge(flatMeters, place);
	}
	vec4			tints	   = textureLod(u_tints, (square + 0.5) * u_tintsShare, 0.0);
	float			floorShare = forestFloor(tints);
	LatticeTriangle cells	   = latticeTriangle(place, 0);
	vec4			painted	   = groundTexture(ground.level, flatMeters, place, cells);
	if (ground.across != ground.level) {
		// Two grounds contest by height (ground-textures.md, "The contest").
		bool  isUpper = ground.level > ground.across;
		int	  upper	  = max(ground.level, ground.across);
		int	  lower	  = min(ground.level, ground.across);
		int	  pair	  = ((upper * (upper - 1)) >> 1) + lower;
		vec4  band	  = u_landPair[2 * pair];
		float through = clamp((isUpper ? ground.distance : -ground.distance) * band.x + band.y, 0.0, 1.0);
		if (through > 0.0 && through < 1.0) {
			vec4  shade		 = u_landPair[2 * pair + 1];
			vec4  other		 = groundTexture(ground.across, flatMeters, place, cells);
			vec4  upperColor = isUpper ? painted : other;
			vec4  lowerColor = isUpper ? other : painted;
			float across	 = 2.0 * through - 1.0;
			float wins =
				clamp((upperColor.a - lowerColor.a) * band.z + across * (band.z + band.w + 0.5) + ground.along * band.w + 0.5, 0.0, 1.0);
			float share = wins + shade.w * (1.0 - wins) * clamp(1.0 + across, 0.0, 1.0);
			float stain = 1.0 - shade.y * (1.0 - smoothstep(0.0, 1.0, across));
			float light = (1.0 - shade.x * (1.0 - wins) * clamp(1.0 + 4.0 * across, 0.0, 1.0)) *
						  (1.0 + shade.z * clamp(1.0 - 5.0 * abs(across - 0.8), 0.0, 1.0));
			vec3 linear = mix(lowerColor.rgb, upperColor.rgb * stain, share) * light;
			return encodeSrgb(linear) * mix(groundTint(lower, tints, floorShare), groundTint(upper, tints, floorShare), share);
		}
	}
	return encodeSrgb(painted.rgb) * groundTint(ground.level, tints, floorShare);
}
