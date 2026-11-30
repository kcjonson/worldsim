// NeedLevels: the shipped human's levels, drains, and mood costs, value for value, each thing a creature's need list
// cannot take refused with its exact text, and a mod's need added to humans.

#include "NeedLevels.h"

#include "ColonistRules.h"
#include "ShippedConfig.test.h"
#include "SyntheticEntries.test.h"
#include "World.h"
#include "components/Mood.h"

#include <assets/MoodConfig.h>
#include <conditions/ConditionVocabulary.h>

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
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

		/// The shipped human's needs. A change to a shipped need's value changes play, and this table with it.
		constexpr std::array<NeedValues, static_cast<std::size_t>(NeedType::Count)> kShippedHumanNeeds = {{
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

		/// The list's need of type `type`; the creature has it.
		const NeedLevel& levelOf(const NeedLevels& levels, NeedType type) {
			const auto found = std::ranges::find(levels.needs(), type, &NeedLevel::type);
			EXPECT_NE(found, levels.needs().end()) << needIdOf(type);
			return *found;
		}

	} // namespace

	TEST(NeedLevels, TheShippedHumansLevelsDrainsAndMoodCostsAreExact) {
		const NeedLevels&	 levels = testing::shippedNeedLevels();
		EXPECT_TRUE(levels.loaded());
		EXPECT_FALSE(NeedLevels{}.loaded());
		const NeedsComponent spawned = testing::shippedNeeds();
		for (const NeedValues& expected : kShippedHumanNeeds) {
			const std::string name = needIdOf(expected.need);
			EXPECT_EQ(levelOf(levels, expected.need).thresholds, (NeedLevels::Thresholds{expected.seek, expected.urgent, expected.critical})) << name;
			EXPECT_EQ(levelOf(levels, expected.need).drain, expected.drainPerGameMinute) << name;
			EXPECT_EQ(levelOf(levels, expected.need).moodCost, expected.moodCost) << name;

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
		EXPECT_EQ(levelOf(levels, NeedType::Hunger).thresholds, (NeedLevels::Thresholds{60.0F, 30.0F, 5.0F}));
		EXPECT_EQ(levelOf(levels, NeedType::Hunger).drain, 0.5F);
		EXPECT_EQ(levelOf(levels, NeedType::Temperature).drain, 0.0F);
		for (const NeedLevel& need : levels.needs()) {
			EXPECT_EQ(need.moodCost, 0.0F) << need.name;
		}

		EXPECT_EQ(
			levels.load(loaded.library, "Human"),
			std::vector<std::string>{"[creatures] Human: no creature of that name loaded, and the sim builds its needs from it"}
		);
		EXPECT_EQ(levelOf(levels, NeedType::Hunger).drain, 0.5F) << "a failed load keeps what was loaded";
	}

	TEST(NeedLevels, WhatTheListCannotTakeIsRefusedNamingTheCreatureAndTheNeed) {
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

		// A need the hand-written code does not name (mojo), or one it names but does not act on (temperature), may be
		// there or not; a need it meets for every colonist may not be missing.
		NeedLevels levels;
		EXPECT_EQ(
			levels.load(loaded.library, "Beast"),
			(std::vector<std::string>{
				"[creatures] Beast: need \"hunger\" <drains> has <rate> rows, which the sim does not evaluate",
				"[creatures] Beast: has no need \"hygiene\", which the hand-written needs code meets for every colonist",
			})
		);
		EXPECT_FALSE(levels.loaded()) << "nothing is kept when there are errors";
	}

	TEST(NeedLevels, ACreatureHoldsAtMostSixteenNeeds) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		std::string						 many = R"(<behavior id="many">)";
		for (std::size_t index = 0; index < kNeedCapacity - 7; ++index) {
			many += R"(<need id="extra)" + std::to_string(index) + R"(" label="Extra" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>)";
		}
		entries.write("behaviors/test/living.xml", kEveryNeed);
		entries.write("behaviors/test/many.xml", many + "</behavior>");
		entries.write(
			"creatures/Beast/Beast.xml",
			creature("Beast", R"(<creature mood="false"><behavior id="test/living"/><behavior id="test/many"/></creature>)")
		);
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		EXPECT_EQ(
			levels.load(loaded.library, "Beast"),
			std::vector<std::string>{"[creatures] Beast: has 17 needs, and a creature holds at most 16"}
		);
		EXPECT_FALSE(levels.loaded());
	}

	// A mod's behavior brings a need, and a creature file adds it to humans with its mood cost: every human has it after
	// the shipped eight, it drains, it costs mood, and conditions read it by its id.
	TEST(NeedLevels, AModFolderAddsANeedToHumans) {
		const testing::SyntheticEntries entries(
			"need-levels",
			testing::SyntheticEntryOptions{
				.definitions = testing::SyntheticDefinitions::Shipped,
				.shippedFolders = {"behaviors", "actions"},
				.creatures = {"Human"},
			}
		);
		std::filesystem::create_directories(entries.root() / "creatures");
		std::filesystem::copy(testing::repoHuman(), entries.root() / "creatures" / "Human", std::filesystem::copy_options::recursive);
		entries.write(
			"behaviors/stargazers/stargazing.xml",
			R"xml(<behavior id="stargazing" label="Stargazing">
  <need id="wonder" label="Wonder" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/></need>
</behavior>)xml"
		);
		entries.write(
			"creatures/Human/stargazers.xml",
			R"xml(<creature><behavior id="stargazers/stargazing"/><moodCost need="wonder" cost="12"/></creature>)xml"
		);
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		ASSERT_EQ(levels.load(loaded.library, "Human"), std::vector<std::string>{});
		ASSERT_EQ(levels.needs().size(), kNeedTypeCount + 1);
		for (const NeedValues& shipped : kShippedHumanNeeds) {
			EXPECT_EQ(levels.needs()[static_cast<std::size_t>(shipped.need)].type, shipped.need) << "the shipped eight keep their order";
		}
		const NeedLevel& wonder = levels.needs().back();
		EXPECT_EQ(wonder.name, "wonder");
		EXPECT_EQ(wonder.label, "Wonder");
		EXPECT_EQ(wonder.type, NeedType::Count) << "the hand-written needs code names no mod's need";
		EXPECT_EQ(wonder.thresholds, (NeedLevels::Thresholds{40.0F, 20.0F, 5.0F}));
		EXPECT_EQ(wonder.drain, 0.02F);
		EXPECT_EQ(wonder.moodCost, 12.0F);

		World				  world;
		const EntityID		  human = world.createEntity();
		NeedsComponent&		  needs = world.addComponent<NeedsComponent>(human, NeedsComponent(levels));
		const std::size_t	  slot = kNeedTypeCount;
		ASSERT_EQ(needs.all().size(), kNeedTypeCount + 1);
		EXPECT_EQ(needs.slotOf("wonder"), slot);
		EXPECT_EQ(needs.labelOf(slot), "Wonder");
		needs.at(slot).decay(100.0F);
		EXPECT_FLOAT_EQ(needs.at(slot).value, 98.0F) << "it drains at its own rate";

		needs.at(slot).value = 0.0F;
		const NeedContributions costs =
			needMoodContributions(needs, assets::NeedPenaltyCurve{.comfortable = 60.0F, .warning = 30.0F, .penaltyAtWarning = 0.3F});
		EXPECT_EQ(costs[slot], -12.0F) << "at 0 it takes its whole mood cost";

		conditions::ConditionVocabulary		  vocabulary;
		std::vector<assets::ConditionKindDef> kinds;
		ASSERT_EQ(
			loadConditionVocabulary(vocabulary, kinds, testing::repoConfig() / "conditions", testing::shippedTraits(), {}, loaded.library.needIds),
			std::vector<std::string>{}
		);
		const conditions::ParseResult parsed = vocabulary.parse("need(wonder) < 5");
		ASSERT_TRUE(parsed.ok()) << parsed.error->describe();
		EXPECT_EQ(vocabulary.evaluate(parsed.condition, {.world = world, .colonist = human}), conditions::Truth::True);
	}

} // namespace ecs::test
