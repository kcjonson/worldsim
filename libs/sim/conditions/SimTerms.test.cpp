// The shipped condition vocabulary (assets/config/conditions) and the terms the sim provides, against a
// small constructed world.

#include "SimTerms.h"
#include "ConditionVocabulary.h"
#include "QueryAccess.h"

#include <ecs/EntityPosition.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/ThoughtTesting.test.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/ActionEntries.h>
#include <ecs/components/Action.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Needs.h>
#include <ecs/components/Task.h>
#include <ecs/components/Traits.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/MoodSystem.h>
#include <ecs/systems/ShippedPriorityConfig.test.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConditionConfig.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/figure/FigureDef.h>

#include <cedar/utils/Log.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace conditions;

namespace {

	constexpr uint32_t kBerryBush = 11;
	constexpr uint32_t kCrate = 12;

	std::filesystem::path shippedConditions() {
		return ecs::testing::repoConfig() / "conditions";
	}

	std::filesystem::path shippedMemoryConfig() {
		return ecs::testing::repoHuman() / "memory.xml";
	}

	/// The mover definitions these tests see.
	void registerMoverDefinitions() {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		registry.clearDefinitions();
		registry.registerSyntheticDefinition("Human", 0);
		registry.registerSyntheticDefinition("Deer", 0);
	}

	uint32_t defId(const std::string& defName) {
		const uint32_t id = assets::AssetRegistry::Get().getDefNameId(defName);
		EXPECT_NE(id, 0U) << defName;
		return id;
	}

	uint16_t capabilityBit(assets::CapabilityType capability) {
		return static_cast<uint16_t>(1U << static_cast<unsigned>(capability));
	}

	/// The shipped vocabulary with one more file, as a mod would add it.
	assets::ConditionConfigLoad loadWithMod(const std::string& body) {
		const test_support::TempFolder temporary("conditions");
		const std::filesystem::path	   folder = temporary.path() / "conditions";
		std::filesystem::copy(shippedConditions(), folder, std::filesystem::copy_options::recursive);
		std::filesystem::create_directories(folder / "mods" / "test");
		{
			std::ofstream mod(folder / "mods" / "test" / "mod.xml");
			mod << "<ConditionVocabulary>" << body << "</ConditionVocabulary>";
		}
		assets::ConditionConfigLoad load = assets::loadConditionConfig(folder);
		return load;
	}

	struct UnansweredLog {
		std::vector<std::string> messages;
		static void				 sink(void* context, const cedar::LogRecord& record) {
			 if (std::strstr(record.message, "which nothing answers") != nullptr) {
				 static_cast<UnansweredLog*>(context)->messages.emplace_back(record.message);
			 }
		}
	};

	class SimTermsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			registerMoverDefinitions();
			ASSERT_TRUE(assets::MemoryConfig::Get().loadFromFile(shippedMemoryConfig().parent_path(), shippedMemoryConfig().filename()));
			build(shippedConditions());

			colonist = spawnColonist({0.0F, 0.0F});
			ecs::NeedsComponent& needs = world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
			needs.get("hunger").value = 15.0F;
			ecs::Attributes attributes = ecs::testing::attributesAt(10.0F, {{&ecs::Attributes::sanity, 17.0F}});
			world.addComponent<ecs::Attributes>(colonist, attributes);
			world.addComponent<ecs::Task>(colonist, ecs::Task{});
			world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
			world.addComponent<ecs::Traits>(colonist, ecs::Traits{.ids = {"volatile", "night_owl"}});
		}

		void TearDown() override {
			ecs::GoalTaskRegistry::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		/// The shipped library's names, with two low-mood behaviors and two thought types of the test's own.
		void build(const std::filesystem::path& folder) {
			const assets::ConditionConfigLoad load = assets::loadConditionConfig(folder);
			for (const std::string& error : load.errors) {
				ADD_FAILURE() << error;
			}
			names = ecs::testing::LibraryNames::of(ecs::testing::shippedEntries(), {"bottled_up", "slept_on_ground"});
			names.lowMoodBehaviors = {
				{.id = "human/hold_it_together", .index = kHoldItTogether, .shifts = {{.attribute = "sanity", .from = 10.0F, .to = 20.0F, .add = 0.5F}}},
				{.id = "human/hoard", .index = kHoard, .shifts = {{.trait = "volatile"}}},
			};
			for (const std::string& error : buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), names.names())) {
				ADD_FAILURE() << error;
			}
		}

		/// The library indices the test's low-mood behaviors stand at.
		static constexpr uint32_t kHoldItTogether = 40;
		static constexpr uint32_t kHoard = 41;

		ecs::EntityID spawnColonist(glm::vec2 position) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{.name = "Test"});
			ecs::setPosition(world, entity, kLanding + position);
			ecs::joinColony(world, entity);
			return entity;
		}

		ecs::Memory& memory() { return *world.getComponent<ecs::Memory>(colonist); }
		ecs::Task&	 task() { return *world.getComponent<ecs::Task>(colonist); }

		Truth evaluate(std::string_view text, ecs::EntityID whom) {
			const ParseResult result = vocabulary.parse(text);
			EXPECT_TRUE(result.ok()) << (result.ok() ? "" : result.error->describe());
			if (!result.ok()) {
				return Truth::Unknown;
			}
			return vocabulary.evaluate(result.condition, {.world = world, .colonist = whom});
		}

		Truth evaluate(std::string_view text) { return evaluate(text, colonist); }

		ecs::World					 world;
		ecs::EntityID				 colonist = ecs::kInvalidEntity;
		ecs::testing::LibraryNames	 names;
		ConditionVocabulary			 vocabulary;
	};

} // namespace

TEST_F(SimTermsTest, TheShippedVocabularyDeclaresEveryTermTheSpecsName) {
	for (const char* name : {"near",		   "count_near",   "in_room",		"room_occupants", "unexplored_in_sight",
							 "observed",	   "owner",		   "owner_present", "opinion",		  "likes",
							 "dislikes",	   "recent_event", "mood",			"mood_cause",	  "need",		   "seeking",
							 "attribute",	   "trait",		   "current_task",	"mid_craft",	  "hours_worked",
							 "in_a_row",	   "affinity",	   "time_below",	"scarcity",		  "colony_mood",
							 "hour",		   "is_night",	   "wetness",		"feels_hot",	  "feels_cold",
							 "count_of",	   "any_need_urgent", "distance",	"human_mood",	  "built_by_self", "asleep",
							 "wears_gear", "bound_for_sleep"}) {
		EXPECT_TRUE(vocabulary.findTerm(name).has_value()) << name;
	}
}

TEST_F(SimTermsTest, TheSpecsExamplesParse) {
	const char* examples[] = {
		// mood.md, Data
		"not owner_present(target) and owner(target) != self",
		"dislikes(owner(target))",
		"not observed",
		// thoughts.md, Data
		"wetness > 0.6",
		"trait(volatile)",
		"feels_hot",
		// mood.md, Conditions and the behavior tables
		"near(bed, 15)",
		"count_near(colonist, 5) >= 2",
		"recent_event(target, argument, 24)",
		"time_below(12, 48)",
		"hours_worked(24) > 10 and not is_night",
		"affinity(human/hoard) >= 2 or in_a_row(human/hold_it_together) > 3",
		"mood_cause is hunger and colony_mood < 30 and hour >= 22",
		"in_room and room_occupants > 3 or unexplored_in_sight",
		"current_task(work) and not mid_craft and opinion(target) < -20",
		"attribute(sanity) > 15 and likes(target) and need(hunger) < 30",
		"scarcity(food) is short and not feels_cold",
		"near(latrine, 30) or near(door, 5) or near(tool, 5) or near(prepared_food, 5)",
	};
	for (const char* example : examples) {
		const ParseResult result = vocabulary.parse(example);
		EXPECT_TRUE(result.ok()) << example << ": " << (result.ok() ? "" : result.error->describe());
	}
}

TEST_F(SimTermsTest, NeedReadsTheNeedsValue) {
	EXPECT_EQ(evaluate("need(hunger) < 20"), Truth::True);
	EXPECT_EQ(evaluate("need(thirst) < 20"), Truth::False);
	EXPECT_FALSE(vocabulary.parse("need(hungr) < 20").ok());
}

// mood reads how the colonist feels, not his target: a low-mood row asks where he is, not where he is heading.
TEST_F(SimTermsTest, MoodReadsTheColonistsMood) {
	EXPECT_EQ(evaluate("mood < 100"), Truth::Unknown) << "no mood yet given";
	world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 38.0F, .target = 90.0F});
	EXPECT_EQ(evaluate("mood < 40 and mood > 36"), Truth::True);
	EXPECT_EQ(evaluate("mood >= 90"), Truth::False);
}

// mood_cause names the largest negative contributor, a need by its id or a held thought by its type's; affinity and
// in_a_row read the roll's tendencies; time_below reads its record of when mood was last at or above each value; and
// colony_mood is the members' average MoodSystem keeps.
TEST_F(SimTermsTest, TheMoodTermsReadTheCauseTheTendenciesAndTheColony) {
	ecs::TimeSystem& time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	EXPECT_EQ(evaluate("mood_cause is hunger"), Truth::Unknown) << "no mood yet given";
	ecs::Mood&				   mood = world.addComponent<ecs::Mood>(colonist, ecs::Mood{.value = 10.0F});
	const std::optional<size_t> hungerSlot = world.getComponent<ecs::NeedsComponent>(colonist)->slotOf("hunger");
	ASSERT_TRUE(hungerSlot.has_value());
	mood.cause = {.kind = ecs::MoodCauseKind::Need, .needSlot = static_cast<uint8_t>(*hungerSlot)};
	EXPECT_EQ(evaluate("mood_cause is hunger"), Truth::True);
	EXPECT_EQ(evaluate("mood_cause is thirst"), Truth::False);

	const ecs::testing::TestThoughtTypes types(
		R"(<thought id="slept_on_ground" label="Slept on the ground" importance="normal"><feeling is="miserable" mood="-10" hours="24"/></thought>)"
	);
	ASSERT_TRUE(types.errors.empty()) << ::testing::PrintToString(types.errors);
	auto&					 thoughts = world.registerSystem<ecs::ThoughtSystem>(types.types);
	const ecs::ThoughtHandle held = thoughts.create({.colonist = colonist, .eventType = types.type("slept_on_ground")});
	mood.cause = {.kind = ecs::MoodCauseKind::Thought, .thought = held.thought};
	EXPECT_EQ(evaluate("mood_cause is slept_on_ground"), Truth::True);
	EXPECT_EQ(evaluate("mood_cause is hunger"), Truth::False);

	ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(ecs::testing::repoHuman(), "mood.xml"));
	EXPECT_EQ(evaluate("affinity(human/hoard) == 1.5"), Truth::True) << "before the roll first sees him, his baseline";
	EXPECT_EQ(evaluate("in_a_row(human/hoard) == 0"), Truth::Unknown);
	EXPECT_EQ(evaluate("time_below(12, 1)"), Truth::Unknown);
	ecs::MoodTendencies& tendencies = world.addComponent<ecs::MoodTendencies>(colonist);
	tendencies.affinities = {{.behavior = {kHoldItTogether}, .learned = 0.1F}, {.behavior = {kHoard}, .learned = 0.5F}};
	tendencies.lastPicked = {kHoldItTogether};
	tendencies.inARow = 3;
	// Sanity 17 is 0.7 of the way from 10 to 20, a 0.35 shift; Volatile the tuning's 0.5: his baselines with what he learned.
	EXPECT_EQ(evaluate("affinity(human/hoard) == 2 and affinity(human/hold_it_together) > 1.44 and affinity(human/hold_it_together) < 1.46"), Truth::True);
	world.getComponent<ecs::Traits>(colonist)->ids = {"night_owl"};
	EXPECT_EQ(evaluate("affinity(human/hoard) == 1.5"), Truth::True) << "a trait gone takes its shift with it";
	EXPECT_EQ(evaluate("in_a_row(human/hold_it_together) == 3 and in_a_row(human/hoard) == 0"), Truth::True);

	tendencies.lastAtOrAbove.fill(time.simulationSeconds());
	time.skipTime(48.0 * ecs::kSimulationSecondsPerGameHour);
	EXPECT_EQ(evaluate("time_below(12, 48)"), Truth::True);
	EXPECT_EQ(evaluate("time_below(12, 49)"), Truth::False) << "under 12 for 48 game hours, not 49";
	EXPECT_EQ(evaluate("time_below(9, 1)"), Truth::False) << "mood is not under 9";

	world.registerSystem<ecs::MoodSystem>(assets::MoodConfig::Get());
	const ecs::EntityID stranger = world.createEntity();
	world.addComponent<ecs::NeedsComponent>(stranger, ecs::testing::shippedNeeds());
	EXPECT_EQ(evaluate("colony_mood > 0"), Truth::Unknown) << "before MoodSystem has run";
	world.update(0.0F);
	ASSERT_LT(world.getComponent<ecs::Mood>(colonist)->value, world.getComponent<ecs::Mood>(stranger)->value);
	EXPECT_EQ(evaluate("colony_mood == mood"), Truth::True) << "the one member's, not the stranger's";
	assets::MoodConfig::Get().clear();
}

TEST_F(SimTermsTest, SeekingIsTrueWhileTheNeedIsBelowItsSeekLevel) {
	EXPECT_EQ(evaluate("seeking(hunger)"), Truth::True);
	EXPECT_EQ(evaluate("seeking(thirst)"), Truth::False);
	ecs::Need& hunger = world.getComponent<ecs::NeedsComponent>(colonist)->get("hunger");
	hunger.value = hunger.seekThreshold;
	EXPECT_EQ(evaluate("seeking(hunger)"), Truth::False) << "at the seek level is not below it";
	EXPECT_EQ(evaluate("seeking(hunger)", world.createEntity()), Truth::Unknown) << "a creature without needs";
	EXPECT_FALSE(vocabulary.parse("seeking(hungr)").ok());
}

TEST_F(SimTermsTest, AttributeReadsTheAttributes) {
	EXPECT_EQ(evaluate("attribute(sanity) >= 15"), Truth::True);
	EXPECT_EQ(evaluate("attribute(work_ethic) == 10"), Truth::True);
	EXPECT_FALSE(vocabulary.parse("attribute(luck) > 1").ok());
}

TEST_F(SimTermsTest, CurrentTaskMatchesAChainIdOrATaskGroup) {
	// The shipped `work` group names the craft's chain, and the `haul` group the pile haul's.
	const std::vector<std::string> chainIds = ecs::testing::shippedChainIds();
	const auto					   craftAtStation = std::ranges::find(chainIds, "craft_at_station");
	const auto					   haulFromPile = std::ranges::find(chainIds, "haul_from_pile");
	ASSERT_NE(craftAtStation, chainIds.end());
	task().chain.frames[0] = {.chain = {static_cast<uint32_t>(craftAtStation - chainIds.begin())}, .step = 0};
	task().chain.depth = 1;
	EXPECT_EQ(evaluate("current_task(craft_at_station)"), Truth::True);
	EXPECT_EQ(evaluate("current_task(work)"), Truth::True);
	EXPECT_EQ(evaluate("current_task(haul)"), Truth::False);

	ASSERT_NE(haulFromPile, chainIds.end());
	task().chain.frames[0] = {.chain = {static_cast<uint32_t>(haulFromPile - chainIds.begin())}, .step = 0};
	EXPECT_EQ(evaluate("current_task(craft_at_station)"), Truth::False);
	EXPECT_EQ(evaluate("current_task(haul)"), Truth::True);

	task().clear();
	EXPECT_EQ(evaluate("current_task(work)"), Truth::False);
}

// current_task takes a chain id, a name whose parts are joined by `/`, and a task group may list it beside other chains; a
// running chain matches its own id and no other chain's.
TEST(SimTermsData, CurrentTaskMatchesARunningChainByItsIdAndAGroupListingIt) {
	const assets::ConditionConfigLoad load = loadWithMod(R"(<TaskGroup name="pastime">craft_at_station human/wash</TaskGroup>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();
	// The work chains are the shipped `work`, `harvest`, and `haul` groups'.
	const std::vector<std::string> chainIds{"human/drink",		"human/wash",	  "place_packaged",		 "build",	 "deconstruct", "cut_marked",
											"cut_and_leave", "cut_and_carry_in", "haul_from_pile", "haul_from_container", "carry_in", "craft_at_station"};
	ConditionVocabulary			   vocabulary;
	ASSERT_TRUE(buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), {.chainIds = chainIds, .needIds = ecs::testing::shippedEntries().needIds}).empty());
	ecs::World			world;
	const ecs::EntityID colonist = world.createEntity();
	ecs::Task&			task = world.addComponent<ecs::Task>(colonist, ecs::Task{});
	task.chain.frames[0] = {.chain = {1}, .step = 0};
	task.chain.depth = 1;
	const auto evaluate = [&](std::string_view text) {
		const ParseResult result = vocabulary.parse(text);
		EXPECT_TRUE(result.ok()) << text << ": " << (result.ok() ? "" : result.error->describe());
		return result.ok() ? vocabulary.evaluate(result.condition, {.world = world, .colonist = colonist}) : Truth::Unknown;
	};
	EXPECT_EQ(evaluate("current_task(human/wash)"), Truth::True);
	EXPECT_EQ(evaluate("current_task(human/drink)"), Truth::False);
	EXPECT_EQ(evaluate("current_task(pastime)"), Truth::True);
	EXPECT_EQ(evaluate("current_task(craft_at_station)"), Truth::False) << "a running chain matches no other chain's id";
	EXPECT_FALSE(vocabulary.parse("current_task(human/)").ok()) << "a `/` joins two parts";
}

TEST_F(SimTermsTest, MidCraftIsACraftUnderWayIncludingFetchingItsInputs) {
	EXPECT_EQ(evaluate("mid_craft"), Truth::False);

	ecs::GoalTaskRegistry& goals = ecs::GoalTaskRegistry::Get();
	const uint64_t		   craftGoal =
		goals.createGoal({.type = ecs::GoalType::Craft, .destinationEntity = 101, .destinationPosition = world::test::origin(),
						  .owner = ecs::GoalOwner::CraftingGoalSystem});

	// The craft at its station: the shipped craft's chain, for the craft goal.
	const std::vector<std::string> chainIds = ecs::testing::shippedChainIds();
	task().chain.frames[0] = {.chain = {static_cast<uint32_t>(std::ranges::find(chainIds, "craft_at_station") - chainIds.begin())}, .step = 0};
	task().chain.depth = 1;
	task().chain.goal = {.goalId = craftGoal, .rootGoalId = craftGoal};
	EXPECT_EQ(evaluate("mid_craft"), Truth::True);
	ecs::GoalTask haulForCraft{.type = ecs::GoalType::Haul, .owner = ecs::GoalOwner::CraftingGoalSystem};
	haulForCraft.destinationPosition = world::test::origin();
	haulForCraft.parentGoalId = craftGoal;
	const uint64_t inputGoal = goals.createGoal(haulForCraft);
	const uint64_t storageGoal =
		goals.createGoal({.type = ecs::GoalType::Haul, .destinationEntity = 102, .destinationPosition = world::test::origin(),
						  .owner = ecs::GoalOwner::StorageGoalSystem});

	// A work chain fetching for the craft's input, toward the craft root, or stocking a storage container.
	task().clear();
	task().chain.depth = 1;
	task().chain.goal = {.goalId = inputGoal, .rootGoalId = goals.rootOf(inputGoal)};
	EXPECT_EQ(evaluate("mid_craft"), Truth::True);
	task().chain.goal = {.goalId = craftGoal, .rootGoalId = craftGoal};
	EXPECT_EQ(evaluate("mid_craft"), Truth::True);
	task().chain.goal = {.goalId = storageGoal, .rootGoalId = storageGoal};
	EXPECT_EQ(evaluate("mid_craft"), Truth::False);

	// A work chain cutting for the craft's input.
	task().clear();
	task().chain.depth = 1;
	task().chain.goal = {.goalId = inputGoal, .rootGoalId = goals.rootOf(inputGoal)};
	EXPECT_EQ(evaluate("mid_craft"), Truth::True);
}

TEST_F(SimTermsTest, AsleepIsAnAsleepActionUnderWay) {
	EXPECT_EQ(evaluate("asleep"), Truth::False) << "no action";
	const ecs::ActionValues sleep{.asleep = true};
	const ecs::ActionValues eat{};
	ecs::Action&			action = world.addComponent<ecs::Action>(colonist, ecs::Action{});
	EXPECT_EQ(evaluate("asleep"), Truth::False) << "no action running";
	action.values = &eat;
	EXPECT_EQ(evaluate("asleep"), Truth::False);
	action.values = &sleep;
	EXPECT_EQ(evaluate("asleep"), Truth::True);
	action.clear();
	EXPECT_EQ(evaluate("asleep"), Truth::False) << "awake once it ends";

	EXPECT_EQ(evaluate("bound_for_sleep"), Truth::False) << "no task";
	ecs::Task& task = world.addComponent<ecs::Task>(colonist, ecs::Task{});
	EXPECT_EQ(evaluate("bound_for_sleep"), Truth::False);
	task.boundForSleep = true;
	EXPECT_EQ(evaluate("bound_for_sleep"), Truth::True) << "on the way there too";
}

TEST_F(SimTermsTest, GearIsAPackOrArmourWorn) {
	for (const char* defName : {"Shirt", "Backpack", "Breastplate"}) {
		assets::AssetDefinition garment;
		garment.defName = defName;
		auto kind = std::make_shared<assets::GarmentDef>();
		kind->onBack = garment.defName == "Backpack";
		kind->armour = garment.defName == "Breastplate";
		garment.garment = std::move(kind);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(garment));
	}
	EXPECT_EQ(evaluate("wears_gear"), Truth::False) << "no inventory";
	auto& inventory = world.addComponent<ecs::Inventory>(colonist, ecs::Inventory{});
	inventory.worn = {{.defName = "Shirt", .quantity = 1}};
	inventory.items = {{.defName = "Backpack", .quantity = 1}};
	EXPECT_EQ(evaluate("wears_gear"), Truth::False) << "a pack she carries isn't on";
	for (const char* defName : {"Backpack", "Breastplate"}) {
		inventory.worn = {{.defName = "Shirt", .quantity = 1}, {.defName = defName, .quantity = 1}};
		EXPECT_EQ(evaluate("wears_gear"), Truth::True) << defName;
	}
}

// The test planet lands at 06:00 at an equinox, so the sun on the landing's meridian is up from about 06:00 to 18:00. She
// stands well away from a pole, where an equinox has neither day nor night.
TEST_F(SimTermsTest, HourReadsThePlanetClockAndNightReadsTheSunAtTheColonistsPlace) {
	ecs::TimeSystem& time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	const ecs::EntityID nowhere = world.createEntity();
	EXPECT_EQ(evaluate("hour > 5.9 and hour < 6.1", nowhere), Truth::True) << "the clock needs no position";
	EXPECT_EQ(evaluate("is_night", nowhere), Truth::Unknown);

	const ecs::EntityID farSide = world.createEntity();
	const auto onTheGround = [](double degreesEast) -> world::WorldPoint {
		return geometry::globe::placeAtLatitudeLongitude(world::WorldGrid::active().planet(), 10.0, ecs::testLandingSite().lonDeg + degreesEast);
	};
	ecs::setPosition(world, colonist, onTheGround(0.0));
	ecs::setPosition(world, farSide, onTheGround(170.0));

	ASSERT_TRUE(time.advanceToClock(12.0 * ecs::kSimulationSecondsPerGameHour));
	EXPECT_EQ(evaluate("hour > 11.9 and hour < 12.1"), Truth::True);
	EXPECT_EQ(evaluate("hour > 11.9 and hour < 12.1", farSide), Truth::True);
	EXPECT_EQ(evaluate("is_night"), Truth::False);
	EXPECT_EQ(evaluate("is_night", farSide), Truth::True);
	ASSERT_TRUE(time.advanceToClock(22.5 * ecs::kSimulationSecondsPerGameHour));
	EXPECT_EQ(evaluate("hour > 22 and hour < 23"), Truth::True);
	EXPECT_EQ(evaluate("hour > 22 and hour < 23", farSide), Truth::True);
	EXPECT_EQ(evaluate("is_night"), Truth::True);
	EXPECT_EQ(evaluate("is_night", farSide), Truth::False);
	ASSERT_TRUE(time.advanceToClock(3.0 * ecs::kSimulationSecondsPerGameHour));
	EXPECT_EQ(evaluate("hour > 2.9 and hour < 3.1"), Truth::True) << "the next day";
	EXPECT_EQ(evaluate("is_night"), Truth::True);

	// A reading a rounding error short of a minute is that minute, to the condition as to the top bar.
	ASSERT_TRUE(time.advanceToClock(12.0 * ecs::kSimulationSecondsPerGameHour));
	time.skipTime((10.0 * ecs::kSimulationSecondsPerGameHour) - 1e-7);
	EXPECT_EQ(time.clockTime().minuteOfDay, 22 * 60);
	EXPECT_EQ(evaluate("hour >= 22"), Truth::True);

	// A 40-hour day, landed at 10:00, counts past 24.
	ecs::TimeSystem& longDay =
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClockOn(ecs::testPlanetOrbit(40.0 * ecs::kSimulationSecondsPerGameHour)));
	longDay.skipTime(26.0 * ecs::kSimulationSecondsPerGameHour);
	EXPECT_EQ(evaluate("hour > 35.9 and hour < 36.1"), Truth::True);

	// Where the sun stands still the hours count up from 06:00 without end.
	worldgen::PlanetOrbit settled = *ecs::testPlanetOrbit(ecs::kSimulationSecondsPerGameDay);
	worldgen::applyActualSpin(settled, 1.0, 0.0);
	ecs::TimeSystem& still =
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClockOn(std::make_shared<const worldgen::PlanetOrbit>(settled)));
	still.skipTime(100.0 * ecs::kSimulationSecondsPerGameHour);
	EXPECT_EQ(evaluate("hour > 105.9 and hour < 106.1"), Truth::True);
}

TEST_F(SimTermsTest, NearCountsRememberedThingsWithinTheRadius) {
	const uint16_t edible = capabilityBit(assets::CapabilityType::Edible);
	memory().rememberWorldEntity(fromLanding(10.0F, 0.0F), kBerryBush, edible);
	memory().rememberWorldEntity(fromLanding(0.0F, 14.0F), kBerryBush, edible);
	memory().rememberWorldEntity(fromLanding(30.0F, 0.0F), kBerryBush, edible);
	memory().rememberWorldEntity(fromLanding(3.0F, 0.0F), kCrate, capabilityBit(assets::CapabilityType::Storage));

	EXPECT_EQ(evaluate("near(food, 15)"), Truth::True);
	EXPECT_EQ(evaluate("near(food, 5)"), Truth::False);
	EXPECT_EQ(evaluate("count_near(food, 15) == 2"), Truth::True);
	EXPECT_EQ(evaluate("count_near(food, 100) == 3"), Truth::True);
	EXPECT_EQ(evaluate("count_near(food, 100) >= 2"), Truth::True);
	EXPECT_EQ(evaluate("count_near(food, 100) < 1"), Truth::False);
	EXPECT_EQ(evaluate("near(storage, 5)"), Truth::True);
	EXPECT_EQ(evaluate("near(station, 100) or near(bed, 100) or near(loose_item, 100) or near(latrine, 100)"), Truth::False);
}

TEST_F(SimTermsTest, KindsWithNoMappingAreUnknownAndLoggedOncePerCondition) {
	UnansweredLog log;
	cedar::Logger::setSink(&UnansweredLog::sink, &log);
	EXPECT_EQ(evaluate("near(lit_fire, 5) and not near(lit_fire, 2)"), Truth::Unknown);
	EXPECT_EQ(evaluate("count_near(structure, 5) > 0"), Truth::Unknown);
	EXPECT_EQ(evaluate("near(door, 5) or near(tool, 5) or near(prepared_food, 5)"), Truth::Unknown);
	EXPECT_EQ(evaluate("near(food, 5)"), Truth::False);
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::Unknown) << "mapped, but there is no clock to judge recency by";
	cedar::Logger::setSink(nullptr, nullptr);
#ifdef DEVELOPMENT_BUILD
	ASSERT_EQ(log.messages.size(), 3U);
	EXPECT_NE(log.messages[0].find("'lit_fire'"), std::string::npos) << log.messages[0];
	EXPECT_NE(log.messages[2].find("'prepared_food'"), std::string::npos) << log.messages[2];
#endif
}

// A mover kind is company: the movers of its definition the colonist saw within the recency window, at
// the places he last saw them. Memory answers it; where they stand now does not matter.
TEST_F(SimTermsTest, NearAColonistIsARecentSightingWithinTheRadius) {
	ecs::TimeSystem& time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	time.skipTime(10.0 * ecs::kSimulationSecondsPerGameHour);
	const double		now = time.simulationSeconds();
	const double		window = assets::MemoryConfig::Get().recentSightingGameMinutes() * ecs::kSimulationSecondsPerGameMinute;
	const uint32_t		colonistDef = defId("Human");
	const ecs::EntityID other = spawnColonist({50.0F, 0.0F});
	const ecs::EntityID another = spawnColonist({50.0F, 0.0F});

	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::False);
	EXPECT_EQ(evaluate("count_near(colonist, 100) == 0"), Truth::True);

	memory().rememberDynamicEntity(ecs::MoverName(other), colonistDef, fromLanding(4.0F, 0.0F), now);
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::True) << "remembered at 4 m, though he stands 50 m off";
	EXPECT_EQ(evaluate("near(colonist, 3)"), Truth::False);
	EXPECT_EQ(evaluate("count_near(colonist, 5) == 1"), Truth::True);

	memory().rememberDynamicEntity(ecs::MoverName(another), colonistDef, fromLanding(0.0F, 6.0F), now - window);
	EXPECT_EQ(evaluate("count_near(colonist, 10) >= 2"), Truth::True) << "seen exactly a window ago still counts";

	memory().rememberDynamicEntity(ecs::MoverName(other), colonistDef, fromLanding(4.0F, 0.0F), now - window - 1.0);
	EXPECT_EQ(evaluate("count_near(colonist, 10) == 1"), Truth::True) << "seen longer ago than the window";
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::False);

	memory().rememberDynamicEntity(ecs::MoverName(other), defId("Deer"), fromLanding(1.0F, 0.0F), now);
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::False) << "a mover of another definition is not a colonist";
}

// The kind `colonist` is a human who is a colony member: one who left the colony, seen as recently, is no colonist.
TEST_F(SimTermsTest, TheColonistKindIsAHumanWhoIsAMember) {
	const ecs::TimeSystem& time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	const ecs::EntityID	   other = spawnColonist({4.0F, 0.0F});
	memory().rememberDynamicEntity(ecs::MoverName(other), defId("Human"), fromLanding(4.0F, 0.0F), time.simulationSeconds());
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::True);

	ecs::leaveColony(world, other);
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::False) << "a human who left the colony";
	EXPECT_EQ(evaluate("count_near(colonist, 5) == 0"), Truth::True);
}

TEST_F(SimTermsTest, NearAMoverIsUnknownWithoutAClock) {
	memory().rememberDynamicEntity(ecs::MoverName(spawnColonist({1.0F, 0.0F})), defId("Human"), fromLanding(1.0F, 0.0F), 0.0);
	EXPECT_EQ(evaluate("near(colonist, 5)"), Truth::Unknown);
	EXPECT_EQ(evaluate("near(food, 5)"), Truth::False);
}

TEST_F(SimTermsTest, EngineNamesComeFromTheEngine) {
	EXPECT_EQ(evaluate("need(digestion) >= 0 and need(temperature) >= 0"), Truth::True);
	EXPECT_EQ(evaluate("attribute(social_need) == 10 and attribute(strength) == 10"), Truth::True);
	// Running the shipped placing chain, the work group's, as SimTermsData's chain test runs one.
	task().chain.frames[0] = {.chain = ecs::testing::shippedEntries().findChain("place_packaged"), .step = 0};
	task().chain.depth = 1;
	EXPECT_EQ(evaluate("current_task(place_packaged) and current_task(work)"), Truth::True);
	EXPECT_FALSE(vocabulary.parse("current_task(None)").ok());
	EXPECT_FALSE(vocabulary.parse("current_task(none)").ok());
}

TEST_F(SimTermsTest, TraitIsTrueForAHeldTraitAndFalseForAnyOtherDefinedOne) {
	EXPECT_EQ(evaluate("trait(volatile)"), Truth::True);
	EXPECT_EQ(evaluate("trait(night_owl) and trait(volatile)"), Truth::True);
	EXPECT_EQ(evaluate("trait(gourmand)"), Truth::False);
	EXPECT_EQ(evaluate("not trait(ascetic) and trait(volatile)"), Truth::True);
}

TEST_F(SimTermsTest, TraitNamesComeFromTheRegistry) {
	EXPECT_FALSE(vocabulary.parse("trait(volatil)").ok());
	EXPECT_FALSE(vocabulary.parse("trait(anything_a_mod_adds)").ok());
	EXPECT_TRUE(vocabulary.parse("trait(hard_worker)").ok());
}

TEST_F(SimTermsTest, OpenSetsTakeAnyName) {
	EXPECT_EQ(evaluate("recent_event(self, any_event, 24)"), Truth::Unknown);
	// The behaviors and the mood causes are filled by their own definitions, so a name none of them gives fails the load.
	EXPECT_FALSE(vocabulary.parse("affinity(made_up_behavior) > 1").ok());
	EXPECT_FALSE(vocabulary.parse("mood_cause is anything").ok());
	EXPECT_FALSE(vocabulary.parse("trait(self)").ok());
	EXPECT_FALSE(vocabulary.parse("trait(5)").ok());
	EXPECT_FALSE(vocabulary.parse("scarcity(gold) is short").ok());
}

TEST_F(SimTermsTest, AnEntityWithoutTheComponentsIsUnknown) {
	const ecs::EntityID bare = world.createEntity();
	EXPECT_EQ(evaluate("need(hunger) < 20", bare), Truth::Unknown);
	EXPECT_EQ(evaluate("attribute(sanity) > 1", bare), Truth::Unknown);
	EXPECT_EQ(evaluate("trait(volatile)", bare), Truth::Unknown);
	EXPECT_EQ(evaluate("current_task(work)", bare), Truth::Unknown);
	EXPECT_EQ(evaluate("mid_craft", bare), Truth::Unknown);
	EXPECT_EQ(evaluate("near(food, 5)", bare), Truth::Unknown);
}

TEST_F(SimTermsTest, ASpecConditionMixesProvidedAndUnprovidedTerms) {
	memory().rememberWorldEntity(fromLanding(5.0F, 0.0F), kBerryBush, capabilityBit(assets::CapabilityType::Sleepable));
	EXPECT_EQ(evaluate("near(bed, 15) and not in_room"), Truth::Unknown);
	EXPECT_EQ(evaluate("near(bed, 2) and not in_room"), Truth::False);
}

TEST(SimTermsData, AKindAddedThroughDataWorksWithNear) {
	const assets::ConditionConfigLoad load = loadWithMod(R"(<Kind name="well" capability="drinkable"/>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();

	ConditionVocabulary vocabulary;
	ASSERT_TRUE(buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), ecs::testing::LibraryNames::of(ecs::testing::shippedEntries()).names()).empty());

	ecs::World			world;
	const ecs::EntityID colonist = world.createEntity();
	ecs::setPosition(world, colonist, fromLanding(0.0F, 0.0F));
	ecs::Memory& memory = world.addComponent<ecs::Memory>(colonist, ecs::Memory{});
	memory.rememberWorldEntity(fromLanding(4.0F, 0.0F), kCrate, capabilityBit(assets::CapabilityType::Drinkable));

	const ParseResult result = vocabulary.parse("near(well, 5) and count_near(well, 3) == 0");
	ASSERT_TRUE(result.ok()) << result.error->describe();
	EXPECT_EQ(vocabulary.evaluate(result.condition, {.world = world, .colonist = colonist}), Truth::True);
}

TEST_F(SimTermsTest, AMoverKindAddedThroughDataWorksWithNear) {
	const assets::ConditionConfigLoad load = loadWithMod(R"(<Kind name="deer" mover="Deer"/><Kind name="unicorn" mover="Unicorn"/>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();
	ConditionVocabulary modded;
	ASSERT_TRUE(buildSimVocabulary(modded, load.config, ecs::testing::shippedTraits(), names.names()).empty());

	const ecs::TimeSystem& time = world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	memory().rememberDynamicEntity(ecs::MoverName(world.createEntity()), defId("Deer"), fromLanding(3.0F, 0.0F), time.simulationSeconds());

	const auto evaluateModded = [&](std::string_view text) {
		const ParseResult result = modded.parse(text);
		EXPECT_TRUE(result.ok()) << (result.ok() ? "" : result.error->describe());
		return result.ok() ? modded.evaluate(result.condition, {.world = world, .colonist = colonist}) : Truth::Unknown;
	};
	EXPECT_EQ(evaluateModded("near(deer, 5) and count_near(deer, 2) == 0 and not near(colonist, 5)"), Truth::True);
	EXPECT_EQ(evaluateModded("near(unicorn, 5)"), Truth::Unknown) << "no asset is defined as Unicorn";
}

TEST(SimTermsData, AModAddsNamesToTheSetsTheConditionsFilesFill) {
	const assets::ConditionConfigLoad load =
		loadWithMod(R"(<Symbols name="event">argument</Symbols><Symbols name="resource">wood</Symbols>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();
	ConditionVocabulary vocabulary;
	ASSERT_TRUE(buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), ecs::testing::LibraryNames::of(ecs::testing::shippedEntries()).names()).empty());
	const ParseResult result = vocabulary.parse("recent_event(self, argument, 24) or scarcity(wood) is short");
	EXPECT_TRUE(result.ok()) << result.error->describe();
	EXPECT_FALSE(vocabulary.parse("scarcity(stone) is short").ok());
}

// observed: another colony member's last look held him, his memory stamping him at vision's last pass. Unknown before
// vision has looked; a sighting from an earlier pass, or one by a human who left the colony, does not count.
TEST_F(SimTermsTest, ObservedIsAnotherMembersSightAtVisionsLastPass) {
	world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
	ecs::VisionSystem& vision = world.registerSystem<ecs::VisionSystem>();
	vision.setUpdateInterval(1);
	const auto makeMover = [&](ecs::EntityID entity) {
		world.addComponent<ecs::Appearance>(entity, ecs::Appearance{"Human"});
		world.addComponent<ecs::AgentRadius>(entity, ecs::AgentRadius{});
	};
	makeMover(colonist);
	EXPECT_EQ(evaluate("observed"), Truth::Unknown) << "vision has not looked";
	vision.update(0.0F);
	EXPECT_EQ(evaluate("observed"), Truth::False) << "nobody else is there, and his own memory is not another's sight";

	const ecs::EntityID watcher = spawnColonist({3.0F, 0.0F});
	world.addComponent<ecs::Memory>(watcher, ecs::Memory{});
	makeMover(watcher);
	world.getSystem<ecs::TimeSystem>().skipTime(60.0);
	vision.update(0.0F);
	EXPECT_EQ(evaluate("observed"), Truth::True);

	ecs::leaveColony(world, watcher);
	EXPECT_EQ(evaluate("observed"), Truth::False) << "a human who left the colony is no member";
	ecs::joinColony(world, watcher);
	ecs::setPosition(world, watcher, fromLanding(500.0F, 0.0F));
	world.getSystem<ecs::TimeSystem>().skipTime(60.0);
	vision.update(0.0F);
	EXPECT_EQ(evaluate("observed"), Truth::False) << "seen at an earlier pass, out of sight at the last";
}

// any_need_urgent: any need of his list below its urgent level, whichever behavior brings it.
TEST_F(SimTermsTest, AnyNeedUrgentReadsEveryNeedOfHisList) {
	ecs::NeedsComponent& needs = *world.getComponent<ecs::NeedsComponent>(colonist);
	for (ecs::Need& need : needs.all()) {
		need.value = 100.0F;
	}
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::False);
	ecs::Need& thirst = needs.get("thirst");
	thirst.value = thirst.urgentThreshold;
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::False) << "at the urgent level, not below it";
	thirst.value = thirst.urgentThreshold - 1.0F;
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::True);
	EXPECT_EQ(evaluate("any_need_urgent", world.createEntity()), Truth::Unknown) << "no needs";
}

// any_need_urgent leaves out a need he is forbidden every way of meeting, by what was worked out for him under the table
// as it stands: once anything in it, or in who is a colonist, changes, every need counts until it is worked out again.
TEST_F(SimTermsTest, AnyNeedUrgentLeavesOutANeedHeIsForbiddenToMeet) {
	ASSERT_TRUE(ecs::loadShippedPriorityConfig());
	ecs::NeedsComponent& needs = *world.getComponent<ecs::NeedsComponent>(colonist);
	for (ecs::Need& need : needs.all()) {
		need.value = 100.0F;
	}
	needs.get("recreation").value = 0.0F;
	const std::span<const assets::WorkRow> rows = ecs::testing::shippedEntries().workRows;
	const assets::EntryHandle<assets::WorkRow> recreation = ecs::testing::shippedEntries().findWorkRow("recreation");
	ecs::setWorkPriority(world, rows, colonist, recreation, ecs::kWorkForbidden);
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::True) << "nothing worked out for him yet";
	ecs::DecisionTrace& trace = world.addComponent<ecs::DecisionTrace>(colonist, ecs::DecisionTrace{});
	const auto			workOut = [&] { trace.needsOff = {.needs = needs.bitOf("recreation"), .tableRevision = ecs::workPrioritiesRevision(world)}; };
	workOut();
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::False);
	needs.get("thirst").value = 0.0F;
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::True) << "the others count as ever";
	needs.get("thirst").value = 100.0F;

	ecs::setWorkPriority(world, rows, colonist, recreation, ecs::workPriorityOn());
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::True) << "allowed since";
	workOut();
	ecs::leaveColony(world, colonist);
	EXPECT_EQ(evaluate("any_need_urgent"), Truth::True) << "no colonist since, whom the table doesn't hold";
}

namespace {

	/// A query engine answering every count with `counted` and every fact of the drawn target with its index, as the
	/// conditions see it through ConditionContext::queries.
	class FixedQueries final : public QueryAccess {
	  public:
		std::optional<uint32_t> count(uint32_t /*query*/, const ConditionContext& /*context*/) override { return counted; }
		std::optional<double>	targetFact(uint16_t fact, const ConditionContext& /*context*/) override { return fact; }
		uint32_t				counted = 2;
	};

} // namespace

// Every query fact is a term of its name on target, and count_of takes a query by its full id; both read the context's
// query engine, and read Unknown with none. A fact nothing answers stays unanswered, and one the conditions files declare
// keeps their declaration; an answered fact a file declares with other types is refused.
TEST_F(SimTermsTest, TheFactsAndCountOfReadTheContextsQueryEngine) {
	const std::string query = names.queryIds.front();
	const auto		  evaluateWith = [&](std::string_view text, QueryAccess* queries) {
		 const ParseResult result = vocabulary.parse(text);
		 EXPECT_TRUE(result.ok()) << text << ": " << (result.ok() ? "" : result.error->describe());
		 return result.ok() ? vocabulary.evaluate(result.condition, {.world = world, .colonist = colonist, .targetDrawn = true, .queries = queries})
							: Truth::Unknown;
	};
	FixedQueries engine;
	const auto	 human = std::to_string(queries::fact::kHumanMood);
	EXPECT_EQ(evaluateWith("count_of(" + query + ") == 2 and distance(target) == 0 and human_mood(target) == " + human, &engine), Truth::True)
		<< "a drawn thing is no entity, and its facts still answer";
	EXPECT_EQ(evaluateWith("count_of(" + query + ") > 0", nullptr), Truth::Unknown);
	EXPECT_EQ(evaluateWith("target != self or target == target", &engine), Truth::Unknown) << "a drawn thing is no entity to compare";
	EXPECT_EQ(evaluateWith("distance(target) >= 0", nullptr), Truth::Unknown);
	EXPECT_EQ(evaluateWith("built_by_self(target) >= 0", &engine), Truth::Unknown) << "answered by nothing";
	EXPECT_EQ(evaluateWith("opinion(target) >= 0", &engine), Truth::Unknown) << "the files' relationships term";
	EXPECT_FALSE(vocabulary.parse("count_of(human/no_such_query) > 0").ok());
	EXPECT_FALSE(vocabulary.parse("distance > 0").ok()) << "a fact takes its target";

	const assets::ConditionConfigLoad load = loadWithMod(R"(<Term name="distance" result="Truth"><Parameter type="Target"/></Term>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();
	ConditionVocabulary modded;
	EXPECT_EQ(
		buildSimVocabulary(modded, load.config, ecs::testing::shippedTraits(), names.names()),
		std::vector<std::string>{"'distance' is provided with types that do not match its declaration"}
	);
}

TEST(SimTermsData, TaskGroupMistakesAreReportedWhenTheSimBinds) {
	const assets::ConditionConfigLoad load =
		loadWithMod(R"(<TaskGroup name="busy">haul_from_pile dance</TaskGroup><TaskGroup name="craft_at_station">build</TaskGroup>)");
	ASSERT_TRUE(load.errors.empty()) << load.errors.front();
	ConditionVocabulary			   vocabulary;
	const std::vector<std::string> errors =
		buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), ecs::testing::LibraryNames::of(ecs::testing::shippedEntries()).names());
	const auto					   mentions = [&](const std::string& text) {
		return std::ranges::any_of(errors, [&](const std::string& error) { return error.find(text) != std::string::npos; });
	};
	EXPECT_TRUE(mentions("task group 'busy': no chain is called 'dance'")) << ::testing::PrintToString(errors);
	EXPECT_TRUE(mentions("task group 'craft_at_station': its name is already a chain")) << ::testing::PrintToString(errors);
	EXPECT_EQ(errors.size(), 2U) << ::testing::PrintToString(errors);
}

// A term the sim answers with names, misspelled in the files, is one error: the names it would take go nowhere.
TEST(SimTermsData, AMisspelledTermTheSimNamesIsOneError) {
	for (const auto& [term, misspelled] : {std::pair{"need", "ned"}, std::pair{"count_of", "count_off"}}) {
		assets::ConditionConfigLoad load = assets::loadConditionConfig(shippedConditions());
		ASSERT_TRUE(load.errors.empty()) << load.errors.front();
		const auto declared = std::ranges::find(load.config.terms, std::string(term), &assets::ConditionTermDef::name);
		ASSERT_NE(declared, load.config.terms.end()) << term;
		declared->name = misspelled;
		ConditionVocabulary vocabulary;
		EXPECT_EQ(
			buildSimVocabulary(vocabulary, load.config, ecs::testing::shippedTraits(), ecs::testing::LibraryNames::of(ecs::testing::shippedEntries()).names()),
			std::vector<std::string>{"'" + std::string(term) + "' is not declared in the condition vocabulary"}
		);
	}
}
