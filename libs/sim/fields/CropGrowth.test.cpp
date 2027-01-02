#include "CropGrowth.h"

#include <assets/AssetDefinition.h>

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

namespace fields {
	namespace {

		// Gathers from 5 to 30 C, is ripe at 600 degree-days, and loses a quarter of its yield a day from 10 days after.
		assets::Cultivation crop() {
			return {
				.baseC = 5.0F,
				.ceilingC = 30.0F,
				.stages =
					{{.ageClass = 0, .degreeDays = 100.0F}, {.ageClass = 1, .degreeDays = 200.0F}, {.ageClass = 2, .degreeDays = 300.0F}},
				.holdsDays = 10.0F,
				.lossPerDay = 0.25F,
			};
		}

		GrowthPace paceOf(double daysInYear, double speed = 1.0) {
			return {.rules = {.speed = speed, .ripeHoldFloorDays = 2.0}, .daysInYear = daysInYear};
		}

		// The day each stage begins on and the day it is ripe, at the same warmth every day. Ripe last, 0 for what never comes.
		std::vector<int> daysOfStages(double dayMeanC, const GrowthPace& pace) {
			const assets::Cultivation plant = crop();
			std::vector<int>		  days(plant.stages.size() + 1, 0);
			Growth					  growth;
			for (int day = 1; day <= 200 && !isRipe(plant, growth.degreeDays); ++day) {
				const std::size_t before = stagesBegun(plant, growth.degreeDays);
				passDay(growth, plant, dayMeanC, pace);
				for (std::size_t stage = before; stage < stagesBegun(plant, growth.degreeDays); ++stage) {
					days[stage] = day;
				}
				if (isRipe(plant, growth.degreeDays)) {
					days.back() = day;
				}
			}
			return days;
		}

		// Without it a stage's degree-days count from the sowing and not from the stage before, people cut the stands that
		// aren't ripe yet, or a planet with a short year never has a harvest.
		TEST(CropGrowthTest, EachStageBeginsOnItsDay) {
			// 10 degree-days a day. A stand 4% behind has 600 once the planting has 625.
			EXPECT_EQ(daysOfStages(15.0, paceOf(365.0)), (std::vector<int>{10, 30, 60, 63}));
			EXPECT_EQ(daysOfStages(15.0, paceOf(73.0)), (std::vector<int>{2, 6, 12, 13})) << "a fifth of the year";
			EXPECT_EQ(daysOfStages(15.0, paceOf(365.0, 5.0)), (std::vector<int>{2, 6, 12, 13})) << "five times the speed";
			EXPECT_EQ(daysOfStages(45.0, paceOf(365.0)), daysOfStages(30.0, paceOf(365.0))) << "warmer than it can use";
		}

		// Without it a cold spell undoes the warm days before it.
		TEST(CropGrowthTest, ColdStopsGrowthAndTakesNoneAway) {
			const assets::Cultivation plant = crop();
			Growth					  growth;
			passDay(growth, plant, 20.0, paceOf(365.0));
			const Growth before = growth;
			for (const double cold : {5.0, 4.9, -40.0}) {
				passDay(growth, plant, cold, paceOf(365.0));
				EXPECT_EQ(growth, before) << cold << " C";
			}
			passDay(growth, plant, 20.0, paceOf(365.0));
			EXPECT_EQ(growth.degreeDays, 30.0);
		}

		// Without it a field changes stage all at once, or the planting is called ripe with a green stand in it.
		TEST(CropGrowthTest, WhenThePlantingIsRipeItsSlowestStandIsAndNotBefore) {
			const assets::Cultivation plant = crop();
			bool					  wasMixed = false;
			for (double degreeDays = 550.0; degreeDays < 650.0; degreeDays += 0.25) {
				const bool isSlowestRipe = stagesBegun(plant, standDegreeDays(degreeDays, -kMostAhead)) == 3;
				const bool isFastestRipe = stagesBegun(plant, standDegreeDays(degreeDays, kMostAhead)) == 3;
				EXPECT_EQ(isRipe(plant, degreeDays), isSlowestRipe) << degreeDays;
				wasMixed = wasMixed || (isFastestRipe && !isSlowestRipe);
			}
			EXPECT_TRUE(wasMixed);
		}

		struct AfterRipe {
			double				daysInYear;
			double				speed;
			double				held;
			std::vector<double> leftAfter; // one day past that, two days, and so on
		};

		// Without it a harvest is lost before anyone can reach it on a planet with a short year, or growing fast for a test
		// spoils it fast too.
		TEST(CropGrowthTest, ARipePlantingHoldsThenLosesItsYieldToNothing) {
			const assets::Cultivation	 plant = crop();
			const std::vector<AfterRipe> years{
				{365.0, 1.0, 10.0, {0.75, 0.5, 0.25, 0.0, 0.0}},
				{365.0, 3.0, 10.0, {0.75, 0.5, 0.25, 0.0, 0.0}},
				{730.0, 1.0, 20.0, {0.875, 0.75, 0.625}},
				{36.5, 1.0, 2.0, {0.0}}, // 1 day by the year, so the floor
			};
			for (const AfterRipe& year : years) {
				SCOPED_TRACE(testing::Message() << year.daysInYear << " days at speed " << year.speed);
				const GrowthPace pace = paceOf(year.daysInYear, year.speed);
				EXPECT_DOUBLE_EQ(daysHeld(plant, pace), year.held);
				Growth growth{.degreeDays = 700.0};
				for (int day = 0; day < static_cast<int>(year.held); ++day) {
					passDay(growth, plant, -40.0, pace);
					EXPECT_EQ(yieldLeft(plant, growth, pace), 1.0) << "day " << day;
					EXPECT_FALSE(isPastRipe(plant, growth, pace)) << "day " << day;
				}
				for (const double left : year.leftAfter) {
					passDay(growth, plant, 20.0, pace);
					EXPECT_TRUE(isPastRipe(plant, growth, pace));
					EXPECT_NEAR(yieldLeft(plant, growth, pace), left, 1.0e-12);
				}
			}
		}

	} // namespace
} // namespace fields
