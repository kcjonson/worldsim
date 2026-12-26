// The place key anywhere on the planet: things share a key exactly when they share a 0.1 m cell and a definition, two that
// can't share a cell never do, and a colonist's memory of them answers by the key.

#include "PlaceKey.h"

#include "TestPlanet.test.h"
#include "components/Memory.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include <gtest/gtest.h>

namespace ecs {
	namespace {

		struct Thing {
			glm::dvec2	  meters;
			std::uint32_t defNameId;
		};

		// Either side of the place, a millimetre to a few metres apart, and two definitions at one spot.
		const std::vector<Thing> kThings{
			{{-0.05, 0.0}, 1}, {{0.05, 0.0}, 1},   {{0.0, -0.05}, 1},	{{0.0, 0.05}, 1},	{{-0.001, -0.001}, 1}, {{0.0, 0.0}, 1},
			{{0.099, 0.099}, 1}, {{0.1, 0.0}, 1},  {{-0.1, 0.0}, 1},	{{-0.101, 0.0}, 1}, {{0.0, 0.0}, 2},	   {{0.13, 0.26}, 1},
			{{0.19, 0.21}, 1},	 {{0.37, 0.02}, 1}, {{-2.34, 1.17}, 1}, {{-2.31, 1.19}, 1},
		};

		// The longest way across a cell, a cube of 0.1 m.
		constexpr double kAcrossACellMeters = 0.1733;

		class PlaceKeyTranslationGate : public ::testing::TestWithParam<world::test::TestPlace> {
		  protected:
			world::WorldPoint pointOf(const Thing& thing) const { return at(thing.meters.x, thing.meters.y); }
			PlaceKey		  keyOf(const Thing& thing) const { return placeKey(pointOf(thing), thing.defNameId); }

			world::test::TestPoints at{world::test::pointAt(GetParam())};
		};

	} // namespace

	INSTANTIATE_TEST_SUITE_P(Places, PlaceKeyTranslationGate, ::testing::ValuesIn(world::test::kTestPlaces), ::testing::PrintToStringParamName());

	TEST_P(PlaceKeyTranslationGate, ThingsShareAKeyExactlyWhenTheyShareACellAndADefinition) {
		constexpr world::CellSize kCell = *world::CellSize::fromMillimeters(100);
		const world::WorldGrid&	  grid = world::WorldGrid::active();
		for (const Thing& first : kThings) {
			for (const Thing& second : kThings) {
				const bool shares = keyOf(first) == keyOf(second);
				const bool sharesACell = grid.cell(pointOf(first), kCell) == grid.cell(pointOf(second), kCell);
				EXPECT_EQ(shares, sharesACell && first.defNameId == second.defNameId);
				if (world::distanceMeters(pointOf(first), pointOf(second)) > kAcrossACellMeters) {
					EXPECT_FALSE(shares) << "too far apart for one cell";
				}
			}
		}
	}

	TEST_P(PlaceKeyTranslationGate, MemoryAnswersByTheKey) {
		Memory			   memory;
		std::set<PlaceKey> keys;
		for (const Thing& thing : kThings) {
			memory.rememberWorldEntity(pointOf(thing), thing.defNameId, 1);
			keys.insert(keyOf(thing));
		}
		EXPECT_EQ(memory.worldEntityCount(), keys.size());
		for (const std::size_t gone : {std::size_t{0}, std::size_t{14}}) {
			memory.forgetWorldEntity(pointOf(kThings[gone]), kThings[gone].defNameId);
			keys.erase(keyOf(kThings[gone]));
		}
		for (const Thing& thing : kThings) {
			EXPECT_EQ(memory.knowsWorldEntity(pointOf(thing), thing.defNameId), keys.contains(keyOf(thing)));
		}
		EXPECT_FALSE(memory.knowsWorldEntity(pointOf(kThings[0]), 1));
		EXPECT_TRUE(memory.knowsWorldEntity(pointOf(kThings[13]), 1)) << "42 cm from the forgotten one";
		EXPECT_TRUE(memory.knowsWorldEntity(pointOf(kThings[10]), 2)) << "of another definition";
		EXPECT_EQ(memory.worldEntityCount(), keys.size());
	}

} // namespace ecs
