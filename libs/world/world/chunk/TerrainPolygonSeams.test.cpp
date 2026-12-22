// Border invariance for the distance-field bake (terrain-polygons-architecture.md
// D4, D7, D10, D14). The bake reads each chunk's unclipped rings and thalwegs, and
// a texel on a chunk border must come out bit-identical in both chunks. So:
//
//  - every non-synthetic ring edge with an endpoint within kSdfNearM plus one
//    0.25 m texel of a shared border is identical in both chunks, and identical to
//    a build with a much wider apron (no edge effect reaches it);
//  - every thalweg point a texel in both chunks' bake regions can read (within
//    kThalwegReachHalfWidths bankfull half-widths) is identical in both, with its
//    half-width, width ratio, and curvature, and identical to the wide build.
//
// Over a hand-built world with shores, straddling lakes and ponds, a fordable cut,
// narrow and wide rivers (hw 20-45 m), river mouths both chunks see and mouths
// only one chunk's extended region contains; then the carved-river world through
// Chunk::generate. Plus the pieces the invariant rests on: the pointwise
// waterline field is the fine lattice's own formula, and the apron covers the
// lattice cell next to the border plus the measured edge-effect depth.
//
// Then the post-processed surfaces (D11, D12, D16): a tile near a border comes
// out the same Mud, point-bar Sand, or raw surface from its own chunk and from
// the neighbor that reads it into its apron.

#include "world/chunk/ApronField.h"
#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkCoordinate.h"
#include "world/chunk/ChunkSampleResult.h"
#include "world/chunk/RiverTestWorld.h"
#include "world/chunk/SurfaceField.h"
#include "world/chunk/TerrainPolygonBuilder.h"
#include "world/chunk/TerrainPolygonBuilderDetail.h"
#include "world/chunk/TerrainPolygonQuery.h"
#include "world/chunk/TerrainPolygonTestSupport.h"
#include "world/chunk/TilePostProcessor.h"
#include "world/coordinates/WorldPointTestSupport.h"

#include <contour/ClipRing.h>
#include <core/ShiftGrid.h>
#include <math/DeterministicMath.h>
#include <random/HashNoise.h>

#include <gtest/gtest-spi.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace world;
using namespace world::terrain_test;

namespace {

	using Segment = TerrainPolygonBuilder::RiverSegment;
	using Pond	  = TerrainPolygonBuilder::Pond;
	using Builder = TerrainPolygonBuilder;

	constexpr uint64_t kWorldSeed	  = 0x5EA35EA3ULL;
	constexpr double   kTwoPi		  = 2.0 * std::numbers::pi;
	constexpr int32_t  kReferenceApron = 48;
	// The reference keeps samples out to its wider apron, so it gathers wider too.
	constexpr double kReferenceMarginM = kRiverGatherMarginM + static_cast<double>(kReferenceApron - kApronTiles);
	// A border texel reads kSdfNearM; the texel one beyond it (for bilinear) one more.
	constexpr int64_t kRingBandMm = static_cast<int64_t>(Builder::kSdfNearM * 1000.0) + 250;
	constexpr int64_t kBakeMarginMm = static_cast<int64_t>(Builder::kBakeMarginM * 1000.0);

	// ---- What the bake reads ----

	struct Box {
		Vec2i64 min;
		Vec2i64 max;

		[[nodiscard]] bool contains(const Vec2i64& p) const { return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y; }

		[[nodiscard]] int64_t outsideMm(const Vec2i64& p) const {
			return std::max({min.x - p.x, p.x - max.x, min.y - p.y, p.y - max.y, int64_t{0}});
		}
	};

	Box grown(const Box& b, int64_t mm) {
		return {{b.min.x - mm, b.min.y - mm}, {b.max.x + mm, b.max.y + mm}};
	}

	Box chunkBox(ChunkCoordinate c) {
		const Vec2i64 min{static_cast<int64_t>(c.column()) * kChunkMillimeters, static_cast<int64_t>(c.row()) * kChunkMillimeters};
		return {min, {min.x + kChunkMillimeters, min.y + kChunkMillimeters}};
	}

	Box intersect(const Box& a, const Box& b) {
		return {{std::max(a.min.x, b.min.x), std::max(a.min.y, b.min.y)}, {std::min(a.max.x, b.max.x), std::min(a.max.y, b.max.y)}};
	}

	// Where two chunks meet (a border segment or a corner point), from their squares.
	Box sharedBorder(ChunkCoordinate a, ChunkCoordinate b) {
		return intersect(chunkBox(a), chunkBox(b));
	}

	using Edge = std::pair<Vec2i64, Vec2i64>;

	// Non-synthetic ring edges with an endpoint in `band`, each with its ends
	// ordered, sorted: a multiset.
	std::vector<Edge> ringEdgesIn(const ChunkTerrainPolygons& polys, const Box& band) {
		std::vector<Edge> out;
		for (const TerrainRing& ring : polys.rings) {
			const size_t n = ring.ring.size();
			for (size_t i = 0; i < n; ++i) {
				if ((ring.profiles[i].flags & ShoreProfile::kFlagSynthetic) != 0) {
					continue;
				}
				const Vec2i64& a = ring.ring[i];
				const Vec2i64& b = ring.ring[(i + 1) % n];
				if (band.contains(a) || band.contains(b)) {
					out.emplace_back(std::min(a, b), std::max(a, b));
				}
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	struct ThalwegPoint {
		Vec2i64 p;
		float	halfWidthM = 0.0F;
		float	widthRatio = 0.0F;
		float	curvature  = 0.0F;
		double	arcLengthM = 0.0;

		bool operator<(const ThalwegPoint& o) const {
			return std::tie(p, halfWidthM, widthRatio, curvature, arcLengthM) <
				   std::tie(o.p, o.halfWidthM, o.widthRatio, o.curvature, o.arcLengthM);
		}
		bool operator==(const ThalwegPoint& o) const {
			return p == o.p && halfWidthM == o.halfWidthM && widthRatio == o.widthRatio && curvature == o.curvature &&
				   arcLengthM == o.arcLengthM;
		}
	};

	// Thalweg points a texel in `texels` can read: within kThalwegReachHalfWidths
	// of their own bankfull half-width of it.
	std::vector<ThalwegPoint> thalwegPointsReading(const ChunkTerrainPolygons& polys, const Box& texels) {
		std::vector<ThalwegPoint> out;
		for (const ThalwegPath& path : polys.thalwegs) {
			for (size_t i = 0; i < path.points.size(); ++i) {
				const double reachMm = Builder::kThalwegReachHalfWidths * static_cast<double>(path.halfWidthM[i]) * 1000.0;
				if (static_cast<double>(texels.outsideMm(path.points[i])) <= reachMm) {
					out.push_back({path.points[i], path.halfWidthM[i], path.widthRatio[i], path.curvature[i], path.arcLengthM[i]});
				}
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	// The nearest (to `from`) element of a but not b or b but not a, and the counts.
	template <typename T, typename Pos>
	std::string describeDifference(const std::vector<T>& a, const std::vector<T>& b, const Box& from, Pos position) {
		std::vector<T> onlyA;
		std::vector<T> onlyB;
		std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(onlyA));
		std::set_difference(b.begin(), b.end(), a.begin(), a.end(), std::back_inserter(onlyB));
		int64_t nearest = -1;
		Vec2i64 where{};
		for (const std::vector<T>* side : {&onlyA, &onlyB}) {
			for (const T& t : *side) {
				const Vec2i64 p = position(t);
				const int64_t d = from.outsideMm(p);
				if (nearest < 0 || d < nearest) {
					nearest = d;
					where	= p;
				}
			}
		}
		return std::to_string(onlyA.size()) + " only in the first, " + std::to_string(onlyB.size()) +
			   " only in the second, nearest " + std::to_string(nearest) + " mm out at (" + std::to_string(where.x) + ", " +
			   std::to_string(where.y) + ")";
	}

	// Two builds agree on every ring edge in `band` and every thalweg point that
	// can reach `texels`. Returns the number of edges and points compared.
	std::pair<size_t, size_t> expectSameForBake(
		const ChunkTerrainPolygons& a, const ChunkTerrainPolygons& b, const Box& band, const Box& texels, const std::string& label
	) {
		const std::vector<Edge> edgesA = ringEdgesIn(a, band);
		const std::vector<Edge> edgesB = ringEdgesIn(b, band);
		EXPECT_TRUE(edgesA == edgesB) << label << " ring edges: "
									  << describeDifference(edgesA, edgesB, band, [](const Edge& e) { return e.first; });
		const std::vector<ThalwegPoint> pointsA = thalwegPointsReading(a, texels);
		const std::vector<ThalwegPoint> pointsB = thalwegPointsReading(b, texels);
		EXPECT_TRUE(pointsA == pointsB) << label << " thalweg points: "
										<< describeDifference(pointsA, pointsB, texels, [](const ThalwegPoint& t) { return t.p; });
		return {edgesA.size(), pointsA.size()};
	}

	// Two adjacent chunks (sharing a border segment or only a corner): everything
	// a texel on the shared border, or in both bake regions, reads.
	std::pair<size_t, size_t> expectPairSeamless(
		ChunkCoordinate ca, const ChunkTerrainPolygons& a, ChunkCoordinate cb, const ChunkTerrainPolygons& b, const std::string& label
	) {
		const Box border = sharedBorder(ca, cb);
		const Box texels = intersect(grown(chunkBox(ca), kBakeMarginMm), grown(chunkBox(cb), kBakeMarginMm));
		return expectSameForBake(a, b, grown(border, kRingBandMm), texels, label);
	}

	// A chunk against its wide-apron reference: everything its bake reads.
	std::pair<size_t, size_t> expectMatchesReference(
		ChunkCoordinate c, const ChunkTerrainPolygons& built, const ChunkTerrainPolygons& reference, const std::string& label
	) {
		return expectSameForBake(built, reference, grown(chunkBox(c), kRingBandMm), grown(chunkBox(c), kBakeMarginMm), label);
	}

	// ---- The hand-built world ----

	struct RiverPoint {
		double x;
		double y;
		float  hw;
	};

	// Consecutive points cut into segments, the arc coordinate the chord length
	// summed from the first point.
	std::vector<Segment> segmentsOf(const std::vector<RiverPoint>& pts) {
		std::vector<Segment> out;
		double				 s = 0.0;
		for (size_t i = 0; i + 1 < pts.size(); ++i) {
			const double next = s + std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y);
			out.push_back({pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y, pts[i].hw, pts[i + 1].hw, s, next});
			s = next;
		}
		return out;
	}

	// A river through `count + 1` points p(t), t from 0 to 1, half-width hw(t).
	std::vector<Segment> riverThrough(
		int count, const std::function<std::pair<double, double>(double)>& p, const std::function<double(double)>& hw
	) {
		std::vector<RiverPoint> pts;
		for (int i = 0; i <= count; ++i) {
			const double t		= static_cast<double>(i) / static_cast<double>(count);
			const auto [x, y] = p(t);
			pts.push_back({x, y, static_cast<float>(hw(t))});
		}
		return segmentsOf(pts);
	}

	void append(std::vector<Segment>& to, const std::vector<Segment>& from) {
		to.insert(to.end(), from.begin(), from.end());
	}

	// The west edge of the lake that only chunk (1, 0)'s extended region reaches:
	// one tile past chunk (0, 0)'s extended region.
	constexpr int64_t kOneSidedLakeX = kChunkSize + kApronTiles + 1;

	// Four chunks (0,0), (1,0), (0,1), (1,1), borders x = 512 m and y = 512 m.
	Biome seamWorldBiome(int64_t tx, int64_t ty) {
		const auto inRect = [tx, ty](int64_t x0, int64_t x1, int64_t y0, int64_t y1) { return tx >= x0 && tx < x1 && ty >= y0 && ty < y1; };
		// A lake straddling x = 512, fed by a river from the west.
		if (inRect(495, 531, 110, 170)) {
			return Biome::Lake;
		}
		// The receiving lakes of two mouths only chunk (1, 0) contains.
		if (inRect(kOneSidedLakeX, 640, 272, 310) || inRect(560, 700, 340, 470)) {
			return Biome::Lake;
		}
		// A lake on the four-chunk corner.
		const double cx = static_cast<double>(tx) + 0.5 - 515.0;
		const double cy = static_cast<double>(ty) + 0.5 - 508.0;
		if (cx * cx + cy * cy < 22.0 * 22.0) {
			return Biome::Lake;
		}
		// An ocean inlet across y = 512 with a ragged edge.
		if (tx >= 200 && tx < 300 && ty >= 500 + static_cast<int64_t>(foundation::hash3(static_cast<int32_t>(tx / 4), 0, 0, 9U) % 9U)) {
			return ty < 560 ? Biome::Ocean : Biome::TemperateGrassland;
		}
		// Small lakes and islets along both borders, away from the rivers.
		const bool nearBorder = (tx >= 460 && tx < 570 && ty >= 180 && ty < 230) || (ty >= 470 && ty < 560 && tx >= 340 && tx < 460);
		if (nearBorder && foundation::valueNoise3(static_cast<float>(tx) / 13.0F, static_cast<float>(ty) / 13.0F, 0.0F, 5U) > 0.6F) {
			return Biome::TemperateWetland;
		}
		return Biome::TemperateGrassland;
	}

	std::vector<Segment> seamWorldRivers() {
		std::vector<Segment> all;
		// Narrow, meandering east across x = 512.
		append(all, riverThrough(60, [](double t) { return std::pair{250.0 + 600.0 * t, 60.0 + 12.0 * std::sin(kTwoPi * 3.0 * t)}; },
								 [](double t) { return 2.5 + 0.5 * std::sin(kTwoPi * 2.0 * t); }));
		// Into the straddling lake from the west: a mouth both chunks see.
		append(all, riverThrough(12, [](double t) { return std::pair{380.0 + 130.0 * t, 140.0 + 4.0 * std::sin(kTwoPi * t)}; },
								 [](double) { return 2.0; }));
		// Tapering through the fordable width a few meters west of x = 512.
		append(all, riverThrough(40, [](double t) { return std::pair{300.0 + 400.0 * t, 205.0 + 5.0 * std::sin(kTwoPi * 2.0 * t)}; },
								 [](double t) { return std::clamp(1.1 - 0.9 * (300.0 + 400.0 * t - 480.0) / 60.0, 0.35, 1.1); }));
		// Narrow, into a lake only chunk (1, 0)'s extended region contains.
		append(all, riverThrough(20, [](double t) { return std::pair{360.0 + 240.0 * t, 290.0 + 3.0 * std::sin(kTwoPi * 2.0 * t)}; },
								 [](double) { return 1.3; }));
		// Wide (hw 25 m), into the other one-sided lake: its capped flare reaches back
		// across x = 512.
		append(all, riverThrough(30, [](double t) { return std::pair{250.0 + 400.0 * t, 405.0 + 10.0 * std::sin(kTwoPi * t)}; },
								 [](double) { return 25.0; }));
		// Wide (hw 40 m) south across y = 512, width varying like a riffle.
		append(all, riverThrough(40, [](double t) { return std::pair{150.0 + 25.0 * std::sin(kTwoPi * 1.5 * t), -150.0 + 900.0 * t}; },
								 [](double t) { return 40.0 + 6.0 * std::sin(kTwoPi * 4.0 * t); }));
		// Narrow south across y = 512.
		append(all, riverThrough(30, [](double t) { return std::pair{305.0 + 8.0 * std::sin(kTwoPi * 2.0 * t), 430.0 + 300.0 * t}; },
								 [](double) { return 1.8; }));
		// Diagonally through the corner lake: in and out right at the corner.
		append(all, riverThrough(24, [](double t) { return std::pair{430.0 + 180.0 * t, 450.0 + 150.0 * t}; }, [](double) { return 2.2; }));
		return all;
	}

	std::vector<Pond> seamWorldPonds() {
		return {{514.0, 245.0, 9.0F, 0.9F, 2.3F, 120}, {760.0, 700.0, 8.0F, 1.1F, 0.2F, 90}};
	}

	struct Gathered {
		std::vector<Segment> segments;
		std::vector<Pond>	 ponds;
	};

	// The gather GeneratedWorldSampler does (RiverNetwork2D and PondNetwork2D
	// footprint culls), with a margin.
	Gathered gatherFor(ChunkCoordinate coord, const std::vector<Segment>& segments, const std::vector<Pond>& ponds, double marginM) {
		const double minX = static_cast<double>(coord.column()) * static_cast<double>(kChunkSize) - marginM;
		const double minY = static_cast<double>(coord.row()) * static_cast<double>(kChunkSize) - marginM;
		const double maxX = minX + static_cast<double>(kChunkSize) + 2.0 * marginM;
		const double maxY = minY + static_cast<double>(kChunkSize) + 2.0 * marginM;
		Gathered	 out;
		for (const Segment& s : segments) {
			const double pad = static_cast<double>(std::max(s.halfWidth0, s.halfWidth1));
			if (std::max(s.x0, s.x1) + pad >= minX && std::min(s.x0, s.x1) - pad <= maxX && std::max(s.y0, s.y1) + pad >= minY &&
				std::min(s.y0, s.y1) - pad <= maxY) {
				out.segments.push_back(s);
			}
		}
		for (const Pond& p : ponds) {
			const double r = static_cast<double>(p.radius) * 1.5;
			if (p.cx + r >= minX && p.cx - r <= maxX && p.cy + r >= minY && p.cy - r <= maxY) {
				out.ponds.push_back(p);
			}
		}
		return out;
	}

	ChunkTerrainPolygons buildSeamWorld(ChunkCoordinate coord, int32_t apronTiles, double marginM) {
		const HandTiles tiles(coord, seamWorldBiome, apronTiles);
		const Gathered	g = gatherFor(coord, seamWorldRivers(), seamWorldPonds(), marginM);
		return buildHand(tiles, kWorldSeed, g.segments, g.ponds);
	}

	// The four chunks at the game's apron, built once for the three tests that read them.
	const ChunkTerrainPolygons& seamWorldChunk(ChunkCoordinate coord) {
		static const std::map<std::pair<int32_t, int32_t>, ChunkTerrainPolygons> built = [] {
			std::map<std::pair<int32_t, int32_t>, ChunkTerrainPolygons> out;
			for (const ChunkCoordinate c : {ChunkCoordinate{Sheet::Main, 0, 0}, ChunkCoordinate{Sheet::Main, 1, 0}, ChunkCoordinate{Sheet::Main, 0, 1}, ChunkCoordinate{Sheet::Main, 1, 1}}) {
				out.emplace(std::pair{c.column(), c.row()}, buildSeamWorld(c, kApronTiles, kRiverGatherMarginM));
			}
			return out;
		}();
		return built.at({coord.column(), coord.row()});
	}

	std::string name(ChunkCoordinate c) {
		return "(" + std::to_string(c.column()) + ", " + std::to_string(c.row()) + ")";
	}

	// Every pair among the four chunks meeting at the corner (1, 1) in chunk units.
	const std::vector<std::pair<ChunkCoordinate, ChunkCoordinate>> kCornerPairs = {
		{{Sheet::Main, 0, 0}, {Sheet::Main, 1, 0}}, {{Sheet::Main, 0, 1}, {Sheet::Main, 1, 1}}, {{Sheet::Main, 0, 0}, {Sheet::Main, 0, 1}}, {{Sheet::Main, 1, 0}, {Sheet::Main, 1, 1}}, {{Sheet::Main, 0, 0}, {Sheet::Main, 1, 1}}, {{Sheet::Main, 1, 0}, {Sheet::Main, 0, 1}}
	};

} // namespace

// ============================================================================
// What the invariant rests on
// ============================================================================

namespace {

	// Lakes and islets of every size everywhere, so shores run through every
	// part of the extended region.
	Biome archipelagoBiome(int64_t tx, int64_t ty) {
		return foundation::valueNoise3(static_cast<float>(tx) / 17.0F, static_cast<float>(ty) / 17.0F, 0.0F, 3U) > 0.55F
				   ? Biome::Lake
				   : Biome::TemperateGrassland;
	}

	struct FieldBuild {
		HandTiles			  tiles;
		terrain_detail::Region region;
		geometry::ScalarField fine;
	};

	FieldBuild fineFieldOf(ChunkCoordinate coord, int32_t apronTiles) {
		HandTiles							 tiles(coord, archipelagoBiome, apronTiles);
		const terrain_detail::Region		 region = terrain_detail::regionOf(apronTiles);
		const Builder::ExtendedTileFn		 fn		= tiles.fn();
		const Builder::BiomeWaterFn			 water	= tiles.waterFn();
		const terrain_detail::ExtendedGrid	 grid(fn, water, region);
		geometry::ScalarField				 fine = terrain_detail::waterlineFineField(grid, region, kWorldSeed, {test::earthSheet(), coord});
		return {std::move(tiles), region, std::move(fine)};
	}

} // namespace

// The pointwise field the mouth test reads is the fine lattice's own formula:
// every lattice sample is exactly the warped point value or, where warpField
// skipped the warp (its whole neighborhood on one side of the isoline), exactly
// the unwarped read, and on the same side either way.
TEST(TerrainPolygonSeamsTest, PointFieldIsTheLatticeFormulaBitForBit) {
	const ChunkCoordinate		coord{Sheet::Main, 2, -1};
	const FieldBuild			build = fineFieldOf(coord, kApronTiles);
	const Builder::BiomeWaterFn water = build.tiles.waterFn();
	const terrain_detail::WaterlineField field(water, kWorldSeed, {test::earthSheet(), coord});
	auto unwarped = [&water](Vec2i64 p) {
		auto coarse = [&water](int64_t gx, int64_t gy) { return terrain_detail::coarseWaterValue(water, gx, gy); };
		return geometry::warpedBilinear(coarse, terrain_detail::kCoarsePhaseMm, Builder::kTileMm, p, {});
	};

	// Samples far enough inside that the lattice's coarse samples are all real.
	constexpr int kInset = 5 * static_cast<int>(Builder::kTileMm / Builder::kFineCellMm);
	int			  warped = 0;
	int			  checked = 0;
	for (int j = kInset; j < build.fine.height - kInset; j += 3) {
		for (int i = kInset; i < build.fine.width - kInset; i += 3) {
			const Vec2i64 p		= build.fine.samplePositionMm(i, j);
			const float	  value = build.fine.at(i, j);
			const float	  point = field.valueAt(p);
			ASSERT_EQ(value >= Builder::kWaterlineIso, point >= Builder::kWaterlineIso) << p.x << ", " << p.y;
			if (value == point) {
				warped += value != unwarped(p) ? 1 : 0;
			} else {
				ASSERT_EQ(value, unwarped(p)) << p.x << ", " << p.y;
			}
			++checked;
		}
	}
	EXPECT_GT(checked, 400000);
	EXPECT_GT(warped, 20000);
}

// How deep the extended region's edge reaches into the waterline field: fine
// samples that differ from a wide-apron build of the same world, measured in from
// the extended boundary. A ring vertex moves with the samples of its marching
// cell and Chaikin reads one more vertex along, so ring geometry is exact from
// half a meter further in. Every run a border texel reads lies in the lattice
// cell next to the border, so the apron must hold that cell, this depth, and a
// safety tile (D4).
TEST(TerrainPolygonSeamsTest, ApronHoldsTheBorderLatticeCellPlusTheEdgeEffect) {
	const ChunkCoordinate coord{Sheet::Main, 0, 0};
	const FieldBuild	  game		= fineFieldOf(coord, kApronTiles);
	const FieldBuild	  reference = fineFieldOf(coord, kReferenceApron);
	const Box			  extended{game.region.extMin, game.region.extMax};

	int64_t depthMm = 0;
	for (int j = 0; j < game.fine.height; ++j) {
		for (int i = 0; i < game.fine.width; ++i) {
			const Vec2i64 p	 = game.fine.samplePositionMm(i, j);
			const int	  ri = static_cast<int>((p.x - reference.fine.originMm.x) / Builder::kFineCellMm);
			const int	  rj = static_cast<int>((p.y - reference.fine.originMm.y) / Builder::kFineCellMm);
			if (game.fine.at(i, j) != reference.fine.at(ri, rj)) {
				const int64_t inward = std::min({p.x - extended.min.x, extended.max.x - p.x, p.y - extended.min.y, extended.max.y - p.y});
				depthMm				 = std::max(depthMm, inward);
			}
		}
	}
	constexpr int64_t kRingSlackMm = 2 * Builder::kFineCellMm;
	std::cout << "[ edge effect ] fine samples differ up to " << depthMm << " mm in from the extended boundary; apron "
			  << kApronTiles << " tiles\n";
	EXPECT_GT(depthMm, 0);
	EXPECT_LE(Builder::kPinLatticeMm + depthMm + kRingSlackMm + Builder::kTileMm, static_cast<int64_t>(kApronTiles) * Builder::kTileMm);
}

// ============================================================================
// The invariant (D4, D10): hand-built world
// ============================================================================

TEST(TerrainPolygonSeamsTest, BorderTexelsReadTheSameGeometryFromEitherChunk) {
	for (const ChunkCoordinate c : {ChunkCoordinate{Sheet::Main, 0, 0}, ChunkCoordinate{Sheet::Main, 1, 0}, ChunkCoordinate{Sheet::Main, 0, 1}, ChunkCoordinate{Sheet::Main, 1, 1}}) {
		expectAllSimple(seamWorldChunk(c), "seam world " + name(c));
	}

	size_t edges  = 0;
	size_t points = 0;
	for (const auto& [ca, cb] : kCornerPairs) {
		const auto [e, p] = expectPairSeamless(ca, seamWorldChunk(ca), cb, seamWorldChunk(cb), name(ca) + " / " + name(cb));
		edges += e;
		points += p;
	}
	std::cout << "[ seam world ] compared " << edges << " ring edges and " << points << " thalweg points across six borders\n";
	// Worth something only if every border carries plenty of both.
	EXPECT_GT(edges, 300U);
	EXPECT_GT(points, 1000U);
}

TEST(TerrainPolygonSeamsTest, BorderGeometryMatchesAWideApronBuild) {
	for (const ChunkCoordinate c : {ChunkCoordinate{Sheet::Main, 0, 0}, ChunkCoordinate{Sheet::Main, 1, 0}, ChunkCoordinate{Sheet::Main, 0, 1}, ChunkCoordinate{Sheet::Main, 1, 1}}) {
		const ChunkTerrainPolygons reference = buildSeamWorld(c, kReferenceApron, kReferenceMarginM);
		const auto [edges, points]			 = expectMatchesReference(c, seamWorldChunk(c), reference, "reference " + name(c));
		EXPECT_GT(edges, 100U);
		EXPECT_GT(points, 200U);
	}
}

// The mouths only one chunk's extended region contains: chunk (0, 0) flares both
// rivers exactly as chunk (1, 0) does, because both read the ground along the
// centerline from the world, not from their rings.
TEST(TerrainPolygonSeamsTest, AMouthPastTheApronFlaresTheSameInBothChunks) {
	const ChunkTerrainPolygons& west = seamWorldChunk({Sheet::Main, 0, 0});
	const ChunkTerrainPolygons& east = seamWorldChunk({Sheet::Main, 1, 0});
	// Chunk (0, 0) has neither receiving lake among its rings.
	for (const TerrainRing& ring : west.rings) {
		if (ring.kind == TerrainRingKind::Waterline) {
			for (const Vec2i64& v : ring.ring) {
				EXPECT_LT(v.x, kOneSidedLakeX * 1000 - 1000) << "chunk (0, 0) sees a one-sided lake";
			}
		}
	}
	// Both flare: the thalweg half-width rises toward each mouth where (0, 0)'s thalweg points reach.
	auto flaredNear = [](const ChunkTerrainPolygons& polys, double yM, double hwM) {
		int flared = 0;
		for (const ThalwegPath& path : polys.thalwegs) {
			for (size_t i = 0; i < path.points.size(); ++i) {
				const Vec2i64& p = path.points[i];
				if (std::abs(static_cast<double>(p.y) / 1000.0 - yM) < 20.0 && p.x > 500000 && p.x < 533000 &&
					path.halfWidthM[i] > static_cast<float>(hwM * 1.05)) {
					++flared;
				}
			}
		}
		return flared;
	};
	EXPECT_GT(flaredNear(west, 290.0, 1.3), 0);
	EXPECT_GT(flaredNear(west, 405.0, 25.0), 0);
	EXPECT_EQ(flaredNear(west, 290.0, 1.3), flaredNear(east, 290.0, 1.3));
	EXPECT_EQ(flaredNear(west, 405.0, 25.0), flaredNear(east, 405.0, 25.0));
}

// ============================================================================
// The invariant: real river geometry through Chunk::generate
// ============================================================================

namespace {

	// The chunk's extended tiles at any apron, computed the way ApronField does
	// (each tile from its owning neighbor's corners, hydrology from this chunk's
	// sample), so a reference build sees what a wider apron would.
	HandTiles realTiles(const Chunk& chunk, int32_t apronTiles, uint64_t worldSeed) {
		const ChunkCoordinate					 coord		  = chunk.coordinate();
		const ChunkSampleResult&				 sample		  = chunk.biomeData();
		const std::shared_ptr<ChunkNeighborhood> neighborhood = std::make_shared<ChunkNeighborhood>(coord, sample, worldSeed, WorldGrid::active());
		HandTiles tiles(coord, [neighborhood](int64_t tx, int64_t ty) { return neighborhood->tileBiomeAt(tx, ty).primary; }, apronTiles);
		for (int32_t ey = 0; ey < tiles.size; ++ey) {
			for (int32_t ex = 0; ex < tiles.size; ++ex) {
				const int64_t lx = tiles.originX() + ex - static_cast<int64_t>(coord.column()) * kChunkSize;
				const int64_t ly = tiles.originY() + ey - static_cast<int64_t>(coord.row()) * kChunkSize;
				const int32_t dx = lx < 0 ? -1 : (lx >= kChunkSize ? 1 : 0);
				const int32_t dy = ly < 0 ? -1 : (ly >= kChunkSize ? 1 : 0);
				const auto	  nx = static_cast<uint16_t>(lx - dx * kChunkSize);
				const auto	  ny = static_cast<uint16_t>(ly - dy * kChunkSize);
				tiles.at(ex, ey) = Chunk::computeTileFrom({
					.coord			 = neighborhood->neighbor(dx, dy),
					.localX			 = nx,
					.localY			 = ny,
					.biome			 = neighborhood->biomes(dx, dy).at(nx, ny),
					.patchNoise		 = &neighborhood->patchNoise(dx, dy),
					.elevationMeters = neighborhood->tileElevation(dx, dy, nx, ny),
					.hydrology		 = &sample,
					.grid			 = &WorldGrid::active(),
					.worldSeed		 = worldSeed,
				});
			}
		}
		return tiles;
	}

	using river_test::RealRiverWorld;
	using river_test::realRiverWorld;

} // namespace

TEST(TerrainPolygonSeamsTest, RealRiverBordersReadTheSameGeometry) {
	const RealRiverWorld& real	 = realRiverWorld();
	const auto&			  chunks = real.chunks;
	size_t				  edges	 = 0;
	size_t points = 0;
	for (const auto& [key, chunk] : chunks) {
		for (const auto& [dx, dy] : {std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}, std::pair{-1, 1}}) {
			const auto next = chunks.find({key.first + dx, key.second + dy});
			if (next == chunks.end()) {
				continue;
			}
			const auto [e, p] = expectPairSeamless(chunk->coordinate(), landingPolygons(*chunk), next->second->coordinate(),
												   landingPolygons(*next->second), "real " + name(chunk->coordinate()) + " / " +
																						name(next->second->coordinate()));
			edges += e;
			points += p;
		}
	}
	std::cout << "[ real river seams ] compared " << edges << " ring edges and " << points << " thalweg points\n";
	EXPECT_GT(edges, 300U);
	EXPECT_GT(points, 300U);

	// The source and trunk chunks against wide-apron references built from the
	// same sample data. The helper rebuilds the game's own apron first, which
	// must reproduce Chunk::generate exactly.
	for (const auto& key : {std::pair{0, 0}, std::pair{0, -1}}) {
		const Chunk&			 chunk	= *chunks.at(key);
		const ChunkSampleResult& sample = chunk.biomeData();
		// The sample's segments and ponds moved into the chunk's own frame, as Chunk::generate gives them to the builder.
		const auto fromSample = [&](const HandTiles& tiles) {
			const WorldGrid& grid = WorldGrid::active();
			return inLandingFrame(
				TerrainPolygonBuilder::build(
					tiles.coord, real.worldSeed, tiles.fn(), tiles.waterFn(), sample.riverSegmentsIn(grid, tiles.coord),
					sample.pondBlobsIn(grid, tiles.coord), grid, tiles.apronTiles
				),
				tiles.coord
			);
		};
		const ChunkTerrainPolygons same = fromSample(realTiles(chunk, kApronTiles, real.worldSeed));
		const ChunkTerrainPolygons stored = landingPolygons(chunk);
		EXPECT_TRUE(sameRings(same.rings, stored.rings)) << name(chunk.coordinate());
		EXPECT_TRUE(sameThalwegs(same.thalwegs, stored.thalwegs)) << name(chunk.coordinate());
		const ChunkTerrainPolygons reference = fromSample(realTiles(chunk, kReferenceApron, real.worldSeed));
		const auto [e, p] =
			expectMatchesReference(chunk.coordinate(), stored, reference, "real reference " + name(chunk.coordinate()));
		EXPECT_GT(e, 100U);
		EXPECT_GT(p, 100U);
	}
}

namespace {

	// The carved-river world with its river carved east across the seam meridian: from the tile at `sourcePlace`,
	// west of longitude 0, 40 degrees east. `row` is the row the trunk's chord between the two tiles
	// either side of the meridian crosses it in.
	struct SeamRiverWorld {
		std::shared_ptr<worldgen::GeneratedWorld> world;
		int32_t									  row = 0;
	};

	SeamRiverWorld seamRiverWorld(worldgen::LatLon sourcePlace) {
		SeamRiverWorld out;
		out.world = river_test::makeSemiDesertWorld();
		const worldgen::SphereGrid&	  sphere = *out.world->grid;
		const worldgen::SheetMapping mapping = WorldGrid::active().sheetMapping(out.world->derived.planetRadiusMeters);
		const double				  width = mapping.widthMeters();
		const worldgen::TileId		  source = sphere.fromLatLon(sourcePlace.latDeg, sourcePlace.lonDeg);
		sphere.latLonOf(source, sourcePlace.latDeg, sourcePlace.lonDeg);
		river_test::carveRiver(*out.world, source, sphere.fromLatLon(sourcePlace.latDeg, sourcePlace.lonDeg + 40.0));

		// Down the carved chain to the two tiles either side of the meridian.
		worldgen::TileId upstream = source;
		for (int guard = 0; guard < 100; ++guard) {
			std::array<worldgen::TileId, 6> neighbors{};
			sphere.neighbors(upstream, neighbors);
			const worldgen::TileId downstream = neighbors[out.world->data.downhill[upstream]];
			worldgen::LatLon	   west;
			worldgen::LatLon	   east;
			sphere.latLonOf(upstream, west.latDeg, west.lonDeg);
			sphere.latLonOf(downstream, east.latDeg, east.lonDeg);
			if (west.lonDeg < 0.0 && east.lonDeg >= 0.0) {
				const worldgen::WorldPos2d from = mapping.toSheet(west);
				const worldgen::WorldPos2d to = mapping.toSheet(east);
				const double			   toSeam = width - from.x;
				const double			   y = from.y + (to.y - from.y) * toSeam / (toSeam + to.x);
				out.row = static_cast<int32_t>(std::floor(y / static_cast<double>(kChunkSize)));
				return out;
			}
			upstream = downstream;
		}
		ADD_FAILURE() << "the carved river never crossed the seam meridian";
		return out;
	}

	// The river from GeneratedWorldSampler, carved across the seam meridian, reads as a river does across any border: the
	// chunks west of the seam (the last column) and east of it (column 0) build the same ring edges and thalweg points
	// near their shared border, and the same nav water, with no gap or sliver along it. Each chunk gathers the river in its
	// own frame; column 0's polygons are read a period east, beside the last column's, as a reader across the seam lifts
	// them. RealRiverBordersReadTheSameGeometry is the same river world away from the seam. Returns the length of the
	// longest blocking shore edge that runs down the seam itself, in millimetres.
	int64_t expectSeamRiverReadsTheSame(worldgen::LatLon sourcePlace) {
		const SeamRiverWorld		river = seamRiverWorld(sourcePlace);
		const WorldGrid&			grid = WorldGrid::active();
		const int32_t				last = grid.columnsAround() - 1;
		const GeneratedWorldSampler sampler(river.world, grid);
		const auto					generated = [&](ChunkCoordinate coord) {
			auto chunk = std::make_unique<Chunk>(coord, sampler.sampleChunk(coord), sampler.getWorldSeed(), grid);
			chunk->generate();
			return chunk;
		};

		size_t edges = 0;
		size_t points = 0;
		size_t crossings = 0;
		int64_t alongSeamMm = 0;
		std::map<int32_t, std::pair<SeamSide, SeamSide>> sides;
		for (int32_t row = river.row - 1; row <= river.row + 1; ++row) {
			const ChunkCoordinate west{Sheet::Main, last, row};
			const ChunkCoordinate east{Sheet::Main, 0, row};
			const ChunkCoordinate eastLifted{Sheet::Main, last + 1, row};
			const auto			  westChunk = generated(west);
			const auto			  eastChunk = generated(east);
			EXPECT_FALSE(westChunk->biomeData().riverSegments.empty()) << "row " << row << ": the last column gathered no river";
			EXPECT_FALSE(eastChunk->biomeData().riverSegments.empty()) << "row " << row << ": column 0 gathered no river";
			const ChunkTerrainPolygons westPolygons = landingPolygons(*westChunk);
			const ChunkTerrainPolygons eastPolygons = inLandingFrame(eastChunk->terrainPolygons(), eastLifted);
			const auto [e, p] = expectPairSeamless(west, westPolygons, eastLifted, eastPolygons, "seam row " + std::to_string(row));
			edges += e;
			points += p;
			sides.emplace(row, std::pair{seamSide(west, westPolygons), seamSide(eastLifted, eastPolygons)});
		}
		for (int32_t row = river.row - 1; row <= river.row; ++row) {
			const ChunkCoordinate west{Sheet::Main, last, row};
			const ChunkCoordinate eastLifted{Sheet::Main, last + 1, row};
			const ChunkCoordinate westAbove{Sheet::Main, last, row + 1};
			const ChunkCoordinate eastAboveLifted{Sheet::Main, last + 1, row + 1};
			const auto [e, p] = expectPairSeamless(
				west, *sides.at(row).first.polys, eastAboveLifted, *sides.at(row + 1).second.polys, "seam diagonal row " + std::to_string(row)
			);
			const auto [f, q] = expectPairSeamless(
				eastLifted, *sides.at(row).second.polys, westAbove, *sides.at(row + 1).first.polys, "seam antidiagonal row " + std::to_string(row)
			);
			edges += e + f;
			points += p + q;
		}
		std::cout << "[ river across the seam ] compared " << edges << " ring edges and " << points << " thalweg points\n";
		EXPECT_GT(edges, 100U);
		EXPECT_GT(points, 100U);

		std::vector<SeamSide> all;
		for (const auto& [row, pair] : sides) {
			all.push_back(pair.first);
			all.push_back(pair.second);
		}
		const geometry::nav::NavMesh mesh = buildSeamMesh(all);
		for (const auto& [row, pair] : sides) {
			SCOPED_TRACE("nav water, seam row " + std::to_string(row));
			expectSeamClassificationAgrees(mesh, pair.first, pair.second, true);
			const int64_t seam = pair.second.min.x;
			const auto meetsSeam = [seam](const SeamSide& side) {
				return !edgesAtBorder(side, true, seam).empty() || !navVerticesOnLine(*side.polys, true, seam).empty();
			};
			if (meetsSeam(pair.first) || meetsSeam(pair.second)) {
				expectBorderVerticesMatch(pair.first, pair.second, true);
			}
			for (const TerrainRing& ring : pair.first.polys->rings) {
				const size_t n = ring.ring.size();
				for (size_t i = 0; ring.blocksMovement && i < n; ++i) {
					const Vec2i64& before = ring.ring[(i + n - 1) % n];
					const Vec2i64& at = ring.ring[i];
					const Vec2i64& after = ring.ring[(i + 1) % n];
					if (at.x != seam || at.y < pair.first.min.y || at.y > pair.first.max.y) {
						continue;
					}
					crossings += (before.x < seam && after.x > seam) || (before.x > seam && after.x < seam) ? 1 : 0;
					alongSeamMm = std::max(alongSeamMm, after.x == seam ? std::abs(after.y - at.y) : 0);
				}
			}
		}
		EXPECT_GE(crossings, 2U) << "blocking shores cross the seam fewer than twice";
		return alongSeamMm;
	}

} // namespace

TEST(TerrainPolygonSeamsTest, ARiverAcrossTheSeamMeridianReadsTheSameFromEitherSide) {
	EXPECT_EQ(expectSeamRiverReadsTheSame({33.51, -23.53}), 0) << "a shore runs down the seam";
}

// A bank that grazes the seam can lie on it for a stretch, a shore the clip gives to one chunk only: the one with the
// water, or for an island's bank the one with the land.
TEST(TerrainPolygonSeamsTest, AShoreDownTheSeamMeridianReadsTheSameFromEitherSide) {
	EXPECT_GT(expectSeamRiverReadsTheSame({53.88, -17.27}), kSeamStepMm) << "no shore runs down the seam past a sample";
}

// expectBorderVerticesMatch on shores that run along the border: a river bank that runs down it, bulges east, and runs
// down it again, and an island whose east bank is on it. A piece missing from either chunk fails.
TEST(TerrainPolygonSeamsTest, AShoreAlongTheBorderIsCheckedInBothChunks) {
	const int64_t line = kChunkMillimeters;
	const auto side = [](ChunkCoordinate coord, const std::vector<Ring>& rings) {
		ChunkTerrainPolygons polys;
		const Vec2i64 min{static_cast<int64_t>(coord.column()) * kChunkMillimeters, 0};
		for (const Ring& ring : rings) {
			polys.rings.push_back({.ring = ring, .blocksMovement = false});
			for (const Ring& piece : geometry::clipRingToRect(ring, {min, {min.x + kChunkMillimeters, kChunkMillimeters}})) {
				polys.navRings.push_back({.ring = piece, .blocksMovement = false});
			}
		}
		return seamSide(coord, polys);
	};
	const std::vector<Ring> bank{{{line - 2000, 1000}, {line, 1000}, {line, 3000}, {line + 500, 4000}, {line, 5000}, {line, 7000}, {line - 2000, 7000}}};
	const std::vector<Ring> island{
		{{line - 9000, 1000}, {line, 1000}, {line + 9000, 1000}, {line + 9000, 9000}, {line, 9000}, {line - 9000, 9000}},
		{{line - 2000, 3000}, {line - 2000, 6000}, {line, 6000}, {line, 3000}},
	};
	for (const std::vector<Ring>& rings : {bank, island}) {
		const SeamSide west = side({Sheet::Main, 0, 0}, rings);
		const SeamSide east = side({Sheet::Main, 1, 0}, rings);
		expectBorderVerticesMatch(west, east, true);
		for (const SeamSide* whole : {&west, &east}) {
			auto dropped = std::make_shared<ChunkTerrainPolygons>(*whole->polys);
			dropped->navRings.pop_back();
			const SeamSide broken{dropped, whole->min, whole->max};
			EXPECT_NONFATAL_FAILURE(expectBorderVerticesMatch(whole == &west ? broken : west, whole == &east ? broken : east, true), "side's clip");
		}
	}
}

// ============================================================================
// Post-processed surfaces across a border (D11, D12, D14, D16)
// ============================================================================
//
// A tile within kRenderSurfaceReachTiles of a border is one the neighbor's render
// tiles are built from (D16), which must be the tile's real post-processed
// surface. So its final surface has to come out the same from its own chunk and
// from the neighbor that reads it from its apron, each answering from its own
// rings: the same point bars, the same distance to water, the same mud roll.

namespace {

	// Chunks (0,0), (1,0), (0,1), (1,1), borders x = 512 m and y = 512 m: a lake
	// straddling each border and wetland pools along both for mud; for point bars,
	// rivers meandering tightly (bends of radius ~12 m, half-width 2.5 m) across
	// x = 512, across y = 512, and along y = 512 through the corner, a bend apex
	// on each border.
	Biome surfaceWorldBiome(int64_t tx, int64_t ty) {
		const auto inRect = [tx, ty](int64_t x0, int64_t x1, int64_t y0, int64_t y1) { return tx >= x0 && tx < x1 && ty >= y0 && ty < y1; };
		if (inRect(500, 525, 150, 190) || inRect(300, 340, 498, 530)) {
			return Biome::Lake;
		}
		const bool nearBorder = inRect(470, 560, 220, 280) || inRect(180, 280, 480, 545);
		if (nearBorder && foundation::valueNoise3(static_cast<float>(tx) / 13.0F, static_cast<float>(ty) / 13.0F, 0.0F, 5U) > 0.6F) {
			return Biome::TemperateWetland;
		}
		return Biome::TemperateGrassland;
	}

	std::vector<Segment> surfaceWorldRivers() {
		auto meander = [](double along) {
			static constexpr double kAmplitudeM	 = 7.6;
			static constexpr double kWavelengthM = 60.0;
			return kAmplitudeM * std::cos(kTwoPi * (along - 512.0) / kWavelengthM);
		};
		auto				 halfWidth = [](double) { return 2.5; };
		std::vector<Segment> all;
		append(all, riverThrough(135, [&meander](double t) {
				   const double x = 380.0 + 270.0 * t;
				   return std::pair{x, 300.0 + meander(x)};
			   }, halfWidth));
		append(all, riverThrough(135, [&meander](double t) {
				   const double y = 380.0 + 270.0 * t;
				   return std::pair{120.0 + meander(y), y};
			   }, halfWidth));
		append(all, riverThrough(135, [&meander](double t) {
				   const double x = 380.0 + 270.0 * t;
				   return std::pair{x, 508.4 + meander(x)};
			   }, halfWidth));
		return all;
	}

	struct SurfaceChunk {
		HandTiles			 tiles;
		ChunkTerrainPolygons polys;
	};

	SurfaceChunk buildSurfaceChunk(ChunkCoordinate coord) {
		HandTiles			 tiles(coord, surfaceWorldBiome);
		const Gathered		 g	   = gatherFor(coord, surfaceWorldRivers(), {}, kRiverGatherMarginM);
		ChunkTerrainPolygons polys = buildHand(tiles, kWorldSeed, g.segments, g.ponds);
		return {std::move(tiles), std::move(polys)};
	}

	// World tiles of `owner`'s square within kRenderSurfaceReachTiles of `reader`'s
	// square (Chebyshev): the tiles `reader`'s render tiles are built from.
	std::vector<std::pair<int64_t, int64_t>> tilesInApronOf(ChunkCoordinate owner, ChunkCoordinate reader) {
		auto outside = [](int64_t t, int64_t lo) { return std::max({lo - t, t - (lo + kChunkSize - 1), int64_t{0}}); };
		const int64_t rx = static_cast<int64_t>(reader.column()) * kChunkSize;
		const int64_t ry = static_cast<int64_t>(reader.row()) * kChunkSize;
		std::vector<std::pair<int64_t, int64_t>> out;
		for (int64_t ty = static_cast<int64_t>(owner.row()) * kChunkSize; ty < static_cast<int64_t>(owner.row() + 1) * kChunkSize; ++ty) {
			for (int64_t tx = static_cast<int64_t>(owner.column()) * kChunkSize; tx < static_cast<int64_t>(owner.column() + 1) * kChunkSize; ++tx) {
				if (std::max(outside(tx, rx), outside(ty, ry)) <= kRenderSurfaceReachTiles) {
					out.emplace_back(tx, ty);
				}
			}
		}
		return out;
	}

	Vec2i64 tileCenterMm(int64_t tx, int64_t ty) {
		return {tx * 1000 + 500, ty * 1000 + 500};
	}

	struct SurfaceTally {
		size_t tiles = 0;
		size_t mud	 = 0;
		size_t bars	 = 0;
	};

	// One tile read from two chunks: the same bar bit, the same distance to water
	// within the mud's reach, the same final surface.
	void expectSameSurface(int64_t tx, int64_t ty, Surface fromOwner, const TerrainPolygonQuery& owner, Surface fromReader,
						   const TerrainPolygonQuery& reader, const std::string& label, SurfaceTally& tally) {
		const double reach = TilePostProcessor::kMudBands.back().reachMm;
		EXPECT_EQ(owner.isPointBar(tx, ty), reader.isPointBar(tx, ty)) << label << " tile " << tx << ", " << ty;
		EXPECT_EQ(owner.distanceToWaterMm(tileCenterMm(tx, ty), reach), reader.distanceToWaterMm(tileCenterMm(tx, ty), reach))
			<< label << " tile " << tx << ", " << ty;
		EXPECT_EQ(fromOwner, fromReader) << label << " tile " << tx << ", " << ty;
		++tally.tiles;
		tally.mud += fromOwner == Surface::Mud ? 1 : 0;
		tally.bars += owner.isPointBar(tx, ty) ? 1 : 0;
	}

	Surface finalFrom(const HandTiles& tiles, const TerrainPolygonQuery& terrain, int64_t tx, int64_t ty) {
		const Surface raw = tiles.at(static_cast<int32_t>(tx - tiles.originX()), static_cast<int32_t>(ty - tiles.originY())).surface;
		return TilePostProcessor::finalSurface({.raw = raw, .tileX = tx, .tileY = ty, .terrain = &terrain, .worldSeed = kWorldSeed, .grid = test::earthSheet()});
	}

} // namespace

TEST(TerrainPolygonSeamsTest, BorderTilesPostProcessTheSameFromEitherChunk) {
	std::map<std::pair<int32_t, int32_t>, SurfaceChunk> built;
	for (const ChunkCoordinate& c : {ChunkCoordinate{Sheet::Main, 0, 0}, ChunkCoordinate{Sheet::Main, 1, 0}, ChunkCoordinate{Sheet::Main, 0, 1}, ChunkCoordinate{Sheet::Main, 1, 1}}) {
		built.emplace(std::pair{c.column(), c.row()}, buildSurfaceChunk(c));
	}
	SurfaceTally straight;
	SurfaceTally diagonal;
	for (const auto& [ca, cb] : kCornerPairs) {
		for (const auto& [owner, reader] : {std::pair{ca, cb}, std::pair{cb, ca}}) {
			const SurfaceChunk&		  o = built.at({owner.column(), owner.row()});
			const SurfaceChunk&		  r = built.at({reader.column(), reader.row()});
			const TerrainPolygonQuery ownerQuery(o.polys);
			const TerrainPolygonQuery readerQuery(r.polys);
			SurfaceTally&			  tally = owner.column() != reader.column() && owner.row() != reader.row() ? diagonal : straight;
			for (const auto& [tx, ty] : tilesInApronOf(owner, reader)) {
				expectSameSurface(tx, ty, finalFrom(o.tiles, ownerQuery, tx, ty), ownerQuery, finalFrom(r.tiles, readerQuery, tx, ty),
								  readerQuery, name(owner) + " read by " + name(reader), tally);
			}
		}
	}
	std::cout << "[ surface seams ] " << straight.tiles << " border tiles (" << straight.mud << " mud, " << straight.bars
			  << " bar), " << diagonal.tiles << " corner tiles (" << diagonal.mud << " mud, " << diagonal.bars << " bar)\n";
	constexpr size_t kReach = kRenderSurfaceReachTiles;
	EXPECT_EQ(straight.tiles, 4U * 2U * kReach * 512U);
	EXPECT_EQ(diagonal.tiles, 2U * 2U * kReach * kReach);
	// Worth something only if the borders carry both.
	EXPECT_GT(straight.mud, 200U);
	EXPECT_GT(straight.bars, 10U);
	EXPECT_GT(diagonal.mud + diagonal.bars, 0U);
}

// The same through Chunk::generate: each chunk's own post-processed tiles
// against the final surface its neighbor computes for them from its apron
// (ApronField, as its render tiles read them) and its own rings.
TEST(TerrainPolygonSeamsTest, RealRiverBorderTilesPostProcessTheSameFromEitherChunk) {
	const RealRiverWorld&							  real = realRiverWorld();
	std::map<std::pair<int32_t, int32_t>, ApronField> aprons;
	for (const auto& [key, chunk] : real.chunks) {
		const ChunkCoordinate coord = chunk->coordinate();
		ChunkNeighborhood	  neighborhood(coord, chunk->biomeData(), real.worldSeed, world::WorldGrid::active());
		aprons.emplace(std::pair{coord.column(), coord.row()}, ApronField::build(neighborhood, chunk->biomeData().rasterHydrology(world::WorldGrid::active(), coord)));
	}
	SurfaceTally tally;
	for (const auto& [key, chunk] : real.chunks) {
		for (const auto& [dx, dy] : {std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}, std::pair{-1, 1}}) {
			const auto next = real.chunks.find({key.first + dx, key.second + dy});
			if (next == real.chunks.end()) {
				continue;
			}
			for (const auto& [owner, reader] : {std::pair{chunk.get(), next->second.get()}, std::pair{next->second.get(), chunk.get()}}) {
				const ChunkCoordinate	  oc = owner->coordinate();
				const ChunkCoordinate	  rc = reader->coordinate();
				const ChunkTerrainPolygons ownerPolygons  = landingPolygons(*owner);
				const ChunkTerrainPolygons readerPolygons = landingPolygons(*reader);
				const TerrainPolygonQuery  ownerQuery(ownerPolygons);
				const TerrainPolygonQuery  readerQuery(readerPolygons);
				const ApronField&		  apron = aprons.at({rc.column(), rc.row()});
				// The reader asks as Chunk::computeRenderData does: its own stored rings, the tile in its own frame.
				const TerrainPolygonQuery readerStored(reader->terrainPolygons());
				for (const auto& [tx, ty] : tilesInApronOf(oc, rc)) {
					const auto	  lx		= static_cast<uint16_t>(tx - static_cast<int64_t>(oc.column()) * kChunkSize);
					const auto	  ly		= static_cast<uint16_t>(ty - static_cast<int64_t>(oc.row()) * kChunkSize);
					const auto	  ex		= static_cast<int32_t>(tx - (static_cast<int64_t>(rc.column()) * kChunkSize - kApronTiles));
					const auto	  ey		= static_cast<int32_t>(ty - (static_cast<int64_t>(rc.row()) * kChunkSize - kApronTiles));
					const Surface fromApron = TilePostProcessor::finalSurface({.raw = apron.tileAt(ex, ey).surface,
																			   .chunk = rc,
																			   .tileX = Chunk::apronTileInChunkFrame(ex),
																			   .tileY = Chunk::apronTileInChunkFrame(ey),
																			   .terrain = &readerStored,
																			   .worldSeed = real.worldSeed,
																			   .grid = reader->worldGrid()});
					expectSameSurface(tx, ty, owner->getTile(lx, ly).surface, ownerQuery, fromApron, readerQuery,
									  "real " + name(oc) + " read by " + name(rc), tally);
				}
			}
		}
	}
	std::cout << "[ real surface seams ] " << tally.tiles << " border tiles (" << tally.mud << " mud, " << tally.bars << " bar)\n";
	EXPECT_GT(tally.mud, 20U) << "the river crosses the borders with mud on its banks";
}

// One pond read in two chunks' frames 512 m apart. For each world seed, near a place of its own,
// the centre is put on the shift grid where the rim's first vertex (straight east, its noise worked
// out as pondRim does) lands within 1e-13 m of a half-millimetre boundary; a vertex summed from an
// unsnapped offset rounds a millimetre apart in the two frames there.
TEST(TerrainPolygonPondRim, SameMillimetreInFramesAWholeNumberOfMetresApart) {
	const WorldGrid					 sheet = test::earthSheet();
	const terrain_detail::NoiseFrame east{sheet, {Sheet::Main, 1, 0}};
	const terrain_detail::NoiseFrame west{sheet, {Sheet::Main, 0, 0}};
	constexpr double				 kFrameShiftM  = 512.0;
	constexpr int64_t				 kFrameShiftMm = 512000;
	const double					 noiseAmpM	   = static_cast<double>(Builder::kPondRimNoiseAmpMm) / 1000.0;
	const double					 c			   = foundation::det_math::cos(0.0);
	const double					 s			   = foundation::det_math::sin(0.0);
	int								 aimed		   = 0;
	for (uint64_t worldSeed = 1; worldSeed <= 400000 && aimed < 8; ++worldSeed) {
		// A half-millimetre boundary is (2m + 1) / 2000 m, which sits on the shift grid's 1/125ths
		// only, so the radius varies too, or no centre gets near enough.
		Pond		 pond{0.0, geometry::onShiftGrid(200.25), 1.0F + 0.001F * static_cast<float>(worldSeed % 997), 0.7F, 2.1F, 150};
		const double radius = worldgen::PondNetwork2D::rimRadiusAt(pond, 0.0);
		const uint32_t seed		= terrain_detail::purposeSeed(worldSeed, terrain_detail::kSaltPondRim);
		double		   cx		= geometry::onShiftGrid(64.0 + 0.00737 * static_cast<double>(worldSeed % 20000));
		double		   offset	= 0.0;
		double		   boundary = 0.0;
		bool		   settled	= false;
		for (int round = 0; round < 3 && !settled; ++round) {
			const Vec2i64 rimMm = terrain_detail::toMm(geometry::Vec2d{cx, pond.cy} + geometry::onShiftGrid(geometry::Vec2d{radius * c, radius * s}));
			const double  perturbation =
				noiseAmpM *
				static_cast<double>(terrain_detail::worldNoise(east, rimMm, Builder::kBankNoiseWavelengthM, seed, Builder::kBankNoiseOctaves));
			const double next = (radius + perturbation) * c;
			settled			  = round > 0 && next == offset;
			offset			  = next;
			if (!settled) {
				boundary = (std::floor((cx + offset) * 1000.0) + 0.5) / 1000.0;
				cx		 = geometry::onShiftGrid(boundary - offset);
			}
		}
		if (!settled || std::abs((cx + offset) - boundary) > 1.0e-13) {
			continue;
		}
		++aimed;
		pond.cx			   = cx;
		const Ring eastRim = terrain_detail::pondRim(pond, worldSeed, east);
		Pond	   moved   = pond;
		moved.cx		   = cx + kFrameShiftM;
		const Ring westRim = terrain_detail::pondRim(moved, worldSeed, west);
		ASSERT_EQ(westRim.size(), eastRim.size());
		for (size_t k = 0; k < eastRim.size(); ++k) {
			EXPECT_EQ(westRim[k], (Vec2i64{eastRim[k].x + kFrameShiftMm, eastRim[k].y})) << "seed " << worldSeed << " vertex " << k;
		}
	}
	EXPECT_GE(aimed, 4);
}
