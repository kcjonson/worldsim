// The translation gate for the placed-entity index and the cell and chunk walks over it (docs/technical/world-coordinates.md
// section 10, section 13 step 5): placed entities filed round a chunk corner, queried by point, give bit-identical answers
// in the same order, measured from the scenario's origin, when the scenario is shifted by whole chunks near and thousands
// of kilometres out on the landing-laid sheet, and across the small wrapping sheet's seam meridian.

#include "PlacementExecutor.h"
#include "SpatialIndex.h"

#include <assets/AssetRegistry.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

namespace assets {
	namespace {

		// In metres from the scenario's origin, a chunk's south-west corner, on the quarter metre so each is a float
		// exactly 3,000 km out too, where placement still holds play-frame floats. They reach west and south of the
		// corner, so the scenario lies across chunk edges, and across the seam meridian when the origin is in column 0.
		struct Placed {
			const char* defName;
			glm::vec2	at;
		};
		const std::vector<Placed> kPlaced{
			{"Test_GateTree", {0.25F, 0.5F}},	  {"Test_GateTree", {3.75F, 3.75F}},  {"Test_GateBush", {4.0F, 0.0F}},
			{"Test_GateBush", {-1.5F, 2.0F}},	  {"Test_GateTree", {-4.0F, -0.25F}}, {"Test_GateBush", {-0.25F, -0.25F}},
			{"Test_GateTree", {-8.0F, 8.0F}},	  {"Test_GateBush", {7.75F, -7.5F}},  {"Test_GateTree", {-12.5F, 0.0F}},
			{"Test_GateTree", {-8.0F, 0.0F}},
			{"Test_GateBush", {511.75F, 511.75F}}, {"Test_GateTree", {2.0F, -511.75F}},
		};

		// Steps from the origin to a chunk, the short way round.
		std::tuple<std::int64_t, std::int64_t> chunkSteps(world::WorldPoint origin, world::ChunkCoordinate chunk) {
			const glm::dvec2 meters = world::offsetExact(origin, world::WorldPoint(chunk, glm::dvec2(0.0)));
			return {std::llround(meters.x / 512.0), std::llround(meters.y / 512.0)};
		}

		// Steps from the origin's cell to a cell, the short way round on a sheet that wraps.
		std::tuple<std::int64_t, std::int64_t> cellSteps(world::WorldCell originCell, world::WorldCell cell, std::int64_t cellsAround) {
			std::int64_t columns = cell.column - originCell.column;
			if (cellsAround > 0) {
				columns = ((columns % cellsAround) + cellsAround + cellsAround / 2) % cellsAround - cellsAround / 2;
			}
			return {columns, cell.row - originCell.row};
		}

		// What each query answered, in its order: a chunk's or cell's steps, and an entity's def and its offset's bits.
		struct Trace {
			std::vector<std::tuple<std::int64_t, std::int64_t>>							chunks;
			std::vector<std::tuple<std::int64_t, std::int64_t>>							cells;
			std::vector<std::tuple<std::int64_t, std::int64_t, std::string, std::uint64_t, std::uint64_t>> hits;

			bool operator==(const Trace&) const = default;
		};

		void record(Trace& trace, world::WorldPoint origin, const std::vector<PlacementExecutor::PlacedHit>& hits) {
			for (const PlacementExecutor::PlacedHit& hit : hits) {
				const auto [column, row] = chunkSteps(origin, hit.chunk);
				const glm::dvec2 at = world::offsetExact(origin, hit.entity->point);
				trace.hits.emplace_back(column, row, hit.entity->defName, std::bit_cast<std::uint64_t>(at.x), std::bit_cast<std::uint64_t>(at.y));
			}
		}

		Trace runScenario(const world::WorldGrid& grid, world::ChunkCoordinate originChunk) {
			const world::WorldGrid::Scope scope{grid};
			const world::test::TestPoints at{world::test::origin(originChunk)};
			const world::WorldPoint		  origin = at(0.0, 0.0);

			// Each entity holding the play-frame float and filed as the game files it, in the play frame's chunk: west of the
			// small sheet's seam that is not the wrapped chunk the grid names.
			PlacementExecutor													  executor(AssetRegistry::Get());
			std::map<std::tuple<std::int32_t, std::int32_t>, AsyncChunkPlacementResult> byChunk;
			for (const Placed& placed : kPlaced) {
				const world::WorldPoint point = at(placed.at.x, placed.at.y);
				PlacedEntity			entity;
				entity.defName = placed.defName;
				const glm::vec2 playMeters = world::offset(world::WorldPoint{}, point);
				entity.point = world::WorldPoint{} + playMeters;
				EXPECT_EQ(entity.point, point) << "the scenario's entity isn't on the float lattice there";
				const world::ChunkCoordinate playChunk(
					world::Sheet::Main,
					static_cast<std::int32_t>(std::floor(playMeters.x / world::kChunkWorldSize)),
					static_cast<std::int32_t>(std::floor(playMeters.y / world::kChunkWorldSize))
				);
				AsyncChunkPlacementResult&	 result = byChunk[{playChunk.column(), playChunk.row()}];
				result.coord = playChunk;
				result.spatialIndex.insert(entity);
				result.entities.push_back(entity);
			}
			for (auto& [steps, result] : byChunk) {
				executor.storeChunkResult(std::move(result));
			}

			Trace trace;
			for (const world::ChunkCoordinate& chunk : grid.chunksNear(at(1.0, 1.0), 20.0F)) {
				trace.chunks.push_back(chunkSteps(origin, chunk));
			}
			for (const world::ChunkCoordinate& chunk : grid.chunksCovering(at(-20.0, -520.0), glm::dvec2(540.0, 1040.0))) {
				trace.chunks.push_back(chunkSteps(origin, chunk));
			}
			const std::int64_t	   cellsAround = grid.wraps() ? grid.widthNanometers() / kPlacedCellSize.nanometers() : 0;
			const world::WorldCell originCell = grid.cell(origin, kPlacedCellSize);
			for (const world::WorldCell& cell : grid.cellsCovering(at(-9.0, -9.0), glm::dvec2(17.5, 18.0), kPlacedCellSize)) {
				trace.cells.push_back(cellSteps(originCell, cell, cellsAround));
			}
			for (const world::WorldCell& cell : grid.cellsNear(at(-0.5, 0.5), 6.0F, kPlacedCellSize)) {
				trace.cells.push_back(cellSteps(originCell, cell, cellsAround));
			}

			record(trace, origin, executor.placedNear(at(0.5, 0.25), 6.0F));
			record(trace, origin, executor.placedNear(at(-1.0, 1.0), 13.0F));
			record(trace, origin, executor.placedIn(at(-8.0, -7.5), glm::vec2(15.75F, 15.5F)));
			record(trace, origin, executor.placedIn(at(-1.0, -600.0), glm::vec2(600.0F, 1200.0F)));
			// Off the float lattice: the bush at (4, 0) is 3.70135 m from this centre, inside the radius by 0.15 mm, which a
			// float measured from the landing loses far out.
			record(trace, origin, executor.placedNear(at(0.3, 0.1), 3.7015F));

			// Take one entity out by the point it holds, and ask again.
			const std::vector<PlacementExecutor::PlacedHit> nearCorner = executor.placedNear(at(0.0, 0.0), 0.5F);
			EXPECT_EQ(nearCorner.size(), 1U);
			if (!nearCorner.empty()) {
				const PlacementExecutor::PlacedHit hit = nearCorner.front();
				EXPECT_TRUE(executor.removeEntity(hit.chunk, hit.entity->point, hit.entity->defName));
			}
			record(trace, origin, executor.placedNear(at(0.0, 0.0), 13.0F));
			return trace;
		}

	} // namespace

	TEST(PlacedTranslationGate, IndexAnswersAreTheSameShiftedByWholeChunks) {
		const world::WorldGrid landingLaid = world::WorldGrid::landingLaid();
		const Trace			   reference = runScenario(landingLaid, {world::Sheet::Main, 0, 0});
		ASSERT_FALSE(reference.hits.empty());

		EXPECT_EQ(runScenario(landingLaid, {world::Sheet::Main, 3, -2}), reference) << "a few chunks over";
		EXPECT_EQ(runScenario(landingLaid, {world::Sheet::Main, -1, 7}), reference) << "across the landing's axes";
		// 6,000 chunks is 3,072 km: the scenario's floats are still exact there, its cells and chunks far from zero.
		EXPECT_EQ(runScenario(landingLaid, {world::Sheet::Main, 6000, -5800}), reference) << "thousands of kilometres out";
		EXPECT_EQ(runScenario(landingLaid, {world::Sheet::Main, -6000, 5800}), reference) << "thousands of kilometres the other way";

		const world::WorldGrid smallSheet = world::test::smallWrappingSheet();
		EXPECT_EQ(runScenario(smallSheet, {world::Sheet::Main, 0, 0}), reference) << "astride the seam meridian";
		EXPECT_EQ(runScenario(smallSheet, {world::Sheet::Main, 1, 3}), reference) << "one chunk east of the seam";
		EXPECT_EQ(runScenario(smallSheet, {world::Sheet::Main, world::test::kSmallSheetColumns - 1, -4}), reference) << "one chunk west of the seam";
		EXPECT_EQ(runScenario(smallSheet, {world::Sheet::Main, world::test::kSmallSheetColumns / 2, 0}), reference) << "half the planet round";
	}

} // namespace assets
