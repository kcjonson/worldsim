// NeedLevels: the shipped human's need entries give the levels, drains, and mood costs the hand-written list and
// needs.xml gave, and each thing the sim's fixed list of needs cannot take is refused with its exact text.

#include "NeedLevels.h"

#include "ShippedConfig.test.h"
#include "SyntheticEntries.test.h"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

namespace ecs::test {

	namespace {

		struct NeedValues {
			NeedType need;
			float	 seek;
			float	 urgent;
			float	 critical;
			float	 drainPerGameMinute;
			float	 moodCost;
		};

		/// Every need's values before the need entries: thresholds and costs as needs.xml gave them, drains as the
		/// literals in Needs.cpp did.
		constexpr std::array<NeedValues, static_cast<std::size_t>(NeedType::Count)> kCarriedOver = {{
			{NeedType::Hunger, 50.0F, 25.0F, 10.0F, 0.08F, 25.0F},
			{NeedType::Thirst, 50.0F, 25.0F, 10.0F, 0.12F, 25.0F},
			{NeedType::Energy, 30.0F, 20.0F, 10.0F, 0.05F, 20.0F},
			{NeedType::Bladder, 30.0F, 20.0F, 10.0F, 0.03F, 10.0F},
			{NeedType::Digestion, 30.0F, 20.0F, 10.0F, 0.02F, 10.0F},
			{NeedType::Hygiene, 40.0F, 25.0F, 15.0F, 0.015F, 15.0F},
			{NeedType::Recreation, 30.0F, 20.0F, 10.0F, 0.01F, 15.0F},
			{NeedType::Temperature, 40.0F, 25.0F, 15.0F, 0.0F, 60.0F},
		}};

		/// A behavior bringing the eight needs the sim tracks, temperature set by its provider.
		constexpr const char* kEveryNeed = R"(<behavior id="living">
  <need id="hunger" label="Hunger" seek="60" urgent="30" critical="5"><drains perGameMinute="0.5"/></need>
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.12"/></need>
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10"><drains perGameMinute="0.05"/></need>
  <need id="bladder" label="Bladder" seek="30" urgent="20" critical="10"><drains perGameMinute="0.03"/></need>
  <need id="digestion" label="Digestion" seek="30" urgent="20" critical="10"><drains perGameMinute="0.02"/></need>
  <need id="hygiene" label="Hygiene" seek="40" urgent="25" critical="15"><drains perGameMinute="0.015"/></need>
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>
  <need id="temperature" label="Temperature" seek="40" urgent="25" critical="15"><setBy provider="thermal_comfort"/></need>
</behavior>)";

		std::string creature(const std::string& name, const std::string& block) {
			return "<AssetDefinitions><AssetDef><defName>" + name + "</defName><assetType>simple</assetType>" + block +
				   "</AssetDef></AssetDefinitions>";
		}

	} // namespace

	TEST(NeedLevels, TheShippedHumanCarriesOverEveryLevelDrainAndMoodCost) {
		const NeedLevels&	 levels = testing::shippedNeedLevels();
		const NeedsComponent spawned = testing::shippedNeeds();
		for (const NeedValues& expected : kCarriedOver) {
			const char* name = needLabel(expected.need);
			EXPECT_EQ(levels.thresholdsOf(expected.need), (NeedLevels::Thresholds{expected.seek, expected.urgent, expected.critical})) << name;
			EXPECT_EQ(levels.drainOf(expected.need), expected.drainPerGameMinute) << name;
			EXPECT_EQ(levels.moodCostOf(expected.need), expected.moodCost) << name;

			const Need& need = spawned.get(expected.need);
			EXPECT_EQ(need.value, 100.0F) << name;
			EXPECT_EQ(need.decayRate, expected.drainPerGameMinute) << name;
			EXPECT_EQ(need.seekThreshold, expected.seek) << name;
			EXPECT_EQ(need.urgentThreshold, expected.urgent) << name;
			EXPECT_EQ(need.criticalThreshold, expected.critical) << name;
			EXPECT_EQ(need.moodCost, expected.moodCost) << name;
		}
		EXPECT_EQ(
			unansweredNeedProviders(testing::shippedEntries(), "Human"),
			std::vector<std::string>{
				"[creatures] Human: need \"temperature\" is set by the provider \"thermal_comfort\", which nothing answers, so it holds at "
				"full"
			}
		);
	}

	TEST(NeedLevels, ACreatureWithNoMoodCostsNoMoodAndAProviderSetNeedDoesNotDrain) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		entries.write("behaviors/test/living.xml", kEveryNeed);
		entries.write("creatures/Beast/Beast.xml", creature("Beast", R"(<creature mood="false"><behavior id="test/living"/></creature>)"));
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		EXPECT_EQ(levels.load(loaded.library, "Beast"), std::vector<std::string>{});
		EXPECT_EQ(levels.thresholdsOf(NeedType::Hunger), (NeedLevels::Thresholds{60.0F, 30.0F, 5.0F}));
		EXPECT_EQ(levels.drainOf(NeedType::Hunger), 0.5F);
		EXPECT_EQ(levels.drainOf(NeedType::Temperature), 0.0F);
		for (std::size_t index = 0; index < static_cast<std::size_t>(NeedType::Count); ++index) {
			EXPECT_EQ(levels.moodCostOf(static_cast<NeedType>(index)), 0.0F) << kNeedLabels[index];
		}

		EXPECT_EQ(
			levels.load(loaded.library, "Human"),
			std::vector<std::string>{"[creatures] Human: no creature of that name loaded, and the sim builds its needs from it"}
		);
		EXPECT_EQ(levels.drainOf(NeedType::Hunger), 0.5F) << "a failed load keeps what was loaded";
	}

	TEST(NeedLevels, WhatTheFixedListCannotTakeIsRefusedNamingTheCreatureAndTheNeed) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		entries.write(
			"behaviors/test/living.xml",
			R"xml(<behavior id="living">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.08"><rate when="current_task(work)" multiply="1.5"/></drains>
  </need>
  <need id="mojo" label="Mojo" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.12"/></need>
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10"><drains perGameMinute="0.05"/></need>
  <need id="bladder" label="Bladder" seek="30" urgent="20" critical="10"><drains perGameMinute="0.03"/></need>
  <need id="digestion" label="Digestion" seek="30" urgent="20" critical="10"><drains perGameMinute="0.02"/></need>
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>
</behavior>)xml"
		);
		entries.write("creatures/Beast/Beast.xml", creature("Beast", R"(<creature mood="false"><behavior id="test/living"/></creature>)"));
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		EXPECT_EQ(
			levels.load(loaded.library, "Beast"),
			(std::vector<std::string>{
				"[creatures] Beast: need \"hunger\" <drains> has <rate> rows, which the sim does not evaluate",
				"[creatures] Beast: need \"mojo\" is no need the sim tracks",
				"[creatures] Beast: has no need \"hygiene\", which the sim tracks for every colonist",
				"[creatures] Beast: has no need \"temperature\", which the sim tracks for every colonist",
			})
		);
		EXPECT_EQ(levels.drainOf(NeedType::Thirst), 0.0F) << "nothing is kept when there are errors";
	}

} // namespace ecs::test
