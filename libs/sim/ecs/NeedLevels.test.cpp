// NeedLevels: the shipped human's levels, drains, and mood costs, value for value, each thing a creature's need list
// cannot take refused with its exact text, and a mod's need added to humans.

#include "NeedLevels.h"

#include "ChainEntries.h"
#include "ClaimIndex.h"
#include "ColonistRules.h"
#include "ShippedConfig.test.h"
#include "SyntheticEntries.test.h"
#include "World.h"
#include "components/Mood.h"
#include "systems/MoodSystem.h"
#include "systems/NeedsDecaySystem.h"
#include "systems/TimeSystem.h"

#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>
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
			const std::vector<NeedLevel>& list = levels.shared()->needs;
			const auto					  found = std::ranges::find(list, type, &NeedLevel::type);
			EXPECT_NE(found, list.end()) << needIdOf(type);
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
		for (const NeedLevel& need : levels.shared()->needs) {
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

	// Sixteen needs, hygiene last: its slot is the mask's top bit, and the claim index files a hygiene task's holder under it.
	TEST(NeedLevels, ACreatureOfSixteenNeedsUsesEverySlot) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		std::string						 more = R"(<behavior id="more">)";
		for (std::size_t index = 0; index < kNeedCapacity - kNeedTypeCount; ++index) {
			more += R"(<need id="extra)" + std::to_string(index) + R"(" label="Extra" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>)";
		}
		std::string living(kEveryNeed);
		const std::string hygiene = R"(  <need id="hygiene" label="Hygiene" seek="40" urgent="25" critical="15"><drains perGameMinute="0.015"/></need>
)";
		living.erase(living.find(hygiene), hygiene.size());
		living.insert(living.find("</behavior>"), hygiene);
		entries.write("behaviors/test/more.xml", more + "</behavior>");
		entries.write("behaviors/test/living.xml", living);
		entries.write(
			"creatures/Beast/Beast.xml",
			creature("Beast", R"(<creature mood="false"><behavior id="test/more"/><behavior id="test/living"/></creature>)")
		);
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		ASSERT_EQ(levels.load(loaded.library, "Beast"), std::vector<std::string>{});
		const std::size_t last = kNeedCapacity - 1;
		World			  world;
		const EntityID	  beast = world.createEntity();
		NeedsComponent&	  needs = world.addComponent<NeedsComponent>(beast, NeedsComponent(levels));
		ASSERT_EQ(needs.all().size(), kNeedCapacity);
		EXPECT_EQ(needs.nameOf(last), "hygiene");
		EXPECT_EQ(needs.slotOf(NeedType::Hygiene), last);
		needs.get(NeedType::Hygiene).value = 5.0F;
		EXPECT_TRUE(needs.at(last).isCritical()) << "written through the need type, read through the slot";

		Task& washing = world.addComponent<Task>(beast);
		washing.type = TaskType::FulfillNeed;
		washing.needToFulfill = NeedType::Hygiene;
		washing.instanceId = 1;
		const uint8_t idle = assets::PriorityConfig::Get().decisionRungs().idle;
		washing.priorityTier = static_cast<uint8_t>(idle == 0 ? 1 : 0);
		ASSERT_TRUE(washing.claims.push(Claim::use(TargetKind::WorldKey, 7)));
		ClaimIndex claims;
		claims.rebuild(world);
		const std::optional<ClaimHolder> holder = claims.useHolder({.kind = TargetKind::WorldKey, .key = 7}, {});
		ASSERT_TRUE(holder.has_value());
		EXPECT_EQ(holder->needs, NeedMask{0x8000}) << "the last slot is the mask's top bit";
	}

	// A need the hand-written needs code names but does not meet may be missing.
	TEST(NeedLevels, ACreatureWithoutTemperatureLoads) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		std::string						 living(kEveryNeed);
		living.erase(living.find("  <need id=\"temperature\""), living.find("</behavior>") - living.find("  <need id=\"temperature\""));
		entries.write("behaviors/test/living.xml", living);
		entries.write("creatures/Beast/Beast.xml", creature("Beast", R"(<creature mood="false"><behavior id="test/living"/></creature>)"));
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		NeedLevels levels;
		EXPECT_EQ(levels.load(loaded.library, "Beast"), std::vector<std::string>{});
		const NeedsComponent needs(levels);
		EXPECT_EQ(needs.all().size(), kNeedTypeCount - 1);
		EXPECT_EQ(needs.slotOf(NeedType::Temperature), std::nullopt);
		EXPECT_EQ(needs.bitOf(NeedType::Temperature), NeedMask{0});
		EXPECT_EQ(needs.bitOf(NeedType::Count), NeedMask{0});
	}

	// A mod's behavior brings a need with a chain whose action restores it, and a creature file adds it to humans with its
	// mood cost: it loads, every human has it after the shipped eight, the running systems drain it and cost mood for it,
	// and conditions read it by its id.
	TEST(NeedLevels, AModFolderAddsANeedToHumans) {
		const testing::SyntheticEntries entries(
			"need-levels",
			testing::SyntheticEntryOptions{
				.definitions = testing::SyntheticDefinitions::Shipped,
				.shippedFolders = {"behaviors", "actions"},
				.creatures = {"Human"},
			}
		);
		// The loader reads no `<creature for="Human">` file from a mod's own folder, so the creature file stands in for one
		// in a copy of the human's folder; the behavior sits in the mod's own behavior folder.
		std::filesystem::create_directories(entries.root() / "creatures");
		std::filesystem::copy(testing::repoHuman(), entries.root() / "creatures" / "Human", std::filesystem::copy_options::recursive);
		entries.write(
			"behaviors/stargazers/stargazing.xml",
			R"xml(<behavior id="stargazing" label="Stargazing">
  <need id="wonder" label="Wonder" seek="40" urgent="20" critical="5"><drains perGameMinute="0.02"/><satisfiedBy chain="gaze"/></need>
  <chain id="gaze"><go query="open_sky"/><do action="gaze"/></chain>
  <query id="open_sky" pick="weighted">
    <from place="around" radius="20" count="4"/><exclude fact="distance" above="20"/><weigh fact="distance" by="-0.1"/>
  </query>
  <action id="gaze" seconds="60" hands="any" interruptable="true" pays="along"><restore need="wonder" amount="30"/></action>
</behavior>)xml"
		);
		entries.write(
			"creatures/Human/stargazers.xml",
			R"xml(<creature><behavior id="stargazers/stargazing"/><moodCost need="wonder" cost="12"/></creature>)xml"
		);
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		ASSERT_EQ(actions.errors, std::vector<std::string>{}) << "an action may restore a mod's need";
		EXPECT_EQ(resolveChainEntries(loaded.library, actions.actions, nullptr).errors, std::vector<std::string>{});
		const ActionValues& gaze = actions.actions.of(loaded.library.findAction("stargazers/gaze"));
		ASSERT_EQ(gaze.effects.size(), 1U);
		EXPECT_EQ(std::get<RestoreRow>(gaze.effects[0]).need, loaded.library.findNeed("wonder"));

		NeedLevels levels;
		ASSERT_EQ(levels.load(loaded.library, "Human"), std::vector<std::string>{});
		const std::vector<NeedLevel>& list = levels.shared()->needs;
		ASSERT_EQ(list.size(), kNeedTypeCount + 1);
		for (const NeedValues& shipped : kShippedHumanNeeds) {
			EXPECT_EQ(list[static_cast<std::size_t>(shipped.need)].type, shipped.need) << "the shipped eight keep their order";
		}
		const NeedLevel& wonder = list.back();
		EXPECT_EQ(wonder.name, "wonder");
		EXPECT_EQ(wonder.label, "Wonder");
		EXPECT_EQ(wonder.type, NeedType::Count) << "the hand-written needs code names no mod's need";
		EXPECT_EQ(wonder.thresholds, (NeedLevels::Thresholds{40.0F, 20.0F, 5.0F}));
		EXPECT_EQ(wonder.drain, 0.02F);
		EXPECT_EQ(wonder.moodCost, 12.0F);

		assets::MoodConfig moodConfig;
		ASSERT_TRUE(moodConfig.loadFromFile(testing::repoHuman(), "mood.xml"));
		World				   world;
		const TimeSystem&	   time = world.registerSystem<TimeSystem>();
		world.registerSystem<NeedsDecaySystem>();
		world.registerSystem<MoodSystem>(moodConfig);
		const EntityID	  human = world.createEntity();
		const std::size_t slot = kNeedTypeCount;
		world.addComponent<NeedsComponent>(human, NeedsComponent(levels));
		const auto needs = [&]() -> NeedsComponent& { return *world.getComponent<NeedsComponent>(human); };
		ASSERT_EQ(needs().all().size(), kNeedTypeCount + 1);
		NeedSlots modNeeds;
		modNeeds.wire(loaded.library.needIds);
		EXPECT_EQ(modNeeds.slotOf(needs(), loaded.library.findNeed("wonder").value()), slot);
		EXPECT_EQ(needs().labelOf(slot), "Wonder");

		const float gameMinutes = 10.0F * time.effectiveTimeScale();
		world.update(10.0F);
		EXPECT_FLOAT_EQ(needs().at(slot).value, 100.0F - (0.02F * gameMinutes)) << "NeedsDecaySystem drains it at its own rate";

		needs().at(slot).value = 0.0F;
		world.update(0.0F);
		const Mood& mood = *world.getComponent<Mood>(human);
		EXPECT_FLOAT_EQ(mood.needContributions[slot], -12.0F) << "MoodSystem takes its whole mood cost at 0";
		EXPECT_EQ(mood.cause, (MoodCause{.kind = MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(slot)}));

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
