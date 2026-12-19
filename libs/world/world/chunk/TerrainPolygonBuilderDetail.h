#pragma once

// Internal to TerrainPolygonBuilder: what the waterline path
// (TerrainPolygonBuilder.cpp) and the pond and channel path
// (TerrainChannelBuilder.cpp) share. Not for use outside those two files.

#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/LatticeNoise.h"
#include "world/chunk/TerrainPolygonBuilder.h"
#include "world/chunk/TerrainPolygons.h"
#include "world/chunk/ThinFeatureGuard.h"
#include "world/coordinates/WorldGrid.h"

#include <contour/ClipRing.h>
#include <contour/WarpField.h>
#include <core/IntegerDivision.h>
#include <core/Vec2d.h>
#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <random/HashNoise.h>
#include <worldgen/sampling/GatherFrame.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace world::terrain_detail {

	using geometry::floorDiv;
	using geometry::Ring;
	using geometry::Vec2d;
	using geometry::Vec2i64;
	using Builder = TerrainPolygonBuilder;

	inline constexpr double kMmPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);

	// Per-purpose salts mixed with the world seed, so each noise term has its own
	// stream and no other system that hashes the world seed lines up with them. Kept
	// in one list so no two purposes share one.
	inline constexpr uint32_t kSaltBankX = 0x5A17B001U;
	inline constexpr uint32_t kSaltBankY = 0x5A17B002U;
	inline constexpr uint32_t kSaltLowX = 0x5A17B003U;
	inline constexpr uint32_t kSaltLowY = 0x5A17B004U;
	inline constexpr uint32_t kSaltLeftBankFine = 0x5A17B005U;
	inline constexpr uint32_t kSaltLeftBankLow = 0x5A17B006U;
	inline constexpr uint32_t kSaltRightBankFine = 0x5A17B007U;
	inline constexpr uint32_t kSaltRightBankLow = 0x5A17B008U;
	inline constexpr uint32_t kSaltPondRim = 0x5A17B009U;
	inline constexpr uint32_t kSaltShoreSlope = 0x5A17B00AU;

	inline uint32_t purposeSeed(uint64_t worldSeed, uint32_t salt) {
		return foundation::hash3(static_cast<int32_t>(salt), static_cast<int32_t>(worldSeed >> 32U), 0,
								 static_cast<uint32_t>(worldSeed));
	}

	// The builder works in its chunk's frame: millimetres from the chunk's south-west
	// corner, which may reach past the chunk. Its world-space noise reads the sheet
	// point a frame millimetre names, the chunk's corner plus it, so every chunk
	// reads one place's noise alike.
	struct NoiseFrame {
		WorldGrid		sheet;
		ChunkCoordinate chunk;
	};

	// fBm at a place, clamped to [-1, 1] (gradient noise can overshoot slightly,
	// and kMaxWarpMm must be a true bound). The place is formed in integers from
	// the chunk and the frame millimetres, so every chunk feeds the noise
	// bit-identical inputs for it. On a sheet that wraps the fBm reads through a
	// lattice that closes every octave round it, its cell found in integer
	// nanometres (LatticeNoise.h). The landing-laid sheet reads it at float
	// positions from the sheet's zero, as it always has; fractalNoise2 reads each
	// octave at its own offset, so unlike fractalNoise3 its octaves' lattice zeros
	// don't line up.
	inline float worldNoise(const NoiseFrame& frame, Vec2i64 frameMm, double wavelengthM, uint32_t seed, int octaves) {
		static_assert(Builder::kNoiseLacunarity == 2.0F, "the sheet's lattices close octaves at lacunarity 2");
		constexpr int64_t kChunkMm = static_cast<int64_t>(kChunkSize) * Builder::kTileMm;
		const int64_t	  cornerX = static_cast<int64_t>(frame.chunk.column()) * kChunkMm;
		const int64_t	  cornerY = static_cast<int64_t>(frame.chunk.row()) * kChunkMm;
		float			  n = 0.0F;
		if (frame.sheet.wraps()) {
			constexpr int64_t kNanometersPerMm = 1'000'000;
			n = latticeFractalNoise(
				frame.sheet.lattice(wavelengthM, int32_t{1} << (octaves - 1)), (cornerX + frameMm.x) * kNanometersPerMm,
				(cornerY + frameMm.y) * kNanometersPerMm, seed, octaves, Builder::kNoiseGain
			);
		} else {
			const auto x = static_cast<float>(static_cast<double>(cornerX + frameMm.x) / kMmPerMeter / wavelengthM);
			const auto y = static_cast<float>(static_cast<double>(cornerY + frameMm.y) / kMmPerMeter / wavelengthM);
			n = foundation::fractalNoise2(x, y, seed, octaves, Builder::kNoiseLacunarity, Builder::kNoiseGain);
		}
		return std::clamp(n, -1.0F, 1.0F);
	}

	// Nearest millimetre, a tie rounding up, so a point a whole number of metres
	// away in another chunk's frame rounds the same way.
	inline Vec2i64 toMm(const Vec2d& meters) {
		return {
			static_cast<int64_t>(std::floor(meters.x * kMmPerMeter + 0.5)), static_cast<int64_t>(std::floor(meters.y * kMmPerMeter + 0.5))
		};
	}

	// Meters on the shift grid (worldgen/sampling/GatherFrame.h): whole meters
	// plus the millimetres past them, so the same place in two chunks' frames
	// differs by exactly the whole meters between them.
	inline Vec2d toMeters(const Vec2i64& mm) {
		constexpr int64_t kMmPerWholeMeter = 1000;
		auto			  axis = [](int64_t value) {
			 const int64_t whole = floorDiv(value, kMmPerWholeMeter);
			 return static_cast<double>(whole) +
					worldgen::onShiftGrid(static_cast<double>(value - whole * kMmPerWholeMeter) / kMmPerMeter);
		};
		return {axis(mm.x), axis(mm.y)};
	}

	// Spelled out rather than std::lerp, whose rounding is left to each standard
	// library (D14).
	inline double lerp(double a, double b, double t) {
		return a + (b - a) * t;
	}

	inline double smoothstep(double x) {
		const double t = std::clamp(x, 0.0, 1.0);
		return t * t * (3.0 - 2.0 * t);
	}

	// The chunk square and the extended region (chunk plus apron), in the chunk's
	// frame: the square runs from zero to a chunk on each axis.
	struct Region {
		Vec2i64 chunkMin;
		Vec2i64 chunkMax;
		Vec2i64 extMin;
		Vec2i64 extMax;
		int32_t apronTiles	 = 0;
		int32_t extendedSize = 0; // tiles per axis

		[[nodiscard]] geometry::RectMm chunkRect() const { return {chunkMin, chunkMax}; }
		[[nodiscard]] geometry::RectMm extendedRect() const { return {extMin, extMax}; }

		[[nodiscard]] bool inExtended(const Vec2i64& p) const {
			return p.x >= extMin.x && p.x <= extMax.x && p.y >= extMin.y && p.y <= extMax.y;
		}

		// Chebyshev distance from the chunk square, 0 inside it.
		[[nodiscard]] int64_t outsideChunkMm(const Vec2i64& p) const {
			return std::max({chunkMin.x - p.x, p.x - chunkMax.x, chunkMin.y - p.y, p.y - chunkMax.y, int64_t{0}});
		}

		// The tile of extended tile (0, 0) in the chunk's frame, per axis: minus the apron.
		[[nodiscard]] Vec2i64 extendedTileOrigin() const { return {extMin.x / Builder::kTileMm, extMin.y / Builder::kTileMm}; }
	};

	Region regionOf(int32_t apronTiles);

	// Extended-region tiles plus the biome water indicator, read once. The
	// indicator comes from the biome water query, the one source every waterline
	// read uses (the fine lattice here, the point field along river centerlines).
	class ExtendedGrid {
	  public:
		ExtendedGrid(const Builder::ExtendedTileFn& tiles, const Builder::BiomeWaterFn& biomeWater, const Region& region)
			: m_tiles(tiles),
			  m_extMin(region.extMin),
			  m_size(region.extendedSize),
			  m_water(static_cast<size_t>(m_size) * static_cast<size_t>(m_size)) {
			const Vec2i64 origin = region.extendedTileOrigin();
			for (int32_t ey = 0; ey < m_size; ++ey) {
				for (int32_t ex = 0; ex < m_size; ++ex) {
					m_water[index(ex, ey)] = biomeWater(origin.x + ex, origin.y + ey) ? 1 : 0;
					m_anyWater			   = m_anyWater || m_water[index(ex, ey)] != 0;
				}
			}
		}

		[[nodiscard]] bool anyWater() const { return m_anyWater; }
		[[nodiscard]] int32_t size() const { return m_size; }

		[[nodiscard]] bool contains(int32_t ex, int32_t ey) const { return ex >= 0 && ey >= 0 && ex < m_size && ey < m_size; }

		// Outside the extended region is land (D4).
		[[nodiscard]] bool water(int32_t ex, int32_t ey) const { return contains(ex, ey) && m_water[index(ex, ey)] != 0; }

		[[nodiscard]] const TileData& tile(int32_t ex, int32_t ey) const { return m_tiles(ex, ey); }

		// Extended tile containing a point (frame mm, fractional allowed).
		[[nodiscard]] std::pair<int32_t, int32_t> tileAt(double xMm, double yMm) const {
			const double tile = static_cast<double>(Builder::kTileMm);
			return {
				static_cast<int32_t>(std::floor((xMm - static_cast<double>(m_extMin.x)) / tile)),
				static_cast<int32_t>(std::floor((yMm - static_cast<double>(m_extMin.y)) / tile))
			};
		}

		[[nodiscard]] std::pair<double, double> tileCenterMm(int32_t ex, int32_t ey) const {
			const double half = static_cast<double>(Builder::kTileMm) / 2.0;
			return {
				static_cast<double>(m_extMin.x + static_cast<int64_t>(ex) * Builder::kTileMm) + half,
				static_cast<double>(m_extMin.y + static_cast<int64_t>(ey) * Builder::kTileMm) + half
			};
		}

	  private:
		[[nodiscard]] size_t index(int32_t ex, int32_t ey) const {
			return static_cast<size_t>(ey) * static_cast<size_t>(m_size) + static_cast<size_t>(ex);
		}

		const Builder::ExtendedTileFn& m_tiles;
		Vec2i64						   m_extMin;
		int32_t						   m_size;
		std::vector<uint8_t>		   m_water;
		bool						   m_anyWater = false;
	};

	// ============ The waterline field (D5 steps 1-3, D6 step 1) ============

	// D5 steps 1-3 at one tile: the biome water indicator `water(x, y)`, blurred and
	// guarded. The one formula for the fine lattice (over the extended grid) and for
	// point queries (over the biome water query).
	template <typename Water> float coarseWaterValue(const Water& water, int64_t x, int64_t y) {
		return guardedBlur(water, x, y, kThinFeatureFloor, kThinFeatureCeil);
	}

	struct WarpSeeds {
		uint32_t bankX;
		uint32_t bankY;
		uint32_t lowX;
		uint32_t lowY;
		NoiseFrame noise;
	};

	WarpSeeds warpSeeds(uint64_t worldSeed, const NoiseFrame& noise);

	// D6 step 1: the world-space warp offset at a point (frame mm), both
	// components clamped to kMaxWarpMm.
	geometry::WarpOffsetMm shoreWarpOffset(Vec2i64 frameMm, const WarpSeeds& seeds);

	// The coarse lattice sits on tile centers: index k at k tiles plus half a
	// tile, so index k is tile k. Chunk borders are tile lines, so it is the same
	// lattice in every chunk's frame.
	inline constexpr Vec2i64 kCoarsePhaseMm{Builder::kTileMm / 2, Builder::kTileMm / 2};

	// The waterline field at any point in the chunk's frame, from the biome water
	// query: the value the fine lattice holds there when it warps, bit for bit,
	// wherever the lattice's coarse samples are free of the extended region's edge
	// (D5, D6). A function of the place alone, so every chunk reads the same
	// ground along a river (D7 mouths).
	class WaterlineField {
	  public:
		WaterlineField(const Builder::BiomeWaterFn& biomeWater, uint64_t worldSeed, const NoiseFrame& noise)
			: m_biomeWater(biomeWater),
			  m_seeds(warpSeeds(worldSeed, noise)) {}

		[[nodiscard]] float valueAt(Vec2i64 frameMm) const;
		[[nodiscard]] bool	waterAt(Vec2i64 frameMm) const { return valueAt(frameMm) >= Builder::kWaterlineIso; }

	  private:
		const Builder::BiomeWaterFn& m_biomeWater;
		WarpSeeds					 m_seeds;
	};

	// D6 step 1 over the extended region: the warped fine lattice the waterline is
	// marched on, before its border is forced to land. Its coarse samples read
	// outside the extended grid as land (the edge effect the apron absorbs).
	geometry::ScalarField waterlineFineField(const ExtendedGrid& grid, const Region& region, uint64_t worldSeed, const NoiseFrame& noise);

	// ============ The shared tail ============

	// The shared tail of every ring (D6 steps 4-7): pin every crossing of the
	// pin lattice (kPinLatticeMm, whose lines chunk borders are, so it is the
	// same in every chunk's frame) and of the extra lines, resample between the
	// pins, then simplify, validating after the last change. `extraPinned` marks
	// vertices pinned besides the lines (fordable cut vertices). The retry ladder
	// only loosens the simplification, never the shape: a per-chunk shape change
	// would break the seam, since the neighbor would not make the same choice.
	// Returns nullopt when every rung folds.
	std::optional<Ring> pinResampleSimplifyValidate(Ring loop, std::span<const int64_t> xLines, std::span<const int64_t> yLines,
													std::span<const Vec2i64> extraPins, ChunkCoordinate coord, const char* what);

	// Loops under kMinLoopAreaMm2 are dropped (D6 step 8).
	bool areaBelowFloor(const Ring& ring);

	// D4: an edge whose endpoints both lie within one fine cell of the same side
	// of the extended rectangle is the closure the forced-land boundary makes.
	bool isSyntheticEdge(const Vec2i64& a, const Vec2i64& b, const Region& region);

	// D4 for clipped vector rings: clipRingToRect closes a ring exactly along the
	// extended rectangle, so an edge is synthetic when both ends lie on one side.
	bool isOnExtendedSide(const Vec2i64& a, const Vec2i64& b, const Region& region);

	// Which tiles count as the land side and the water side of a ring vertex.
	// Waterline rings split on the biome water indicator. Channel and pond
	// water is not biome water, and the tile raster paints it Surface::Water
	// at its true width (a sub-tile stream may cover no tile center): their
	// land side is a tile that is neither, their water side whatever tile the
	// probe falls in.
	enum class SideRule : uint8_t { BiomeWater, VectorWater };

	// D15 per-vertex profile. Every scale is a named constant on the builder.
	// Flags other than rock are the caller's (synthetic and fordable-cut edges
	// are found differently per ring kind). Slope reads world-space noise, so
	// it takes the world seed.
	std::vector<ShoreProfile> shoreProfiles(const Ring& ring, WaterKind water, const ExtendedGrid& grid, SideRule rule, uint64_t worldSeed, const NoiseFrame& noise);

	// D8: the rim of a pond, unclipped: kPondRimSpacingM arc spacing from theta
	// 0, each radius perturbed by world-space noise.
	Ring pondRim(const Builder::Pond& pond, uint64_t worldSeed, const NoiseFrame& noise);

	// D8: every gathered pond's rim, clipped to the extended region.
	void buildPonds(std::vector<TerrainRing>& rings, std::span<const Builder::Pond> ponds, const ExtendedGrid& grid,
					const Region& region, uint64_t worldSeed, const NoiseFrame& noise, ChunkCoordinate coord);

	// D7: the gathered segments as channel rings and thalwegs, flaring where a
	// centerline enters the waterline field or a pond rim.
	void buildChannels(ChunkTerrainPolygons& out, std::span<const Builder::RiverSegment> segments,
					   std::span<const Builder::Pond> ponds, const WaterlineField& waterline, const ExtendedGrid& grid,
					   const Region& region, uint64_t worldSeed, const NoiseFrame& noise, ChunkCoordinate coord);

} // namespace world::terrain_detail
