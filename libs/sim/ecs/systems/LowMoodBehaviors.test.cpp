// The shipped low-mood behaviors, each on its shipped entry through the real roll and decision: picked when its
// requirements hold, its chain run, its end, its relief or none, and its cooldown; and the requirements that keep an
// episode from starting with its end already come or nothing to do. See /docs/design/game-systems/colonists/mood.md
// (Behaviors) and /docs/development-log/plans/2026-12-14-behavior-data-migration.md (ticket 43, stage 3 design).

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "CollisionSystem.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "ShippedPriorityConfig.test.h"
#include "ThoughtSourceSystem.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ActionEntries.h"
#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../ShippedConfig.test.h"
#include "../SyntheticEntries.test.h"
#include "../ThoughtTesting.test.h"
#include "../WorkPriorities.h"
#include "../StorageChanges.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Colonist.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/PlayerControlled.h"
#include "../components/ResourceStack.h"
#include "../components/Attributes.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"
#include "../components/Thoughts.h"
#include "../components/Location.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/NearPlaces.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;

namespace ecs::test {

	namespace {

		/// A mood the shipped curve, its most chance made 1, rolls at every look, and every shipped ramp is full at.
		constexpr float kLowMood = 5.0F;

		/// Game minutes past an episode's hours its end may come: the hours are asked at his decisions.
		constexpr double kDecisionSlack = 0.7;

		/// The work-group chains the shipped gathering work leaves out, named as the vocabulary's task groups name them,
		/// which the groups need to read; a colonist ordered to the carry runs one, a task current_task(work) reads as
		/// work. Its action outlasts every test.
		constexpr const char* kOrders = R"(<orders>
  <order id="carry_here" label="Carry" on="ground" chain="build"/>
  <chain id="build"><go to="target"/><do action="carry_goods"/></chain>
  <chain id="craft_at_station"><do action="carry_goods"/></chain>
  <chain id="haul_from_container"><do action="carry_goods"/></chain>
  <chain id="place_packaged"><do action="carry_goods"/></chain>
  <chain id="deconstruct"><do action="carry_goods"/></chain>
  <chain id="cut_marked"><do action="carry_goods"/></chain>
</orders>)";

		constexpr const char* kActions = R"(<actions>
  <action id="carry_goods" label="Carry" seconds="100000" hands="any" interruptable="true"/>
</actions>)";

		/// The feelings the shipped announcements and reliefs name beyond the tests' own.
		constexpr const char* kFeelings = R"(
  <feeling id="bored" label="Bored"/>
  <feeling id="weary" label="Weary"/>
  <feeling id="smug" label="Smug"/>
  <feeling id="uneasy" label="Uneasy"/>
  <feeling id="desperate" label="Desperate"/>
  <feeling id="amused" label="Amused"/>
)";

		/// The body of the shipped thought config's `<thoughts>` file `name`.
		std::string shippedThoughtsFile(const char* name) {
			std::ifstream	  file(testing::repoConfig() / "thoughts" / name);
			const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
			const std::size_t open = text.find("<thoughts>");
			const std::size_t close = text.rfind("</thoughts>");
			return open == std::string::npos || close == std::string::npos ? std::string() : text.substr(open + 10, close - open - 10);
		}

		/// The shipped thought `id` of `file` in the thought config, as written.
		std::string shippedThought(const char* file, const std::string& id) {
			std::ifstream	  read(testing::repoConfig() / "thoughts" / file);
			const std::string text((std::istreambuf_iterator<char>(read)), std::istreambuf_iterator<char>());
			const std::size_t open = text.find("<thought id=\"" + id + "\"");
			const std::size_t close = open == std::string::npos ? std::string::npos : text.find("</thought>", open);
			return close == std::string::npos ? std::string() : text.substr(open, close + 10 - open);
		}

	} // namespace

	class LowMoodBehaviorsTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			ASSERT_TRUE(loadShippedPriorityConfig());
			// The shipped tuning with every look rolling, so a test reads the pick, not the curve.
			useTuning({{"maxChance=\"0.3\"", "maxChance=\"1\""}});
			ASSERT_TRUE(assets::MemoryConfig::Get().loadFromFile(testing::repoHuman(), "memory.xml"));
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().registerSyntheticDefinition(std::string(kHumanDefinition), 0);
			assets::AssetDefinition berry;
			berry.defName = "Berry";
			berry.label = "Berry";
			berry.itemProperties = assets::ItemProperties{};
			berry.itemProperties->stackSize = 20;
			berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			berry.capabilities.carryable = assets::CarryableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(berry));
			world = std::make_unique<World>();
			time = &world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		}

		void TearDown() override {
			world.reset();
			assets::MoodConfig::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
		}

		/// The shipped mood tuning with each (from, to) of `replaced` replaced.
		void useTuning(const std::vector<std::pair<std::string, std::string>>& replaced) {
			std::ifstream shipped(testing::repoHuman() / "mood.xml");
			std::string	  text((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
			for (const auto& [from, to] : replaced) {
				const std::size_t at = text.find(from);
				ASSERT_NE(at, std::string::npos) << from;
				text.replace(at, from.size(), to);
			}
			std::ofstream(moodFolder.path() / "mood.xml") << text;
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(moodFolder.path(), "mood.xml")) << ::testing::PrintToString(assets::MoodConfig::Get().problems());
		}

		/// The shipped behaviors, actions, and gathering work (hauling piles in) with the tests' order, and the creature
		/// Moody, who includes eating, sleeping, dressing, wandering, and the shipped `behaviors` (low-mood ones, and enjoying nature
		/// for a need of Recreation); wired into the world with the shipped mood thoughts. Work is offered only for the goals a test makes.
		void load(const std::vector<std::string>& behaviors) {
			std::string included;
			for (const std::string& behavior : behaviors) {
				included += R"(<behavior id=")" + behavior + R"("/>)";
				included += behavior == "human/enjoying_nature" ? R"(<moodCost need="recreation" cost="15"/>)" : "";
			}
			entries = std::make_unique<testing::SyntheticEntries>(
				"low-mood-behaviors",
				testing::SyntheticEntryOptions{
					.definitions = testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}, .creatures = {"Moody"}
				}
			);
			entries->write("actions/test.xml", kActions);
			entries->write("orders/orders.xml", kOrders);
			std::ifstream	  shipped(testing::repoConfig() / "work" / "gathering.xml");
			const std::string gathering((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
			ASSERT_FALSE(gathering.empty());
			entries->write("work/gathering.xml", gathering);
			entries->write(
				"work/rows.xml",
				R"(<colonyWork><row id="gathering" label="Gathering"/><row id="hauling" label="Hauling"/>)"
				R"(<row id="recreation" label="Recreation"><match need="recreation"/></row></colonyWork>)"
			);
			entries->write(
				"creatures/Moody/Moody.xml",
				R"(<AssetDefinitions><AssetDef><defName>Moody</defName><assetType>simple</assetType><creature mood="true">)"
				R"(<behavior id="human/eating"/><behavior id="human/sleeping"/><behavior id="human/dressing"/><behavior id="common/wandering"/>)" + included +
					R"(<moodCost need="hunger" cost="25"/><moodCost need="energy" cost="20"/></creature></AssetDef></AssetDefinitions>)"
			);
			loaded = entries->load();
			ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			actions = resolveActionEntries(loaded.library);
			ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
			world->registerSystem<ActionSystem>(actions.actions);
			// The shipped tuning replaces the tests' own, so the shipped lines are held to the game's line length.
			thoughtTypes = std::make_unique<testing::TestThoughtTypes>(
				kFeelings + shippedThoughtsFile("mood.xml") + shippedThought("events.xml", "slept_on_ground") + shippedThought("events.xml", "slept_in_bed"),
				shippedThoughtsFile("tuning.xml")
			);
			ASSERT_TRUE(thoughtTypes->errors.empty()) << ::testing::PrintToString(thoughtTypes->errors);
			world->registerSystem<ThoughtSystem>(thoughtTypes->types);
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
			ecs::setPosition(*world, entity, kLanding + at);
			world->addComponent<AgentRadius>(entity, AgentRadius{});
			world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
			world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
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

		/// Colonists walk, push each other apart, and stop beside what they walk to, as in the game.
		void walking() {
			world->registerSystem<MovementSystem>();
			world->registerSystem<PhysicsSystem>();
			world->registerSystem<CollisionSystem>();
		}

		/// Each episode toast as its act raises it, with who it names.
		void hearToasts() {
			world->getSystem<ActionSystem>().setEpisodeActCallback([this](EntityID raisedFor) {
				const std::optional<AIDecisionSystem::EpisodeToast> toast = world->getSystem<AIDecisionSystem>().episodeToastOf(raisedFor);
				ASSERT_TRUE(toast.has_value()) << "every social behavior raises a toast";
				toasts.emplace_back(raisedFor, *toast);
			});
		}

		void name(EntityID entity, const char* called) { world->addComponent<Colonist>(entity, Colonist{.name = called}); }

		/// `who` saw `other` where he stands, at this moment of the clock.
		void knows(EntityID who, EntityID other) {
			const uint32_t	human = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(other)->point);
			world->getComponent<Memory>(who)->rememberDynamicEntity(MoverName(other), human, kLanding + at, time->simulationSeconds());
		}

		/// What he is doing, to tell it untouched by another's episode: his task, his action and how far along it is, and
		/// his claims.
		struct Doing {
			uint64_t																	  task = 0;
			std::string																	  action;
			float																		  elapsed = 0.0F;
			std::vector<std::tuple<ClaimTarget, uint32_t, uint32_t, uint16_t, ClaimKind>> claims;
		};

		[[nodiscard]] Doing doingOf(EntityID entity) const {
			const Task&	  task = *world->getComponent<Task>(entity);
			const Action& action = *world->getComponent<Action>(entity);
			Doing		  doing{
					  .task = task.instanceId,
					  .action = action.values != nullptr ? action.values->id : std::string(),
					  .elapsed = action.elapsed,
			  };
			for (const Claim& claim : task.claims) {
				doing.claims.emplace_back(claim.target(), claim.itemDefNameId(), claim.quantity(), claim.slotIndex(), claim.kind());
			}
			return doing;
		}

		/// He goes on with what he was doing before: the same task, the same action further along, the same claims.
		void expectUntouched(EntityID entity, const Doing& before) const {
			const Doing now = doingOf(entity);
			EXPECT_EQ(now.task, before.task) << "his task untouched";
			EXPECT_EQ(now.action, before.action) << "his action goes on";
			EXPECT_GT(now.elapsed, before.elapsed) << "and further along, not started again";
			EXPECT_EQ(now.claims, before.claims) << "his claims as they were";
		}

		/// His thought `thought`'s label as the Log shows it, {subject} named.
		[[nodiscard]] std::string labelOfThought(EntityID entity, const char* thought) const {
			const Thought* held = heldThought(entity, thought);
			return held == nullptr ? std::string() : renderThoughtLabel(thoughtTypes->types, *world->getComponent<Thoughts>(entity), *held);
		}

		/// His last thought `thought`'s label as the Log shows it, held or not: an announcement has no mood to hold.
		[[nodiscard]] std::string labelOfLogged(EntityID entity, const char* thought) const {
			const auto*				 thoughts = world->getComponent<Thoughts>(entity);
			const ThoughtEventTypeId type = thoughtTypes->type(thought);
			const auto				 logged = std::ranges::find(thoughts->record, type, &Thought::eventType);
			return logged == thoughts->record.end() ? std::string() : renderThoughtLabel(thoughtTypes->types, *thoughts, *logged);
		}

		/// Updates of `seconds` each, until `done` or `most` of them.
		template <typename Until> void updateUntil(Until done, int most, float seconds) {
			for (int tick = 0; tick < most && !done(); ++tick) {
				world->update(seconds);
			}
		}

		/// The thought sources hear the actions, as the game's do, so a finished sleep gives its thought.
		void hearActions() {
			VisionSystem& vision = world->registerSystem<VisionSystem>();
			world->registerSystem<ThoughtSourceSystem>(thoughtTypes->types).listenTo(world->getSystem<ActionSystem>(), vision);
		}

		void needAt(EntityID entity, std::string_view need, float value) { world->getComponent<NeedsComponent>(entity)->get(need).value = value; }

		/// He is ordered to the stand-in work where he stands, and is at it.
		void atWork(EntityID entity) {
			auto&			ai = world->getSystem<AIDecisionSystem>();
			ChainTarget		here;
			const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(entity)->point);
			here.identity = PointPlace{};
			here.position = kLanding + at;
			here.goal = kLanding + at;
			ASSERT_EQ(ai.issueOrder(entity, loaded.library.findOrder("carry_here"), here), AIDecisionSystem::OrderRefusal::None);
			world->update(0.016F);
			ASSERT_TRUE(running(entity, "build"));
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
			time->skipTime(count * kSimulationSecondsPerGameMinute);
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

		/// His task line, as the info panel reads it: the behavior's label with its target named.
		[[nodiscard]] std::optional<std::string> labelOf(EntityID entity) const {
			const Task& task = *world->getComponent<Task>(entity);
			if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::LowMood) {
				return std::nullopt;
			}
			return task.reason;
		}

		/// What his roster card reads.
		[[nodiscard]] std::string cardOf(EntityID entity) const {
			const std::string* card = world->getSystem<AIDecisionSystem>().lowMoodCardOf(*world->getComponent<Task>(entity));
			return card != nullptr ? *card : std::string();
		}

		/// His cooldown ends `hours` game hours after the clock's present reading.
		void expectCooldown(EntityID entity, double hours) const {
			EXPECT_NEAR(
				world->getComponent<MoodTendencies>(entity)->cooldownEndsAt, time->simulationSeconds() + (hours * kSimulationSecondsPerGameHour), 2.0
			);
		}

		/// The shipped entry of `behavior`.
		[[nodiscard]] const assets::LowMoodEntry& entryOf(const char* behavior) const {
			return *loaded.library.behaviors[loaded.library.findBehavior(behavior).index].lowMood;
		}

		/// An item of `mass` kg a unit, `stackSize` to a stack, that is no food.
		static void registerGoods(const char* defName, float mass, uint32_t stackSize) {
			assets::AssetDefinition goods;
			goods.defName = defName;
			goods.label = defName;
			goods.itemProperties = assets::ItemProperties{};
			goods.itemProperties->stackSize = stackSize;
			goods.itemProperties->massKg = mass;
			goods.capabilities.carryable = assets::CarryableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(goods));
		}

		/// A storage container at `at` holding `count` of `item`, which the colony knows through each of `knownBy`.
		EntityID storeAt(glm::vec2 at, const char* item, uint32_t count, std::initializer_list<EntityID> knownBy) {
			const auto storageBit = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
			if (assets::AssetRegistry::Get().getDefNameId("Test_LowMoodStorage") == 0) {
				assets::AssetRegistry::Get().registerSyntheticDefinition("Test_LowMoodStorage", storageBit);
			}
			const EntityID store = world->createEntity();
			ecs::setPosition(*world, store, kLanding + at);
			world->addComponent<Appearance>(store, Appearance{"Test_LowMoodStorage"});
			world->addComponent<Inventory>(store, Inventory::createForStorage());
			world->addComponent<StorageConfiguration>(store, StorageConfiguration{});
			if (count > 0) {
				addItem(*world->getComponent<Inventory>(store), item, count);
			}
			const uint32_t definition = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodStorage");
			for (const EntityID entity : knownBy) {
				world->getComponent<Memory>(entity)->rememberWorldEntity(kLanding + at, definition, storageBit);
			}
			return store;
		}

		/// `store` takes `item`, keeping `minimum` of it for work.
		void accepts(EntityID store, const char* item, uint32_t minimum = 0) {
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(item);
			ASSERT_NE(def, nullptr) << item;
			world->getComponent<StorageConfiguration>(store)->setRule(StorageRule{.defName = item, .category = def->category, .minAmount = minimum});
		}

		/// The colony's haul goal stocking `store` with `items`, as StorageGoalSystem raises it.
		void haulTo(EntityID store, std::initializer_list<const char*> items) {
			GoalTask haul;
			haul.type = GoalType::Haul;
			haul.owner = GoalOwner::StorageGoalSystem;
			haul.destinationEntity = store;
			haul.destinationPosition = kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(store)->point));
			for (const char* item : items) {
				haul.acceptedDefNameIds.push_back(assets::AssetRegistry::Get().getDefNameId(item));
			}
			haul.status = GoalStatus::Available;
			GoalTaskRegistry::Get().createGoal(std::move(haul));
		}

		/// A loose pile of `count` of `item` at `at`, which each of `knownBy` remembers.
		EntityID pileAt(glm::vec2 at, const char* item, uint32_t count, std::initializer_list<EntityID> knownBy) {
			const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(item);
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			makeLoosePile(*world, pile, defNameId, kLanding + at, count);
			for (const EntityID entity : knownBy) {
				world->getComponent<Memory>(entity)->rememberWorldEntity(
					kLanding + at, defNameId, static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Carryable))
				);
			}
			return pile;
		}

		/// The units his task's claims hold of sources.
		[[nodiscard]] uint32_t sourceClaimedBy(EntityID entity) const {
			uint32_t held = 0;
			for (const Claim& claim : world->getComponent<Task>(entity)->claims) {
				held += claim.kind() == ClaimKind::SourceQuantity ? claim.quantity() : 0U;
			}
			return held;
		}

		[[nodiscard]] uint32_t stockOf(EntityID store, const char* item) const { return world->getComponent<Inventory>(store)->getQuantity(item); }

		[[nodiscard]] uint32_t carriedOf(EntityID entity, const char* item) const {
			return availableQuantity(*world->getComponent<Inventory>(entity), item);
		}

		/// A crafting station, the Workbench, at `at`, which each of `knownBy` knows of.
		void stationAt(glm::vec2 at, std::initializer_list<EntityID> knownBy) {
			if (assets::AssetRegistry::Get().getDefNameId("Test_LowMoodWorkbench") == 0) {
				assets::AssetDefinition station;
				station.defName = "Test_LowMoodWorkbench";
				station.label = "Workbench";
				station.capabilities.craftable = assets::CraftableCapability{};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(station));
			}
			const uint32_t definition = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodWorkbench");
			const auto	   craftableBit = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Craftable));
			for (const EntityID entity : knownBy) {
				world->getComponent<Memory>(entity)->rememberWorldEntity(kLanding + at, definition, craftableBit);
			}
		}

		/// What the chains set down on the ground, as the game lands it: what, where, and how many.
		void hearDrops() {
			world->getSystem<ActionSystem>().setDropResourceCallback(countedDrops([this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
				drops.push_back({.defName = defName, .at = {x, y}, .quantity = quantity});
			}));
		}

		/// The bio piles within `radius` of `at`.
		[[nodiscard]] std::size_t bioPilesNear(glm::vec2 at, float radius) {
			std::size_t piles = 0;
			for (auto [entity, appearance, position] : world->view<Appearance, Location>()) {
				(void)entity;
				piles += appearance.defName == "Misc_BioPile" && glm::distance(world::offset(kLanding, position.point), at) <= radius ? 1U : 0U;
			}
			return piles;
		}

		void expectRelief(EntityID entity, const char* thought, float mood, float hours) const {
			const Thought* relief = heldThought(entity, thought);
			ASSERT_NE(relief, nullptr) << thought;
			ASSERT_TRUE(relief->moodEffect.has_value());
			EXPECT_FLOAT_EQ(relief->moodEffect->amount, mood);
			EXPECT_FLOAT_EQ(relief->moodEffect->durationGameHours, hours);
		}

		/// What a colonist held of an episode in bursts, read as each burst he received landed: the mood of his one thought
		/// and its line.
		struct Received {
			std::vector<float>					 stings;
			std::vector<std::optional<uint16_t>> lines;
		};

		/// An episode in bursts run to its end: what each receiver held after each burst he received, each task line in
		/// turn, how many landed, when its act began, and when it ended.
		struct BurstsRun {
			std::unordered_map<EntityID, Received> received;
			std::vector<std::string>			   labels;
			uint32_t							   landed = 0;
			std::optional<double>				   firstAct;
			double								   endedAt = 0.0;
		};

		/// Updates of `seconds` each while `bob` is in his episode, at most `most`, `each` given the bursts landed after
		/// every update he is still in it; his receivers' thought `thought` read as each burst lands on them.
		template <typename Each> BurstsRun runBursts(EntityID bob, const char* thought, Each each, float seconds = 0.1F, int most = 4000) {
			BurstsRun run;
			for (int tick = 0; tick < most && inEpisode(bob); ++tick) {
				world->update(seconds);
				const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
				if (episode == nullptr) {
					run.endedAt = time->simulationSeconds();
					break;
				}
				const std::vector<BurstReceiver> receivers = episode->receivers;
				run.landed = episode->landed;
				if (!run.firstAct.has_value()) {
					run.firstAct = episode->actStartedAt;
				}
				if (const std::optional<std::string> label = labelOf(bob); label.has_value() && (run.labels.empty() || run.labels.back() != *label)) {
					run.labels.push_back(*label);
				}
				for (const BurstReceiver& receiver : receivers) {
					Received& got = run.received[receiver.colonist];
					if (receiver.heard > got.stings.size()) {
						const Thought* held = heldThought(receiver.colonist, thought);
						got.stings.push_back(held != nullptr && held->moodEffect.has_value() ? held->moodEffect->amount : 0.0F);
						got.lines.push_back(held != nullptr ? held->line : std::nullopt);
					}
				}
				each(run.landed);
			}
			return run;
		}

		/// Each line differs from the one before it, and every burst had one.
		static void expectNoLineTwiceRunning(const Received& got) {
			for (std::size_t burst = 0; burst < got.lines.size(); ++burst) {
				EXPECT_TRUE(got.lines[burst].has_value()) << "burst " << burst + 1 << " has a line";
				if (burst > 0) {
					EXPECT_NE(got.lines[burst], got.lines[burst - 1]) << "burst " << burst + 1 << " repeats the line before it";
				}
			}
		}

		/// `asker` in an episode of `bursts` bursts whose landed bursts went to each of `visits` in turn, as the bursts'
		/// queries read it: the last of them is the one he is on.
		void inBurstsVisiting(EntityID asker, uint32_t bursts, std::initializer_list<EntityID> visits) {
			world->removeComponent<LowMoodEpisode>(asker);
			world->addComponent<LowMoodEpisode>(asker, LowMoodEpisode{.bursts = bursts});
			LowMoodEpisode& episode = *world->getComponent<LowMoodEpisode>(asker);
			for (const EntityID visited : visits) {
				episode.visit(visited);
				++episode.run;
			}
		}

		/// The chance each colonist has of being drawn by the shipped query `query`, asked by `asker` where he stands with
		/// what he remembers: the weighted pick's own rule (a candidate's score less the lowest, plus one, over the total)
		/// applied to every candidate the query keeps.
		[[nodiscard]] std::unordered_map<EntityID, double> drawChances(EntityID asker, const char* query) {
			queries::QueryRequest request;
			request.query = loaded.library.findQuery(query);
			request.creature = asker;
			request.position = world->getComponent<Location>(asker)->point;
			request.memory = world->getComponent<Memory>(asker);
			request.alternates = 15;
			queries::QueryWorld reading;
			reading.world = world.get();
			reading.now = time->simulationSeconds();
			reading.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes();
			const queries::QueryResult result = wired.evaluator->evaluate(request, reading);
			std::unordered_map<EntityID, double> chances;
			if (result.ranked.empty()) {
				return chances;
			}
			float lowest = result.ranked.front().score;
			for (const queries::QueryCandidate& candidate : result.ranked) {
				lowest = std::min(lowest, candidate.score);
			}
			double total = 0.0;
			for (const queries::QueryCandidate& candidate : result.ranked) {
				total += candidate.score - lowest + 1.0F;
			}
			for (const queries::QueryCandidate& candidate : result.ranked) {
				chances[candidate.entity()] = (candidate.score - lowest + 1.0F) / total;
			}
			return chances;
		}

		/// `asker`'s chance of drawing `who` from the shipped query `query`; none for one the query does not keep.
		[[nodiscard]] double chanceOf(EntityID asker, const char* query, EntityID who) {
			const std::unordered_map<EntityID, double> chances = drawChances(asker, query);
			const auto								   found = chances.find(who);
			return found != chances.end() ? found->second : 0.0;
		}

		struct Drop {
			std::string defName;
			glm::vec2	at{};
			uint32_t	quantity = 0;
		};
		std::vector<Drop> drops;

		std::unique_ptr<World>							 world;
		TimeSystem*										 time = nullptr;
		test_support::TempFolder						 moodFolder{"low-mood-behaviors-tuning"};
		std::unique_ptr<testing::SyntheticEntries>		 entries;
		assets::EntryLoad								 loaded;
		ActionEntriesLoad								 actions;
		std::unique_ptr<testing::TestThoughtTypes>		 thoughtTypes;
		std::unique_ptr<conditions::ConditionVocabulary> vocabulary;
		testing::WiredChains							 wired;
		std::vector<std::pair<EntityID, AIDecisionSystem::EpisodeToast>> toasts;
	};

	// Hold it together is given at the roll and over there: "Kept it together" and one more "Bottled up", his task as it
	// was, at work or asleep, no relief, and its hour's cooldown. Nothing in the world changes, so nothing shows it.
	TEST_F(LowMoodBehaviorsTest, HoldItTogetherLeavesAWorkerAtWorkAndASleeperAsleep) {
		load({"human/hold_it_together"});
		EXPECT_EQ(entryOf("human/hold_it_together").toast, assets::ToastLevel::None);
		const EntityID worker = colonist(kLowMood);
		const EntityID driven = colonist(kLowMood, {-10.0F, 0.0F});
		world->update(0.016F);
		// One the player is directly controlling rolls as any other, and a thought takes him from nobody.
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.enterControl(driven), AIDecisionSystem::OrderRefusal::None);
		lookNow(driven);
		world->update(0.016F);
		EXPECT_EQ(thoughtsOf(driven, "held_it_together"), 1U);
		EXPECT_NE(world->getComponent<PlayerControlled>(driven), nullptr) << "he stays the player's";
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
		EXPECT_TRUE(running(worker, "build"));
		EXPECT_TRUE(performing(worker, "carry_goods"));
		EXPECT_GE(world->getComponent<Action>(worker)->elapsed, workDone) << "his action goes on, not started again";
		EXPECT_EQ(world->getComponent<MoodTendencies>(worker)->inARow, 1U);
		expectCooldown(worker, 1.0);

		// No roll wakes a sleeper, and the dev verb's hold, which only gives thoughts, leaves him asleep.
		const EntityID sleeper = colonist(kLowMood, {10.0F, 0.0F});
		needAt(sleeper, "energy", 25.0F);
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
		// A narrower curve, so his look rolls at 5 though his line is 35; the line itself is the shipped one.
		useTuning({{"maxChance=\"0.3\"", "maxChance=\"1\""}, {"span=\"40\"", "span=\"20\""}});
		load({"human/dawdle"});
		EXPECT_EQ(entryOf("human/dawdle").toast, assets::ToastLevel::None);
		const EntityID worker = colonist(kLowMood);
		const EntityID idle = colonist(kLowMood, {20.0F, 0.0F});
		const EntityID slower = colonist(kLowMood, {40.0F, 0.0F});
		// Sanity 20 slides his roll line from 45 down to 35.
		const EntityID steady = colonist(kLowMood, {60.0F, 0.0F});
		world->addComponent<Attributes>(steady, testing::attributesAt(10.0F, {{&Attributes::sanity, 20.0F}}));
		world->update(0.016F);
		atWork(worker);
		atWork(slower);
		atWork(steady);
		lookNow(worker);
		lookNow(idle);
		lookNow(slower);
		lookNow(steady);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(idle)) << "no work, no dawdling";
		EXPECT_EQ(thoughtsOf(idle, "dawdled"), 0U);
		for (const EntityID dawdler : {worker, slower, steady}) {
			ASSERT_TRUE(inEpisode(dawdler));
			EXPECT_TRUE(running(dawdler, "human/dawdle"));
			EXPECT_TRUE(performing(dawdler, "human/dawdle")) << "where he stands";
			EXPECT_EQ(labelOf(dawdler), std::optional<std::string>("Dawdling"));
			EXPECT_EQ(thoughtsOf(dawdler, "dawdled"), 1U);
		}

		minutes(2.0F);
		ASSERT_TRUE(inEpisode(worker)) << "its end was not true at the pick";
		world->getComponent<Mood>(worker)->value = 44.0F;
		world->getComponent<Mood>(steady)->value = 34.0F;
		minutes(2.0F);
		EXPECT_TRUE(inEpisode(worker)) << "44 is under his line of 45";
		EXPECT_TRUE(inEpisode(steady)) << "34 is under his line of 35";
		world->getComponent<Mood>(worker)->value = 45.0F;
		world->getComponent<Mood>(steady)->value = 35.0F;
		minutes(2.0F);
		EXPECT_FALSE(inEpisode(worker)) << "his mood is back at his roll line, 45";
		EXPECT_FALSE(inEpisode(steady)) << "and his at 35";
		expectCooldown(worker, 12.0);
		EXPECT_TRUE(inEpisode(slower));
		minutes(350.0F);
		EXPECT_TRUE(inEpisode(slower)) << "inside its 6 hours";
		minutes(5.0F);
		EXPECT_FALSE(inEpisode(slower)) << "6 hours from the act";
		expectCooldown(slower, 12.0);
		world.reset();
	}

	// Wander off alone: he walks 15 to 30 m off and lingers there; at 3 h, or when a need turns urgent, it is over with
	// "Walked it off" (small: +3 for 6 h) and its 12-hour cooldown. A colonist the roll catches with an urgent need does
	// not wander off, since its end would be true at once.
	TEST_F(LowMoodBehaviorsTest, WanderOffWalksOffAndLingersUntilThreeHoursOrAnUrgentNeed) {
		load({"human/wander_off"});
		EXPECT_EQ(entryOf("human/wander_off").toast, assets::ToastLevel::None);
		const EntityID low = colonist(kLowMood);
		const EntityID hungry = colonist(kLowMood, {0.0F, 80.0F});
		const EntityID cut = colonist(kLowMood, {80.0F, 0.0F});
		needAt(hungry, "hunger", 20.0F);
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
			const glm::vec2 from = world::offset(kLanding, world->getComponent<ecs::Location>(walker)->point);
			const float		off = glm::distance(world::offset(kLanding, task.targetPosition), from);
			EXPECT_GE(off, 15.0F - 0.5F);
			EXPECT_LE(off, 30.0F + 0.5F);
			ecs::setPosition(*world, walker, task.targetPosition);
			task.state = TaskState::Arrived;
		}
		world->update(0.016F);
		ASSERT_TRUE(performing(low, "human/linger"));
		ASSERT_TRUE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value());

		minutes(30.0F);
		needAt(cut, "hunger", 20.0F);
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

	// A drained Recreation he is forbidden to see to is no urgent need to a low mood: he wanders off as one with none
	// does, and the walk isn't cut short. Allowed again, or with a hunger the table can't touch, it is one. The player
	// controlling him, who decides nothing then, changes none of it.
	TEST_F(LowMoodBehaviorsTest, AForbiddenRecreationKeepsNobodyFromWanderingOff) {
		load({"human/enjoying_nature", "human/wander_off"});
		const auto& rows = loaded.library.workRows;
		const auto	forbidEverything = [&](EntityID entity) {
			 for (uint32_t row = 0; row < rows.size(); row = rows[row].branchEnd) {
				 setWorkPriority(*world, rows, entity, {row}, kWorkForbidden);
			 }
			 needAt(entity, "recreation", 0.0F);
		};
		const EntityID forbidden = colonist(kLowMood);
		const EntityID hungry = colonist(kLowMood, {0.0F, 80.0F});
		const EntityID controlled = colonist(kLowMood, {80.0F, 0.0F});
		const EntityID allowedAgain = colonist(kLowMood, {80.0F, 80.0F});
		for (const EntityID each : {forbidden, hungry, controlled, allowedAgain}) {
			forbidEverything(each);
		}
		needAt(hungry, "hunger", 20.0F);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().enterControl(controlled), AIDecisionSystem::OrderRefusal::None);
		setWorkPriority(*world, rows, allowedAgain, loaded.library.findWorkRow("recreation"), workPriorityOn());
		for (const EntityID each : {forbidden, hungry, controlled, allowedAgain}) {
			lookNow(each);
		}
		world->update(0.016F);
		EXPECT_TRUE(inEpisode(forbidden));
		EXPECT_TRUE(inEpisode(controlled));
		EXPECT_FALSE(inEpisode(hungry)) << "no setting lets a hunger be passed over";
		EXPECT_FALSE(inEpisode(allowedAgain)) << "judged by a table that has changed since";

		ASSERT_TRUE(running(forbidden, "human/wander_off"));
		ecs::setPosition(*world, forbidden, world->getComponent<Task>(forbidden)->targetPosition);
		world->getComponent<Task>(forbidden)->state = TaskState::Arrived;
		world->update(0.016F);
		ASSERT_TRUE(performing(forbidden, "human/linger"));
		setWorkPriority(*world, rows, hungry, loaded.library.findWorkRow("hauling"), workPriorityOn());
		minutes(30.0F);
		minutes(2.0F);
		EXPECT_TRUE(inEpisode(forbidden)) << "ended by the need he may not see to, with another's cell changed meanwhile";
		setWorkPriority(*world, rows, forbidden, loaded.library.findWorkRow("recreation"), workPriorityOn());
		minutes(2.0F);
		EXPECT_FALSE(inEpisode(forbidden)) << "allowed again, the need ends it";
		world.reset();
	}

	// Oversleep is "4 h past rested": a rested colonist only lies in, 4 game hours where he is, "Sleeping in", and it is
	// over with "Slept it off" (small: +3 for 6 h) and its day's cooldown. A tired one sleeps until rested, then lies in.
	TEST_F(LowMoodBehaviorsTest, OversleepIsFourHoursPastRested) {
		load({"human/oversleep"});
		EXPECT_EQ(entryOf("human/oversleep").toast, assets::ToastLevel::None);
		EXPECT_FLOAT_EQ(entryOf("human/oversleep").cooldownHours, 24.0F);
		const EntityID rested = colonist(kLowMood);
		const EntityID tired = colonist(kLowMood, {20.0F, 0.0F});
		needAt(tired, "energy", 50.0F);
		world->update(0.016F);
		lookNow(rested);
		lookNow(tired);
		world->update(0.016F);
		for (const EntityID sleeper : {rested, tired}) {
			ASSERT_TRUE(inEpisode(sleeper));
			ASSERT_TRUE(running(sleeper, "human/oversleep"));
			EXPECT_EQ(labelOf(sleeper), std::optional<std::string>("Sleeping in"));
			EXPECT_EQ(thoughtsOf(sleeper, "stayed_in_bed"), 1U);
		}
		world->update(0.016F);
		EXPECT_TRUE(performing(rested, "human/lie_in")) << "rested, he only lies in";
		EXPECT_TRUE(world->getComponent<LowMoodEpisode>(rested)->actStartedAt.has_value()) << "the lie-in is the act";
		EXPECT_TRUE(performing(tired, "human/sleep_until_rested"));

		for (int second = 0; second < 230; ++second) {
			world->update(1.0F);
		}
		EXPECT_TRUE(inEpisode(rested)) << "inside its 4 hours";
		for (int second = 0; second < 20 && inEpisode(rested); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(rested)) << "4 hours past rested";
		const Thought* relief = heldThought(rested, "slept_it_off");
		ASSERT_NE(relief, nullptr);
		ASSERT_TRUE(relief->moodEffect.has_value());
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 3.0F);
		EXPECT_FLOAT_EQ(relief->moodEffect->durationGameHours, 6.0F);
		expectCooldown(rested, 24.0);

		EXPECT_TRUE(performing(tired, "human/sleep_until_rested")) << "still sleeping off 50 energy";
		bool layIn = false;
		for (int second = 0; second < 1200 && !layIn; ++second) {
			world->update(1.0F);
			layIn = performing(tired, "human/lie_in");
		}
		ASSERT_TRUE(layIn) << "rested, he lies in";
		EXPECT_GE(world->getComponent<NeedsComponent>(tired)->get("energy").value, 99.0F);
		for (int second = 0; second < 230; ++second) {
			world->update(1.0F);
		}
		EXPECT_TRUE(inEpisode(tired)) << "inside the 4 hours past rested";
		for (int second = 0; second < 20 && inEpisode(tired); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(tired));
		EXPECT_NE(heldThought(tired, "slept_it_off"), nullptr);
		world.reset();
	}

	// A critical need takes him out of bed: the episode is over with no relief, and its cooldown begins.
	TEST_F(LowMoodBehaviorsTest, ACriticalNeedEndsOversleepWithNoRelief) {
		load({"human/oversleep"});
		const EntityID low = colonist(kLowMood);
		needAt(low, "energy", 50.0F);
		addItem(*world->getComponent<Inventory>(low), "Berry", 3);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(performing(low, "human/sleep_until_rested"));
		needAt(low, "hunger", 5.0F);
		for (int tick = 0; tick < 10 && inEpisode(low); ++tick) {
			world->update(0.6F);
		}
		EXPECT_FALSE(inEpisode(low)) << "starving, he gets up to eat";
		EXPECT_TRUE(running(low, "human/eat_a_meal"));
		EXPECT_EQ(heldThought(low, "slept_it_off"), nullptr) << "interrupted, no relief";
		expectCooldown(low, 24.0);
		world.reset();
	}

	// His sleep spot is a bed he knows within 50 m, else where he stands; the bed is his through the lie-in, so nobody
	// takes it from under him.
	TEST_F(LowMoodBehaviorsTest, OversleepTakesABedWithinFiftyMetresAndKeepsItThroughTheLieIn) {
		const uint16_t			sleepable = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Sleepable));
		assets::AssetDefinition bedDefinition;
		bedDefinition.defName = "Test_LowMoodBed";
		bedDefinition.label = "Bed";
		bedDefinition.capabilities.sleepable = assets::SleepableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bedDefinition));
		const uint32_t bed = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodBed");
		load({"human/oversleep"});
		const EntityID near = colonist(kLowMood);
		const EntityID far = colonist(kLowMood, {0.0F, 200.0F});
		const glm::vec2 nearBed{40.0F, 0.0F};
		world->getComponent<Memory>(near)->rememberWorldEntity(kLanding + nearBed, bed, sleepable);
		world->getComponent<Memory>(far)->rememberWorldEntity(fromLanding(60.0F, 200.0F), bed, sleepable);
		world->update(0.016F);
		lookNow(near);
		lookNow(far);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(near));
		ASSERT_TRUE(inEpisode(far));
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(near)->target.kind(), ChainTarget::Kind::Thing) << "the bed at 40 m";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(far)->target.kind(), ChainTarget::Kind::Place) << "not the bed at 60 m";

		Task& task = *world->getComponent<Task>(near);
		ecs::setPosition(*world, near, task.targetPosition);
		task.state = TaskState::Arrived;
		const auto bedHolder = [&] {
			const auto holder = world->getSystem<AIDecisionSystem>().claimIndex().useHolder(
				ClaimTarget::worldKey(placeKey(kLanding + nearBed, bed)), {}
			);
			return holder.has_value() ? holder->colonist : kInvalidEntity;
		};
		needAt(near, "energy", 80.0F);
		world->update(0.6F);
		ASSERT_TRUE(performing(near, "human/sleep_until_rested"));
		world->update(0.6F);
		EXPECT_EQ(bedHolder(), near) << "the bed is his while he sleeps";
		bool layIn = false;
		for (int second = 0; second < 1500 && !layIn; ++second) {
			world->update(1.0F);
			layIn = performing(near, "human/lie_in");
		}
		ASSERT_TRUE(layIn) << "rested, he lies in on the bed";
		world->update(0.6F);
		EXPECT_EQ(bedHolder(), near) << "the bed is his while he lies in";
		world.reset();
	}

	// An oversleeper's sleep is a sleep: tired on the ground he has "Slept on the ground" once, tired in a good bed "Slept
	// in a bed"; rested, he skips the sleep and only lies in, and has neither.
	TEST_F(LowMoodBehaviorsTest, AnOversleepersSleepGivesTheSleepThoughts) {
		const uint16_t			sleepable = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Sleepable));
		assets::AssetDefinition bedDefinition;
		bedDefinition.defName = "Test_LowMoodGoodBed";
		bedDefinition.label = "Bed";
		bedDefinition.capabilities.sleepable = assets::SleepableCapability{.quality = 80.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bedDefinition));
		const uint32_t bed = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodGoodBed");
		load({"human/oversleep"});
		hearActions();
		const EntityID ground = colonist(kLowMood);
		const EntityID bedded = colonist(kLowMood, {0.0F, 100.0F});
		const EntityID rested = colonist(kLowMood, {100.0F, 0.0F});
		// The thought sources hear colonists.
		for (const EntityID sleeper : {ground, bedded, rested}) {
			world->addComponent<Colonist>(sleeper, Colonist{.name = "Sleeper"});
		}
		needAt(ground, "energy", 80.0F);
		needAt(bedded, "energy", 80.0F);
		const glm::vec2 bedAt{0.0F, 100.0F};
		world->getComponent<Memory>(bedded)->rememberWorldEntity(kLanding + bedAt, bed, sleepable);
		world->update(0.016F);
		lookNow(ground);
		lookNow(bedded);
		lookNow(rested);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(ground));
		ASSERT_TRUE(inEpisode(bedded));
		ASSERT_TRUE(inEpisode(rested));
		ASSERT_EQ(world->getComponent<LowMoodEpisode>(bedded)->target.kind(), ChainTarget::Kind::Thing) << "his bed, where he stands";
		for (int second = 0; second < 1500 && (inEpisode(ground) || inEpisode(bedded) || inEpisode(rested)); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(ground));
		EXPECT_FALSE(inEpisode(bedded));
		EXPECT_EQ(thoughtsOf(ground, "slept_on_ground"), 1U);
		EXPECT_EQ(thoughtsOf(ground, "slept_in_bed"), 0U);
		EXPECT_EQ(thoughtsOf(bedded, "slept_in_bed"), 1U);
		EXPECT_EQ(thoughtsOf(bedded, "slept_on_ground"), 0U);
		EXPECT_EQ(thoughtsOf(rested, "slept_on_ground"), 0U) << "a lie-in is no sleep";
		EXPECT_EQ(thoughtsOf(rested, "slept_in_bed"), 0U);
		world.reset();
	}

	// Each shipped behavior's base and ramp, read from what the real roll weighed: at mood 25 every ramp of 40 / 30 is
	// full and the weight is the base (go anywhere doubled with no latrine known); at 35 such a ramp is half. Hold it
	// together's ramp is any: 30 at both. Noon, nobody near, every attribute at its middle, so no other row applies.
	TEST_F(LowMoodBehaviorsTest, TheRollWeighsEachBehaviorByItsBaseAndRamp) {
		useTuning({{"maxChance=\"0.3\"", "maxChance=\"1\""}, {"below=\"45\" span=\"40\"", "below=\"100\" span=\"1\""}});
		load({"human/hold_it_together", "human/dawdle", "human/wander_off", "human/oversleep", "human/go_anywhere"});
		ASSERT_TRUE(time->advanceToClock(12.0 * kSimulationSecondsPerGameHour));
		const EntityID full = colonist(25.0F);
		const EntityID half = colonist(35.0F, {30.0F, 0.0F});
		for (const EntityID entity : {full, half}) {
			world->addComponent<Attributes>(entity, testing::attributesAt(10.0F));
			needAt(entity, "bladder", 70.0F);
		}
		world->update(0.016F);
		atWork(full);
		atWork(half);
		const auto weighed = [&](EntityID entity) {
			lookNow(entity);
			world->update(0.016F);
			std::unordered_map<std::string, double> weights;
			for (const AIDecisionSystem::RollWeight& weighed : world->getSystem<AIDecisionSystem>().lastRollOf(entity)) {
				weights[*weighed.behavior] = weighed.weight;
			}
			return weights;
		};
		const std::unordered_map<std::string, double> atFull = weighed(full);
		EXPECT_DOUBLE_EQ(atFull.at("human/hold_it_together"), 30.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/dawdle"), 10.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/wander_off"), 8.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/oversleep"), 8.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/go_anywhere"), 8.0) << "4, doubled with no latrine known";
		const std::unordered_map<std::string, double> atHalf = weighed(half);
		EXPECT_DOUBLE_EQ(atHalf.at("human/hold_it_together"), 30.0);
		EXPECT_DOUBLE_EQ(atHalf.at("human/dawdle"), 5.0);
		EXPECT_DOUBLE_EQ(atHalf.at("human/wander_off"), 4.0);
		EXPECT_DOUBLE_EQ(atHalf.at("human/oversleep"), 4.0);
		EXPECT_DOUBLE_EQ(atHalf.at("human/go_anywhere"), 4.0);
		world.reset();
	}

	// Skip hygiene / go anywhere: with something to relieve, he relieves himself where he stands, "Going wherever", and it
	// is over when done, with no relief and its 6-hour cooldown. A colonist with nothing to relieve never does it.
	TEST_F(LowMoodBehaviorsTest, GoAnywhereRelievesWhereHeStandsOnlyWithSomethingToRelieve) {
		load({"human/go_anywhere"});
		EXPECT_EQ(entryOf("human/go_anywhere").toast, assets::ToastLevel::None);
		const EntityID low = colonist(kLowMood);
		const EntityID empty = colonist(kLowMood, {20.0F, 0.0F});
		const EntityID bowels = colonist(kLowMood, {40.0F, 0.0F});
		needAt(low, "bladder", 60.0F);
		needAt(bowels, "digestion", 60.0F);
		world->update(0.016F);
		lookNow(low);
		lookNow(empty);
		lookNow(bowels);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(empty)) << "nothing to relieve";
		EXPECT_EQ(thoughtsOf(empty, "went_wherever"), 0U);
		EXPECT_TRUE(inEpisode(bowels)) << "his digestion is something to relieve";
		ASSERT_TRUE(inEpisode(low));
		EXPECT_TRUE(running(low, "human/go_here"));
		EXPECT_TRUE(performing(low, "human/relieve_both"));
		EXPECT_EQ(labelOf(low), std::optional<std::string>("Going wherever"));
		EXPECT_EQ(thoughtsOf(low, "went_wherever"), 1U);
		for (int second = 0; second < 10 && inEpisode(low); ++second) {
			world->update(1.0F);
		}
		EXPECT_FALSE(inEpisode(low));
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(low)->get("bladder").value, 100.0F);
		const glm::vec2 here = world::offset(kLanding, world->getComponent<ecs::Location>(low)->point);
		std::size_t		piles = 0;
		for (auto [entity, appearance, position] : world->view<Appearance, Location>()) {
			(void)entity;
			piles += appearance.defName == "Misc_BioPile" && glm::distance(world::offset(kLanding, position.point), here) < 1.0F ? 1U : 0U;
		}
		EXPECT_EQ(piles, 1U) << "a bio pile where he stood";
		expectCooldown(low, 6.0);
		world.reset();
	}

	// Vent to someone: he walks up beside a colonist he saw, "Venting to Rin", and the warning toast "Venting to Rin" comes
	// once, as the first burst begins. Six bursts of a minute, a quarter minute's pause between, all within 10 minutes of
	// the first: Rin's one "Got an earful from Bob" grows with each (-1, -1, -1, -1, -2, -2 of its -2 for 6 h), its line
	// never the one before, and it is over with "Got it off my chest" (medium: +8 for 12 h) and its 6-hour cooldown. Rin
	// keeps working: his task, action, and claims as they were, and nothing on him claimed. Zed, nearer but asleep, is
	// never picked.
	TEST_F(LowMoodBehaviorsTest, VentTalksAtAListenerInSixBurstsWhileHeKeepsWorking) {
		load({"human/vent"});
		walking();
		hearToasts();
		const assets::LowMoodEntry& entry = entryOf("human/vent");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 6.0F);
		EXPECT_EQ(entry.bursts, 6U);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {3.0F, 0.0F});
		const EntityID zed = colonist(80.0F, {0.0F, 2.0F});
		name(bob, "Bob");
		name(rin, "Rin");
		needAt(zed, "energy", 25.0F);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(performing(zed, "human/sleep"));
		atWork(rin);
		knows(bob, rin);
		knows(bob, zed);
		const Doing rinsWork = doingOf(rin);
		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		ASSERT_TRUE(running(bob, "human/vent"));
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Venting to Rin")) << "the info panel's task line names him";
		EXPECT_EQ(cardOf(bob), "Venting") << "the card's short text names nobody";
		EXPECT_EQ(thoughtsOf(bob, "needed_to_vent"), 1U);
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";

		float closest = 100.0F;
		float farthest = 0.0F;
		bool  claimedNothing = true;
		const BurstsRun run = runBursts(bob, "got_an_earful", [&](uint32_t) {
			if (performing(bob, "human/vent")) {
				const float apart = glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(bob)->point), world::offset(kLanding, world->getComponent<ecs::Location>(rin)->point));
				closest = std::min(closest, apart);
				farthest = std::max(farthest, apart);
				claimedNothing = claimedNothing && world->getComponent<Task>(bob)->claims.size() == 0U &&
								 !world->getSystem<AIDecisionSystem>().claimIndex().useHolder(ClaimTarget::entity(rin), {}).has_value();
			}
		});
		EXPECT_EQ(run.landed, 6U);
		EXPECT_EQ(run.received.at(rin).stings, (std::vector<float>{-1.0F, -1.0F, -1.0F, -1.0F, -2.0F, -2.0F}));
		expectNoLineTwiceRunning(run.received.at(rin));
		EXPECT_FALSE(run.received.contains(zed)) << "a sleeper is never picked";
		EXPECT_EQ(thoughtsOf(zed, "got_an_earful"), 0U);
		ASSERT_TRUE(run.firstAct.has_value());
		EXPECT_LE((run.endedAt - *run.firstAct) / kSimulationSecondsPerGameMinute, 10.0 + kDecisionSlack) << "within 10 minutes of the first burst";
		EXPECT_LE(farthest, 1.0F + 0.05F) << "beside him at every burst";
		EXPECT_GE(closest, 0.6F - 0.05F) << "not on top of him";
		EXPECT_TRUE(claimedNothing) << "nothing of Rin's is his";
		EXPECT_EQ(run.labels, (std::vector<std::string>{"Venting to Rin"}));

		EXPECT_FALSE(inEpisode(bob));
		expectRelief(bob, "got_it_off_my_chest", 8.0F, 12.0F);
		expectCooldown(bob, 6.0);
		ASSERT_EQ(toasts.size(), 1U) << "one toast an episode";
		EXPECT_EQ(toasts[0].first, bob);
		EXPECT_EQ(toasts[0].second.level, assets::ToastLevel::Warn);
		EXPECT_EQ(toasts[0].second.text, "Venting to Rin");

		EXPECT_EQ(thoughtsOf(rin, "got_an_earful"), 1U) << "one Log entry";
		const Thought* earful = heldThought(rin, "got_an_earful");
		ASSERT_NE(earful, nullptr);
		EXPECT_FLOAT_EQ(earful->moodEffect->amount, -2.0F);
		EXPECT_FLOAT_EQ(earful->moodEffect->durationGameHours, 6.0F);
		EXPECT_EQ(earful->burstsHeard, 6U);
		EXPECT_EQ(labelOfThought(rin, "got_an_earful"), "Got an earful from Bob");
		expectUntouched(rin, rinsWork);
		EXPECT_FALSE(inEpisode(rin));

		// Cal, low, knows only Zed, asleep 2 m off: there is nobody to vent to.
		const EntityID cal = colonist(kLowMood, {0.0F, 4.0F});
		world->update(0.016F);
		knows(cal, zed);
		EXPECT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(cal, "human/vent", zed), AIDecisionSystem::EpisodeRefusal::NoTarget)
			<< "a sleeper is no listener";
		world.reset();
	}

	// Each burst draws its listener again, within Vent's 30 m of where he stands. Rin walks a few metres off after the
	// first burst and Bob follows her for the next; after the third she walks 45 m off, out of his range, and Bob turns
	// on Tom, 2 m away: "Venting to Tom" from then on, the toast still the one that named Rin. Each holds a thought
	// sized by the bursts he received (three each: -1), and Bob's relief is by all six delivered, +8.
	TEST_F(LowMoodBehaviorsTest, VentFollowsAListenerAndTurnsOnAnotherWhenSheWalksOutOfRange) {
		load({"human/vent"});
		walking();
		hearToasts();
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {3.0F, 0.0F});
		const EntityID tom = colonist(80.0F, {0.0F, 200.0F});
		name(bob, "Bob");
		name(rin, "Rin");
		name(tom, "Tom");
		world->update(0.016F);
		// Both at work, so neither walks off unless moved.
		atWork(rin);
		atWork(tom);
		knows(bob, rin);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/vent", rin), AIDecisionSystem::EpisodeRefusal::None);
		const glm::vec2 walkedTo{5.0F, 1.5F};
		bool			followed = false;
		bool			movedOff = false;
		bool			walkedAway = false;
		const BurstsRun run = runBursts(bob, "got_an_earful", [&](uint32_t landed) {
			if (landed == 1 && !movedOff) {
				movedOff = true;
				ecs::setPosition(*world, rin, kLanding + walkedTo);
				knows(bob, rin);
			}
			const Task& task = *world->getComponent<Task>(bob);
			if (movedOff && landed == 1 && task.state == TaskState::Moving) {
				followed = followed || glm::distance(world::offset(kLanding, task.targetPosition), walkedTo) < 1.5F;
			}
			if (landed == 3 && !walkedAway) {
				walkedAway = true;
				ecs::setPosition(*world, rin, kLanding + (walkedTo + glm::vec2{45.0F, 0.0F}));
				knows(bob, rin);
				ecs::setPosition(*world, tom, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(bob)->point) + glm::vec2{0.0F, 2.0F}));
				knows(bob, tom);
			}
		});
		EXPECT_TRUE(followed) << "the second burst's walk headed to where she stood";
		EXPECT_EQ(run.landed, 6U);
		EXPECT_EQ(run.received.at(rin).stings, (std::vector<float>{-1.0F, -1.0F, -1.0F}));
		EXPECT_EQ(run.received.at(tom).stings, (std::vector<float>{-1.0F, -1.0F, -1.0F}));
		EXPECT_EQ(run.labels, (std::vector<std::string>{"Venting to Rin", "Venting to Tom"})) << "the panel names whoever he is on";
		EXPECT_EQ(heldThought(rin, "got_an_earful")->burstsHeard, 3U);
		EXPECT_EQ(labelOfThought(tom, "got_an_earful"), "Got an earful from Bob");
		expectRelief(bob, "got_it_off_my_chest", 8.0F, 12.0F);
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Venting to Rin") << "the toast names the first";

		// Mid-burst, Ida steps about 4 m off: still in earshot, the burst goes on; past 5 m it is over, and it lands.
		const EntityID pia = colonist(kLowMood, {0.0F, 300.0F});
		const EntityID ida = colonist(80.0F, {0.9F, 300.0F});
		world->update(0.016F);
		atWork(ida);
		knows(pia, ida);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(pia, "human/vent", ida), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([&] { return performing(pia, "human/vent"); }, 60, 0.1F);
		ASSERT_TRUE(performing(pia, "human/vent"));
		world->update(0.1F);
		ecs::setPosition(*world, ida, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(ida)->point) + (glm::vec2(3.0F, 0.0F))));
		world->update(0.1F);
		EXPECT_TRUE(performing(pia, "human/vent")) << "about 4 m off, still in earshot";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(pia)->landed, 0U);
		ecs::setPosition(*world, ida, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(ida)->point) + (glm::vec2(3.0F, 0.0F))));
		world->update(0.1F);
		EXPECT_FALSE(performing(pia, "human/vent")) << "out of earshot";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(pia)->landed, 1U) << "she heard some of it";
		world.reset();
	}

	// One his burst's walk does not close on in a game minute (she walks off as fast as he follows) is given up on and less
	// likely after: Bob turns to Tom, standing 5 m off, and every burst lands on Tom. One who walks out of range while he
	// walks to her is drawn again from those in range. One who dies in the pause after his burst leaves the next burst to
	// whoever is left. With nobody in range as he walks, it is over with relief for what landed.
	TEST_F(LowMoodBehaviorsTest, VentGivesUpOnAWalkerAndDrawsAgainWhenHisListenerLeavesOrDies) {
		load({"human/vent"});
		walking();
		hearToasts();
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {6.0F, 0.0F});
		const EntityID tom = colonist(80.0F, {0.0F, 5.0F});
		name(bob, "Bob");
		name(rin, "Rin");
		name(tom, "Tom");
		world->update(0.016F);
		atWork(tom);
		knows(bob, rin);
		knows(bob, tom);
		ASSERT_EQ(decisions.startEpisode(bob, "human/vent", rin), AIDecisionSystem::EpisodeRefusal::None);
		const double startedAt = time->simulationSeconds();
		std::optional<double> turnedAt;
		const BurstsRun walkedOff = runBursts(bob, "got_an_earful", [&](uint32_t) {
			if (!turnedAt.has_value()) {
				// Rin keeps her distance at his walking pace, 2 m a game minute.
				ecs::setPosition(*world, rin, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(rin)->point) + (glm::vec2(0.2F, 0.0F))));
				if (labelOf(bob) == std::optional<std::string>("Venting to Tom")) {
					turnedAt = time->simulationSeconds();
					// And then walks on out of his range, so the bursts' draws are Tom's alone.
					ecs::setPosition(*world, rin, fromLanding(50.0F, 0.0F));
				}
			}
		});
		ASSERT_TRUE(turnedAt.has_value());
		EXPECT_LE((*turnedAt - startedAt) / kSimulationSecondsPerGameMinute, 1.0 + kDecisionSlack) << "given up on within a game minute or so";
		EXPECT_EQ(walkedOff.landed, 6U);
		EXPECT_FALSE(walkedOff.received.contains(rin)) << "she never heard a burst";
		EXPECT_EQ(walkedOff.received.at(tom).stings.size(), 6U);
		EXPECT_EQ(walkedOff.labels, (std::vector<std::string>{"Venting to Rin", "Venting to Tom"}));
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Venting to Tom") << "the toast comes with the first burst, on Tom";

		// Sue walks toward Ida, 10 m off, who is taken 45 m off on the way: Sue turns to Una, in range.
		const EntityID sue = colonist(kLowMood, {0.0F, 100.0F});
		const EntityID ida = colonist(80.0F, {10.0F, 100.0F});
		const EntityID una = colonist(80.0F, {0.0F, 106.0F});
		name(una, "Una");
		world->update(0.016F);
		atWork(ida);
		atWork(una);
		knows(sue, ida);
		knows(sue, una);
		ASSERT_EQ(decisions.startEpisode(sue, "human/vent", ida), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.1F);
		ASSERT_EQ(world->getComponent<Task>(sue)->state, TaskState::Moving);
		ecs::setPosition(*world, ida, fromLanding(45.0F, 100.0F));
		const BurstsRun idaLeft = runBursts(sue, "got_an_earful", [](uint32_t) {});
		EXPECT_EQ(idaLeft.landed, 6U);
		EXPECT_FALSE(idaLeft.received.contains(ida));
		EXPECT_EQ(idaLeft.received.at(una).stings.size(), 6U);

		// Ned dies in the pause after Mal's first burst; Oz, 3 m off, hears the rest.
		const EntityID mal = colonist(kLowMood, {0.0F, 200.0F});
		const EntityID ned = colonist(80.0F, {0.9F, 200.0F});
		const EntityID oz = colonist(80.0F, {0.0F, 203.0F});
		name(ned, "Ned");
		name(oz, "Oz");
		world->update(0.016F);
		atWork(ned);
		atWork(oz);
		knows(mal, ned);
		knows(mal, oz);
		ASSERT_EQ(decisions.startEpisode(mal, "human/vent", ned), AIDecisionSystem::EpisodeRefusal::None);
		bool			nedDied = false;
		const BurstsRun afterDeath = runBursts(mal, "got_an_earful", [&](uint32_t landed) {
			const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(mal);
			if (!nedDied && landed == 1 && episode != nullptr && episode->runLanded) {
				nedDied = true;
				world->destroyEntity(ned);
			}
		});
		ASSERT_TRUE(nedDied);
		EXPECT_EQ(afterDeath.landed, 6U) << "the rest went to Oz";
		EXPECT_EQ(afterDeath.received.at(oz).stings.size(), 5U);
		EXPECT_EQ(afterDeath.labels, (std::vector<std::string>{"Venting to Ned", "Venting to Oz"}));

		// After Kim's first burst Lee walks 10 m off, and on Kim's way to him 45 m off: nobody in range, one of six landed.
		const EntityID kim = colonist(kLowMood, {0.0F, 300.0F});
		const EntityID lee = colonist(80.0F, {0.9F, 300.0F});
		world->update(0.016F);
		atWork(lee);
		knows(kim, lee);
		ASSERT_EQ(decisions.startEpisode(kim, "human/vent", lee), AIDecisionSystem::EpisodeRefusal::None);
		int				leeMoved = 0;
		const BurstsRun outOfRange = runBursts(kim, "got_an_earful", [&](uint32_t landed) {
			if (leeMoved == 0 && landed == 1) {
				leeMoved = 1;
				ecs::setPosition(*world, lee, fromLanding(10.0F, 300.0F));
			} else if (leeMoved == 1 && world->getComponent<Task>(kim)->state == TaskState::Moving) {
				leeMoved = 2;
				ecs::setPosition(*world, lee, fromLanding(45.0F, 300.0F));
			}
		});
		EXPECT_EQ(leeMoved, 2);
		EXPECT_EQ(outOfRange.landed, 1U);
		expectRelief(kim, "got_it_off_my_chest", 1.0F, 12.0F);
		world.reset();
	}

	// Range on the walk is to where his colonist stands, however many others are in it: with twenty nearer than Rin, 12 m
	// off and standing, Bob walks all the way to her, gives up on nobody, and his first burst lands on her.
	TEST_F(LowMoodBehaviorsTest, ABurstsWalkKeepsItsColonistWithTwentyOthersInRange) {
		load({"human/vent"});
		walking();
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {12.0F, 0.0F});
		std::vector<EntityID> others;
		for (int index = 0; index < 20; ++index) {
			const float angle = std::numbers::pi_v<float> * (0.6F + 0.04F * static_cast<float>(index));
			const float metres = 3.0F + 0.25F * static_cast<float>(index);
			others.push_back(colonist(80.0F, {metres * std::cos(angle), metres * std::sin(angle)}));
		}
		world->update(0.016F);
		atWork(rin);
		knows(bob, rin);
		for (const EntityID other : others) {
			atWork(other);
			knows(bob, other);
		}
		ASSERT_EQ(decisions.startEpisode(bob, "human/vent", rin), AIDecisionSystem::EpisodeRefusal::None);
		bool walkedToAnother = false;
		updateUntil(
			[&] {
				const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
				const Task*			  task = world->getComponent<Task>(bob);
				walkedToAnother = walkedToAnother ||
								  (task->chain.entryKind == ChainEntryKind::LowMood &&
								   task->chain.stepTarget.kind() == ChainTarget::Kind::Mover && task->chain.stepTarget.entity() != rin);
				return episode == nullptr || episode->landed == 1;
			},
			200, 0.1F
		);
		const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
		ASSERT_NE(episode, nullptr);
		EXPECT_EQ(episode->landed, 1U);
		EXPECT_EQ(episode->latestVisited, rin);
		EXPECT_FALSE(walkedToAnother) << "never drawn again on the way";
		EXPECT_TRUE(episode->gaveUpOn.empty());
		world.reset();
	}

	// With nobody in his range before a burst, the episode is over, with the relief for the bursts delivered: Lee walks
	// 40 m off after the third of six, +4. One who dies mid-burst ends it, with relief for those delivered before (two,
	// +3); one who leaves the colony is nobody to vent to at the next burst (two, +3). Its cooldown begins each time.
	TEST_F(LowMoodBehaviorsTest, VentEndsWithReliefForWhatHeDeliveredWhenNobodyIsLeftInRange) {
		load({"human/vent"});
		walking();
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		const EntityID kim = colonist(kLowMood, {0.0F, 60.0F});
		const EntityID lee = colonist(80.0F, {0.9F, 60.0F});
		world->update(0.016F);
		atWork(lee);
		knows(kim, lee);
		ASSERT_EQ(decisions.startEpisode(kim, "human/vent", lee), AIDecisionSystem::EpisodeRefusal::None);
		bool			leeLeft = false;
		const BurstsRun outOfRange = runBursts(kim, "got_an_earful", [&](uint32_t landed) {
			if (landed == 3 && !leeLeft) {
				leeLeft = true;
				ecs::setPosition(*world, lee, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(lee)->point) + (glm::vec2{40.0F, 0.0F})));
				knows(kim, lee);
			}
		});
		EXPECT_EQ(outOfRange.landed, 3U);
		EXPECT_EQ(outOfRange.received.at(lee).stings, (std::vector<float>{-1.0F, -1.0F, -1.0F}));
		expectRelief(kim, "got_it_off_my_chest", 4.0F, 12.0F);
		expectCooldown(kim, 6.0);

		const EntityID mal = colonist(kLowMood, {0.0F, 90.0F});
		const EntityID ned = colonist(80.0F, {0.9F, 90.0F});
		world->update(0.016F);
		atWork(ned);
		knows(mal, ned);
		ASSERT_EQ(decisions.startEpisode(mal, "human/vent", ned), AIDecisionSystem::EpisodeRefusal::None);
		const auto thirdBegun = [&] {
			const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(mal);
			return episode != nullptr && episode->landed == 2 && performing(mal, "human/vent");
		};
		updateUntil(thirdBegun, 2000, 0.1F);
		ASSERT_TRUE(thirdBegun()) << "the third burst began";
		world->destroyEntity(ned);
		updateUntil([&] { return !inEpisode(mal); }, 5, 0.1F);
		EXPECT_FALSE(inEpisode(mal)) << "nobody left to vent at";
		expectRelief(mal, "got_it_off_my_chest", 3.0F, 12.0F);
		expectCooldown(mal, 6.0);

		const EntityID sue = colonist(kLowMood, {0.0F, 120.0F});
		const EntityID ida = colonist(80.0F, {0.9F, 120.0F});
		world->update(0.016F);
		atWork(ida);
		knows(sue, ida);
		ASSERT_EQ(decisions.startEpisode(sue, "human/vent", ida), AIDecisionSystem::EpisodeRefusal::None);
		bool			idaLeft = false;
		const BurstsRun left = runBursts(sue, "got_an_earful", [&](uint32_t landed) {
			if (landed == 2 && !idaLeft) {
				idaLeft = true;
				leaveColony(*world, ida);
			}
		});
		EXPECT_EQ(left.landed, 2U) << "out of the colony, nobody to vent to";
		expectRelief(sue, "got_it_off_my_chest", 3.0F, 12.0F);
		world.reset();
	}

	// Snipe / insult: he walks up, "Sniping at Rin" with its toast as the first remark begins: ten remarks of a quarter
	// minute, a quarter minute's pause between, within 10 minutes of the first. Rin's one "Sniped at by Bob" grows with
	// each (-1, -1, -1, -2, -2, -2, -3, -3, -4, -4 of its -4 for 12 h), its line never the one before; no relief, its
	// 3-hour cooldown. A target gone on the way, or asleep by the time he gets there, ends it with nothing said and no
	// toast.
	TEST_F(LowMoodBehaviorsTest, SnipeIsTenPettyRemarksAndAGoneTargetEndsItUnsaid) {
		load({"human/snipe"});
		walking();
		hearToasts();
		EXPECT_EQ(entryOf("human/snipe").toast, assets::ToastLevel::Warn);
		EXPECT_EQ(entryOf("human/snipe").bursts, 10U);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {2.0F, 0.0F});
		name(bob, "Bob");
		name(rin, "Rin");
		world->update(0.016F);
		atWork(rin);
		knows(bob, rin);
		const Doing rinsWork = doingOf(rin);
		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Sniping at Rin"));
		EXPECT_EQ(cardOf(bob), "Sniping");
		EXPECT_EQ(thoughtsOf(bob, "snapped_at"), 1U);
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		const BurstsRun run = runBursts(bob, "sniped_at", [](uint32_t) {}, 0.05F);
		EXPECT_EQ(run.landed, 10U);
		EXPECT_EQ(run.received.at(rin).stings, (std::vector<float>{-1.0F, -1.0F, -1.0F, -2.0F, -2.0F, -2.0F, -3.0F, -3.0F, -4.0F, -4.0F}));
		expectNoLineTwiceRunning(run.received.at(rin));
		ASSERT_TRUE(run.firstAct.has_value());
		EXPECT_LE((run.endedAt - *run.firstAct) / kSimulationSecondsPerGameMinute, 10.0 + kDecisionSlack) << "within 10 minutes of the first remark";
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Sniping at Rin");
		EXPECT_EQ(thoughtsOf(rin, "sniped_at"), 1U) << "one Log entry";
		const Thought* sniped = heldThought(rin, "sniped_at");
		ASSERT_NE(sniped, nullptr);
		EXPECT_FLOAT_EQ(sniped->moodEffect->durationGameHours, 12.0F);
		EXPECT_EQ(labelOfThought(rin, "sniped_at"), "Sniped at by Bob");
		expectUntouched(rin, rinsWork);
		EXPECT_EQ(world->getComponent<Thoughts>(bob)->heldIds.size(), 0U) << "no relief";
		expectCooldown(bob, 3.0);

		// Mara starts for Tom, who is gone before she reaches him.
		const EntityID mara = colonist(kLowMood, {0.0F, 40.0F});
		const EntityID tom = colonist(80.0F, {4.0F, 40.0F});
		world->update(0.016F);
		knows(mara, tom);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(mara, "human/snipe", tom), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.1F);
		world->destroyEntity(tom);
		updateUntil([&] { return !inEpisode(mara); }, 5, 0.6F);
		EXPECT_FALSE(inEpisode(mara)) << "nobody to snipe at";
		expectCooldown(mara, 3.0);
		EXPECT_EQ(toasts.size(), 1U) << "no act, no toast";

		// Vic falls asleep while Uma walks to him: she gets there to a sleeper, and nothing is said.
		const EntityID uma = colonist(kLowMood, {0.0F, -40.0F});
		const EntityID vic = colonist(80.0F, {4.5F, -40.0F});
		world->update(0.016F);
		knows(uma, vic);
		// Tired, he lies down at his next decision, after she has picked him awake.
		needAt(vic, "energy", 25.0F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(uma, "human/snipe", vic), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([&] { return !inEpisode(uma); }, 60, 0.1F);
		ASSERT_TRUE(performing(vic, "human/sleep")) << "he fell asleep";
		EXPECT_FALSE(inEpisode(uma)) << "nobody awake to snipe at";
		EXPECT_FALSE(performing(uma, "human/snipe")) << "never started";
		EXPECT_EQ(thoughtsOf(vic, "sniped_at"), 0U);
		expectCooldown(uma, 3.0);
		EXPECT_EQ(toasts.size(), 1U) << "no act, no toast";
		world.reset();
	}

	// Argue: he walks up and argues at Rin, "Arguing with Rin" with its toast as the first burst begins: ten bursts of a
	// minute, a quarter minute's pause between, within 15 minutes of the first. Rin, of low Civility, holds one "Argued at
	// by Bob" growing with each (-1, -1, -2, -2, -3, -4, -4, -5, -5, -6 of its -6 for 12 h), its line never the one before;
	// "Said my piece" (small: +3 for 6 h) and its 12-hour cooldown. Sam, of middling Civility, walks out of earshot
	// mid-burst: that burst lands, Cy follows him for the next, and Sam ends on -4. Two who pick each other at once meet
	// between them, both argue, and both finish: neither waits on the other.
	TEST_F(LowMoodBehaviorsTest, ArgueIsTenBurstsAndTwoArguingAtEachOtherBothFinish) {
		load({"human/argue"});
		walking();
		hearToasts();
		EXPECT_EQ(entryOf("human/argue").toast, assets::ToastLevel::Warn);
		EXPECT_EQ(entryOf("human/argue").bursts, 10U);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {3.0F, 0.0F});
		name(bob, "Bob");
		name(rin, "Rin");
		world->addComponent<Attributes>(rin, testing::attributesAt(10.0F, {{&Attributes::civility, 4.0F}}));
		world->update(0.016F);
		atWork(rin);
		knows(bob, rin);
		const Doing rinsWork = doingOf(rin);
		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Arguing with Rin"));
		EXPECT_EQ(cardOf(bob), "Arguing");
		EXPECT_EQ(thoughtsOf(bob, "picked_an_argument"), 1U);
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		const BurstsRun run = runBursts(bob, "argued_at", [](uint32_t) {});
		EXPECT_EQ(run.landed, 10U);
		EXPECT_EQ(run.received.at(rin).stings, (std::vector<float>{-1.0F, -1.0F, -2.0F, -2.0F, -3.0F, -4.0F, -4.0F, -5.0F, -5.0F, -6.0F}))
			<< "Civility 4, furious";
		expectNoLineTwiceRunning(run.received.at(rin));
		ASSERT_TRUE(run.firstAct.has_value());
		EXPECT_LE((run.endedAt - *run.firstAct) / kSimulationSecondsPerGameMinute, 15.0 + kDecisionSlack) << "within 15 minutes of the first burst";
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Arguing with Rin");
		expectRelief(bob, "said_my_piece", 3.0F, 6.0F);
		expectCooldown(bob, 12.0);
		EXPECT_FLOAT_EQ(heldThought(rin, "argued_at")->moodEffect->durationGameHours, 12.0F);
		EXPECT_EQ(labelOfThought(rin, "argued_at"), "Argued at by Bob");
		expectUntouched(rin, rinsWork);

		const EntityID cy = colonist(kLowMood, {0.0F, 70.0F});
		const EntityID sam = colonist(80.0F, {0.9F, 70.0F});
		world->update(0.016F);
		atWork(sam);
		knows(cy, sam);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(cy, "human/argue", sam), AIDecisionSystem::EpisodeRefusal::None);
		bool			samLeft = false;
		uint32_t		landedWhenHeLeft = 0;
		bool			followed = false;
		const BurstsRun chased = runBursts(cy, "argued_at", [&](uint32_t landed) {
			if (!samLeft && landed == 1 && performing(cy, "human/argue")) {
				world->update(0.5F);
				samLeft = true;
				landedWhenHeLeft = world->getComponent<LowMoodEpisode>(cy)->landed;
				ecs::setPosition(*world, sam, kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(sam)->point) + (glm::vec2(6.0F, 0.0F))));
				knows(cy, sam);
			}
			if (samLeft && performing(cy, "human/argue")) {
				followed = followed ||
						   glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(cy)->point), world::offset(kLanding, world->getComponent<ecs::Location>(sam)->point)) <= 1.05F;
			}
		});
		ASSERT_TRUE(samLeft);
		EXPECT_EQ(landedWhenHeLeft, 1U);
		EXPECT_TRUE(followed) << "the next burst is beside where he went";
		// The walk after him spends some of the 15 minutes, so the clock may end it a burst short.
		EXPECT_GE(chased.landed, 9U);
		const std::vector<float> annoyed{-1.0F, -1.0F, -1.0F, -2.0F, -2.0F, -2.0F, -3.0F, -3.0F, -4.0F, -4.0F};
		EXPECT_EQ(chased.received.at(sam).stings, std::vector<float>(annoyed.begin(), annoyed.begin() + chased.landed))
			<< "Civility at its middle, annoyed";
		expectRelief(cy, "said_my_piece", std::round(3.0F * static_cast<float>(chased.landed) / 10.0F), 6.0F);

		const EntityID mara = colonist(kLowMood, {0.0F, 40.0F});
		const EntityID tom = colonist(kLowMood, {4.0F, 40.0F});
		name(mara, "Mara");
		name(tom, "Tom");
		world->update(0.016F);
		knows(mara, tom);
		knows(tom, mara);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.startEpisode(mara, "human/argue", tom), AIDecisionSystem::EpisodeRefusal::None);
		ASSERT_EQ(decisions.startEpisode(tom, "human/argue", mara), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([&] { return performing(mara, "human/argue") && performing(tom, "human/argue"); }, 60, 0.1F);
		ASSERT_TRUE(performing(mara, "human/argue"));
		ASSERT_TRUE(performing(tom, "human/argue"));
		EXPECT_LE(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(mara)->point), world::offset(kLanding, world->getComponent<ecs::Location>(tom)->point)), 1.05F);
		updateUntil([&] { return !inEpisode(mara) && !inEpisode(tom); }, 20, 1.0F);
		EXPECT_FALSE(inEpisode(mara));
		EXPECT_FALSE(inEpisode(tom));
		EXPECT_EQ(labelOfThought(mara, "argued_at"), "Argued at by Tom");
		EXPECT_EQ(labelOfThought(tom, "argued_at"), "Argued at by Mara");
		EXPECT_NE(heldThought(mara, "said_my_piece"), nullptr);
		EXPECT_NE(heldThought(tom, "said_my_piece"), nullptr);
		EXPECT_EQ(toasts.size(), 4U);
		world.reset();
	}

	// Spread gloom: six spells of 5 minutes within the hour, "Moping" with its toast as the first begins. Before each he
	// walks over to an awake colonist within 30 m, likelier one he has moped beside less, and each colonist who sees a
	// spell begin holds one "Sat near a raincloud" growing with the spells he saw (-1, -1, -1, -1, -2, -2 of its -2 for
	// 6 h), its line never the one before. Rin, Tom, and Ada stand apart, each seeing only what is near him, and the spells
	// move round all three; the sleeper beside him is never walked to and sees nothing, a worker in sight of them all sees
	// them and works on, and one out of sight sees none. The toast comes with the first spell, not before. No relief, and
	// its 6-hour cooldown.
	TEST_F(LowMoodBehaviorsTest, SpreadGloomMovesRoundTheColonistsAndGloomsThoseWhoSeeEachSpell) {
		load({"human/spread_gloom"});
		walking();
		hearToasts();
		EXPECT_EQ(entryOf("human/spread_gloom").toast, assets::ToastLevel::Warn);
		EXPECT_EQ(entryOf("human/spread_gloom").bursts, 6U);
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {3.0F, -2.0F});
		const EntityID tom = colonist(80.0F, {-3.0F, -2.0F});
		const EntityID ada = colonist(80.0F, {0.0F, 4.0F});
		const EntityID sleeper = colonist(80.0F, {0.0F, -1.5F});
		// A worker in sight of every spell, whose work goes on, and one 200 m off, out of sight of all.
		const EntityID worker = colonist(80.0F, {0.0F, -8.0F});
		const EntityID far = colonist(80.0F, {200.0F, 0.0F});
		name(bob, "Bob");
		// The onlookers appear as humans, so sight records them as colonists, and stand still with no behaviors of their
		// own; each sees 3 m. The sleeper sleeps by his.
		for (const EntityID entity : {rin, tom, ada}) {
			world->getComponent<Appearance>(entity)->defName = std::string(kHumanDefinition);
			world->getComponent<Memory>(entity)->sightRadius = 3.0F;
		}
		needAt(sleeper, "energy", 25.0F);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(performing(sleeper, "human/sleep"));
		atWork(worker);
		const Doing workersWork = doingOf(worker);
		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Moping"));
		EXPECT_EQ(cardOf(bob), "Moping");
		EXPECT_EQ(thoughtsOf(bob, "moped"), 1U);
		bool toastWithTheFirstSpell = true;
		const BurstsRun run = runBursts(bob, "gloomy_company", [&](uint32_t) {
			if (const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob)) {
				toastWithTheFirstSpell = toastWithTheFirstSpell && toasts.empty() != episode->actStartedAt.has_value();
			}
		});
		EXPECT_TRUE(toastWithTheFirstSpell) << "no toast on his way to the first spell, and one from its start";
		EXPECT_EQ(run.landed, 6U);
		EXPECT_EQ(thoughtsOf(worker, "gloomy_company"), 1U) << "the worker saw the spells";
		expectUntouched(worker, workersWork);
		EXPECT_EQ(thoughtsOf(far, "gloomy_company"), 0U) << "out of sight";
		const std::vector<float> stings{-1.0F, -1.0F, -1.0F, -1.0F, -2.0F, -2.0F};
		for (const EntityID witness : {rin, tom, ada}) {
			ASSERT_TRUE(run.received.contains(witness)) << "every one of the three saw a spell";
			const Received& got = run.received.at(witness);
			EXPECT_EQ(got.stings, std::vector<float>(stings.begin(), stings.begin() + static_cast<std::ptrdiff_t>(got.stings.size())));
			expectNoLineTwiceRunning(got);
			EXPECT_EQ(thoughtsOf(witness, "gloomy_company"), 1U) << "one Log entry";
			EXPECT_FLOAT_EQ(heldThought(witness, "gloomy_company")->moodEffect->durationGameHours, 6.0F);
		}
		EXPECT_FALSE(run.received.contains(sleeper)) << "a sleeper sees nothing";
		EXPECT_EQ(thoughtsOf(bob, "gloomy_company"), 0U) << "not his own";
		ASSERT_TRUE(run.firstAct.has_value());
		EXPECT_LE((run.endedAt - *run.firstAct) / kSimulationSecondsPerGameMinute, 60.0 + kDecisionSlack) << "within the hour from the first spell";
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Moping");
		EXPECT_EQ(world->getComponent<Thoughts>(bob)->heldIds.size(), 0U) << "no relief";
		expectCooldown(bob, 6.0);
		world.reset();
	}

	// Over a whole episode with Ann 2 m off, Ben 4 m, and Cat 25 m, the spells go round all three, and nobody has a third
	// before each has had one: nearness alone would keep him by Ann and Ben. Each sees only the spell beside him.
	TEST_F(LowMoodBehaviorsTest, SpreadGloomGoesRoundEveryoneBeforeAnyoneHasAThird) {
		load({"human/spread_gloom"});
		walking();
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID bob = colonist(kLowMood);
		const EntityID ann = colonist(80.0F, {2.0F, 0.0F});
		const EntityID ben = colonist(80.0F, {0.0F, 4.0F});
		const EntityID cat = colonist(80.0F, {-25.0F, 0.0F});
		for (const EntityID entity : {ann, ben, cat}) {
			world->getComponent<Appearance>(entity)->defName = std::string(kHumanDefinition);
			world->getComponent<Memory>(entity)->sightRadius = 1.5F;
		}
		world->update(0.016F);
		for (const EntityID entity : {ann, ben, cat}) {
			atWork(entity);
			knows(bob, entity);
		}
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/spread_gloom", ann), AIDecisionSystem::EpisodeRefusal::None);
		std::vector<EntityID> wentTo;
		const BurstsRun		  run = runBursts(bob, "gloomy_company", [&](uint32_t landed) {
			  const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
			  if (episode != nullptr && landed > wentTo.size()) {
				  wentTo.push_back(episode->latestVisited);
			  }
		  });
		EXPECT_EQ(run.landed, 5U) << "his walks to and from Cat leave no time in the hour for a sixth";
		const auto namesOf = [&](const std::vector<EntityID>& visits) {
			std::string names;
			for (const EntityID visited : visits) {
				names += visited == ann ? "Ann " : visited == ben ? "Ben " : visited == cat ? "Cat " : "? ";
			}
			return names;
		};
		EXPECT_EQ(namesOf(wentTo), "Ann Ann Ben Cat Ann ") << "the seed's draw";
		std::unordered_map<EntityID, int> spells;
		for (const EntityID visited : wentTo) {
			const bool everyoneHasOne = spells[ann] > 0 && spells[ben] > 0 && spells[cat] > 0;
			EXPECT_TRUE(++spells[visited] <= 2 || everyoneHasOne) << namesOf(wentTo) << ": a third before each had one";
		}
		EXPECT_GE(spells[cat], 1) << "Cat, farthest, had his";
		world.reset();
	}

	// One he reaches who does not see the spell begin gives him no spell: he draws again at once and walks on, never moping
	// beside her. Rin, 3 m off, sees nothing past a hand's breadth; Tom, 8 m off, sees him come. With only one who cannot
	// see him in range he goes on drawing, and it is over once nobody is.
	TEST_F(LowMoodBehaviorsTest, SpreadGloomDrawsAgainAtOnceWhenNobodySeesASpellBegin) {
		load({"human/spread_gloom"});
		walking();
		hearToasts();
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {3.0F, 0.0F});
		const EntityID tom = colonist(80.0F, {-8.0F, 0.0F});
		for (const EntityID entity : {rin, tom}) {
			world->getComponent<Appearance>(entity)->defName = std::string(kHumanDefinition);
		}
		world->getComponent<Memory>(rin)->sightRadius = 0.1F;
		world->getComponent<Memory>(tom)->sightRadius = 3.0F;
		world->update(0.016F);
		atWork(rin);
		atWork(tom);
		knows(bob, rin);
		knows(bob, tom);
		ASSERT_EQ(decisions.startEpisode(bob, "human/spread_gloom", rin), AIDecisionSystem::EpisodeRefusal::None);
		bool mopedBesideRin = false;
		updateUntil(
			[&] {
				const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
				mopedBesideRin = mopedBesideRin ||
								 (performing(bob, "human/mope") &&
								  glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(bob)->point), world::offset(kLanding, world->getComponent<ecs::Location>(rin)->point)) < 2.0F);
				return episode == nullptr || episode->landed == 1;
			},
			400, 0.1F
		);
		const LowMoodEpisode* episode = world->getComponent<LowMoodEpisode>(bob);
		ASSERT_NE(episode, nullptr);
		EXPECT_EQ(episode->landed, 1U);
		EXPECT_EQ(episode->visitsTo(rin), 0U) << "no spell beside her";
		EXPECT_EQ(episode->latestVisited, tom);
		EXPECT_FALSE(mopedBesideRin);
		EXPECT_EQ(thoughtsOf(tom, "gloomy_company"), 1U);
		EXPECT_EQ(thoughtsOf(rin, "gloomy_company"), 0U);
		ASSERT_EQ(toasts.size(), 1U) << "the toast with the first spell had, beside Tom";

		// Cy's only colonist in range cannot see him: no spell. After the draws of an update find nobody to see him he
		// stands a game minute and draws afresh, a few draws a minute and not every update, until she can see him, when the
		// next spell lands; and it is over once she walks out of his range.
		// Cy is content, so he rolls nothing of his own while the colony's decisions are counted; the episode is given him.
		const EntityID cy = colonist(80.0F, {0.0F, 100.0F});
		const EntityID dee = colonist(80.0F, {3.0F, 100.0F});
		world->getComponent<Appearance>(dee)->defName = std::string(kHumanDefinition);
		world->getComponent<Memory>(dee)->sightRadius = 0.1F;
		world->update(0.016F);
		atWork(dee);
		knows(cy, dee);
#ifdef DEVELOPMENT_BUILD
		// What the colony's own decisions ask in five game minutes, fifty updates, with Cy not in an episode.
		const uint64_t idleBefore = wired.evaluator->evaluations;
		updateUntil([] { return false; }, 50, 0.1F);
		const uint64_t idleEvaluations = wired.evaluator->evaluations - idleBefore;
		ecs::setPosition(*world, cy, fromLanding(0.0F, 100.0F));
#endif
		ASSERT_EQ(decisions.startEpisode(cy, "human/spread_gloom", dee), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([] { return false; }, 20, 0.1F);
		ASSERT_TRUE(inEpisode(cy)) << "someone is in range";
		const glm::vec2 stood = world::offset(kLanding, world->getComponent<ecs::Location>(cy)->point);
#ifdef DEVELOPMENT_BUILD
		const uint64_t evaluationsBefore = wired.evaluator->evaluations;
#endif
		updateUntil([] { return false; }, 50, 0.1F);
#ifdef DEVELOPMENT_BUILD
		// Drawing every update would be four draws an update, two hundred over and above the colony's own.
		EXPECT_LE(wired.evaluator->evaluations - evaluationsBefore, idleEvaluations + 30U)
			<< "five game minutes, fifty updates: four draws a minute, and his looks come twice as often as with him idle";
#endif
		ASSERT_TRUE(inEpisode(cy));
		EXPECT_LT(glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(cy)->point), stood), 1.0F) << "he waits where he stands";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(cy)->landed, 0U);
		EXPECT_FALSE(world->getComponent<LowMoodEpisode>(cy)->actStartedAt.has_value()) << "no time spent moping";
		world->getComponent<Memory>(dee)->sightRadius = 3.0F;
		updateUntil([&] { return !inEpisode(cy) || world->getComponent<LowMoodEpisode>(cy)->landed == 1; }, 30, 0.1F);
		ASSERT_TRUE(inEpisode(cy));
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(cy)->landed, 1U) << "she sees him: the next spell lands";
		EXPECT_EQ(thoughtsOf(dee, "gloomy_company"), 1U);
		ecs::setPosition(*world, dee, fromLanding(45.0F, 100.0F));
		updateUntil([&] { return !inEpisode(cy); }, 150, 0.1F);
		EXPECT_FALSE(inEpisode(cy)) << "nobody in range";
		EXPECT_EQ(toasts.size(), 2U) << "Cy's toast with his first spell had";
		world.reset();
	}

	// Who each burst goes to, drawn by the shipped queries where Bob stands: the chance each colonist has, by the weighted
	// pick's own rule. Vent, Snipe, and Argue count a metre nearer as one more, and the one his latest burst went to as
	// nine more, from the first burst on: Rin, his latest, and Tom both 4 m off, Rin stays 10 in 11; Rin 15 m off and Tom
	// 2 m, Tom 5 in 6. Spread gloom counts a metre as a half, and each spell a colonist has had as 24 m: Tom, visited, at
	// 2 m and Rin, not, at 12 m, Rin 8 in 9; Rin at 28 m, Tom 2 in 3. Each keeps only who stands within its range, where
	// she stands and not where he last saw her: Snipe's 20 m, the others' 30 m, in a metre inside and out a metre past.
	TEST_F(LowMoodBehaviorsTest, EachBurstIsDrawnWithinRangeNearerFirstLeaningAsTheBehaviorDoes) {
		load({"human/vent", "human/snipe", "human/argue", "human/spread_gloom"});
		const EntityID bob = colonist(80.0F);
		const EntityID rin = colonist(80.0F, {4.0F, 0.0F});
		const EntityID tom = colonist(80.0F, {0.0F, 4.0F});
		knows(bob, rin);
		knows(bob, tom);
		// Moved without being seen again: he remembers her where she was, and the queries read where she is.
		const auto rinAt = [&](float metres) { ecs::setPosition(*world, rin, kLanding + glm::vec2{metres, 0.0F}); };
		const auto tomAt = [&](float metres) { ecs::setPosition(*world, tom, kLanding + glm::vec2{0.0F, metres}); };
		const std::array<const char*, 3> talkers{"human/who_to_vent_to", "human/who_to_snipe_at", "human/who_to_argue_with"};

		// A metre moves a chance by less than a quarter, as one between two is worth p (1 - p) at most.
		constexpr double kChanceRounding = 0.25 * kPlaceRoundingMeters;

		inBurstsVisiting(bob, 6, {rin});
		for (const char* query : talkers) {
			EXPECT_NEAR(chanceOf(bob, query, rin), 10.0 / 11.0, kChanceRounding) << query << ": stays on Rin, both 4 m off, after one burst";
			EXPECT_GE(chanceOf(bob, query, rin), 0.9) << query;
		}
		rinAt(15.0F);
		tomAt(2.0F);
		for (const char* query : talkers) {
			EXPECT_NEAR(chanceOf(bob, query, tom), 5.0 / 6.0, kChanceRounding) << query << ": turns to Tom, 2 m off, from Rin 15 m off";
		}
		rinAt(31.0F);
		for (const char* query : talkers) {
			EXPECT_EQ(chanceOf(bob, query, rin), 0.0) << query << ": past its range, never";
			EXPECT_NEAR(chanceOf(bob, query, tom), 1.0, kChanceRounding) << query;
		}

		// With one of them the whole of what he feels: Vent leans 3 toward one who lifted him, Snipe and Argue 6 toward one
		// who stung him. Tom the cause, both 4 m off: Vent stays on Rin 7 in 8, Snipe and Argue 4 in 5. Rin the cause, 15 m
		// off, and Tom 2 m: Vent turns to Tom 2 in 3, Snipe and Argue only 1 in 4.
		if (world->getComponent<Thoughts>(bob) == nullptr) {
			world->addComponent<Thoughts>(bob, Thoughts{});
		}
		Thoughts&  feels = *world->getComponent<Thoughts>(bob);
		const auto causedBy = [&](EntityID cause, float amount) {
			const ThoughtId id = feels.nextId++;
			feels.heldIds.clear();
			feels.record.push_back({.id = id, .subject = ThoughtSubject::aboutColonist(cause), .moodEffect = MoodEffect::timed(amount, 24.0F), .count = 1});
			feels.heldIds.push_back(id);
		};
		rinAt(4.0F);
		tomAt(4.0F);
		causedBy(tom, 5.0F);
		EXPECT_NEAR(chanceOf(bob, "human/who_to_vent_to", rin), 7.0 / 8.0, kChanceRounding) << "Tom lifted him";
		causedBy(tom, -5.0F);
		EXPECT_NEAR(chanceOf(bob, "human/who_to_snipe_at", rin), 4.0 / 5.0, kChanceRounding) << "Tom stung him";
		EXPECT_NEAR(chanceOf(bob, "human/who_to_argue_with", rin), 4.0 / 5.0, kChanceRounding) << "Tom stung him";
		rinAt(15.0F);
		tomAt(2.0F);
		causedBy(rin, 5.0F);
		EXPECT_NEAR(chanceOf(bob, "human/who_to_vent_to", tom), 2.0 / 3.0, kChanceRounding) << "Rin lifted him";
		causedBy(rin, -5.0F);
		EXPECT_NEAR(chanceOf(bob, "human/who_to_snipe_at", tom), 1.0 / 4.0, kChanceRounding) << "Rin stung him";
		EXPECT_NEAR(chanceOf(bob, "human/who_to_argue_with", tom), 1.0 / 4.0, kChanceRounding) << "Rin stung him";
		feels.heldIds.clear();

		inBurstsVisiting(bob, 6, {tom});
		rinAt(12.0F);
		EXPECT_NEAR(chanceOf(bob, "human/someone_to_mope_near", rin), 8.0 / 9.0, kChanceRounding) << "spread gloom goes to who has had no spell";
		EXPECT_GE(chanceOf(bob, "human/someone_to_mope_near", rin), 0.75);
		rinAt(28.0F);
		EXPECT_NEAR(chanceOf(bob, "human/someone_to_mope_near", tom), 2.0 / 3.0, kChanceRounding) << "but not so far: Tom again, 2 m off";
		world->removeComponent<LowMoodEpisode>(bob);

		const auto inRange = [&](const char* query, float range) {
			rinAt(range - 1.0F);
			EXPECT_GT(chanceOf(bob, query, rin), 0.0) << query << ": a metre inside its " << range << " m";
			rinAt(range + 1.0F);
			EXPECT_EQ(chanceOf(bob, query, rin), 0.0) << query << ": a metre past its " << range << " m";
		};
		inRange("human/who_to_vent_to", 30.0F);
		inRange("human/who_to_snipe_at", 20.0F);
		inRange("human/who_to_argue_with", 30.0F);
		inRange("human/someone_to_mope_near", 30.0F);

		// Remembered 10 m off, she is 100 m off: no query draws her.
		rinAt(10.0F);
		knows(bob, rin);
		rinAt(100.0F);
		for (const char* query : {"human/who_to_vent_to", "human/who_to_snipe_at", "human/who_to_argue_with", "human/someone_to_mope_near"}) {
			EXPECT_EQ(chanceOf(bob, query, rin), 0.0) << query << ": measured where she stands";
		}
		world.reset();
	}

	// The four's base and ramp as the real roll weighed them, and the rows that read his attributes and his target: at
	// mood 15 every ramp is full (Vent 6, Snipe 6, Argue 8, Spread gloom 4); at 20 Argue's and Spread gloom's 25 / 15 are
	// half, and at 35 Vent's and Snipe's 40 / 30 are half and the others out. Low Civility and high Social Need double their
	// rows and lift the baseline to 1.5; a target also low doubles Argue. Likes, dislikes, and crowded wait on their systems
	// and apply nothing. Among sleepers alone, or with nobody about, none of the four takes part; with the one colonist he
	// knows 25 m off, all but Snipe do, its 20 m falling short; with the one he saw 10 m off now 100 m off, none does.
	TEST_F(LowMoodBehaviorsTest, TheRollWeighsTheSocialBehaviorsByBaseRampAndTheirRows) {
		useTuning({{"maxChance=\"0.3\"", "maxChance=\"1\""}, {"below=\"45\" span=\"40\"", "below=\"100\" span=\"1\""}});
		load({"human/vent", "human/snipe", "human/argue", "human/spread_gloom"});
		const EntityID bob = colonist(15.0F);
		const EntityID ann = colonist(20.0F, {0.0F, 1.0F});
		const EntityID cal = colonist(15.0F, {100.0F, 0.0F});
		const EntityID rin = colonist(80.0F, {3.0F, 0.0F});
		const EntityID tom = colonist(80.0F, {0.0F, 4.0F});
		const EntityID low = colonist(15.0F, {103.0F, 0.0F});
		const EntityID fay = colonist(35.0F, {0.0F, 2.0F});
		const EntityID dee = colonist(15.0F, {200.0F, 0.0F});
		const EntityID sleeping = colonist(80.0F, {202.0F, 0.0F});
		const EntityID dozing = colonist(80.0F, {200.0F, 2.0F});
		const EntityID eli = colonist(15.0F, {300.0F, 0.0F});
		const EntityID gus = colonist(15.0F, {400.0F, 0.0F});
		const EntityID hal = colonist(80.0F, {425.0F, 0.0F});
		const EntityID ivy = colonist(15.0F, {500.0F, 0.0F});
		const EntityID jon = colonist(80.0F, {510.0F, 0.0F});
		for (const EntityID entity : {bob, cal, fay, dee, eli, gus, ivy}) {
			world->addComponent<Attributes>(entity, testing::attributesAt(10.0F));
		}
		world->addComponent<Attributes>(ann, testing::attributesAt(10.0F, {{&Attributes::civility, 0.0F}, {&Attributes::socialNeed, 20.0F}}));
		needAt(sleeping, "energy", 25.0F);
		needAt(dozing, "energy", 25.0F);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(performing(sleeping, "human/sleep"));
		ASSERT_TRUE(performing(dozing, "human/sleep"));
		for (const EntityID asker : {bob, ann, fay}) {
			knows(asker, rin);
			knows(asker, tom);
		}
		knows(cal, low);
		knows(dee, sleeping);
		knows(dee, dozing);
		knows(gus, hal);
		knows(ivy, jon);
		const auto weighed = [&](EntityID entity) {
			lookNow(entity);
			world->update(0.016F);
			std::unordered_map<std::string, double> weights;
			for (const AIDecisionSystem::RollWeight& weight : world->getSystem<AIDecisionSystem>().lastRollOf(entity)) {
				weights[*weight.behavior] = weight.weight;
			}
			return weights;
		};
		const std::unordered_map<std::string, double> atFull = weighed(bob);
		EXPECT_DOUBLE_EQ(atFull.at("human/vent"), 6.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/snipe"), 6.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/argue"), 8.0);
		EXPECT_DOUBLE_EQ(atFull.at("human/spread_gloom"), 4.0);
		const std::unordered_map<std::string, double> leaning = weighed(ann);
		EXPECT_DOUBLE_EQ(leaning.at("human/vent"), 18.0) << "6, x2 for Social Need 20, x1.5 his baseline";
		EXPECT_DOUBLE_EQ(leaning.at("human/snipe"), 18.0) << "6, x2 for Civility 0, x1.5 his baseline";
		EXPECT_DOUBLE_EQ(leaning.at("human/argue"), 6.0) << "8 half-ramped at 20, x1.5 his baseline";
		EXPECT_DOUBLE_EQ(leaning.at("human/spread_gloom"), 2.0) << "4 half-ramped at 20";
		const std::unordered_map<std::string, double> atLow = weighed(cal);
		EXPECT_DOUBLE_EQ(atLow.at("human/argue"), 16.0) << "8, x2 with the one he would argue with also low";
		EXPECT_DOUBLE_EQ(atLow.at("human/spread_gloom"), 4.0) << "one colonist in range is someone to mope near";
		const std::unordered_map<std::string, double> halfRamped = weighed(fay);
		EXPECT_DOUBLE_EQ(halfRamped.at("human/vent"), 3.0) << "6, half its 40 / 30 ramp at 35";
		EXPECT_DOUBLE_EQ(halfRamped.at("human/snipe"), 3.0) << "6, half its 40 / 30 ramp at 35";
		EXPECT_FALSE(halfRamped.contains("human/argue")) << "its 25 / 15 ramp is 0 at 35";
		const std::unordered_map<std::string, double> amongSleepers = weighed(dee);
		EXPECT_FALSE(amongSleepers.contains("human/vent")) << "a sleeper is nobody to vent at";
		EXPECT_FALSE(amongSleepers.contains("human/snipe")) << "nor to snipe at";
		EXPECT_FALSE(amongSleepers.contains("human/argue")) << "nor to argue with";
		EXPECT_FALSE(amongSleepers.contains("human/spread_gloom")) << "nor to mope near";
		const std::unordered_map<std::string, double> alone = weighed(eli);
		for (const char* social : {"human/vent", "human/snipe", "human/argue", "human/spread_gloom"}) {
			EXPECT_FALSE(alone.contains(social)) << social << ": nobody about";
		}
		const std::unordered_map<std::string, double> farOff = weighed(gus);
		EXPECT_DOUBLE_EQ(farOff.at("human/vent"), 6.0) << "25 m is within Vent's 30";
		EXPECT_FALSE(farOff.contains("human/snipe")) << "past Snipe's 20";
		EXPECT_DOUBLE_EQ(farOff.at("human/argue"), 8.0) << "within Argue's 30";
		EXPECT_DOUBLE_EQ(farOff.at("human/spread_gloom"), 4.0) << "within Spread gloom's 30";
		// Ivy saw Jon 10 m off, and he has walked 100 m off since: he is nobody near.
		ecs::setPosition(*world, jon, fromLanding(600.0F, 0.0F));
		const std::unordered_map<std::string, double> wentOff = weighed(ivy);
		for (const char* social : {"human/vent", "human/snipe", "human/argue", "human/spread_gloom"}) {
			EXPECT_FALSE(wentOff.contains(social)) << social << ": measured where he stands, not where she saw him";
		}
		world.reset();
	}

	// Binge eat: hungry at 40 with stored food 3 m off, he walks to the storage container, takes what fills him (two
	// berries, at 30 a berry), and eats them there to full, "Stress eating", its toast as he takes them; the stock falls by
	// two, and it is over with "Comfort food" (small: +3 for 6 h) and its 12-hour cooldown. At 80 or more he is full
	// enough, and never binges.
	TEST_F(LowMoodBehaviorsTest, BingeEatTakesWhatFillsHimAndEatsItToFull) {
		load({"human/binge_eat"});
		walking();
		hearToasts();
		const assets::LowMoodEntry& entry = entryOf("human/binge_eat");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 12.0F);
		ASSERT_TRUE(entry.endsHours.has_value());
		EXPECT_FLOAT_EQ(*entry.endsHours, 1.0F);
		const EntityID bob = colonist(kLowMood);
		const EntityID full = colonist(kLowMood, {40.0F, 0.0F});
		const EntityID nearlyFull = colonist(kLowMood, {80.0F, 0.0F});
		name(bob, "Bob");
		needAt(bob, "hunger", 40.0F);
		needAt(nearlyFull, "hunger", 80.0F);
		const EntityID store = storeAt({3.0F, 0.0F}, "Berry", 10, {bob, full, nearlyFull});
		world->update(0.016F);
		lookNow(bob);
		lookNow(full);
		lookNow(nearlyFull);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(full)) << "full, nothing to binge on";
		EXPECT_FALSE(inEpisode(nearlyFull)) << "80 is full enough";
		EXPECT_EQ(thoughtsOf(nearlyFull, "stress_ate"), 0U);
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_TRUE(running(bob, "human/binge"));
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Stress eating"));
		EXPECT_EQ(cardOf(bob), "Stress eating");
		EXPECT_EQ(thoughtsOf(bob, "stress_ate"), 1U);
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";

		updateUntil([&] { return performing(bob, "human/binge"); }, 100, 0.1F);
		ASSERT_TRUE(performing(bob, "human/binge"));
		EXPECT_EQ(stockOf(store, "Berry"), 8U) << "two berries fill him from 40";
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.level, assets::ToastLevel::Warn);
		EXPECT_EQ(toasts[0].second.text, "Stress eating");
		updateUntil([&] { return !inEpisode(bob); }, 40, 0.5F);
		EXPECT_FALSE(inEpisode(bob)) << "full, he stops";
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(bob)->get("hunger").value, 100.0F);
		EXPECT_EQ(carriedOf(bob, "Berry"), 0U) << "he ate what he took, and no more";
		EXPECT_EQ(stockOf(store, "Berry"), 8U);
		expectRelief(bob, "comfort_food", 3.0F, 6.0F);
		expectCooldown(bob, 12.0);
		EXPECT_EQ(toasts.size(), 1U);

		// Tom's claim is sized at the roll, two berries from 40; on his walk his hunger is 75, and at the storage container
		// he takes the one berry that fills him then, his claim cut to it.
		const EntityID tom = colonist(kLowMood, {0.0F, 40.0F});
		needAt(tom, "hunger", 40.0F);
		const EntityID farStore = storeAt({10.0F, 40.0F}, "Berry", 10, {tom});
		world->update(0.016F);
		lookNow(tom);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(tom));
		EXPECT_EQ(sourceClaimedBy(tom), 2U) << "two berries fill him from 40";
		needAt(tom, "hunger", 75.0F);
		updateUntil([&] { return world->getComponent<Action>(tom)->isActive(); }, 200, 0.1F);
		ASSERT_TRUE(world->getComponent<Action>(tom)->isActive()) << "his take began";
		EXPECT_EQ(sourceClaimedBy(tom), 1U) << "his claim holds the one he takes";
		updateUntil([&] { return !inEpisode(tom); }, 100, 0.2F);
		EXPECT_EQ(stockOf(farStore, "Berry"), 9U) << "one berry fills him from 75";
		EXPECT_EQ(carriedOf(tom, "Berry"), 0U);
		world.reset();
	}

	// Eat the last of something: the colony's storage containers hold two berries in all, and he walks to them, takes what
	// fills him, both at 40, and eats them there, "Eating the last Berry"; the berries are gone, and it is over with "Had
	// the last of it" (small: +3 for 6 h) and its 12-hour cooldown. Three in store is no last of anything. One who is
	// hungry for one berry takes one of the last two and leaves the other.
	TEST_F(LowMoodBehaviorsTest, EatTheLastEatsTheLastOneOrTwoOfAFood) {
		assets::AssetDefinition stew;
		stew.defName = "Test_LowMoodStew";
		stew.label = "Stew";
		stew.itemProperties = assets::ItemProperties{};
		stew.itemProperties->stackSize = 20;
		stew.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
		stew.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stew));
		load({"human/eat_the_last"});
		walking();
		hearToasts();
		const assets::LowMoodEntry& entry = entryOf("human/eat_the_last");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 12.0F);
		ASSERT_TRUE(entry.endsHours.has_value());
		EXPECT_FLOAT_EQ(*entry.endsHours, 0.25F);
		const EntityID bob = colonist(kLowMood);
		const EntityID sated = colonist(kLowMood, {0.0F, 6.0F});
		name(bob, "Bob");
		needAt(bob, "hunger", 55.0F);
		needAt(sated, "hunger", 85.0F);
		const EntityID store = storeAt({3.0F, 0.0F}, "Berry", 3, {bob, sated});
		world->update(0.016F);
		lookNow(bob);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(bob)) << "three left is no last of anything";

		removeItem(*world->getComponent<Inventory>(store), "Berry", 1);
		storageChanged(*world);
		lookNow(bob);
		lookNow(sated);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(sated)) << "full, the last two are nothing to him";
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Eating the last Berry"));
		EXPECT_EQ(cardOf(bob), "Eating the last");
		EXPECT_EQ(labelOfLogged(bob, "ate_the_last"), "Ate the last Berry");
		updateUntil([&] { return !inEpisode(bob); }, 100, 0.2F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(stockOf(store, "Berry"), 0U) << "both eaten";
		EXPECT_EQ(carriedOf(bob, "Berry"), 0U);
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(bob)->get("hunger").value, 100.0F);
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Eating the last Berry");
		expectRelief(bob, "had_the_last_of_it", 3.0F, 6.0F);
		expectCooldown(bob, 12.0);

		// Eve carries berries of her own; the last two are stew, and it is the stew she eats.
		const EntityID eve = colonist(kLowMood, {0.0F, 40.0F});
		needAt(eve, "hunger", 70.0F);
		addItem(*world->getComponent<Inventory>(eve), "Berry", 3);
		const EntityID last = storeAt({3.0F, 40.0F}, "Test_LowMoodStew", 2, {eve});
		world->update(0.016F);
		lookNow(eve);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(eve));
		EXPECT_EQ(labelOf(eve), std::optional<std::string>("Eating the last Stew"));
		updateUntil([&] { return !inEpisode(eve); }, 100, 0.2F);
		EXPECT_FALSE(inEpisode(eve));
		EXPECT_EQ(stockOf(last, "Test_LowMoodStew"), 1U) << "one stew fills her from 70; the other stays";
		EXPECT_EQ(carriedOf(eve, "Test_LowMoodStew"), 0U) << "she ate the stew she took";
		EXPECT_EQ(carriedOf(eve, "Berry"), 3U) << "and none of her own berries";
		world.reset();
	}

	// Another colonist, hungry, on his way to the last two berries for a meal, when an episode of Eat the last draws them:
	// the episode takes them, and he goes for the pile he knows, holding nothing on that storage container once it is
	// over; then he is told who took them, "Bob ate the last of it" (-2 for 6 h).
	TEST_F(LowMoodBehaviorsTest, AnEaterOnHisWayToTheLastOfAFoodGoesForOtherFood) {
		load({"human/eat_the_last"});
		walking();
		const EntityID bob = colonist(kLowMood, {2.0F, 0.0F});
		const EntityID rin = colonist(80.0F, {-10.0F, 0.0F});
		name(bob, "Bob");
		needAt(bob, "hunger", 55.0F);
		needAt(rin, "hunger", 20.0F);
		const EntityID store = storeAt({0.0F, 0.0F}, "Berry", 2, {bob, rin});
		const EntityID pile = pileAt({-25.0F, 0.0F}, "Berry", 5, {rin});
		world->update(0.016F);
		ASSERT_TRUE(running(rin, "human/fetch_food"));
		ASSERT_EQ(world->getComponent<Task>(rin)->chain.stepTarget.entity(), store) << "the nearer food, the last two berries";
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/eat_the_last", store), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.016F);
		world->update(0.6F);
		ASSERT_TRUE(running(bob, "human/eat_the_last"));
		const Task& rinsTask = *world->getComponent<Task>(rin);
		const auto	onTheStore = [&](const Claim& claim) {
			 return claim.target() == ClaimTarget::entity(store);
		};
		EXPECT_TRUE(running(rin, "human/fetch_food")) << "he goes for food all the same";
		EXPECT_EQ(rinsTask.chain.stepTarget.kind(), ChainTarget::Kind::Thing) << "the pile he knows, not the storage container";
		EXPECT_EQ(rinsTask.chain.stepTarget.position, world->getComponent<Location>(pile)->point);
		EXPECT_TRUE(std::ranges::none_of(rinsTask.claims, onTheStore));
		updateUntil([&] { return !inEpisode(bob); }, 100, 0.2F);
		EXPECT_EQ(stockOf(store, "Berry"), 0U) << "Bob ate both";
		EXPECT_TRUE(std::ranges::none_of(world->getComponent<Task>(rin)->claims, onTheStore)) << "nothing of Rin's is on the store";
		const Thought* beaten = heldThought(rin, "beaten_to_the_last");
		ASSERT_NE(beaten, nullptr) << "Rin is told who took it";
		EXPECT_FLOAT_EQ(beaten->moodEffect->amount, -2.0F);
		EXPECT_FLOAT_EQ(beaten->moodEffect->durationGameHours, 6.0F);
		EXPECT_EQ(labelOfThought(rin, "beaten_to_the_last"), "Bob ate the last of it");
		updateUntil([&] { return world->getComponent<ResourceStack>(pile)->quantity < 5U; }, 300, 0.2F);
		EXPECT_LT(world->getComponent<ResourceStack>(pile)->quantity, 5U) << "he ate from the pile";
		world.reset();
	}

	// Who wanted the last of a food is told who took it once he has eaten any of it, whether or not the episode runs its
	// course: Bob, cut short by a critical need after one of his two berries, has no relief and Rin has her thought. Tom,
	// cut short on his way, took and ate nothing, and Ana, whom he bumped, is told nothing.
	TEST_F(LowMoodBehaviorsTest, WhoWantedTheLastIsToldOnceHeHasEatenAnyOfIt) {
		assets::AssetDefinition stew;
		stew.defName = "Test_LowMoodStew";
		stew.label = "Stew";
		stew.itemProperties = assets::ItemProperties{};
		stew.itemProperties->stackSize = 10;
		stew.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
		stew.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stew));
		load({"human/eat_the_last"});
		walking();
		// Each row's food is the colony's last of its kind.
		const auto contested = [&](float row, const char* eater, const char* wanter, const char* food) {
			const EntityID taker = colonist(kLowMood, {2.0F, row});
			const EntityID other = colonist(80.0F, {-10.0F, row});
			name(taker, eater);
			name(other, wanter);
			// Above seek, so the taker's own hunger claims none of the store his wanter fetches from.
			needAt(taker, "hunger", 60.0F);
			needAt(other, "hunger", 20.0F);
			const EntityID store = storeAt({0.0F, row}, food, 2, {taker, other});
			return std::array<EntityID, 3>{taker, other, store};
		};
		const auto [bob, rin, bobsStore] = contested(0.0F, "Bob", "Rin", "Berry");
		const auto [tom, ana, tomsStore] = contested(40.0F, "Tom", "Ana", "Test_LowMoodStew");
		ecs::setPosition(*world, tom, fromLanding(12.0F, 40.0F));
		world->update(0.016F);
		ASSERT_TRUE(running(rin, "human/fetch_food"));
		ASSERT_TRUE(running(ana, "human/fetch_food"));
		ASSERT_EQ(world->getComponent<Task>(rin)->chain.stepTarget.entity(), bobsStore);
		ASSERT_EQ(world->getComponent<Task>(ana)->chain.stepTarget.entity(), tomsStore);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/eat_the_last", bobsStore), AIDecisionSystem::EpisodeRefusal::None);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(tom, "human/eat_the_last", tomsStore), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.016F);
		ASSERT_TRUE(std::ranges::none_of(world->getComponent<Task>(ana)->claims, [&](const Claim& claim) {
			return claim.target() == ClaimTarget::entity(tomsStore);
		})) << "Tom's claim bumped her";

		needAt(tom, "energy", 5.0F);
		updateUntil([&] { return carriedOf(bob, "Berry") == 1U; }, 200, 0.05F);
		ASSERT_EQ(carriedOf(bob, "Berry"), 1U) << "one of the two eaten";
		needAt(bob, "energy", 5.0F);
		updateUntil([&] { return !inEpisode(bob) && !inEpisode(tom); }, 100, 0.05F);
		ASSERT_FALSE(inEpisode(bob));
		ASSERT_FALSE(inEpisode(tom));
		EXPECT_EQ(heldThought(bob, "had_the_last_of_it"), nullptr) << "cut short, no relief";
		EXPECT_EQ(labelOfThought(rin, "beaten_to_the_last"), "Bob ate the last of it");
		EXPECT_EQ(heldThought(tom, "had_the_last_of_it"), nullptr);
		EXPECT_EQ(stockOf(tomsStore, "Test_LowMoodStew") + carriedOf(tom, "Test_LowMoodStew"), 2U) << "Tom ate none";
		EXPECT_EQ(heldThought(ana, "beaten_to_the_last"), nullptr) << "nothing of it eaten, nothing to tell";
		world.reset();
	}

	// Hoard: he walks to a storage container of food within 15 m and fills his pack from it: 35 berries of a kilogram each
	// fill his 35 kg, "Hoarding food" with its toast, and the stock falls by 35, past the 50 the storage container keeps
	// for work, which holds back no episode; it is over with "Felt prepared" (small: +3 for 6 h) and its day's cooldown.
	// The food is his own from then: hungry, he eats from his pack and fetches none. A pack already full keeps him out,
	// and so does a storage container with no food in it.
	TEST_F(LowMoodBehaviorsTest, HoardFillsHisPackWithStoredFoodThatIsHisFromThen) {
		registerGoods("Test_LowMoodAnvil", 35.0F, 1);
		load({"human/hoard"});
		walking();
		hearToasts();
		const assets::LowMoodEntry& entry = entryOf("human/hoard");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 24.0F);
		ASSERT_TRUE(entry.endsHours.has_value());
		EXPECT_FLOAT_EQ(*entry.endsHours, 1.0F);
		const EntityID bob = colonist(kLowMood);
		const EntityID laden = colonist(kLowMood, {0.0F, 40.0F});
		const EntityID empty = colonist(kLowMood, {0.0F, 80.0F});
		name(bob, "Bob");
		addItem(*world, *world->getComponent<Inventory>(laden), "Test_LowMoodAnvil", 1);
		const EntityID store = storeAt({3.0F, 0.0F}, "Berry", 60, {bob, laden});
		accepts(store, "Berry", 50);
		storeAt({3.0F, 80.0F}, "Berry", 0, {empty});
		world->update(0.016F);
		lookNow(bob);
		lookNow(laden);
		lookNow(empty);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(laden)) << "no room in his pack";
		EXPECT_FALSE(inEpisode(empty)) << "no food to hoard";
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Hoarding food"));
		EXPECT_EQ(cardOf(bob), "Hoarding food");
		EXPECT_EQ(thoughtsOf(bob, "stashed_food"), 1U);
		updateUntil([&] { return !inEpisode(bob); }, 100, 0.2F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(carriedOf(bob, "Berry"), 35U) << "his 35 kg, full";
		EXPECT_EQ(stockOf(store, "Berry"), 25U) << "below the 50 kept for work";
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Hoarding food");
		expectRelief(bob, "felt_prepared", 3.0F, 6.0F);
		expectCooldown(bob, 24.0);

		needAt(bob, "hunger", 40.0F);
		world->update(1.0F);
		EXPECT_TRUE(running(bob, "human/eat_a_meal")) << "his hoard is his own food";
		updateUntil([&] { return world->getComponent<NeedsComponent>(bob)->get("hunger").value >= 95.0F; }, 100, 0.6F);
		EXPECT_EQ(stockOf(store, "Berry"), 25U) << "nothing more from the store";
		EXPECT_EQ(carriedOf(bob, "Berry"), 33U) << "two berries take him from 40 past 95";
		world.reset();
	}

	// Hoard goes through every food in the storage container, best first, on the shipped foods' masses: one stew (0.6 kg)
	// and three hundred berries (0.15 kg); the stew first, then the 229 berries his 34.4 kg left hold. Berries first, he
	// would have had 233 and no room for the stew. With room for all of a hundred berries, he takes them all and the
	// stew, and stops at a storage container with no food left. What he hoards stays his while the colony stocks another
	// storage container with both: nothing carries it there.
	TEST_F(LowMoodBehaviorsTest, HoardTakesEveryFoodInTheStorageContainerBestFirst) {
		const auto food = [](const char* defName, float mass, uint32_t stackSize, float nutrition, float quality) {
			assets::AssetDefinition def;
			def.defName = defName;
			def.label = defName;
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = stackSize;
			def.itemProperties->massKg = mass;
			def.itemProperties->edible = assets::EdibleCapability{nutrition, quality, true};
			def.capabilities.carryable = assets::CarryableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		};
		food("Test_LowMoodStew", 0.6F, 10, 0.8F, 75.0F);
		food("Test_LowMoodSmallBerry", 0.15F, 200, 0.3F, 50.0F);
		load({"human/hoard"});
		walking();
		const EntityID bob = colonist(kLowMood);
		const EntityID eve = colonist(kLowMood, {0.0F, 40.0F});
		const EntityID plenty = storeAt({3.0F, 0.0F}, "Test_LowMoodSmallBerry", 300, {bob});
		addItem(*world->getComponent<Inventory>(plenty), "Test_LowMoodStew", 1);
		const EntityID few = storeAt({3.0F, 40.0F}, "Test_LowMoodSmallBerry", 100, {eve});
		addItem(*world->getComponent<Inventory>(few), "Test_LowMoodStew", 1);
		world->update(0.016F);
		lookNow(bob);
		lookNow(eve);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		ASSERT_TRUE(inEpisode(eve));
		updateUntil([&] { return !inEpisode(bob) && !inEpisode(eve); }, 200, 0.2F);
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodStew"), 1U) << "the stew first";
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodSmallBerry"), 229U) << "then the berries his pack has room for";
		EXPECT_EQ(stockOf(plenty, "Test_LowMoodSmallBerry"), 71U);
		EXPECT_EQ(carriedOf(eve, "Test_LowMoodStew"), 1U);
		EXPECT_EQ(carriedOf(eve, "Test_LowMoodSmallBerry"), 100U) << "every food the storage container held";
		EXPECT_EQ(stockOf(few, "Test_LowMoodStew") + stockOf(few, "Test_LowMoodSmallBerry"), 0U);
		expectRelief(bob, "felt_prepared", 3.0F, 6.0F);
		expectRelief(eve, "felt_prepared", 3.0F, 6.0F);

		const EntityID pantry = storeAt({-6.0F, 20.0F}, "Test_LowMoodStew", 0, {bob, eve});
		accepts(pantry, "Test_LowMoodStew");
		accepts(pantry, "Test_LowMoodSmallBerry");
		haulTo(pantry, {"Test_LowMoodStew", "Test_LowMoodSmallBerry"});
		pileAt({-3.0F, 30.0F}, "Test_LowMoodStew", 2, {bob, eve});
		updateUntil([&] { return stockOf(pantry, "Test_LowMoodStew") >= 2U; }, 600, 0.2F);
		EXPECT_EQ(stockOf(pantry, "Test_LowMoodStew"), 2U) << "the loose stew is hauled in, and none of either hoard";
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodStew"), 1U) << "his hoard is his";
		EXPECT_EQ(carriedOf(eve, "Test_LowMoodStew"), 1U) << "her hoard is hers";
		EXPECT_EQ(carriedOf(eve, "Test_LowMoodSmallBerry"), 100U);
		world.reset();
	}

	// A hoard whose next food is gone by its turn (another colonist took it after his first take) is a hoard of what he
	// took: it ran its course, so "Felt prepared" comes as it ends.
	TEST_F(LowMoodBehaviorsTest, AHoardWhoseNextFoodIsGoneKeepsWhatHeTookAndItsRelief) {
		assets::AssetDefinition stew;
		stew.defName = "Test_LowMoodStew";
		stew.label = "Stew";
		stew.itemProperties = assets::ItemProperties{};
		stew.itemProperties->stackSize = 10;
		stew.itemProperties->massKg = 0.6F;
		stew.itemProperties->edible = assets::EdibleCapability{0.8F, 75.0F, true};
		stew.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stew));
		load({"human/hoard"});
		walking();
		const EntityID bob = colonist(kLowMood);
		const EntityID store = storeAt({3.0F, 0.0F}, "Berry", 20, {bob});
		addItem(*world->getComponent<Inventory>(store), "Test_LowMoodStew", 1);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/hoard", store), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([&] { return carriedOf(bob, "Test_LowMoodStew") == 1U; }, 400, 0.02F);
		ASSERT_EQ(carriedOf(bob, "Test_LowMoodStew"), 1U) << "the stew first";
		ASSERT_EQ(carriedOf(bob, "Berry"), 0U) << "the berries not yet";
		removeItem(*world->getComponent<Inventory>(store), "Berry", 20);
		storageChanged(*world);
		updateUntil([&] { return !inEpisode(bob); }, 100, 0.2F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodStew"), 1U) << "what he took stays his";
		expectRelief(bob, "felt_prepared", 3.0F, 6.0F);
		expectCooldown(bob, 24.0);
		world.reset();
	}

	// Scatter draws Berries, and his hunger goes critical after the take: the episode ends, the packful goes down where he
	// stands, and he eats as a starving colonist does. The packful is the episode's to set down, never his meal, so no
	// meal begins on it only to have it dropped from under him.
	TEST_F(LowMoodBehaviorsTest, AScatterOfFoodCutShortByHungerDropsTheFoodAndHeStillEats) {
		load({"human/scatter_stockpile"});
		walking();
		hearDrops();
		const EntityID bob = colonist(kLowMood);
		const EntityID store = storeAt({3.0F, 0.0F}, "Berry", 60, {bob});
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(bob, "human/scatter_stockpile", store), AIDecisionSystem::EpisodeRefusal::None);
		updateUntil([&] { return carriedOf(bob, "Berry") > 0; }, 400, 0.02F);
		const uint32_t taken = carriedOf(bob, "Berry");
		ASSERT_GT(taken, 0U);
		needAt(bob, "hunger", 5.0F);
		for (int update = 0; update < 200 && inEpisode(bob); ++update) {
			EXPECT_FALSE(performing(bob, "human/eat")) << "the packful is the episode's, not his meal";
			world->update(0.02F);
		}
		ASSERT_FALSE(inEpisode(bob));
		ASSERT_EQ(drops.size(), 1U) << "the packful goes down";
		EXPECT_EQ(drops[0].quantity, taken);
		EXPECT_EQ(heldThought(bob, "let_off_steam"), nullptr);
		updateUntil([&] { return world->getComponent<NeedsComponent>(bob)->get("hunger").value > 30.0F; }, 600, 0.2F);
		EXPECT_GT(world->getComponent<NeedsComponent>(bob)->get("hunger").value, 30.0F) << "he ate";
		world.reset();
	}

	// Scatter stockpile: he takes a packful of one kind of goods from a storage container within 10 m (35 stones of a
	// kilogram), walks 2 to 6 m off, and flings it down as a pile, "Making a mess of the stores" with its toast; whoever sees
	// him take it gets "Watched Bob trash the stores" (-4 for 12 h); it is over with "Let off steam" (medium: +8 for 12 h)
	// and its 2-day cooldown. An empty storage container is nothing to scatter, and a full pack keeps him out.
	TEST_F(LowMoodBehaviorsTest, ScatterFlingsAPackfulOfStoredGoodsDownAFewMetresOff) {
		registerGoods("Test_LowMoodStone", 1.0F, 20);
		registerGoods("Test_LowMoodAnvil", 35.0F, 1);
		load({"human/scatter_stockpile"});
		walking();
		hearToasts();
		hearDrops();
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const assets::LowMoodEntry& entry = entryOf("human/scatter_stockpile");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 48.0F);
		ASSERT_TRUE(entry.endsHours.has_value());
		EXPECT_FLOAT_EQ(*entry.endsHours, 0.5F);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {4.0F, 1.0F});
		const EntityID empty = colonist(kLowMood, {0.0F, 60.0F});
		const EntityID laden = colonist(kLowMood, {0.0F, 120.0F});
		name(bob, "Bob");
		world->getComponent<Appearance>(rin)->defName = std::string(kHumanDefinition);
		addItem(*world, *world->getComponent<Inventory>(laden), "Test_LowMoodAnvil", 1);
		const EntityID store = storeAt({3.0F, 0.0F}, "Test_LowMoodStone", 60, {bob, laden});
		storeAt({3.0F, 60.0F}, "Test_LowMoodStone", 0, {empty});
		world->update(0.016F);
		lookNow(bob);
		lookNow(empty);
		lookNow(laden);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(empty)) << "nothing in it to scatter";
		EXPECT_FALSE(inEpisode(laden)) << "no room in his pack";
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Making a mess of the stores"));
		EXPECT_EQ(cardOf(bob), "Making a mess");
		EXPECT_EQ(thoughtsOf(bob, "trashed_the_stores"), 1U);
		updateUntil([&] { return carriedOf(bob, "Test_LowMoodStone") > 0; }, 200, 0.2F);
		ASSERT_GT(carriedOf(bob, "Test_LowMoodStone"), 0U);
		EXPECT_EQ(thoughtsOf(rin, "saw_the_stores_trashed"), 0U) << "a take is no mess yet";
		updateUntil([&] { return !inEpisode(bob); }, 200, 0.2F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(stockOf(store, "Test_LowMoodStone"), 25U) << "a packful gone from the store";
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodStone"), 0U) << "and none kept";
		ASSERT_EQ(drops.size(), 1U) << "flung down in one pile";
		EXPECT_EQ(drops[0].defName, "Test_LowMoodStone");
		EXPECT_EQ(drops[0].quantity, 35U);
		const float off = glm::distance(drops[0].at, glm::vec2(3.0F, 0.0F));
		EXPECT_GE(off, 0.5F) << "a few metres from the store";
		EXPECT_LE(off, 8.0F);
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Making a mess of the stores");
		const Thought* watched = heldThought(rin, "saw_the_stores_trashed");
		ASSERT_NE(watched, nullptr) << "Rin saw him fling it";
		EXPECT_FLOAT_EQ(watched->moodEffect->amount, -4.0F);
		EXPECT_FLOAT_EQ(watched->moodEffect->durationGameHours, 12.0F);
		EXPECT_EQ(labelOfThought(rin, "saw_the_stores_trashed"), "Watched Bob trash the stores");
		expectRelief(bob, "let_off_steam", 8.0F, 12.0F);
		expectCooldown(bob, 48.0);

		// The pile he left lands as the game lands it, and it is hauling work: the stones go back in.
		pileAt(drops[0].at, "Test_LowMoodStone", drops[0].quantity, {rin});
		accepts(store, "Test_LowMoodStone");
		haulTo(store, {"Test_LowMoodStone"});
		updateUntil([&] { return stockOf(store, "Test_LowMoodStone") == 60U; }, 600, 0.2F);
		EXPECT_EQ(stockOf(store, "Test_LowMoodStone"), 60U) << "hauled back in";
		world.reset();
	}

	// A scatter cut short between his take and the fling, by a critical need, leaves the packful where he stands as the
	// fling would have, with no relief, and nobody is stung by a mess that never happened; its cooldown still holds.
	TEST_F(LowMoodBehaviorsTest, AScatterCutShortBeforeTheFlingSetsItsGoodsDownWhereHeStands) {
		registerGoods("Test_LowMoodStone", 1.0F, 20);
		load({"human/scatter_stockpile"});
		walking();
		hearDrops();
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID bob = colonist(kLowMood);
		const EntityID rin = colonist(80.0F, {4.0F, 1.0F});
		world->getComponent<Appearance>(rin)->defName = std::string(kHumanDefinition);
		const EntityID store = storeAt({3.0F, 0.0F}, "Test_LowMoodStone", 60, {bob});
		world->update(0.016F);
		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(inEpisode(bob));
		updateUntil([&] { return world->getComponent<Action>(bob)->isActive(); }, 200, 0.05F);
		ASSERT_TRUE(world->getComponent<Action>(bob)->isActive()) << "his take began";
		needAt(bob, "energy", 5.0F);
		updateUntil([&] { return !inEpisode(bob); }, 200, 0.05F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(carriedOf(bob, "Test_LowMoodStone"), 0U) << "nothing of it kept";
		ASSERT_EQ(drops.size(), 1U) << "set down in one pile";
		EXPECT_EQ(drops[0].quantity, 35U);
		EXPECT_EQ(stockOf(store, "Test_LowMoodStone"), 25U);
		EXPECT_EQ(thoughtsOf(rin, "saw_the_stores_trashed"), 0U) << "no fling, no sting";
		EXPECT_EQ(heldThought(bob, "let_off_steam"), nullptr) << "cut short, no relief";
		expectCooldown(bob, 48.0);
		world.reset();
	}

	// Relieve self on a station: with something to relieve, he walks to a station within 5 m and relieves himself at its
	// foot, "Fouling the Workbench" with its toast; the bio pile lands beside the station and stays; it is over with "Petty
	// revenge" (small: +3 for 6 h) and its day's cooldown. With nothing to relieve he never does it.
	TEST_F(LowMoodBehaviorsTest, RelieveOnAStationLeavesABioPileAtItsFoot) {
		load({"human/relieve_on_station"});
		walking();
		hearToasts();
		const assets::LowMoodEntry& entry = entryOf("human/relieve_on_station");
		EXPECT_EQ(entry.toast, assets::ToastLevel::Warn);
		EXPECT_FLOAT_EQ(entry.cooldownHours, 24.0F);
		ASSERT_TRUE(entry.endsHours.has_value());
		EXPECT_NEAR(*entry.endsHours * 60.0F, 5.0F, 0.001F) << "5 minutes";
		const EntityID bob = colonist(kLowMood);
		const EntityID empty = colonist(kLowMood, {0.0F, 40.0F});
		name(bob, "Bob");
		needAt(bob, "bladder", 60.0F);
		const glm::vec2 bench{3.0F, 0.0F};
		stationAt(bench, {bob});
		stationAt({3.0F, 40.0F}, {empty});
		world->update(0.016F);
		lookNow(bob);
		lookNow(empty);
		world->update(0.016F);
		EXPECT_FALSE(inEpisode(empty)) << "nothing to relieve";
		ASSERT_TRUE(inEpisode(bob));
		EXPECT_TRUE(toasts.empty()) << "on his way, the act has not begun";
		EXPECT_EQ(labelOf(bob), std::optional<std::string>("Fouling the Workbench"));
		EXPECT_EQ(cardOf(bob), "Fouling a station");
		EXPECT_EQ(labelOfLogged(bob, "fouled_a_station"), "Left a present by the Workbench");
		EXPECT_EQ(bioPilesNear(bench, 2.0F), 0U);
		updateUntil([&] { return !inEpisode(bob); }, 100, 0.2F);
		EXPECT_FALSE(inEpisode(bob));
		EXPECT_EQ(bioPilesNear(bench, 2.0F), 1U) << "at the station's foot";
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(bob)->get("bladder").value, 100.0F);
		ASSERT_EQ(toasts.size(), 1U);
		EXPECT_EQ(toasts[0].second.text, "Fouling the Workbench");
		expectRelief(bob, "petty_revenge", 3.0F, 6.0F);
		expectCooldown(bob, 24.0);
		world.reset();
	}

	// Each taking behavior on a storage container emptied while he walks to it: his take would lift nothing, so it ends
	// there with its act never begun, no toast and no relief, and the cooldown every ended episode leaves.
	TEST_F(LowMoodBehaviorsTest, ATakingEpisodeWhoseStorageContainerIsEmptiedOnHisWayGivesNoToastOrRelief) {
		registerGoods("Test_LowMoodStone", 1.0F, 20);
		load({"human/binge_eat", "human/eat_the_last", "human/hoard", "human/scatter_stockpile"});
		walking();
		hearToasts();
		struct Taking {
			const char* behavior;
			const char* goods;
			const char* relief;
			double		cooldownHours;
		};
		constexpr std::array<Taking, 4> kTakings{{
			{.behavior = "human/binge_eat", .goods = "Berry", .relief = "comfort_food", .cooldownHours = 12.0},
			{.behavior = "human/eat_the_last", .goods = "Berry", .relief = "had_the_last_of_it", .cooldownHours = 12.0},
			{.behavior = "human/hoard", .goods = "Berry", .relief = "felt_prepared", .cooldownHours = 24.0},
			{.behavior = "human/scatter_stockpile", .goods = "Test_LowMoodStone", .relief = "let_off_steam", .cooldownHours = 48.0},
		}};
		for (std::size_t index = 0; index < kTakings.size(); ++index) {
			const Taking&	taking = kTakings[index];
			const float		row = 40.0F * static_cast<float>(index);
			const EntityID	taker = colonist(kLowMood, {0.0F, row});
			needAt(taker, "hunger", 40.0F);
			const EntityID store = storeAt({8.0F, row}, taking.goods, 2, {taker});
			world->update(0.016F);
			ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(taker, taking.behavior, store), AIDecisionSystem::EpisodeRefusal::None)
				<< taking.behavior;
			world->update(0.016F);
			removeItem(*world->getComponent<Inventory>(store), taking.goods, 2);
			storageChanged(*world);
			updateUntil([&] { return !inEpisode(taker); }, 200, 0.2F);
			EXPECT_FALSE(inEpisode(taker)) << taking.behavior;
			EXPECT_TRUE(std::ranges::none_of(toasts, [&](const auto& toast) { return toast.first == taker; })) << taking.behavior << ": no act, no toast";
			EXPECT_EQ(heldThought(taker, taking.relief), nullptr) << taking.behavior << ": no relief";
			EXPECT_EQ(carriedOf(taker, taking.goods), 0U) << taking.behavior;
			expectCooldown(taker, taking.cooldownHours);
		}
		world.reset();
	}

	// A hauler on his way to a pile of berries for a storage container loses his share to a binge that draws the pile:
	// the episode's claim takes it, his task ends at his next decision, and he plans again on the berry the binge leaves,
	// never on the two it holds.
	TEST_F(LowMoodBehaviorsTest, AHaulerWalkingToAPileLosesItToAnEpisodeAndPlansAgain) {
		load({"human/binge_eat"});
		walking();
		// The hauler decides first, so the load is his; Bob is above seek, so his own hunger claims none of the pile.
		const EntityID hauler = colonist(80.0F, {-12.0F, 0.0F});
		const EntityID bob = colonist(kLowMood, {2.0F, 0.0F});
		needAt(bob, "hunger", 60.0F);
		pileAt({0.0F, 0.0F}, "Berry", 3, {bob, hauler});
		const EntityID store = storeAt({-30.0F, 0.0F}, "Berry", 0, {hauler});
		accepts(store, "Berry");
		haulTo(store, {"Berry"});
		world->update(0.016F);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_EQ(world::offset(kLanding, world->getComponent<Task>(hauler)->chain.source.position), glm::vec2(0.0F, 0.0F)) << "the pile";
		ASSERT_GE(sourceClaimedBy(hauler), 2U) << "a load, more than the binge leaves";

		lookNow(bob);
		world->update(0.016F);
		ASSERT_TRUE(running(bob, "human/binge"));
		EXPECT_EQ(sourceClaimedBy(bob), 2U) << "two fill him from 60";
		// He decided before Bob in that update, so his decision on the bump is the next one.
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<Task>(hauler)->bumpedBy, kInvalidEntity) << "his decision acted on the bump";
		EXPECT_TRUE(running(hauler, "haul_from_pile")) << "and planned the haul again";
		EXPECT_LE(sourceClaimedBy(hauler), 1U) << "on at most the berry the binge leaves";
		updateUntil([&] { return !inEpisode(bob); }, 200, 0.2F);
		EXPECT_FLOAT_EQ(world->getComponent<NeedsComponent>(bob)->get("hunger").value, 100.0F) << "the binge had its two";
		updateUntil([&] { return stockOf(store, "Berry") > 0; }, 600, 0.2F);
		EXPECT_EQ(stockOf(store, "Berry"), 1U) << "he hauled the one left";
		world.reset();
	}

	// Ordinary eating on the shipped chains: with food in his pack he eats it there and fetches none; with none he fetches
	// a meal, here the stored stew, and eats that.
	TEST_F(LowMoodBehaviorsTest, AnOrdinaryEaterEatsFromHisPackAndFetchesOnlyWithNone) {
		assets::AssetDefinition stew;
		stew.defName = "Test_LowMoodStew";
		stew.label = "Stew";
		stew.itemProperties = assets::ItemProperties{};
		stew.itemProperties->stackSize = 10;
		stew.itemProperties->edible = assets::EdibleCapability{0.8F, 75.0F, true};
		stew.capabilities.carryable = assets::CarryableCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stew));
		load({});
		walking();
		const EntityID packed = colonist(80.0F);
		const EntityID empty = colonist(80.0F, {0.0F, 40.0F});
		addItem(*world->getComponent<Inventory>(packed), "Berry", 2);
		const EntityID store = storeAt({4.0F, 0.0F}, "Test_LowMoodStew", 3, {packed});
		const EntityID other = storeAt({4.0F, 40.0F}, "Test_LowMoodStew", 3, {empty});
		needAt(packed, "hunger", 40.0F);
		needAt(empty, "hunger", 40.0F);
		updateUntil([&] { return carriedOf(packed, "Berry") < 2U && stockOf(other, "Test_LowMoodStew") < 3U; }, 200, 0.2F);
		EXPECT_LT(carriedOf(packed, "Berry"), 2U) << "he ate his own";
		EXPECT_EQ(stockOf(store, "Test_LowMoodStew"), 3U) << "and fetched nothing";
		updateUntil([&] { return world->getComponent<NeedsComponent>(empty)->get("hunger").value >= 100.0F; }, 300, 0.2F);
		EXPECT_EQ(stockOf(other, "Test_LowMoodStew"), 2U) << "one stew fetched";
		EXPECT_EQ(carriedOf(empty, "Test_LowMoodStew"), 0U) << "and eaten";
		world.reset();
	}

	// The five's base and ramp as the real roll weighed them, with everything they need in reach and nobody watching:
	// at mood 10 Binge eat 5, Eat the last 3, Hoard 5, Scatter 5 at 2 / 9 of its 12 / 3 ramp, and Relieve on a station 3,
	// x2 unobserved; at 35 Binge eat and Eat the last are half their 40 / 30 ramp, the station 1.5 x2, and Hoard and
	// Scatter out.
	TEST_F(LowMoodBehaviorsTest, TheRollWeighsTheFoodAndStorageBehaviorsByBaseAndRamp) {
		useTuning({{"maxChance=\"0.3\"", "maxChance=\"1\""}, {"below=\"45\" span=\"40\"", "below=\"100\" span=\"1\""}});
		load({"human/binge_eat", "human/eat_the_last", "human/hoard", "human/scatter_stockpile", "human/relieve_on_station"});
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		ASSERT_TRUE(time->advanceToClock(12.0 * kSimulationSecondsPerGameHour));
		const EntityID low = colonist(10.0F);
		const EntityID middling = colonist(35.0F, {0.0F, -1.5F}); // well within the 5 m that the station is to be in
		for (const EntityID entity : {low, middling}) {
			world->addComponent<Attributes>(entity, testing::attributesAt(10.0F));
			needAt(entity, "hunger", 70.0F);
			needAt(entity, "bladder", 70.0F);
		}
		storeAt({3.0F, 0.0F}, "Berry", 2, {low, middling});
		stationAt({0.0F, 3.0F}, {low, middling});
		world->update(0.016F);
		const auto weighed = [&](EntityID entity) {
			lookNow(entity);
			world->update(0.016F);
			std::unordered_map<std::string, double> weights;
			for (const AIDecisionSystem::RollWeight& weight : world->getSystem<AIDecisionSystem>().lastRollOf(entity)) {
				weights[*weight.behavior] = weight.weight;
			}
			return weights;
		};
		// He rolls first: whatever his episode claims of the two berries leaves one for the other's targets.
		const std::unordered_map<std::string, double> atMiddling = weighed(middling);
		const std::unordered_map<std::string, double> atLow = weighed(low);
		EXPECT_DOUBLE_EQ(atLow.at("human/binge_eat"), 5.0);
		EXPECT_DOUBLE_EQ(atLow.at("human/eat_the_last"), 3.0);
		EXPECT_DOUBLE_EQ(atLow.at("human/hoard"), 5.0);
		EXPECT_NEAR(atLow.at("human/scatter_stockpile"), 5.0 * 2.0 / 9.0, 1e-5);
		EXPECT_DOUBLE_EQ(atLow.at("human/relieve_on_station"), 6.0) << "3, x2 with nobody watching";
		EXPECT_DOUBLE_EQ(atMiddling.at("human/binge_eat"), 2.5);
		EXPECT_DOUBLE_EQ(atMiddling.at("human/eat_the_last"), 1.5);
		EXPECT_DOUBLE_EQ(atMiddling.at("human/relieve_on_station"), 3.0);
		EXPECT_FALSE(atMiddling.contains("human/hoard")) << "its 25 / 15 ramp is 0 at 35";
		EXPECT_FALSE(atMiddling.contains("human/scatter_stockpile")) << "its 12 / 3 ramp is 0 at 35";
		world.reset();
	}

} // namespace ecs::test
