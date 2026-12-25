// globe_water.glsl - the water and the shore of a chunk on the round planet, painted as tile.frag's water.glsl paints them.
// What differs is where the numbers come from (ShorePicture.h), and that shimmer and foam change in place rather than drift,
// because on a globe there is no one way for a pattern to drift.

uniform usampler2D u_shoreTiles;	 // the number of the tile in each square of 8 m, or 0xFFFF
uniform sampler2D  u_shoreDistances; // the tiles from u_shoreFirst on, u_shoreColumns to a row
uniform sampler2D  u_shoreLooks;
uniform sampler2D  u_shoreChannels; // the first u_channelCount tiles, u_channelColumns to a row
uniform vec2	   u_shoreTilesShare; // 1 over a picture's size, here and below
uniform vec2	   u_shoreDistancesShare;
uniform vec2	   u_shoreLooksShare;
uniform vec2	   u_shoreChannelsShare;
uniform int		   u_shoreFirst;
uniform int		   u_shoreColumns;
uniform int		   u_channelCount;
uniform int		   u_channelColumns;
uniform vec2	   u_shoreOrigin;
uniform float	   u_time;
uniform float	   u_metersPerPixel;

uniform float u_wobbleAmp;
uniform float u_alongAmp;
uniform float u_drySandW;
uniform float u_wetSandW;
uniform float u_mudW;
uniform float u_bandTail;
uniform float u_edgeW;
uniform float u_edgeSlopeGain;
uniform float u_edgeMin;
uniform float u_edgeMax;
uniform float u_lodBandM;
uniform float u_shallowsK;
uniform float u_shallowsMin;
uniform float u_shallowsMax;
uniform float u_slopeMin;
uniform float u_midAt;
uniform float u_bedOpacity;
uniform float u_bedFade;
uniform float u_patchAmp;
uniform float u_barT0;
uniform float u_barT1;
uniform float u_weedT0;
uniform float u_weedT1;
uniform float u_shimmerAmp;
uniform float u_foamW;
uniform float u_thalwegInner;
uniform float u_thalwegOuter;
uniform float u_thalwegDepth;
uniform float u_riffleWavelength;
uniform float u_riffleAmp;
uniform float u_poolAmp;
uniform float u_flowSpeed;
uniform vec3  u_drySand;
uniform vec3  u_wetSand;
uniform vec3  u_mudBank;
uniform vec3  u_bedGrass;
uniform vec3  u_edgeColor;
uniform vec3  u_waterShallow;
uniform vec3  u_waterMid;
uniform vec3  u_waterDeep;
uniform vec3  u_riffleLight;
uniform vec3  u_barColor;
uniform vec3  u_weedColor;
uniform vec3  u_foam;

const uint	kWaterNear = 1u;
const uint	kWaterOpen = 2u;
const float kFarMeters = 16.0; // ShorePicture::kDistanceRange
const float kArcRange  = 48.0;
const float kArcLap	   = 64.0;
const float kTurn	   = 6.2831853;

struct WaterPixel {
	bool  shows;
	bool  hasShore;	  // near enough to look like one
	bool  hasChannel; // a river's
	float meters;	  // to the shore, below 0 in the water
	float cover;	  // the water's: at 1 the ground doesn't show
	vec2  inTile;	  // metres
	int	  tile;
};

// A tile's texels lie half a step past it on every side.
vec4 shoreRead(sampler2D tiles, vec2 share, int tile, int columns, vec2 inTile, float perMeter, int side) {
	float number = float(tile);
	float wide	 = float(columns);
	float row	 = floor((number + 0.5) / wide);
	vec2  at	 = vec2(number - row * wide, row) * float(side) + 1.0 + inTile * perMeter;
	return textureLod(tiles, at * share, 0.0);
}

WaterPixel waterPixel(uint state, vec2 flatMeters, LatticePlace place) {
	WaterPixel water = WaterPixel(state == kWaterOpen, false, false, kFarMeters, state == kWaterOpen ? 1.0 : 0.0, vec2(0.0), 0);
	if (state != kWaterNear) {
		water.meters = state == kWaterOpen ? -kFarMeters : kFarMeters;
		return water;
	}
	vec2  square = (flatMeters - u_shoreOrigin) * (1.0 / 8.0);
	vec2  whole	 = floor(square);
	water.tile		 = int(textureLod(u_shoreTiles, (whole + 0.5) * u_shoreTilesShare, 0.0).r);
	water.inTile	 = (square - whole) * 8.0;
	water.hasShore	 = water.tile >= u_shoreFirst;
	water.hasChannel = water.tile < u_channelCount;
	if (!water.hasShore) {
		// Out in a river, as deep as it gets.
		water.shows	 = true;
		water.meters = -kFarMeters;
		water.cover	 = 1.0;
		return water;
	}
	water.meters = shoreRead(u_shoreDistances, u_shoreDistancesShare, water.tile - u_shoreFirst, u_shoreColumns, water.inTile, 4.0, 34).r * kFarMeters;

	float reach = max(max(u_drySandW, u_wetSandW), u_mudW) * (1.0 + u_alongAmp) + u_edgeW * (1.0 + u_edgeSlopeGain) + u_wobbleAmp + u_metersPerPixel;
	water.shows = water.meters < reach;
	if (!water.shows) {
		return water;
	}
	if (u_metersPerPixel <= u_lodBandM) {
		water.meters += u_wobbleAmp * latticeWaves(place, 1, 3, 11u).x;
	}
	water.cover = 1.0 - smoothstep(-0.5 * u_metersPerPixel, 0.5 * u_metersPerPixel, water.meters);
	return water;
}

float shoreBand(float meters, float width) {
	return width > 0.0 ? 1.0 - smoothstep(min(width * u_bandTail, width - u_metersPerPixel), width, meters) : 0.0;
}

// Noise that changes in place: each corner swings at its own time.
float swingingNoise(LatticePlace place, int finer, float swingsPerSecond, uint seed) {
	float sum	   = 0.0;
	float strength = 2.0 / 3.0;
	for (int octave = 0; octave < 2; ++octave) {
		LatticeTriangle triangle = latticeTriangle(place, finer + octave);
		vec3			weight	 = smoothWeights(triangle.weight);
		uvec3			hash	 = cornerHashes(place.face, triangle, seed + uint(octave) * 101u);
		vec3			start	 = vec3(unpackUnorm4x8(hash.x).x, unpackUnorm4x8(hash.y).x, unpackUnorm4x8(hash.z).x);
		sum += strength * dot(weight, sin(kTurn * (start + u_time * swingsPerSecond)));
		strength *= 0.5;
	}
	return sum;
}

vec3 waterColor(WaterPixel water, vec3 ground, LatticePlace place) {
	float pixel	 = u_metersPerPixel;
	bool  fine	 = pixel <= u_lodBandM;
	float meters = water.meters;
	vec4  look	 = water.hasShore ? shoreRead(u_shoreLooks, u_shoreLooksShare, water.tile - u_shoreFirst, u_shoreColumns, water.inTile, 0.5, 6) : vec4(0.5, 0.0, 0.0, 0.0);
	float slope	 = look.r;
	float open	 = look.g;
	float sand	 = look.b;
	float mud	 = look.a;
	float grass	 = max(1.0 - sand - mud, 0.0);
	float gentle = 1.0 - slope;
	float along	 = 1.0 + u_alongAmp * (water.hasShore ? latticeWaves(place, 0, 2, 23u).x : 0.0);

	float edgeWidth = u_edgeW * (1.0 + u_edgeSlopeGain * slope);
	float edgeDrawn = max(edgeWidth, pixel);
	float edge = (1.0 - smoothstep(0.0, edgeDrawn, abs(meters))) * mix(u_edgeMin, u_edgeMax, slope) * (edgeWidth / edgeDrawn);

	vec3 land = ground;
	land	  = mix(land, u_drySand, shoreBand(meters, u_drySandW * gentle * sand * along));
	land	  = mix(land, u_wetSand, shoreBand(meters, u_wetSandW * gentle * sand * along));
	land	  = mix(land, u_mudBank, shoreBand(meters, u_mudW * gentle * mud * along));
	land	  = mix(land, u_edgeColor, edge);
	if (water.cover <= 0.0) {
		return land;
	}

	float shallows = clamp(u_shallowsK / max(slope, u_slopeMin), u_shallowsMin, u_shallowsMax);
	float depth	   = clamp(-meters / (shallows * along), 0.0, 1.0);
	vec3  bed	   = sand * u_drySand + mud * u_mudBank + grass * u_bedGrass;
	vec3  color	   = mix(u_waterShallow, u_waterMid, smoothstep(0.0, u_midAt, depth));
	color		   = mix(color, u_waterDeep, smoothstep(u_midAt, 1.0, depth));
	color		   = mix(mix(bed, color, u_bedOpacity), color, smoothstep(0.0, u_bedFade, depth));

	if (water.hasChannel) {
		// Metres along, distance from the middle, width, bend (ShorePicture::channels).
		vec4  channel	 = shoreRead(u_shoreChannels, u_shoreChannelsShare, water.tile, u_channelColumns, water.inTile, 1.0, 10);
		float fromMiddle = abs(channel.g) * 2.0;
		float deep		 = 1.0 - smoothstep(u_thalwegInner, u_thalwegOuter, fromMiddle);
		color			 = mix(color, u_waterDeep, deep * u_thalwegDepth);
		if (fine && fromMiddle < 1.9) {
			float width	 = channel.b * 2.0;
			float bend	 = smoothstep(0.10, 0.25, abs(channel.a));
			float inside = 1.0 - smoothstep(1.5, 1.9, fromMiddle);
			float riffle = smoothstep(1.1, 1.3, width) * (1.0 - bend) * inside;
			float pool	 = (1.0 - smoothstep(0.8, 0.95, width)) * bend * inside;
			float wave	 = kArcLap / max(1.0, floor(kArcLap / u_riffleWavelength + 0.5));
			// Light runs down the river, but only broken patches of the water catch it: whole waves would line the banks like a comb.
			vec4  broken = latticeWaves(place, 1, 2, 67u);
			float phase	 = (channel.r * kArcRange - u_time * u_flowSpeed) * (kTurn / wave) + broken.x * 6.0;
			float glint	 = smoothstep(0.0, 0.5, broken.y) * (0.5 + 0.5 * sin(phase));
			color		 = mix(color, u_riffleLight, riffle * glint * u_riffleAmp * (1.0 - deep));
			color		 = mix(color, u_waterDeep, pool * u_poolAmp);
		}
	}

	if (fine) {
		float patches = latticeWaves(place, -1, 3, 37u).x;
		float under	  = smoothstep(0.3, 0.5, depth);
		color		  = mix(color, u_barColor, smoothstep(u_barT0, u_barT1, patches) * under * u_patchAmp);
		color		  = mix(color, u_weedColor, smoothstep(u_weedT0, u_weedT1, -patches) * under * u_patchAmp);
		color += u_shimmerAmp * swingingNoise(place, 2, 0.25, 41u);
	}

	float foamDrawn = max(u_foamW, pixel);
	float foam		= open * smoothstep(-foamDrawn, 0.0, meters) * (u_foamW / foamDrawn);
	if (foam > 0.0) {
		color = mix(color, u_foam, foam * smoothstep(0.2, 0.6, 0.5 + 0.5 * swingingNoise(place, 2, 0.125, 53u)));
	}
	return mix(land, mix(color, u_edgeColor, edge), water.cover);
}
