// The translation gate for the place key (docs/technical/world-coordinates.md section 10, section 13 step 15): things
// a few centimetres apart, either side of the scenario origin's axes and on its cell edges, share a key exactly when
// they share a 0.1 m cell and a definition, and a colonist's memory of them answers the same, with the scenario at
// the landing, a few chunks over, 3,000 km and 10,000 km out on the landing-laid sheet, and astride the small wrapping
// sheet's seam.

#include "PlaceKey.h"

#include "components/Memory.h"

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <vector>

#include <gtest/gtest.h>

namespace ecs {
	namespace {

		struct Thing {
			std::int64_t eastMillimeters;
			std::int64_t northMillimeters;
			std::uint32_t defNameId;
		};

		// Around the origin, a chunk's south-west corner: either side of both its axes, on and beside cell edges, and two
		// definitions at one spot. Most are closer than a float's step 3,000 km out.
		const std::vector<Thing> kThings{
			{-50, 0, 1},  {50, 0, 1},	 {0, -50, 1},  {0, 50, 1},	 {-1, -1, 1},	{0, 0, 1},	 {99, 99, 1},	 {100, 0, 1},
			{-100, 0, 1}, {-101, 0, 1}, {0, 0, 2},	 {130, 260, 1}, {190, 210, 1}, {370, 20, 1}, {-2340, 1170, 1}, {-2310, 1190, 1},
		};

		std::int64_t floorDecimeters(std::int64_t millimeters) {
			return millimeters >= 0 ? millimeters / 100 : -((-millimeters + 99) / 100);
		}

		bool shareACell(const Thing& first, const Thing& second) {
			return floorDecimeters(first.eastMillimeters) == floorDecimeters(second.eastMillimeters) &&
				   floorDecimeters(first.northMillimeters) == floorDecimeters(second.northMillimeters) && first.defNameId == second.defNameId;
		}

		world::WorldPoint pointOf(const world::test::TestPoints& at, const Thing& thing) {
			return at(static_cast<double>(thing.eastMillimeters) / 1000.0, static_cast<double>(thing.northMillimeters) / 1000.0);
		}

		struct Trace {
			std::vector<bool>		  sameKey; // for each pair of things, in order
			std::size_t				  remembered = 0;
			std::vector<bool>		  knownAfterForgetting;
			std::size_t				  rememberedAfterForgetting = 0;
		};

		Trace runScenario(world::ChunkCoordinate originChunk) {
			const world::test::TestPoints at{world::test::origin(originChunk)};
			Trace						  trace;
			for (std::size_t i = 0; i < kThings.size(); ++i) {
				for (std::size_t j = i + 1; j < kThings.size(); ++j) {
					trace.sameKey.push_back(placeKey(pointOf(at, kThings[i]), kThings[i].defNameId) == placeKey(pointOf(at, kThings[j]), kThings[j].defNameId));
				}
			}

			Memory memory;
			for (const Thing& thing : kThings) {
				memory.rememberWorldEntity(pointOf(at, thing), thing.defNameId, 1);
			}
			trace.remembered = memory.worldEntityCount();
			memory.forgetWorldEntity(pointOf(at, kThings[0]), kThings[0].defNameId);
			memory.forgetWorldEntity(pointOf(at, kThings[14]), kThings[14].defNameId);
			for (const Thing& thing : kThings) {
				trace.knownAfterForgetting.push_back(memory.knowsWorldEntity(pointOf(at, thing), thing.defNameId));
			}
			trace.rememberedAfterForgetting = memory.worldEntityCount();
			return trace;
		}

		std::vector<bool> expectedSameKey() {
			std::vector<bool> expected;
			for (std::size_t i = 0; i < kThings.size(); ++i) {
				for (std::size_t j = i + 1; j < kThings.size(); ++j) {
					expected.push_back(shareACell(kThings[i], kThings[j]));
				}
			}
			return expected;
		}

		void expectSame(const char* where, world::ChunkCoordinate origin, const Trace& base) {
			SCOPED_TRACE(where);
			const Trace shifted = runScenario(origin);
			EXPECT_EQ(shifted.sameKey, expectedSameKey());
			EXPECT_EQ(shifted.remembered, base.remembered);
			EXPECT_EQ(shifted.knownAfterForgetting, base.knownAfterForgetting);
			EXPECT_EQ(shifted.rememberedAfterForgetting, base.rememberedAfterForgetting);
		}

	} // namespace

	TEST(PlaceKeyTranslationGate, WholeChunkShiftsKeyTheSameThingsTheSame) {
		// At the landing the origin is the landing itself, where a cut that truncates toward zero joins the cells
		// either side of each axis.
		const Trace base = runScenario({world::Sheet::Main, 0, 0});
		EXPECT_EQ(base.sameKey, expectedSameKey());
		EXPECT_EQ(base.remembered, 10U) << "four things share one cell and three pairs share others";
		EXPECT_FALSE(base.knownAfterForgetting[0]);
		EXPECT_TRUE(base.knownAfterForgetting[1]) << "a thing 10 cm east of a forgotten one is still known";
		EXPECT_FALSE(base.knownAfterForgetting[15]) << "forgetting one forgets the other in its cell";

		expectSame("landing-laid sheet, south-west of the landing", {world::Sheet::Main, -1, -1}, base);
		expectSame("landing-laid sheet, a few chunks over", {world::Sheet::Main, 8, -2}, base);
		expectSame("landing-laid sheet, 3,000 km east and 1,000 km south", {world::Sheet::Main, 6003, -1998}, base);
		expectSame("landing-laid sheet, just over 10,000 km east", {world::Sheet::Main, 19532, 0}, base);
		expectSame("landing-laid sheet, just over 10,000 km east", {world::Sheet::Main, 19532, 0}, base);

		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		expectSame("small wrapping sheet", {world::Sheet::Main, 5, 3}, base);
		expectSame("small wrapping sheet, astride the seam meridian", {world::Sheet::Main, 0, -2}, base);
		expectSame("small wrapping sheet, the origin in the last column", {world::Sheet::Main, world::test::kSmallSheetColumns - 1, -2}, base);
	}

	TEST(PlaceKeyTranslationGate, AThingAcrossTheSeamHasOneKey) {
		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		const world::WorldPoint		  westOfTheSeam = world::test::TestPoints{world::test::origin({world::Sheet::Main, 0, -2})}(-0.05, 0.25);
		const world::WorldPoint		  inTheLastColumn = world::test::TestPoints{world::test::origin({world::Sheet::Main, world::test::kSmallSheetColumns - 1, -2})}(511.95, 0.25);
		EXPECT_EQ(westOfTheSeam, inTheLastColumn);
		EXPECT_EQ(placeKey(westOfTheSeam, 1), placeKey(inTheLastColumn, 1));
		EXPECT_NE(placeKey(westOfTheSeam, 1), placeKey(world::test::TestPoints{world::test::origin({world::Sheet::Main, 0, -2})}(0.05, 0.25), 1));
	}

	// The key is the cell and the definition themselves: one column and row on two sheets are two places, and so are two
	// cells 2^32 columns (429,497 km) apart, which a key packed into 64 bits made one.
	TEST(PlaceKeyTranslationGate, KeysTellSheetsAndFarColumnsApart) {
		const geometry::Vec2i64 spot{1'250, -730};
		const PlaceKey			onMain = placeKey(world::WorldPoint::fromMillimeters(world::Sheet::Main, spot), 1);
		const PlaceKey			onNorth = placeKey(world::WorldPoint::fromMillimeters(world::Sheet::North, spot), 1);
		const PlaceKey			onSouth = placeKey(world::WorldPoint::fromMillimeters(world::Sheet::South, spot), 1);
		EXPECT_EQ(onNorth.column, onMain.column);
		EXPECT_EQ(onNorth.row, onMain.row);
		EXPECT_NE(onMain, onNorth);
		EXPECT_NE(onMain, onSouth);
		EXPECT_NE(onNorth, onSouth);

		constexpr std::int64_t kColumnsApart = std::int64_t{1} << 32;
		const PlaceKey far = placeKey(world::WorldPoint::fromMillimeters(world::Sheet::Main, {spot.x + kColumnsApart * 100, spot.y}), 1);
		EXPECT_EQ(far.column, onMain.column + kColumnsApart);
		EXPECT_EQ(far.row, onMain.row);
		EXPECT_NE(far, onMain);
		EXPECT_NE(std::hash<PlaceKey>{}(far), std::hash<PlaceKey>{}(onMain));
	}

} // namespace ecs
