#include "scenes/game/dev/SimulationJson.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {

	using nlohmann::json;

	TEST(SimulationJsonTest, CostsAreEachUpdatesAndEachMovers) {
		ecs::SystemCost decisions{
			.name = "AIDecision",
			.updates = 4,
			.updateMilliseconds = 2.0,
			.longestUpdateMilliseconds = 1.5,
			.endTickMilliseconds = 0.4,
			.colonists = {.visits = 8, .milliseconds = 1.6},
			.animals = {}
		};
		const json view = json::parse(world_sim::costJson({decisions}, {}, {.colonists = 2, .animals = 0}, true));
		EXPECT_EQ(view["colonists"], 2);
		EXPECT_EQ(view["timesMovers"], true);
		const json& system = view["systems"][0];
		EXPECT_EQ(system["name"], "AIDecision");
		EXPECT_DOUBLE_EQ(system["microsecondsEach"], 500.0);
		EXPECT_DOUBLE_EQ(system["endTickMicrosecondsEach"], 100.0);
		EXPECT_DOUBLE_EQ(system["longestMicroseconds"], 1500.0);
		EXPECT_DOUBLE_EQ(system["colonists"]["microsecondsEach"], 200.0);
		EXPECT_FALSE(system.contains("animals"));
		EXPECT_FALSE(view.contains("sight"));
	}

	TEST(SimulationJsonTest, SightIsEachPasses) {
		ecs::SightCounts sight{.passes = 4, .looks = 12, .stoodStill = 8, .unchanged = 2, .milliseconds = 2.0, .countingMilliseconds = 0.4};
		sight.of(ecs::SightPart::Index) = 1.0;
		const json view = json::parse(world_sim::costJson({}, sight, {}, true))["sight"];
		EXPECT_EQ(view["passes"], 4);
		EXPECT_DOUBLE_EQ(view["looksEach"], 3.0);
		EXPECT_DOUBLE_EQ(view["stoodStillEach"], 2.0);
		EXPECT_DOUBLE_EQ(view["unchangedEach"], 0.5);
		EXPECT_DOUBLE_EQ(view["microsecondsEach"], 500.0);
		EXPECT_DOUBLE_EQ(view["countingMicrosecondsEach"], 100.0);
		EXPECT_EQ(view["parts"].size(), ecs::kSightPartNames.size());
		EXPECT_DOUBLE_EQ(view["parts"]["index"], 250.0);
	}

	TEST(SimulationJsonTest, DecisionsAreByCauseWithTheOnesNobodyHadLeftOut) {
		ecs::DecisionCounts counts;
		counts.of(ecs::MoverKind::Colonist, ecs::DecisionCause::ActionRunning) = {.made = 60, .changed = 1, .milliseconds = 0.5};
		counts.of(ecs::MoverKind::Colonist, ecs::DecisionCause::NoTask) = {.made = 2, .changed = 2, .milliseconds = 0.0};
		counts.countClaimIndexBuild();
		counts.countClaimIndexBuild();
		const json view = json::parse(world_sim::decisionsJson(counts));
		EXPECT_EQ(view["colonists"]["total"]["made"], 62);
		EXPECT_EQ(view["colonists"]["total"]["changed"], 3);
		EXPECT_EQ(view["colonists"]["causes"].size(), 2U);
		EXPECT_EQ(view["colonists"]["causes"]["actionRunning"]["made"], 60);
		EXPECT_EQ(view["animals"]["total"]["made"], 0);
		EXPECT_EQ(view["claimIndexBuilds"], 2);
	}

	TEST(SimulationJsonTest, AChecksumIsWholeHexadecimalByPart) {
		ecs::SimulationChecksum sum;
		sum.of(ecs::ChecksumPart::Needs) = 0xFEDCBA9876543210ULL;
		sum.of(ecs::ChecksumPart::Goals) = 0x1FULL;
		const json view = json::parse(world_sim::checksumJson(sum));
		EXPECT_EQ(view.size(), ecs::kChecksumParts);
		EXPECT_EQ(view["needs"], "fedcba9876543210");
		EXPECT_EQ(view["goals"], "000000000000001f");
	}

} // namespace
