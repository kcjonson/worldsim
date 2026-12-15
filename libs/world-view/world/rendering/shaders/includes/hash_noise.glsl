// hash_noise.glsl - foundation::hash3, gradientNoise2PairCell and
// fractalNoise2SplitPair (salal's foundation, random/HashNoise.h) in GLSL. The hash is
// integer math and matches the C++ bit for bit; the float steps are the same
// expressions, so a value agrees with the C++ to within rounding (a GPU compiler may
// fuse a multiply-add). SurfaceFieldGolden.test.cpp holds the two together through
// the land field.

// Whole numbers move between int and float here without the GPU's conversion unit,
// which runs at an eighth of the float rate and is what the tile pass is short of:
// adding 1.5 * 2^23 to a float leaves it rounded to a whole number in the low
// mantissa bits. Exact under 2^22 in magnitude, so the values are the ones a
// conversion gives. Exact only in source order: a compiler that moved the bias
// across the arithmetic around it, (F - K) + f taken as (F + f) - K or (F - K) * s
// as F * s - K * s, would round f to a whole number or s's product to the bias's
// precision. So the bias only meets folds that stay exact (whole numbers, powers
// of two: the gradient decode's - 1, the blur's / 16) and arguments a fold can't
// reach into (floors). A whole number that is then added to a fraction or scaled
// by one converts with float() (splitNoisePoint's base below, the 4x4 block's
// gather corner in land.glsl), a few conversions a pixel that cost nothing
// measurable. `precise` would hold the order too, but the NVIDIA compiler turns it
// into no fused multiply-adds well past the marked values: 0.02 to 0.05 ms on the
// desert view.
const float kWholeBias	   = 12582912.0;
const int	kWholeBiasBits = 0x4B400000;

/// x rounded to the nearest whole number.
int roundToInt(float x) {
	return floatBitsToInt(x + kWholeBias) - kWholeBiasBits;
}

/// u (under 2^22) as a float.
float smallToFloat(uint u) {
	return intBitsToFloat(int(u) | kWholeBiasBits) - kWholeBias;
}

uint noiseHash3(int x, int y, int z, uint seed) {
	uint h = 0x811C9DC5u;
	h ^= seed;
	h *= 0xBF58476Du;
	h ^= h >> 16u;
	h ^= uint(x);
	h *= 0x94D049BBu;
	h ^= h >> 16u;
	h ^= uint(y);
	h *= 0xBF58476Du;
	h ^= h >> 16u;
	h ^= uint(z);
	h *= 0x94D049BBu;
	h ^= h >> 16u;
	h ^= h >> 15u;
	h *= 0x85EBCA77u;
	h ^= h >> 13u;
	h *= 0xC2B2AE3Du;
	h ^= h >> 16u;
	return h;
}

// The x and y of detail::gradient's 16 entries (its z only ever multiplies zero in
// 2D), each stored as g + 1 in two bits of a constant. A const array indexed by a
// hash would be copied to local memory in every fragment.
const uint kNoiseGradientX = 0x52552222u;
const uint kNoiseGradientY = 0x0A22550Au;

float noiseQuintic(float t) {
	return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

/// detail::gradient's entry `index` (0..15), x and y.
vec2 noiseGradient(uint index) {
	uvec2 g = uvec2(kNoiseGradientX, kNoiseGradientY) >> (index * 2u) & 3u;
	return vec2(smallToFloat(g.x), smallToFloat(g.y)) - 1.0;
}

/// The two fields of gradientNoise2PairCell at one corner: gradients from bits 0-3
/// and 4-7 of the corner's hash.
vec2 noiseCornerPair(ivec2 cell, vec2 d, uint seed) {
	uint h	= noiseHash3(cell.x, cell.y, 0, seed);
	vec2 g1 = noiseGradient(h & 15u);
	vec2 g2 = noiseGradient((h >> 4u) & 15u);
	return vec2(g1.x * d.x + g1.y * d.y, g2.x * d.x + g2.y * d.y);
}

/// A lattice column taken round a sheet `period` columns wide, from within one period
/// either side of it; a period of 0 is a sheet that doesn't wrap.
int noiseWrapColumn(int column, int period) {
	return period > 0 ? column + (column >= period ? -period : (column < 0 ? period : 0)) : column;
}

/// gradientNoise2PairCell on a lattice whose columns close after `period` (0: never).
vec2 gradientNoise2PairCell(ivec2 cell, vec2 f, uint seed, int period) {
	int	  west = noiseWrapColumn(cell.x, period);
	int	  east = noiseWrapColumn(cell.x + 1, period);
	float ux  = noiseQuintic(f.x);
	float uy  = noiseQuintic(f.y);
	vec2  g00 = noiseCornerPair(ivec2(west, cell.y), f, seed);
	vec2  g10 = noiseCornerPair(ivec2(east, cell.y), vec2(f.x - 1.0, f.y), seed);
	vec2  g01 = noiseCornerPair(ivec2(west, cell.y + 1), vec2(f.x, f.y - 1.0), seed);
	vec2  g11 = noiseCornerPair(ivec2(east, cell.y + 1), vec2(f.x - 1.0, f.y - 1.0), seed);
	vec2  x0  = g00 + ux * (g10 - g00);
	vec2  x1  = g01 + ux * (g11 - g01);
	return x0 + uy * (x1 - x0);
}

/// floor(a / b) for b > 0 with one unsigned divide: of a, or for a negative a of
/// |a| + b - 1, negated. Branching to a divide either side put two in the code.
int noiseFloorDiv(int a, int b) {
	int q = int(uint(a >= 0 ? a : b - 1 - a) / uint(b));
	return a >= 0 ? q : -q;
}

// fractalNoise2SplitPair's position, split into whole wavelengths `q` and the
// remainder `base`, in [0, wavelength), with the lattice's cells round the sheet.
struct SplitNoisePoint {
	ivec2 q;
	vec2  base;
	int	  around;
};

/// A point `whole` meters plus `frac` from a chunk's corner, on a lattice of whole-meter
/// cells where the corner sits `remainder` meters into cell `cellOrigin` (worked out on
/// the CPU, TileNoiseLattices.h), `around` cells round the sheet (0: it doesn't wrap).
SplitNoisePoint splitNoisePoint(ivec2 cellOrigin, ivec2 remainder, int around, ivec2 whole, vec2 frac, int wavelength) {
	ivec2			at = remainder + whole;
	ivec2			k  = ivec2(noiseFloorDiv(at.x, wavelength), noiseFloorDiv(at.y, wavelength));
	SplitNoisePoint p;
	p.q		 = cellOrigin + k;
	p.base	 = vec2(at - k * wavelength) + frac;
	p.around = around;
	return p;
}

/// Octave `i` of fractalNoise2SplitPair at lacunarity 2, unweighted.
vec2 splitNoiseOctave(SplitNoisePoint p, float invWavelength, uint seed, int i) {
	int	  cells = 1 << i;
	vec2  u		= p.base * (invWavelength * float(cells));
	vec2  cell	= floor(u);
	ivec2 c		= ivec2(roundToInt(cell.x), roundToInt(cell.y));
	return gradientNoise2PairCell(p.q * cells + c, u - cell, seed + uint(i), p.around * cells);
}

// fractalNoise2SplitPair with lacunarity 2, summing only the first `summed` of its
// `octaves` (a far-zoom LOD drops the finer ones) but normalizing over all of them,
// so each kept octave weighs what it does in the full sum. `invWavelength` must be
// the CPU's 1.0F / float(wavelength), passed in so both sides scale by the same float.
vec2 fractalNoise2SplitPair(SplitNoisePoint p, float invWavelength, uint seed, int octaves, float gain, int summed) {
	vec2			value = vec2(0.0);
	float			amp	  = 1.0;
	float			norm  = 0.0;
	for (int i = 0; i < octaves; ++i) {
		if (i < summed) {
			value += splitNoiseOctave(p, invWavelength, seed, i) * amp;
		}
		norm += amp;
		amp *= gain;
	}
	return norm > 0.0 ? value / norm : vec2(0.0);
}
