// What a source costs (/docs/technical/queries-and-chains.md, What a source costs), on trips a player would lay out: a
// colonist with no skill, walking 2 m a second, with the shipped lean of 0.2.

#include "SupplyTrip.h"

#include <gtest/gtest.h>

namespace queries::test {

	namespace {
		constexpr float kSecondsPerMeter = 30.0F;
		constexpr float kLean = 0.2F;

		constexpr SupplySource kWoodyBush{.holds = 4.0F, .perTake = 1.0F, .takeSeconds = 240.0F, .harvested = false};
		constexpr SupplySource kTree{.holds = 22.0F, .perTake = 22.0F, .takeSeconds = 10800.0F, .harvested = false};

		constexpr SupplySource pileOf(float units) {
			return {.holds = units, .takeSeconds = 30.0F};
		}

		/// The trip to a source `meters` off for goods wanted where he stands.
		constexpr SupplyTrip outAndBack(const SupplySource& source, float meters, float wanted, float lean = kLean) {
			return {
				.source = source,
				.walkToSourceSeconds = meters * kSecondsPerMeter,
				.walkInSeconds = meters * kSecondsPerMeter,
				.wanted = wanted,
				.harvestedLean = lean,
			};
		}
	} // namespace

	TEST(SupplyTripTest, ATripCostsTheWalksAndTheWorkForAllThatIsWantedWithHarvestedGoodsAFifthCheaper) {
		struct Case {
			const char*	 name;
			SupplySource source;
			float		 meters;
			float		 wanted;
			float		 seconds;
		};
		for (const Case& row : {
				 Case{"one of a pile of 4", pileOf(4.0F), 20.0F, 1.0F, 984.0F},
				 Case{"all of a pile of 4", pileOf(4.0F), 20.0F, 4.0F, 984.0F},
				 Case{"one cut of a bush", kWoodyBush, 5.0F, 1.0F, 540.0F},
				 Case{"two cuts of a bush", kWoodyBush, 5.0F, 2.0F, 780.0F},
				 Case{"four cuts of a bush, one walk", kWoodyBush, 5.0F, 4.0F, 1260.0F},
				 Case{"one Stick 5 km off", pileOf(1.0F), 5000.0F, 1.0F, 240024.0F},
				 Case{"one Stick 5 km off with four wanted", pileOf(1.0F), 5000.0F, 4.0F, 600096.0F},
				 Case{"four from a bush beside him", kWoodyBush, 1.0F, 4.0F, 1020.0F},
				 Case{"one loose Wood with four wanted", pileOf(1.0F), 5.0F, 4.0F, 696.0F},
				 Case{"a felled tree", kTree, 20.0F, 4.0F, 12000.0F},
				 Case{"one loose with four wanted", pileOf(1.0F), 20.0F, 4.0F, 2496.0F},
				 Case{"four loose a little farther", pileOf(4.0F), 30.0F, 4.0F, 1464.0F},
				 Case{"a bush 50 m off", kWoodyBush, 50.0F, 4.0F, 3960.0F},
				 Case{"a pile 120 m off", pileOf(4.0F), 120.0F, 4.0F, 5784.0F},
			 }) {
			EXPECT_NEAR(tripCostSeconds(outAndBack(row.source, row.meters, row.wanted)), row.seconds, row.seconds * 1.0e-5F) << row.name;
			EXPECT_NEAR(tripCostPerUnit(outAndBack(row.source, row.meters, row.wanted)), row.seconds / row.wanted, row.seconds * 1.0e-5F)
				<< row.name;
		}
	}

	// The owner's "small bias": against a bush 5 m off with one Stick wanted, the lean reaches a pile about 2 m farther out.
	TEST(SupplyTripTest, TheLeanTurnsOnlyACloseCall) {
		const float bush = tripCostSeconds(outAndBack(kWoodyBush, 5.0F, 1.0F));
		EXPECT_LT(tripCostSeconds(outAndBack(pileOf(4.0F), 10.5F, 1.0F)), bush);
		EXPECT_GT(tripCostSeconds(outAndBack(pileOf(4.0F), 10.5F, 1.0F, 0.0F)), bush);
		EXPECT_GT(tripCostSeconds(outAndBack(pileOf(4.0F), 11.0F, 1.0F)), bush);
	}

	// With goods in hand a source costs what it adds to the walk in: next to nothing on the way, the whole detour behind him.
	// Coming back for it later costs the walk out from the destination and back.
	TEST(SupplyTripTest, WithGoodsInHandASourceCostsWhatItAddsToTheWalkIn) {
		SupplyTrip onTheWay = outAndBack(pileOf(4.0F), 20.0F, 2.0F);
		onTheWay.straightInSeconds = onTheWay.walkToSourceSeconds + onTheWay.walkInSeconds;
		EXPECT_FLOAT_EQ(tripCostSeconds(onTheWay), 24.0F);
		SupplyTrip behindHim = onTheWay;
		behindHim.straightInSeconds = 0.5F * onTheWay.walkInSeconds;
		EXPECT_FLOAT_EQ(tripCostSeconds(behindHim), (600.0F + 30.0F + 600.0F - 300.0F) * 0.8F);
		EXPECT_FLOAT_EQ(tripCostPerUnit(returnTrip(onTheWay, 4.0F)), (600.0F + 30.0F + 600.0F) * 0.8F / 4.0F);
	}

	// He walks to a tool once, however many sources fill the trip, and goods in hand are walked in before he goes for one.
	TEST(SupplyTripTest, TheWalkForAToolCountsOnceAndGoodsInHandGoInBeforeIt) {
		SupplyTrip byWayOfTheTool = outAndBack(kWoodyBush, 20.0F, 8.0F);
		const float held = tripCostSeconds(byWayOfTheTool);
		const float later = tripCostPerUnit(returnTrip(byWayOfTheTool, 8.0F));
		byWayOfTheTool.walkToToolSeconds = 900.0F;
		EXPECT_FLOAT_EQ(tripCostSeconds(byWayOfTheTool), held + 900.0F);
		EXPECT_FLOAT_EQ(tripCostPerUnit(returnTrip(byWayOfTheTool, 8.0F)), later);
	}

	// What a source adds is walking alone, by way of its tool, however many like it would fill the trip or long it takes.
	TEST(SupplyTripTest, ASourceJoinsTheLoadByTheWalkItAdds) {
		SupplyTrip trip = outAndBack(kWoodyBush, 20.0F, 8.0F);
		EXPECT_TRUE(joinsLoad(trip)) << "with no limit any does";
		trip.straightInSeconds = 300.0F;
		trip.mostAddedSeconds = 900.0F;
		EXPECT_TRUE(joinsLoad(trip));
		trip.walkToToolSeconds = 30.0F;
		EXPECT_FALSE(joinsLoad(trip));
		EXPECT_TRUE(joinsLoad(trip, 30.0F));
		EXPECT_TRUE(joinsLoad(returnTrip(trip, 8.0F))) << "coming back, he holds nothing to add to";
	}

	// The margin is worth its walk to the source, so it counts as often as that walk does.
	TEST(SupplyTripTest, TheMarginMakesASourceThatMuchNearer) {
		SupplyTrip nearer = outAndBack(pileOf(1.0F), 20.0F, 4.0F);
		nearer.walkToSourceSeconds -= 300.0F;
		EXPECT_FLOAT_EQ(tripCostSeconds(outAndBack(pileOf(1.0F), 20.0F, 4.0F), 300.0F), tripCostSeconds(nearer));
	}

	// With the source at the destination, going now and coming back for it cost the same a unit, whatever he stands to walk:
	// the detour is nothing, and rounding does not decide.
	TEST(SupplyTripTest, ASourceAtTheDestinationCostsNoMoreNowThanLater) {
		for (int step = 1; step <= 400; ++step) {
			const float walk = static_cast<float>(step) * 7.3F;
			const float work = static_cast<float>(step % 37) * 11.7F + 0.1F;
			for (const float wanted : {1.0F, 3.0F, 7.0F}) {
				const SupplyTrip now{
					.source = {.perTake = 1.0F, .takeSeconds = work, .harvested = false},
					.walkToSourceSeconds = walk,
					.straightInSeconds = walk,
					.wanted = wanted
				};
				EXPECT_TRUE(costsNoMore(tripCostPerUnit(now), tripCostPerUnit(returnTrip(now, wanted)))) << walk << ", " << work;
			}
		}
		EXPECT_FALSE(costsNoMore(101.0F, 100.0F)) << "the slack hides no real difference";
	}

} // namespace queries::test
