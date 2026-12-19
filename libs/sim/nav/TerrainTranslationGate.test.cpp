// The translation gate for terrain (docs/technical/world-coordinates.md section 10, section 13 step 12): a pond
// generated in a chunk near the landing, 3,000 km out on the landing-laid sheet, and either side of the small
// wrapping sheet's seam, read through the readers that take a chunk's stored rings: the terrain's pace, the chunk's
// point queries (what the shore fact and the wading pace read), nav's water gathering, and placement's water veto.
// Each must answer as the stored rings do at the point's exact millimetres in the chunk, which the gate works out
// by integers alone. Generation's shore noise follows the planet, so each place grows its own pond; the gate holds
// each reader to its own chunk's rings rather than comparing ponds.

#include "NavCoords.h"
#include "NavInputBuilder.h"

#include <world/chunk/Chunk.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/chunk/TerrainPolygonQuery.h>
#include <world/chunk/TerrainSpeeds.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>
#include <nav/NavMesh.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace nav {
	namespace {

		using geometry::Vec2i64;

		constexpr float	 kWading = 0.5F;
		constexpr double kPondEastM = 200.0;
		constexpr double kPondNorthM = 200.0;
		constexpr double kSearchMm = 3000.0;

		struct Place {
			world::ChunkCoordinate chunk;
			// Whether float metres from the landing are exact there, where placement's veto, which still reads them,
			// is held to the rings too.
			bool landingMetersExact = false;
		};

		struct Tally {
			std::size_t water = 0;
			std::size_t shore = 0;
		};

		void expectReadersAgree(const Place& place, const std::string& label, Tally& tally) {
			const world::ChunkCoordinate chunk = place.chunk;
			// The chunk's corner in its sheet's millimetres.
			const Vec2i64 corner = world::test::origin(chunk).millimeters();
			// The chunk manager holds the chunk, and the synthetic sampler lays its pond, in heldChunkOf's numbering, which
			// west of the seam counts down from -1 where the grid's chunk wraps: the sheet's millimetres taken the short
			// way round from its zero, nav's.
			const world::WorldPoint				centre = world::WorldPoint(chunk, glm::dvec2(kPondEastM, kPondNorthM));
			const world::ChunkCoordinate		held = world::heldChunkOf(centre);
			const Vec2i64						heldCentre = sheetMillimeters(centre);
			const worldgen::PondNetwork2D::Pond pond{
				.cx = static_cast<double>(heldCentre.x) / 1000.0,
				.cy = static_cast<double>(heldCentre.y) / 1000.0,
				.radius = 15.0F,
				.phaseA = 0.0F,
				.phaseB = 0.0F,
				.depth = 120
			};
			world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7U, world::SyntheticMap{.pond = pond}));
			chunks.setLoadRadius(0);
			chunks.update(centre);
			chunks.finishPendingGeneration();
			const world::Chunk* generated = chunks.getChunk(held);
			EXPECT_NE(generated, nullptr) << label;
			if (generated == nullptr || !generated->isReady()) {
				return;
			}

			world::SurfaceSpeedModifiers land;
			land.fill(1.0F);
			const world::TerrainSpeeds		 speeds(chunks, land, kWading);
			const world::TerrainPolygonQuery stored(generated->terrainPolygons());
			const world::test::TestPoints	 at{world::test::origin(chunk)};
			for (double north = kPondNorthM - 25.0; north < kPondNorthM + 25.0; north += 0.25) {
				for (double east = kPondEastM - 25.0; east < kPondEastM + 25.0; east += 0.25) {
					// Off the quarter-metre grid, which a float still holds exactly 3,000 km out, and under a millimetre off
					// the lattice, as a mover stands.
					const world::WorldPoint point = at(east + 0.1104, north - 0.0703);
					EXPECT_EQ(point.chunk(), chunk) << label;
					// The point's millimetres in the chunk, by integers: its sheet millimetres less the chunk's corner.
					const Vec2i64 inChunk = point.millimeters() - corner;
					const bool	  inside = stored.isInsideWater(inChunk);
					const double  distance = stored.distanceToWaterMm(inChunk, kSearchMm);
					tally.water += inside ? 1 : 0;
					tally.shore += !inside && distance < kSearchMm ? 1 : 0;

					ASSERT_EQ(speeds.speedModifierAt(point) == kWading, inside) << label << " pace at " << east << ", " << north;
					ASSERT_EQ(generated->isInsideWater(point), inside) << label << " at " << east << ", " << north;
					ASSERT_EQ(generated->distanceToWaterMm(point, kSearchMm), distance) << label << " at " << east << ", " << north;
					if (place.landingMetersExact) {
						const glm::vec2 playMeters{
							static_cast<float>(static_cast<double>(corner.x) / 1000.0 + east),
							static_cast<float>(static_cast<double>(corner.y) / 1000.0 + north)
						};
						const Vec2i64 vetoAt = Vec2i64{corner.x + static_cast<std::int64_t>(east * 1000.0), corner.y + static_cast<std::int64_t>(north * 1000.0)};
						ASSERT_EQ(world::isInsideWaterAtPlayFrame(stored, chunk, playMeters), stored.isInsideWater(vetoAt - corner))
							<< label << " veto at " << east << ", " << north;
					}
				}
			}

			// Nav's water: each ring's vertices, back on the sheet, are the stored vertices where the chunk holds them.
			std::vector<geometry::nav::NavInputPolygon> gathered;
			appendChunkWater(held, generated->terrainPolygons(), gathered);
			const world::Frame frame(chunk);
			std::size_t		   ring = 0;
			for (const world::TerrainRing& terrain : generated->terrainPolygons().navRings) {
				if (terrain.ring.size() < 3) {
					continue;
				}
				EXPECT_LT(ring, gathered.size()) << label;
				if (ring >= gathered.size()) {
					break;
				}
				const std::vector<Vec2i64>& sheetRing = gathered[ring].ring;
				EXPECT_EQ(sheetRing.size(), terrain.ring.size()) << label;
				for (std::size_t vertex = 0; vertex < std::min(sheetRing.size(), terrain.ring.size()); ++vertex) {
					EXPECT_EQ(sheetPoint(chunk.sheet(), sheetRing[vertex]), frame.point(terrain.ring[vertex])) << label << " ring " << ring;
				}
				++ring;
			}
			EXPECT_EQ(ring, gathered.size()) << label;
			EXPECT_GT(ring, 0U) << label << ": the pond gave nav no water";
		}

	} // namespace

	TEST(TerrainTranslationGateTest, EveryReaderAnswersAsTheStoredRingsWhereverThePondLies) {
		{
			const world::WorldGrid::Scope grid{world::WorldGrid::landingLaid()};
			for (const Place& place : {Place{{world::Sheet::Main, 3, 2}, true}, Place{{world::Sheet::Main, -1, 1}, true}, Place{{world::Sheet::Main, 6003, -1998}, false}}) {
				const std::string label = "landing-laid (" + std::to_string(place.chunk.column()) + ", " + std::to_string(place.chunk.row()) + ")";
				Tally			  tally;
				expectReadersAgree(place, label, tally);
				EXPECT_GT(tally.water, 5000U) << label << ": the pond is there";
				EXPECT_GT(tally.shore, 500U) << label << ": its shore is read";
			}
		}
		{
			const world::WorldGrid::Scope grid{world::test::smallWrappingSheet()};
			for (const Place& place : {Place{{world::Sheet::Main, world::test::kSmallSheetColumns - 1, 3}}, Place{{world::Sheet::Main, 0, -2}}}) {
				const std::string label = "wrapping (" + std::to_string(place.chunk.column()) + ", " + std::to_string(place.chunk.row()) + ")";
				Tally			  tally;
				expectReadersAgree(place, label, tally);
				EXPECT_GT(tally.water, 5000U) << label << ": the pond is there";
				EXPECT_GT(tally.shore, 500U) << label << ": its shore is read";
			}
		}
	}

} // namespace nav
