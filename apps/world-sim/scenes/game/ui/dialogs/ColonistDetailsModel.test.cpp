// The dossier's Bio tendency rows: which readings are named, their order, and how each says how often he picked it lately.

#include "ColonistDetailsModel.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace world_sim::test {

	namespace {
		using Reading = ecs::AIDecisionSystem::AffinityReading;

		const std::string kBehavior = "human/test";
		const std::string kHoards = "Hoards";
		const std::string kMopes = "Mopes";
		const std::string kVents = "Vents";
		const std::string kSnipes = "Snipes";

		Reading named(const std::string& tendency, float affinity, uint32_t picks) {
			return {.behavior = &kBehavior, .affinity = affinity, .baseline = 1.0F, .tendency = &tendency, .recentPicks = picks};
		}
	} // namespace

	// No picks in the last 15 days says nothing, one says "once", more say how many.
	TEST(ColonistDetailsModelTest, ATendencySaysHowOftenHePickedItInTheLastFifteenDays) {
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kHoards, 2.4F, 0), named(kMopes, 2.3F, 1), named(kVents, 2.2F, 2)});
		EXPECT_EQ(
			lines,
			(std::vector<TendencyLine>{
				{.name = "Hoards", .earned = ""},
				{.name = "Mopes", .earned = "once in the last 15 days"},
				{.name = "Vents", .earned = "2 times in the last 15 days"},
			})
		);
	}

	// A reading with no tendency name is no row; the rest go higher affinity first, equal ones in the readings' order.
	TEST(ColonistDetailsModelTest, OnlyNamedReadingsAreRowsStrongestFirstAndEqualOnesInOrder) {
		Reading unnamed = named(kHoards, 2.9F, 3);
		unnamed.tendency = nullptr;
		const std::vector<TendencyLine> lines =
			ColonistDetailsModel::tendencyLinesOf({named(kMopes, 2.05F, 7), unnamed, named(kVents, 2.6F, 4), named(kSnipes, 2.05F, 7)});
		ASSERT_EQ(lines.size(), 3U) << "the unnamed reading is dropped";
		EXPECT_EQ(lines[0].name, "Vents");
		EXPECT_EQ(lines[1].name, "Mopes") << "equal to Snipes, and before it in the readings";
		EXPECT_EQ(lines[2].name, "Snipes");
	}

} // namespace world_sim::test
