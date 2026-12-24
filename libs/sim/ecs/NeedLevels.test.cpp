// NeedLevels: the shipped human's levels, drains, and mood costs, value for value, each thing a creature's need list
// cannot take refused with its exact text, a drain's rate rows as the decay applies them, and a mod's need added to humans.

#include "NeedLevels.h"
#include "PlaceKeys.test.h"

#include "ActionEntries.h"
#include "ChainEntries.h"
#include "ClaimIndex.h"
#include "ColonistRules.h"
#include "ShippedConfig.test.h"
#include "SyntheticEntries.test.h"
#include "World.h"
#include "components/Action.h"
#include "components/Mood.h"
#include "systems/MoodSystem.h"
#include "systems/NeedsDecaySystem.h"
#include "systems/TimeSystem.h"

#include <assets/MoodConfig.h>
#include <assets/PriorityConfig.h>
#include <conditions/ConditionVocabulary.h>
#include <conditions/RowConditions.h>

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

namespace ecs::test {

	namespace {

		struct NeedValues {
			const char* need;
			float		seek;
			float		urgent;
			float		critical;
			float		drainPerGameMinute;
			float		moodCost;
			/// What its drain is multiplied by while he sleeps.
			float asleepMultiply;
		};

		/// The shipped human's needs, in its list's order. A change to a shipped need's value changes play, and this table
		/// with it.
		constexpr std::array<NeedValues, 8> kShippedHumanNeeds = {{
			{"hunger", 50.0F, 25.0F, 10.0F, 0.08F, 25.0F, 0.5F},
			{"thirst", 50.0F, 25.0F, 10.0F, 0.12F, 25.0F, 0.5F},
			{"energy", 30.0F, 20.0F, 10.0F, 0.073F, 20.0F, 0.0F},
			{"bladder", 30.0F, 20.0F, 10.0F, 0.03F, 10.0F, 0.5F},
			{"digestion", 30.0F, 20.0F, 10.0F, 0.02F, 10.0F, 0.5F},
			{"hygiene", 40.0F, 25.0F, 15.0F, 0.015F, 15.0F, 0.5F},
			{"recreation", 30.0F, 20.0F, 10.0F, 0.01F, 15.0F, 0.0F},
			{"temperature", 40.0F, 25.0F, 15.0F, 0.0F, 60.0F, 1.0F},
		}};

		/// The needs kEveryNeed brings.
		constexpr std::size_t kEveryNeedCount = 8;

		/// A behavior bringing the shipped human's eight needs, temperature set by its provider.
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

		/// The list's need whose id is `needId`; the creature has it.
		const NeedLevel& levelOf(const NeedLevels& levels, std::string_view needId) {
			const std::vector<NeedLevel>& list = levels.shared()->needs;
			const auto					  found = std::ranges::find(list, needId, &NeedLevel::name);
			EXPECT_NE(found, list.end()) << needId;
			return *found;
		}

	} // namespace

	TEST(NeedLevels, TheShippedHumansLevelsDrainsAndMoodCostsAreExact) {
		const NeedLevels&	 levels = testing::shippedNeedLevels();
		EXPECT_TRUE(levels.loaded());
		EXPECT_FALSE(NeedLevels{}.loaded());
		const NeedsComponent spawned = testing::shippedNeeds();
		for (const NeedValues& expected : kShippedHumanNeeds) {
			const std::string name = expected.need;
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
		// A 24-hour body: a colonist who woke rested seeks sleep after about 16 waking hours (game-clock.md).
		const NeedLevel& energy = levelOf(levels, "energy");
		EXPECT_NEAR((100.0F - energy.thresholds[0]) / energy.drain / 60.0F, 16.0F, 0.1F) << "hours awake until he seeks sleep";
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
		EXPECT_EQ(levelOf(levels, "hunger").thresholds, (NeedLevels::Thresholds{60.0F, 30.0F, 5.0F}));
		EXPECT_EQ(levelOf(levels, "hunger").drain, 0.5F);
		EXPECT_EQ(levelOf(levels, "temperature").drain, 0.0F);
		for (const NeedLevel& need : levels.shared()->needs) {
			EXPECT_EQ(need.moodCost, 0.0F) << need.name;
		}

		EXPECT_EQ(
			levels.load(loaded.library, "Human"),
			std::vector<std::string>{"[creatures] Human: no creature of that name loaded, and the sim builds its needs from it"}
		);
		EXPECT_EQ(levelOf(levels, "hunger").drain, 0.5F) << "a failed load keeps what was loaded";
	}

	TEST(NeedLevels, AnyNeedMayBeThereOrNotAndADrainMayHaveRateRows) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		entries.write(
			"behaviors/test/living.xml",
			R"xml(<behavior id="living">
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.12"><rate when="current_task(work)" multiply="1.5"/></drains>
  </need>
  <need id="mojo" label="Mojo" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10"><drains perGameMinute="0.05"/></need>
  <need id="bladder" label="Bladder" seek="30" urgent="20" critical="10"><drains perGameMinute="0.03"/></need>
  <need id="recreation" label="Recreation" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>
</behavior>)xml"
		);
		entries.write("creatures/Beast/Beast.xml", creature("Beast", R"(<creature mood="false"><behavior id="test/living"/></creature>)"));
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		// Any need may be there or not, hunger included: the load requires no need of a creature.
		NeedLevels levels;
		EXPECT_EQ(levels.load(loaded.library, "Beast"), std::vector<std::string>{});
		EXPECT_EQ(levels.shared()->creature, "Beast");
		EXPECT_EQ(levels.shared()->needs.size(), 5U);
		EXPECT_FALSE(NeedsComponent(levels).slotOf("hunger").has_value());
		EXPECT_EQ(levelOf(levels, "thirst").drain, 0.12F) << "the plain rate; the rows are the decay's";
	}

	namespace {

		/// A world with the decay wired to `library`'s rate rows, compiled against a vocabulary of its names, and one creature
		/// of `levels` with an action that is asleep or not.
		struct DecayWorld {
			DecayWorld(const assets::EntryLibrary& library, const NeedLevels& levels) {
				std::vector<assets::ConditionKindDef> kinds;
				// The shipped library's names, which the shipped vocabulary's task groups name, with the library's needs.
				testing::LibraryNames names = testing::LibraryNames::of(testing::shippedEntries());
				names.needIds = library.needIds;
				EXPECT_EQ(
					loadConditionVocabulary(vocabulary, kinds, testing::repoConfig() / "conditions", testing::shippedTraits(), names.names()),
					std::vector<std::string>{}
				);
				conditions::RowConditionsLoad compiled = conditions::compileRowConditions(library, vocabulary);
				EXPECT_EQ(compiled.errors, std::vector<std::string>{});
				rowConditions = std::move(compiled.conditions);
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<NeedsDecaySystem>().setRates(library, rowConditions);
				creature = world.createEntity();
				world.addComponent<NeedsComponent>(creature, NeedsComponent(levels));
				world.addComponent<Action>(creature, Action{});
			}

			void sleeps(bool asleep) { world.getComponent<Action>(creature)->values = asleep ? &sleep : nullptr; }

			/// What each need lost over `seconds` of play.
			std::vector<float> lostOver(float seconds) {
				NeedsComponent& needs = *world.getComponent<NeedsComponent>(creature);
				for (Need& need : needs.all()) {
					need.value = 50.0F;
				}
				world.update(seconds);
				std::vector<float> lost;
				for (const Need& need : needs.all()) {
					lost.push_back(50.0F - need.value);
				}
				return lost;
			}

			[[nodiscard]] float gameMinutes(float seconds) { return seconds * world.getSystem<TimeSystem>().gameTimeScale() / static_cast<float>(kSimulationSecondsPerGameMinute); }

			conditions::ConditionVocabulary vocabulary;
			conditions::RowConditions		rowConditions;
			World							world;
			EntityID						creature = kInvalidEntity;
			ActionValues					sleep{.asleep = true};
		};

	} // namespace

	TEST(NeedLevels, ADrainsRateRowsMultiplyItWhileTheirConditionHolds) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		entries.write(
			"behaviors/test/living.xml",
			R"xml(<behavior id="living">
  <need id="hunger" label="Hunger" seek="50" urgent="25" critical="10"><drains perGameMinute="0.1"/></need>
  <need id="energy" label="Energy" seek="30" urgent="20" critical="10">
    <drains perGameMinute="0.05"><rate when="asleep" multiply="0"/></drains>
  </need>
  <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10">
    <drains perGameMinute="0.2"><rate when="asleep" multiply="0.5"/><rate when="asleep" multiply="0.25"/></drains>
  </need>
</behavior>)xml"
		);
		entries.write("creatures/Beast/Beast.xml", creature("Beast", R"(<creature mood="false"><behavior id="test/living"/></creature>)"));
		const assets::EntryLoad loaded = entries.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		NeedLevels levels;
		ASSERT_EQ(levels.load(loaded.library, "Beast"), std::vector<std::string>{});

		DecayWorld	decay(loaded.library, levels);
		const float minutes = decay.gameMinutes(10.0F);
		decay.sleeps(false);
		std::vector<float> lost = decay.lostOver(10.0F);
		EXPECT_NEAR(lost[0], 0.1F * minutes, 1e-4F) << "hunger, with no rows";
		EXPECT_NEAR(lost[1], 0.05F * minutes, 1e-4F) << "energy drains while he is awake";
		EXPECT_NEAR(lost[2], 0.2F * minutes, 1e-4F) << "no row holds";

		decay.sleeps(true);
		lost = decay.lostOver(10.0F);
		EXPECT_NEAR(lost[0], 0.1F * minutes, 1e-4F) << "hunger still drains while he sleeps";
		EXPECT_EQ(lost[1], 0.0F) << "energy holds while he sleeps";
		EXPECT_NEAR(lost[2], 0.2F * 0.5F * 0.25F * minutes, 1e-4F) << "two rows that hold multiply";
	}

	// Energy and recreation hold while he sleeps, and the needs that drain fall at half speed.
	TEST(NeedLevels, TheShippedHumansNeedsDrainAtTheirAsleepRatesWhileHeSleeps) {
		DecayWorld	decay(testing::shippedEntries(), testing::shippedNeedLevels());
		const float minutes = decay.gameMinutes(10.0F);
		decay.sleeps(true);
		const std::vector<float> lost = decay.lostOver(10.0F);
		for (const NeedValues& shipped : kShippedHumanNeeds) {
			const float expected = shipped.drainPerGameMinute * shipped.asleepMultiply * minutes;
			EXPECT_NEAR(lost[testing::shippedNeedSlot(shipped.need)], expected, 1e-4F) << shipped.need;
		}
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

	// Sixteen needs, digestion last: its slot is the mask's top bit, and the claim index files a digestion task's holder under
	// it.
	TEST(NeedLevels, ACreatureOfSixteenNeedsUsesEverySlot) {
		const testing::SyntheticEntries entries("need-levels", testing::SyntheticEntryOptions{.creatures = {"Beast"}});
		std::string						 more = R"(<behavior id="more">)";
		for (std::size_t index = 0; index < kNeedCapacity - kEveryNeedCount; ++index) {
			more += R"(<need id="extra)" + std::to_string(index) + R"(" label="Extra" seek="30" urgent="20" critical="10"><drains perGameMinute="0.01"/></need>)";
		}
		std::string living(kEveryNeed);
		const std::string digestion = R"(  <need id="digestion" label="Digestion" seek="30" urgent="20" critical="10"><drains perGameMinute="0.02"/></need>
)";
		living.erase(living.find(digestion), digestion.size());
		living.insert(living.find("</behavior>"), digestion);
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
		EXPECT_EQ(needs.nameOf(last), "digestion");
		EXPECT_EQ(needs.slotOf("digestion"), last);
		needs.get("digestion").value = 5.0F;
		EXPECT_TRUE(needs.at(last).isCritical()) << "written through the need's id, read through the slot";

		Task& relieving = world.addComponent<Task>(beast);
		relieving.chain.depth = 1;
		relieving.chain.needs = needs.bitOf("digestion");
		relieving.instanceId = 1;
		const uint8_t idle = assets::PriorityConfig::Get().decisionRungs().idle;
		relieving.priorityTier = static_cast<uint8_t>(idle == 0 ? 1 : 0);
		const PlaceKey spot = ecs::test::numberedKey(7);
		ASSERT_TRUE(relieving.claims.push(Claim::use(spot)));
		ClaimIndex claims;
		claims.rebuild(world);
		const std::optional<ClaimHolder> holder = claims.useHolder(ClaimTarget::worldKey(spot), {});
		ASSERT_TRUE(holder.has_value());
		EXPECT_EQ(holder->needs, NeedMask{0x8000}) << "the last slot is the mask's top bit";
	}

	// A need the shipped human has may be missing from another creature.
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
		EXPECT_EQ(needs.all().size(), kEveryNeedCount - 1);
		EXPECT_EQ(needs.slotOf("temperature"), std::nullopt);
		EXPECT_EQ(needs.bitOf("temperature"), NeedMask{0});
		EXPECT_EQ(needs.bitOf("wonder"), NeedMask{0}) << "a need no behavior brings";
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
  <action id="gaze" label="Gaze" seconds="60" hands="any" interruptable="true" pays="along"><restore need="wonder" amount="30"/></action>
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
		EXPECT_EQ(resolveChainEntries(loaded.library, actions.actions, &testing::shippedThoughtTypes()).errors, std::vector<std::string>{});
		const ActionValues& gaze = actions.actions.of(loaded.library.findAction("stargazers/gaze"));
		ASSERT_EQ(gaze.effects.size(), 1U);
		EXPECT_EQ(std::get<RestoreRow>(gaze.effects[0]).need, loaded.library.findNeed("wonder"));

		NeedLevels levels;
		ASSERT_EQ(levels.load(loaded.library, "Human"), std::vector<std::string>{});
		const std::vector<NeedLevel>& list = levels.shared()->needs;
		ASSERT_EQ(list.size(), kShippedHumanNeeds.size() + 1);
		for (std::size_t slot = 0; slot < kShippedHumanNeeds.size(); ++slot) {
			EXPECT_EQ(list[slot].name, kShippedHumanNeeds[slot].need) << "the shipped eight keep their order";
		}
		const NeedLevel& wonder = list.back();
		EXPECT_EQ(wonder.name, "wonder");
		EXPECT_EQ(wonder.label, "Wonder");
		EXPECT_EQ(NeedsComponent(levels).slotOf("wonder"), std::optional<std::size_t>(kShippedHumanNeeds.size()))
			<< "a mod's need goes after the shipped eight";
		EXPECT_EQ(wonder.thresholds, (NeedLevels::Thresholds{40.0F, 20.0F, 5.0F}));
		EXPECT_EQ(wonder.drain, 0.02F);
		EXPECT_EQ(wonder.moodCost, 12.0F);

		assets::MoodConfig moodConfig;
		ASSERT_TRUE(moodConfig.loadFromFile(testing::repoHuman(), "mood.xml"));
		conditions::ConditionVocabulary		  vocabulary;
		std::vector<assets::ConditionKindDef> kinds;
		testing::LibraryNames names = testing::LibraryNames::of(testing::shippedEntries());
		names.needIds = loaded.library.needIds;
		ASSERT_EQ(loadConditionVocabulary(vocabulary, kinds, testing::repoConfig() / "conditions", testing::shippedTraits(), names.names()), std::vector<std::string>{});
		conditions::RowConditionsLoad rowConditions = conditions::compileRowConditions(loaded.library, vocabulary);
		ASSERT_EQ(rowConditions.errors, std::vector<std::string>{});
		World				   world;
		const TimeSystem&	   time = world.registerSystem<TimeSystem>(testPlanetClock());
		world.registerSystem<NeedsDecaySystem>().setRates(loaded.library, rowConditions.conditions);
		world.registerSystem<MoodSystem>(moodConfig);
		const EntityID	  human = world.createEntity();
		const std::size_t slot = kShippedHumanNeeds.size();
		world.addComponent<NeedsComponent>(human, NeedsComponent(levels));
		const auto needs = [&]() -> NeedsComponent& { return *world.getComponent<NeedsComponent>(human); };
		ASSERT_EQ(needs().all().size(), kShippedHumanNeeds.size() + 1);
		NeedSlots modNeeds;
		modNeeds.wire(loaded.library.needIds);
		EXPECT_EQ(modNeeds.slotOf(needs(), loaded.library.findNeed("wonder").value()), slot);
		EXPECT_EQ(needs().labelOf(slot), "Wonder");

		const float gameMinutes = 10.0F * time.gameTimeScale() / static_cast<float>(kSimulationSecondsPerGameMinute);
		world.update(10.0F);
		EXPECT_FLOAT_EQ(needs().at(slot).value, 100.0F - (0.02F * gameMinutes)) << "NeedsDecaySystem drains it at its own rate";

		needs().at(slot).value = 0.0F;
		world.update(0.0F);
		const Mood& mood = *world.getComponent<Mood>(human);
		EXPECT_FLOAT_EQ(mood.needContributions[slot], -12.0F) << "MoodSystem takes its whole mood cost at 0";
		EXPECT_EQ(mood.cause, (MoodCause{.kind = MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(slot)}));

		const conditions::ParseResult parsed = vocabulary.parse("need(wonder) < 5");
		ASSERT_TRUE(parsed.ok()) << parsed.error->describe();
		EXPECT_EQ(vocabulary.evaluate(parsed.condition, {.world = world, .colonist = human}), conditions::Truth::True);
	}

} // namespace ecs::test
