// The shipped low-mood behaviors, each on its shipped entry through the real roll and decision: picked when its
// requirements hold, its chain run, its end, its relief or none, and its cooldown; and the requirements that keep an
// episode from starting with its end already come or nothing to do. See /docs/design/game-systems/colonists/mood.md
// (Behaviors) and /docs/technical/behavior-data-migration.md (ticket 43, stage 3 design).

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ShippedPriorityConfig.test.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"

#include "../ActionEntries.h"
#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../SyntheticEntries.test.h"
#include "../ThoughtTesting.test.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/SourceReachMemo.h"
#include "../components/Task.h"
#include "../components/Thoughts.h"
#include "../components/Transform.h"

#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ecs::test {

	namespace {

		constexpr uint32_t kSeed = 20261212;

		/// A mood the shipped curve, its most chance made 1, rolls at every look, and every shipped ramp is full at.
		constexpr float kLowMood = 5.0F;

		/// Chains named as the vocabulary's task groups name work's, which the groups need to read; a colonist ordered to
		/// the carry-in has a work task as current_task(work) reads one. Its action outlasts every test.
		constexpr const char* kOrders = R"(<orders>
  <order id="carry_here" label="Carry" on="ground" chain="carry_in"/>
  <chain id="carry_in"><go to="target"/><do action="carry_goods"/></chain>
  <chain id="craft_at_station"><do action="carry_goods"/></chain>
  <chain id="cut_and_carry_in"><do action="carry_goods"/></chain>
  <chain id="haul_from_pile"><do action="carry_goods"/></chain>
  <chain id="haul_from_container"><do action="carry_goods"/></chain>
  <chain id="place_packaged"><do action="carry_goods"/></chain>
  <chain id="build"><do action="carry_goods"/></chain>
  <chain id="deconstruct"><do action="carry_goods"/></chain>
  <chain id="clear_site"><do action="carry_goods"/></chain>
</orders>)";

		constexpr const char* kActions = R"(<actions>
  <action id="carry_goods" label="Carry" seconds="100000" hands="any" interruptable="true"/>
</actions>)";

		/// The feelings the shipped announcements and reliefs name beyond the tests' own.
		constexpr const char* kFeelings = R"(
  <feeling id="bored" label="Bored"/>
  <feeling id="weary" label="Weary"/>
)";

		/// The shipped mood thoughts, the body of their `<thoughts>` file.
		std::string shippedMoodThoughts() {
			std::ifstream	  file(testing::repoConfig() / "thoughts" / "mood.xml");
			const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			const std::size_t open = text.find("<thoughts>");
			const std::size_t close = text.rfind("</thoughts>");
			return open == std::string::npos || close == std::string::npos ? std::string() : text.substr(open + 10, close - open - 10);
		}

	} // namespace

	class LowMoodBehaviorsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			ASSERT_TRUE(loadShippedPriorityConfig());
			// The shipped tuning with every look rolling, so a test reads the pick, not the curve.
			std::ifstream shipped(testing::repoHuman() / "mood.xml");
			std::string	  text((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
			const std::size_t chance = text.find("maxChance=\"0.3\"");
			ASSERT_NE(chance, std::string::npos);
			text.replace(chance, 15, "maxChance=\"1\"");
			std::ofstream(moodFolder.path() / "mood.xml") << text;
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(moodFolder.path(), "mood.xml")) << ::testing::PrintToString(assets::MoodConfig::Get().problems());
			ASSERT_TRUE(assets::MemoryConfig::Get().loadFromFile(testing::repoHuman(), "memory.xml"));
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().registerSyntheticDefinition("Test_LowMoodBehaviors_IdZeroReservation", 0);
			assets::AssetRegistry::Get().registerSyntheticDefinition(std::string(kHumanDefinition), 0);
			world = std::make_unique<World>();
			time = &world->registerSystem<TimeSystem>();
			world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), kSeed);
		}

		void TearDown() override {
			world.reset();
			assets::MoodConfig::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
		}

		/// The shipped behaviors and actions with the tests' order, and the creature Moody, who includes eating, sleeping, wandering,
		/// and the shipped low-mood behavior `behavior`; wired into the world with the shipped mood thoughts.
		void load(const std::string& behavior) {
			entries = std::make_unique<testing::SyntheticEntries>(
				"low-mood-behaviors",
				testing::SyntheticEntryOptions{
					.definitions = testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}, .creatures = {"Moody"}
				}
			);
			entries->write("actions/test.xml", kActions);
			entries->write("orders/orders.xml", kOrders);
			entries->write(
				"creatures/Moody/Moody.xml",
				R"(<AssetDefinitions><AssetDef><defName>Moody</defName><assetType>simple</assetType><creature mood="true">)"
				R"(<behavior id="human/eating"/><behavior id="human/sleeping"/><behavior id="common/wandering"/><behavior id=")" +
					behavior + R"("/><moodCost need="hunger" cost="25"/><moodCost need="energy" cost="20"/></creature></AssetDef></AssetDefinitions>)"
			);
			loaded = entries->load();
			ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			actions = resolveActionEntries(loaded.library);
			ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
			world->registerSystem<ActionSystem>(actions.actions, kSeed);
			thoughtTypes = std::make_unique<testing::TestThoughtTypes>(kFeelings + shippedMoodThoughts());
			ASSERT_TRUE(thoughtTypes->errors.empty()) << ::testing::PrintToString(thoughtTypes->errors);
			world->registerSystem<ThoughtSystem>(thoughtTypes->types, kSeed);
			testing::LibraryNames names = testing::LibraryNames::of(testing::shippedEntries());
			names.lowMoodBehaviors = conditions::lowMoodBehaviorsOf(loaded.library);
			names.queryIds = queryIdsOf(loaded.library);
			names.chainIds = chainIdsOf(loaded.library);
			vocabulary = std::make_unique<conditions::ConditionVocabulary>();
			std::vector<assets::ConditionKindDef> kinds;
			const std::vector<std::string>		  vocabularyErrors =
				loadConditionVocabulary(*vocabulary, kinds, testing::repoConfig() / "conditions", testing::shippedTraits(), names.names());
			ASSERT_TRUE(vocabularyErrors.empty()) << ::testing::PrintToString(vocabularyErrors);
			wired = testing::WiredChains::of(loaded.library, actions.actions, &thoughtTypes->types, *vocabulary, kinds);
			ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
			testing::wireChains(*world, loaded.library, wired);
		}

		/// A colony member of the creature Moody at `mood`, which nothing changes (no MoodSystem runs), every need full.
		EntityID colonist(float mood, glm::vec2 at = {0.0F, 0.0F}) {
			const EntityID entity = world->createEntity();
			world->addComponent<Position>(entity, Position{at});
			world->addComponent<AgentRadius>(entity, AgentRadius{});
			world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(entity, MovementTarget{{0.0F, 0.0F}, 2.0F, false});
			world->addComponent<NeedsComponent>(entity, testing::shippedNeeds());
			world->addComponent<Memory>(entity, Memory{});
			world->addComponent<Inventory>(entity, Inventory::createForColonist());
			world->addComponent<Task>(entity, Task{});
			world->addComponent<DecisionTrace>(entity, DecisionTrace{});
			world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
			world->addComponent<Appearance>(entity, Appearance{"Moody"});
			world->addComponent<Action>(entity, Action{});
			world->addComponent<Mood>(entity, Mood{.value = mood});
			joinColony(*world, entity);
			for (Need& need : world->getComponent<NeedsComponent>(entity)->all()) {
				need.value = 100.0F;
			}
			return entity;
		}

		void needAt(EntityID entity, NeedType need, float value) { world->getComponent<NeedsComponent>(entity)->get(need).value = value; }

		/// He is ordered to the stand-in work where he stands, and is at it.
		void atWork(EntityID entity) {
			auto&			ai = world->getSystem<AIDecisionSystem>();
			ChainTarget		here;
			const glm::vec2 at = world->getComponent<Position>(entity)->value;
			here.kind = ChainTarget::Kind::Place;
			here.position = at;
			here.goal = at;
			ASSERT_EQ(ai.issueOrder(entity, loaded.library.findOrder("carry_here"), here), AIDecisionSystem::OrderRefusal::None);
			world->update(0.016F);
			ASSERT_TRUE(running(entity, "carry_in"));
			ASSERT_TRUE(testing::isPerforming(*world->getComponent<Action>(entity), "carry_goods"));
		}

		/// The roll looks at him at the next update, as a game hour since its last look does.
		void lookNow(EntityID entity) {
			MoodTendencies* tendencies = world->getComponent<MoodTendencies>(entity);
			ASSERT_NE(tendencies, nullptr) << "the roll has not seen him";
			tendencies->lookedAt = time->simulationSeconds() - kSimulationSecondsPerGameHour;
		}

		/// `count` game minutes pass, then the world updates with a decision's interval.
		void minutes(float count) {
			time->skipTime(count);
			world->update(0.6F);
		}

		[[nodiscard]] std::size_t thoughtsOf(EntityID entity, const char* thought) const {
			const auto*				 thoughts = world->getComponent<Thoughts>(entity);
			const ThoughtEventTypeId type = thoughtTypes->type(thought);
			return thoughts == nullptr ? 0U : static_cast<std::size_t>(std::ranges::count(thoughts->record, type, &Thought::eventType));
		}

		[[nodiscard]] const Thought* heldThought(EntityID entity, const char* thought) const {
			const auto*				 thoughts = world->getComponent<Thoughts>(entity);
			const ThoughtEventTypeId type = thoughtTypes->type(thought);
			for (const ThoughtId id : thoughts != nullptr ? thoughts->heldIds : std::vector<ThoughtId>{}) {
				if (const Thought* held = findThought(*thoughts, id); held != nullptr && held->eventType == type) {
					return held;
				}
			}
			return nullptr;
		}

		[[nodiscard]] bool running(EntityID entity, std::string_view chain) const {
			return testing::isRunning(loaded.library, *world->getComponent<Task>(entity), chain);
		}

		[[nodiscard]] bool performing(EntityID entity, std::string_view action) const {
			return testing::isPerforming(*world->getComponent<Action>(entity), action);
		}

		[[nodiscard]] bool inEpisode(EntityID entity) const { return world->getComponent<LowMoodEpisode>(entity) != nullptr; }

		[[nodiscard]] std::optional<std::string> labelOf(EntityID entity) const {
			return world->getSystem<AIDecisionSystem>().lowMoodLabelOf(entity, *world->getComponent<Task>(entity));
		}

		/// His cooldown ends `hours` game hours from now.
		void expectCooldown(EntityID entity, double hours) const {
			EXPECT_NEAR(
				world->getComponent<MoodTendencies>(entity)->cooldownEndsAt, time->simulationSeconds() + (hours * kSimulationSecondsPerGameHour), 2.0
			);
		}

		/// The shipped entry of `behavior`.
		[[nodiscard]] const assets::LowMoodEntry& entryOf(const char* behavior) const {
			return *loaded.library.behaviors[loaded.library.findBehavior(behavior).index].lowMood;
		}

		std::unique_ptr<World>							 world;
		TimeSystem*										 time = nullptr;
		test_support::TempFolder						 moodFolder{"low-mood-behaviors-tuning"};
		std::unique_ptr<testing::SyntheticEntries>		 entries;
		assets::EntryLoad								 loaded;
		ActionEntriesLoad								 actions;
		std::unique_ptr<testing::TestThoughtTypes>		 thoughtTypes;
		std::unique_ptr<conditions::ConditionVocabulary> vocabulary;
		testing::WiredChains							 wired;
	};

	// Hold it together is given at the roll and over there: "Kept it together" and one more "Bottled up", his task as it
	// was, at work or asleep, no relief, and its hour's cooldown. Nothing in the world changes, so nothing shows it.
	TEST_F(LowMoodBehaviorsTest, HoldItTogetherLeavesAWorkerAtWorkAndASleeperAsleep) {
		load("human/hold_it_together");
		EXPECT_EQ(entryOf("human/hold_it_together").toast, assets::ToastLevel::None);
		const EntityID worker = colonist(kLowMood);
		world->update(0.016F);
		atWork(worker);
		const uint64_t workedUnder = world->getComponent<Task>(worker)->instanceId;
		const float	   workDone = world->getComponent<Action>(worker)->elapsed;
		lookNow(worker);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(worker)) << "over as it is given";
		EXPECT_EQ(thoughtsOf(worker, "held_it_together"), 1U);
		ASSERT_NE(heldThought(worker, "bottled_up"), nullptr);
		EXPECT_EQ(heldThought(worker, "bottled_up")->count, 1U);
		EXPECT_EQ(world->getComponent<Task>(worker)->instanceId, workedUnder) << "his task untouched";
		EXPECT_TRUE(running(worker, "carry_in"));
		EXPECT_TRUE(performing(worker, "carry_goods"));
		EXPECT_GE(world->getComponent<Action>(worker)->elapsed, workDone) << "his action goes on, not started again";
		EXPECT_EQ(world->getComponent<MoodTendencies>(worker)->inARow, 1U);
		expectCooldown(worker, 1.0);

		// No roll wakes a sleeper, and the dev verb's hold, which only gives thoughts, leaves him asleep.
		const EntityID sleeper = colonist(kLowMood, {10.0F, 0.0F});
		needAt(sleeper, NeedType::Energy, 25.0F);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(performing(sleeper, "human/sleep"));
		const uint64_t sleptUnder = world->getComponent<Task>(sleeper)->instanceId;
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(sleeper, "human/hold_it_together", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.016F);
		EXPECT_TRUE(performing(sleeper, "human/sleep")) << "he sleeps on";
		EXPECT_EQ(world->getComponent<Task>(sleeper)->instanceId, sleptUnder);
		EXPECT_EQ(thoughtsOf(sleeper, "bottled_up"), 1U);
		world.reset();
	}

	// Dawdle: only a colonist with work dawdles; he stops at it and stands, "Dawdling". Its end on mood back at his roll
	// line is false at any pick, so it does not end at its first asking; it ends once his mood is up, or at 6 h, with no
	// relief and his 12-hour cooldown begun.
	TEST_F(LowMoodBehaviorsTest, DawdleStopsAWorkerUntilHisMoodIsUpOrSixHoursPass) {
		load("human/dawdle");
		EXPECT_EQ(entryOf("human/dawdle").toast, assets::ToastLevel::None);
		const EntityID worker = colonist(kLowMood);
		const EntityID idle = colonist(kLowMood, {20.0F, 0.0F});
		const EntityID slower = colonist(kLowMood, {40.0F, 0.0F});
		world->update(0.016F);
		atWork(worker);
		atWork(slower);
		lookNow(worker);
		lookNow(idle);
		lookNow(slower);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(idle)) << "no work, no dawdling";
		EXPECT_EQ(thoughtsOf(idle, "dawdled"), 0U);
		for (const EntityID dawdler : {worker, slower}) {
			ASSERT_TRUE(inEpisode(dawdler));
			EXPECT_TRUE(running(dawdler, "human/dawdle"));
			EXPECT_TRUE(performing(dawdler, "human/dawdle")) << "where he stands";
			EXPECT_EQ(labelOf(dawdler), std::optional<std::string>("Dawdling"));
			EXPECT_EQ(thoughtsOf(dawdler, "dawdled"), 1U);
		}

		minutes(2.0F);
		ASSERT_TRUE(inEpisode(worker)) << "its end was not true at the pick";
		world->getComponent<Mood>(worker)->value = 50.0F;
		minutes(1.0F);
		EXPECT_FALSE(inEpisode(worker)) << "his mood is back up";
		expectCooldown(worker, 12.0);
		EXPECT_TRUE(inEpisode(slower));
		minutes(355.0F);
		EXPECT_TRUE(inEpisode(slower)) << "inside its 6 hours";
		minutes(3.0F);
		EXPECT_FALSE(inEpisode(slower)) << "6 hours from the act";
		expectCooldown(slower, 12.0);
		world.reset();
	}

	// Wander off alone: he walks 15 to 30 m off and lingers there; at 3 h, or when a need turns urgent, it is over with
	// "Walked it off" (small: +3 for 6 h) and its 12-hour cooldown. A colonist the roll catches with an urgent need does
	// not wander off, since its end would be true at once.
	TEST_F(LowMoodBehaviorsTest, WanderOffWalksOffAndLingersUntilThreeHoursOrAnUrgentNeed) {
		load("human/wander_off");
		EXPECT_EQ(entryOf("human/wander_off").toast, assets::ToastLevel::None);
		const EntityID low = colonist(kLowMood);
		const EntityID hungry = colonist(kLowMood, {0.0F, 80.0F});
		const EntityID cut = colonist(kLowMood, {80.0F, 0.0F});
		needAt(hungry, NeedType::Hunger, 20.0F);
		world->update(0.016F);
		lookNow(low);
		lookNow(hungry);
		lookNow(cut);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(hungry)) << "an urgent need keeps it out";
		EXPECT_EQ(thoughtsOf(hungry, "wandered_off"), 0U);

		for (const EntityID walker : {low, cut}) {
			ASSERT_TRUE(inEpisode(walker));
			ASSERT_TRUE(running(walker, "human/wander_off"));
			EXPECT_EQ(labelOf(walker), std::optional<std::string>("Wandering off alone"));
			EXPECT_EQ(thoughtsOf(walker, "wandered_off"), 1U);
			Task&			task = *world->getComponent<Task>(walker);
			const glm::vec2 from = world->getComponent<Position>(walker)->value;
			const float		off = glm::distance(task.targetPosition, from);
			EXPECT_GE(off, 15.0F - 0.5F);
			EXPECT_LE(off, 30.0F + 0.5F);
			world->getComponent<Position>(walker)->value = task.targetPosition;
			task.state = TaskState::Arrived;
		}
		world->update(0.016F);
		ASSERT_TRUE(performing(low, "human/linger"));
		ASSERT_TRUE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value());

		minutes(30.0F);
		needAt(cut, NeedType::Hunger, 20.0F);
		minutes(2.0F);
		EXPECT_FALSE(inEpisode(cut)) << "an urgent need ends it";
		EXPECT_NE(heldThought(cut, "walked_it_off"), nullptr) << "it ran its course";
		EXPECT_TRUE(inEpisode(low));
		minutes(146.0F);
		EXPECT_TRUE(inEpisode(low)) << "inside its 3 hours";
		minutes(3.0F);
		EXPECT_FALSE(inEpisode(low)) << "3 hours from the act";
		const Thought* relief = heldThought(low, "walked_it_off");
		ASSERT_NE(relief, nullptr);
		ASSERT_TRUE(relief->moodEffect.has_value());
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 3.0F);
		EXPECT_FLOAT_EQ(relief->moodEffect->durationGameHours, 6.0F);
		expectCooldown(low, 12.0);
		world.reset();
	}

	// Oversleep: with no bed he lies where he is, "Sleeping in", and sleeps the night's sleep through though he is rested,
	// so its act begins; then he lies in 4 h more, and it is over with "Slept it off" and its day's cooldown.
	TEST_F(LowMoodBehaviorsTest, OversleepSleepsThroughThenLiesIn) {
		load("human/oversleep");
		EXPECT_EQ(entryOf("human/oversleep").toast, assets::ToastLevel::None);
		const EntityID low = colonist(kLowMood);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(low));
		ASSERT_TRUE(running(low, "human/oversleep"));
		EXPECT_EQ(labelOf(low), std::optional<std::string>("Sleeping in"));
		EXPECT_EQ(thoughtsOf(low, "stayed_in_bed"), 1U);
		world->update(0.016F);
		ASSERT_TRUE(performing(low, "human/sleep")) << "rested, he sleeps all the same";
		EXPECT_TRUE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value()) << "so its act begins";
		bool layIn = false;
		for (int second = 0; second < 500 && !layIn; ++second) {
			world->update(1.0F);
			layIn = performing(low, "human/lie_in");
		}
		ASSERT_TRUE(layIn) << "the night's sleep, then the lie-in";
		EXPECT_TRUE(inEpisode(low));
		for (int second = 0; second < 260 && inEpisode(low); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(low));
		EXPECT_NE(heldThought(low, "slept_it_off"), nullptr);
		expectCooldown(low, 24.0);
		world.reset();
	}

	// Skip hygiene / go anywhere: with something to relieve, he relieves himself where he stands, "Going wherever", and it
	// is over when done, with no relief and its 6-hour cooldown. A colonist with nothing to relieve never does it.
	TEST_F(LowMoodBehaviorsTest, GoAnywhereRelievesWhereHeStandsOnlyWithSomethingToRelieve) {
		load("human/go_anywhere");
		EXPECT_EQ(entryOf("human/go_anywhere").toast, assets::ToastLevel::None);
		const EntityID low = colonist(kLowMood);
		const EntityID empty = colonist(kLowMood, {20.0F, 0.0F});
		needAt(low, NeedType::Bladder, 60.0F);
		world->update(0.016F);
		lookNow(low);
		lookNow(empty);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(empty)) << "nothing to relieve";
		EXPECT_EQ(thoughtsOf(empty, "went_wherever"), 0U);
		ASSERT_TRUE(inEpisode(low));
		EXPECT_TRUE(running(low, "human/go_here"));
		EXPECT_TRUE(performing(low, "human/relieve_both"));
		EXPECT_EQ(labelOf(low), std::optional<std::string>("Going wherever"));
		EXPECT_EQ(thoughtsOf(low, "went_wherever"), 1U);
		for (int second = 0; second < 10 && inEpisode(low); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(low));
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(low)->get(NeedType::Bladder).value, 100.0F);
		expectCooldown(low, 6.0);
		world.reset();
	}

} // namespace ecs::test
