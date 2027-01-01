#include "Plantings.h"

#include <construction/ConstructionPoints.test.h>

#include <gtest/gtest.h>

#include <initializer_list>

namespace fields {
	namespace {

		// Without it each stretch is a planting of its own, hundreds to a field, or what was sown today is as old as what was
		// sown yesterday.
		TEST(PlantingsTest, OnlyTheSameFieldCropAndDayIsTheSamePlanting) {
			const Sowing			sowing{.field = 7, .crop = 3, .day = 12};
			const world::WorldPoint first = construction::test::at(0, 0);
			Plantings				plantings;
			const PlantingId		begun = plantings.joinOrBegin(sowing, first);
			EXPECT_NE(begun, kInvalidPlanting);
			EXPECT_EQ(plantings.joinOrBegin(sowing, construction::test::at(9000, 0)), begun);
			EXPECT_EQ(plantings.get(begun)->place, first) << "its warmth would be another place's from then on";
			for (const Sowing& other :
				 {Sowing{.field = 8, .crop = 3, .day = 12},
				  Sowing{.field = 7, .crop = 4, .day = 12},
				  Sowing{.field = 7, .crop = 3, .day = 13}}) {
				EXPECT_NE(plantings.joinOrBegin(other, first), begun);
			}
			EXPECT_EQ(plantings.all().size(), 4U);
		}

		// Without it ground that still names a planting that is gone has another's crop on it.
		TEST(PlantingsTest, WhatIsSetIsThatPlantingsAloneAndAnIdIsGivenOutOnce) {
			const world::WorldPoint place = construction::test::at(0, 0);
			Plantings				plantings;
			const PlantingId		first = plantings.joinOrBegin({.field = 1, .crop = 1, .day = 1}, place);
			const PlantingId		second = plantings.joinOrBegin({.field = 1, .crop = 1, .day = 2}, place);
			plantings.setGrowth(second, {.degreeDays = 40.0, .daysSinceRipe = 2.0});
			plantings.setOwed(second, 250'000);
			EXPECT_EQ(plantings.get(first)->growth, Growth{});
			EXPECT_EQ(plantings.get(first)->owed, 0);
			plantings.remove(first);
			EXPECT_EQ(plantings.get(first), nullptr);
			EXPECT_EQ(plantings.get(second)->growth, (Growth{.degreeDays = 40.0, .daysSinceRipe = 2.0}));
			EXPECT_EQ(plantings.get(second)->owed, 250'000);
			plantings.remove(second);
			EXPECT_GT(plantings.joinOrBegin({.field = 1, .crop = 1, .day = 1}, place), second);
		}

	} // namespace
} // namespace fields
