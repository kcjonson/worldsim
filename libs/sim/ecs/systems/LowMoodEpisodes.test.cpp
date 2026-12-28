// The episode roll, the pick, the episode on the low_mood rung, relief, affinity, the cooldown, and the refusals, on
// low-mood behaviors of the tests' own through the real decision. See /docs/design/game-systems/colonists/mood.md (The
// episode cycle) and /docs/technical/queries-and-chains.md (Low-mood behaviors).

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "MovementSystem.h"
#include "PhysicsSystem.h"
#include "ShippedPriorityConfig.test.h"
#include "ThoughtSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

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
#include "../components/Attributes.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/Mood.h"
#include "../components/Movement.h"
#include "../components/PlayerControlled.h"
#include "../components/PlayerOrder.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"
#include "../components/Thoughts.h"
#include "../components/Traits.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/MoodConfig.h>
#include <assets/RecipeRegistry.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {

		constexpr uint32_t kSeed = 20261205;

		/// The thought types the tests' behaviors give beside the shipped ones (holding it together's stack among them): the
		/// relief's words, and a momentary thought each think-only behavior gives, which the tests count its picks by.
		constexpr const char* kThoughts = R"(
  <thought id="test_relieved" label="Felt better" importance="normal"><feeling is="relieved" mood="+1" hours="1"/></thought>
  <thought id="test_relieved_about" label="Felt better about {subject}" importance="normal"><feeling is="relieved" mood="+1" hours="1"/></thought>
  <thought id="test_held" label="Held it in" importance="normal"><feeling is="content"/></thought>
  <thought id="test_sighed" label="Sighed" importance="normal"><feeling is="content"/></thought>
  <thought id="test_out" label="Never picked" importance="normal"><feeling is="content"/></thought>
  <thought id="test_announced" label="Had a moment" importance="major"><feeling is="annoyed"/></thought>
  <thought id="test_ranted_at" label="Ranted at" importance="normal"><feeling is="annoyed" mood="-6" hours="3"/></thought>
)";

		/// What every test behavior's `<lowMood>` says of itself: its announcement, its toast, and its tendency's name.
		const std::string kSpoken = R"(announce="test_announced" toast="none" tendency="Has moments" card="Having a moment")";

		/// A burst of ranting: a walk to him, a 2 s rant, and "Ranted at" (-6 for 3 h) given to him.
		const std::string kRantAt = R"(<go to="target"/><do action="rant"/><think thought="test_ranted_at" to="target"/>)";

		/// Ranting at a colonist 20 m or less away in `count` bursts, each `steps` (by default kRantAt), for at most `hours`,
		/// with medium relief; `chains` beside the burst's own.
		std::pair<std::string, std::string>
		ranter(const std::string& count, const std::string& steps = kRantAt, const std::string& hours = "1", const std::string& chains = "") {
			return {"rant", R"(<behavior id="rant" label="Ranting at {target}"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="someone"/>
  <effect chain="rant_at"/><bursts count=")" + count + R"("/><ends hours=")" + hours + R"("/><relief amount="medium" thought="test_relieved"/></lowMood>
  <chain id="rant_at">)" + steps + "</chain>" + chains + R"(
  <query id="someone" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="20"/></query></behavior>)"};
		}

		/// kRantAt with "Ranted at" given to each colonist who sees the rant.
		const std::string kRantToWitnesses = R"(<go to="target"/><do action="rant"/><think thought="test_ranted_at" to="witnesses"/>)";

		/// A think-only behavior `id` of `base`, giving `thought`, with `rows` inside its `<lowMood>`, `ramp` as its ramp
		/// attributes, `entries` (its queries) beside its chain, and `cooldownHours` its cooldown: by default less than the
		/// hour between looks, so it holds off no roll.
		std::pair<std::string, std::string> thinker(
			const std::string& id, int base, const std::string& thought, const std::string& rows = "",
			const std::string& ramp = R"(rampStart="100" rampFull="0")", const std::string& entries = "", const std::string& cooldownHours = "0.5"
		) {
			return {id, R"(<behavior id=")" + id + R"(" label="Test"><lowMood )" + kSpoken + " " + ramp + R"( base=")" + std::to_string(base) + R"(" cooldownHours=")" +
							cooldownHours + R"(">)" + rows + R"(<effect chain=")" + id +
							R"(_chain"/><ends after="task"/><relief amount="none"/></lowMood><chain id=")" + id + R"(_chain"><think thought=")" +
							thought + R"(" to="self"/></chain>)" + entries + "</behavior>"};
		}

		/// Brooding where he stands, `ends` its `<ends>` rows: an interruptable action that outlasts every test, with small
		/// relief and a 6-hour cooldown.
		std::pair<std::string, std::string> brooder(const std::string& ends) {
			return {"brood", R"(<behavior id="brood" label="Brooding"><lowMood )" + kSpoken + R"( base="10" cooldownHours="6"><effect chain="brood_here"/>)" + ends +
								 R"(<relief amount="small" thought="test_relieved"/></lowMood><chain id="brood_here"><do action="brood"/></chain></behavior>)"};
		}

		/// Brooding by a remembered berry 40 m or less away, for an hour from when the brooding begins, with small relief and
		/// a 4-hour cooldown, `ends` its own end; with `napsFirst`, a 5 s nap fetched under a `have` before the walk.
		std::pair<std::string, std::string> farBrooder(bool napsFirst, const std::string& ends = R"(<ends hours="1"/>)") {
			return {"brood_far", R"(<behavior id="brood_far" label="Brooding"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="berry"/>
  <effect chain="brood_there"/><ends after="task"/>)" + ends + R"(<relief amount="small" thought="test_relieved"/></lowMood>
  <chain id="brood_there">)" + (napsFirst ? R"(<have capability="edible" fetch="nap_first"/>)" : "") +
									 R"(<go to="target"/><do action="brood"/></chain>
  <chain id="nap_first"><do action="nap"/></chain>
  <query id="berry" pick="weighted"><from item="Berry"/><exclude fact="distance" above="40"/></query></behavior>)"};
		}

		/// Brooding at a ripe food bush or at a storage container holding food 40 m or less away, its `do` claiming the use
		/// of the bush or a share of the store: what a bumping selection takes from holders on lower rungs.
		std::pair<std::string, std::string> bushBrooder() {
			return {"by_bush", R"(<behavior id="by_bush" label="Brooding"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="bush"/>
  <effect chain="brood_by_bush"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="brood_by_bush"><go to="target"/><do action="brood" claims="use"/></chain>
  <query id="bush" pick="weighted"><from yields="edible"/><exclude fact="distance" above="40"/></query></behavior>)"};
		}
		/// Brooding at a remembered pile of food 40 m or less away, its `do` claiming a share of it.
		std::pair<std::string, std::string> pileBrooder() {
			return {"by_pile", R"(<behavior id="by_pile" label="Brooding"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="pile"/>
  <effect chain="brood_by_pile"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="brood_by_pile"><go to="target"/><do action="brood" claims="source_quantity"/></chain>
  <query id="pile" pick="weighted"><from pile="edible"/><exclude fact="distance" above="40"/></query></behavior>)"};
		}
		/// Sulking where he stands, then brooding at the nearest ripe food bush, which a later leg's query finds and claims.
		std::pair<std::string, std::string> sulkThenBushBrooder() {
			return {"sulk_then_bush", R"(<behavior id="sulk_then_bush" label="Brooding"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4">
  <effect chain="sulk_then_brood"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="sulk_then_brood"><do action="sulk"/><go query="near_bush"/><do action="brood" claims="use"/></chain>
  <query id="near_bush"><from yields="edible"/><weigh fact="distance" by="-1"/></query></behavior>)"};
		}
		/// Brooding at a storage container holding food 40 m or less away, `label` its label.
		std::pair<std::string, std::string> storeBrooder(const std::string& label = "Brooding") {
			return {"by_store", R"(<behavior id="by_store" label=")" + label + R"("><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="store"/>
  <effect chain="brood_by_store"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="brood_by_store"><go to="target"/><do action="brood" claims="source_quantity"/></chain>
  <query id="store" pick="weighted"><from container="edible"/><exclude fact="distance" above="40"/></query></behavior>)"};
		}

		/// Sulking where he stands for 30 s, an interruptable action, with small relief and a 4-hour cooldown.
		const std::pair<std::string, std::string> kSulk = {
			"sulk", R"(<behavior id="sulk" label="Sulking">
  <lowMood announce="test_announced" toast="none" tendency="Sulks" card="Having a moment" rampStart="100" rampFull="0" base="10" cooldownHours="4"><effect chain="sulk_here"/><ends after="task"/><relief amount="small" thought="test_relieved"/></lowMood>
  <chain id="sulk_here"><do action="sulk"/></chain>
</behavior>)"
		};

		constexpr const char* kActions = R"(<actions>
  <action id="sulk" label="Sulk" seconds="1800" hands="any" interruptable="true"/>
  <action id="dawdle" label="Dawdle" seconds="1800" hands="any" interruptable="true"/>
  <action id="brood" label="Brood" seconds="100000" hands="any" interruptable="true"/>
  <action id="slumber" label="Slumber" seconds="100000" hands="any" interruptable="false"/>
  <action id="nap" label="Nap" seconds="300" hands="any" interruptable="false"/>
  <action id="doze" label="Doze" seconds="1200" hands="any" interruptable="true" asleep="true"/>
  <action id="rant" label="Rant" seconds="120" hands="any" interruptable="true"/>
  <action id="blurt" label="Blurt" seconds="0.01" hands="any" interruptable="true"/>
</actions>)";

		constexpr const char* kOrders = R"(<orders>
  <order id="dawdle_here" label="Dawdle" on="ground" chain="dawdle_at_target"/>
  <chain id="dawdle_at_target"><go to="target"/><do action="dawdle"/></chain>
  <order id="slumber_here" label="Slumber" on="ground" chain="slumber_at_target"/>
  <chain id="slumber_at_target"><go to="target"/><do action="slumber"/></chain>
  <order id="doze_here" label="Doze" on="ground" chain="doze_at_target"/>
  <chain id="doze_at_target"><go to="target"/><do action="doze"/></chain>
  <order id="sit_by" label="Sit by" on="harvestable" chain="sit_by_target"/>
  <chain id="sit_by_target"><go to="target"/><do action="brood" claims="use"/></chain>
</orders>)";

	} // namespace

	class LowMoodTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			ASSERT_TRUE(loadShippedPriorityConfig());
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(testing::repoHuman(), "mood.xml"));
			ASSERT_TRUE(assets::MemoryConfig::Get().loadFromFile(testing::repoHuman(), "memory.xml"));
			// The colonist kind a query draws is the Human movers who are colony members.
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().registerSyntheticDefinition(std::string(kHumanDefinition), 0);
			assets::AssetDefinition berry;
			berry.defName = "Berry";
			berry.label = "Berry";
			berry.itemProperties = assets::ItemProperties{};
			berry.itemProperties->stackSize = 20;
			berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(berry));
			start(kSeed);
		}

		void TearDown() override {
			world.reset();
			assets::MoodConfig::Get().clear();
			assets::MemoryConfig::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
		}

		/// A fresh world with the clock and the decision, seeded with `seed`.
		void start(uint32_t seed) {
			world = std::make_unique<World>(seed);
			time = &world->registerSystem<TimeSystem>(testPlanetClock());
			world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		}

		/// The shipped episode tuning with the roll's most chance, the affinity's rise, the roll's line and span, and the
		/// small relief's mood replaced.
		void useEpisodes(float maxChance, float rise = 0.15F, int below = 45, int span = 40, const std::string& smallReliefMood = "3") {
			std::ifstream			  shipped(testing::repoHuman() / "mood.xml");
			std::string				  text((std::istreambuf_iterator<char>(shipped)), std::istreambuf_iterator<char>());
			const auto				  replace = [&text](const std::string& from, const std::string& to) {
				  const std::size_t at = text.find(from);
				  ASSERT_NE(at, std::string::npos) << from;
				  text.replace(at, from.size(), to);
			};
			replace("maxChance=\"0.3\"", "maxChance=\"" + std::to_string(maxChance) + "\"");
			replace("rise=\"0.15\"", "rise=\"" + std::to_string(rise) + "\"");
			replace("below=\"45\" span=\"40\"", "below=\"" + std::to_string(below) + "\" span=\"" + std::to_string(span) + "\"");
			replace("<Small mood=\"3\"", "<Small mood=\"" + smallReliefMood + "\"");
			std::ofstream(moodFolder.path() / "mood.xml") << text;
			ASSERT_TRUE(assets::MoodConfig::Get().loadFromFile(moodFolder.path(), "mood.xml")) << ::testing::PrintToString(assets::MoodConfig::Get().problems());
		}

		/// The library of the shipped behaviors and actions with `behaviors` (file stem, body) under behaviors/test/, the
		/// tests' actions and orders, and the creature Moody, who includes eating, wandering, and each of `behaviors`;
		/// wired into the world with its actions, the thought types, and a vocabulary that names its low-mood behaviors.
		void load(const std::vector<std::pair<std::string, std::string>>& behaviors) {
			entries = std::make_unique<testing::SyntheticEntries>(
				"low-mood",
				testing::SyntheticEntryOptions{
					.definitions = testing::SyntheticDefinitions::RegistryThenShipped, .shippedFolders = {"behaviors", "actions"}, .creatures = {"Moody"}
				}
			);
			std::string included;
			for (const auto& [stem, body] : behaviors) {
				entries->write("behaviors/test/" + stem + ".xml", body);
				included += R"(<behavior id="test/)" + stem + R"("/>)";
			}
			entries->write("actions/test.xml", kActions);
			entries->write("orders/orders.xml", kOrders);
			entries->write(
				"creatures/Moody/Moody.xml",
				R"(<AssetDefinitions><AssetDef><defName>Moody</defName><assetType>simple</assetType><creature mood="true">)"
				R"(<behavior id="human/eating"/><behavior id="common/wandering"/>)" +
					included + R"(<moodCost need="hunger" cost="25"/></creature></AssetDef></AssetDefinitions>)"
			);
			loaded = entries->load();
			ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
			actions = resolveActionEntries(loaded.library);
			ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
			world->registerSystem<ActionSystem>(actions.actions);
			thoughtTypes = std::make_unique<testing::TestThoughtTypes>(std::string(kThoughts) + std::string(testing::kShippedThinkThoughts));
			ASSERT_TRUE(thoughtTypes->errors.empty()) << ::testing::PrintToString(thoughtTypes->errors);
			world->registerSystem<ThoughtSystem>(thoughtTypes->types);
			testing::LibraryNames names = testing::LibraryNames::of(testing::shippedEntries());
			names.lowMoodBehaviors = conditions::lowMoodBehaviorsOf(loaded.library);
			names.queryIds = queryIdsOf(loaded.library);
			vocabulary = std::make_unique<conditions::ConditionVocabulary>();
			std::vector<assets::ConditionKindDef> kinds;
			const std::vector<std::string> vocabularyErrors =
				loadConditionVocabulary(*vocabulary, kinds, testing::repoConfig() / "conditions", testing::shippedTraits(), names.names());
			ASSERT_TRUE(vocabularyErrors.empty()) << ::testing::PrintToString(vocabularyErrors);
			wired = testing::WiredChains::of(loaded.library, actions.actions, &thoughtTypes->types, *vocabulary, kinds);
			ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
			testing::wireChains(*world, loaded.library, wired);
		}

		/// A colony member of the creature Moody at `mood`, which nothing changes (no MoodSystem runs).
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
			return entity;
		}

		/// The roll looks at him at the next update, as a game hour since its last look does.
		void lookNow(EntityID entity) {
			MoodTendencies* tendencies = world->getComponent<MoodTendencies>(entity);
			ASSERT_NE(tendencies, nullptr) << "the roll has not seen him";
			tendencies->lookedAt = time->simulationSeconds() - kSimulationSecondsPerGameHour;
		}

		/// `count` game hours, in `steps` updates each.
		void hours(int count, int steps = 1) {
			for (int hour = 0; hour < count * steps; ++hour) {
				time->skipTime(kSimulationSecondsPerGameHour / steps);
				world->update(0.016F);
			}
		}

		/// The thoughts of type `thought` he has had.
		[[nodiscard]] std::size_t thoughtsOf(EntityID entity, const char* thought) const {
			const auto* thoughts = world->getComponent<Thoughts>(entity);
			const ThoughtEventTypeId type = thoughtTypes->type(thought);
			return thoughts == nullptr ? 0U : static_cast<std::size_t>(std::ranges::count(thoughts->record, type, &Thought::eventType));
		}

		[[nodiscard]] const Thought* heldThought(EntityID entity, const char* thought) const {
			const auto* thoughts = world->getComponent<Thoughts>(entity);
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

		/// His affinity for `behavior`, as the roll and the affinity term read it: his baseline with what he has learned.
		[[nodiscard]] float affinityOf(EntityID entity, const char* behavior) const {
			const assets::EntryHandle<assets::BehaviorEntry> handle = loaded.library.findBehavior(behavior);
			const auto*										 tendencies = world->getComponent<MoodTendencies>(entity);
			const BehaviorAffinity*							 held = tendencies != nullptr ? tendencies->affinityFor(handle) : nullptr;
			return ecs::affinityOf(
				*world, entity, loaded.library.behaviors[handle.index].lowMood->affinities, held != nullptr ? held->learned : 0.0F,
				assets::MoodConfig::Get().episodes().affinity
			);
		}

		/// A ripe bush whose cut gives one berry, registered before the library loads, which reads what yields food.
		static void registerBerryBush() {
			assets::AssetDefinition bush;
			bush.defName = "Test_BerryBush";
			bush.label = "Berry bush";
			bush.capabilities.harvestable = assets::HarvestableCapability{};
			bush.capabilities.harvestable->yieldDefName = "Berry";
			bush.capabilities.harvestable->amountMin = 1;
			bush.capabilities.harvestable->amountMax = 1;
			// Slow to cut, so one who has begun is still at work while the tests decide around him.
			bush.capabilities.harvestable->durability = 1000.0F;
			bush.capabilities.harvestable->destructive = false;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(bush));
		}

		/// A bush of registerBerryBush's, remembered by each of `knownBy` at `at`; its memory key, the key a use of it is
		/// claimed under.
		PlaceKey berryBush(glm::vec2 at, std::initializer_list<EntityID> knownBy) {
			const uint32_t bushDefinition = assets::AssetRegistry::Get().getDefNameId("Test_BerryBush");
			for (const EntityID entity : knownBy) {
				world->getComponent<Memory>(entity)->rememberWorldEntity(
					kLanding + at, bushDefinition, static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Harvestable))
				);
			}
			return placeKey(kLanding + at, bushDefinition);
		}

		/// A storage container at `at` holding `berries`, which the colony knows through each of `knownBy`.
		EntityID berryStore(glm::vec2 at, uint32_t berries, std::initializer_list<EntityID> knownBy) {
			const uint16_t storageBit = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
			if (assets::AssetRegistry::Get().getDefNameId("Test_LowMoodStorage") == 0) {
				assets::AssetRegistry::Get().registerSyntheticDefinition("Test_LowMoodStorage", storageBit);
			}
			const EntityID store = world->createEntity();
			ecs::setPosition(*world, store, kLanding + at);
			world->addComponent<Appearance>(store, Appearance{"Test_LowMoodStorage"});
			world->addComponent<Inventory>(store, Inventory::createForStorage());
			world->addComponent<StorageConfiguration>(store, StorageConfiguration{});
			addItem(*world->getComponent<Inventory>(store), "Berry", berries);
			const uint32_t storeDefinition = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodStorage");
			for (const EntityID entity : knownBy) {
				world->getComponent<Memory>(entity)->rememberWorldEntity(kLanding + at, storeDefinition, storageBit);
			}
			return store;
		}

		/// Every need of his full but hunger, at `hunger`.
		void hungerAt(EntityID entity, float hunger) {
			for (Need& need : world->getComponent<NeedsComponent>(entity)->all()) {
				need.value = 100.0F;
			}
			world->getComponent<NeedsComponent>(entity)->get("hunger").value = hunger;
		}

		/// Whether any claim in the decision's index is held under task instance `instanceId`.
		[[nodiscard]] bool indexHolds(uint64_t instanceId) const {
			bool held = false;
			world->getSystem<AIDecisionSystem>().claimIndex().forEachClaim([&](const Claim&, const ClaimHolder& holder) {
				held = held || holder.instanceId == instanceId;
			});
			return held;
		}

		/// Who holds the use of the remembered thing `key`, none when nobody does.
		[[nodiscard]] EntityID useHolderOf(PlaceKey key) const {
			const auto holder = world->getSystem<AIDecisionSystem>().claimIndex().useHolder(ClaimTarget::worldKey(key), {});
			return holder.has_value() ? holder->colonist : kInvalidEntity;
		}

		[[nodiscard]] ChainTarget placeAt(glm::vec2 at) const {
			ChainTarget place;
			place.identity = PointPlace{};
			place.position = kLanding + at;
			place.goal = kLanding + at;
			return place;
		}

		/// A content colonist named `name` at `at`, appearing as a human so a colonist query draws him, whom `knownBy` remembers.
		EntityID listener(const std::string& name, glm::vec2 at, EntityID knownBy) {
			const EntityID entity = colonist(80.0F, at);
			world->addComponent<Colonist>(entity, Colonist{.name = name});
			world->getComponent<Appearance>(entity)->defName = std::string(kHumanDefinition);
			const uint32_t human = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
			world->getComponent<Memory>(knownBy)->rememberDynamicEntity(MoverName(entity), human, kLanding + at, time->simulationSeconds());
			return entity;
		}

		/// Updates of `seconds` while he holds an episode, at most `most`; at each, `each` with the episode he holds.
		template <typename Each> void throughEpisode(EntityID entity, Each&& each, float seconds = 0.5F, int most = 400) {
			for (int update = 0; update < most && world->getComponent<LowMoodEpisode>(entity) != nullptr; ++update) {
				each(*world->getComponent<LowMoodEpisode>(entity));
				world->update(seconds);
			}
		}

		std::unique_ptr<World>						world;
		TimeSystem*									time = nullptr;
		test_support::TempFolder					moodFolder{"low-mood-tuning"};
		std::unique_ptr<testing::SyntheticEntries> entries;
		assets::EntryLoad							loaded;
		ActionEntriesLoad							actions;
		std::unique_ptr<testing::TestThoughtTypes> thoughtTypes;
		std::unique_ptr<conditions::ConditionVocabulary> vocabulary;
		testing::WiredChains						wired;
	};

	// The chance per game hour follows the design's curve, ((45 - mood) / 40)^2 x 30% and never more, and personality slides
	// it along the mood axis: Sanity 0 to 20 from +10 to -10, Volatile +5, held within 10 either way.
	TEST_F(LowMoodTest, TheChanceFollowsTheCurveAndPersonalitySlidesIt) {
		const assets::MoodEpisodes& episodes = assets::MoodConfig::Get().episodes();
		EXPECT_DOUBLE_EQ(episodeChance(episodes.roll, 45.0F, 0.0F), 0.0);
		EXPECT_DOUBLE_EQ(episodeChance(episodes.roll, 60.0F, 0.0F), 0.0);
		EXPECT_NEAR(episodeChance(episodes.roll, 35.0F, 0.0F), 0.01875, 1e-6);
		EXPECT_NEAR(episodeChance(episodes.roll, 20.0F, 0.0F), 0.1171875, 1e-6);
		EXPECT_NEAR(episodeChance(episodes.roll, 5.0F, 0.0F), 0.3, 1e-6);
		EXPECT_NEAR(episodeChance(episodes.roll, 0.0F, 0.0F), 0.3, 1e-6) << "never more than 30%";
		EXPECT_NEAR(episodeChance(episodes.roll, 50.0F, 10.0F), episodeChance(episodes.roll, 40.0F, 0.0F), 1e-9) << "a slide up of 10";

		const EntityID steady = world->createEntity();
		EXPECT_FLOAT_EQ(episodeShift(*world, steady, episodes.shift), 0.0F) << "no attributes or traits, no slide";
		world->addComponent<Attributes>(steady, testing::attributesAt(10.0F, {{&Attributes::sanity, 20.0F}}));
		EXPECT_FLOAT_EQ(episodeShift(*world, steady, episodes.shift), -10.0F);
		const EntityID shaky = world->createEntity();
		world->addComponent<Attributes>(shaky, testing::attributesAt(10.0F, {{&Attributes::sanity, 8.0F}}));
		world->addComponent<Traits>(shaky, Traits{.ids = {"volatile"}});
		EXPECT_FLOAT_EQ(episodeShift(*world, shaky, episodes.shift), 7.0F);
		world->getComponent<Attributes>(shaky)->sanity = 0.0F;
		EXPECT_FLOAT_EQ(episodeShift(*world, shaky, episodes.shift), 10.0F) << "held within 10";
	}

	// No roll at or above the line; at most one look a game hour on his own clock; and none within the cooldown of the
	// behavior whose episode last ended.
	TEST_F(LowMoodTest, NoRollAtTheLineOrMoreThanOnceAnHourOrWithinTheCooldown) {
		useEpisodes(1.0F, 0.0F);
		load({thinker("hold", 30, "test_held")});
		const EntityID content = colonist(45.0F);
		const EntityID low = colonist(0.0F, {20.0F, 0.0F});
		world->update(0.016F);
		ASSERT_NE(world->getComponent<MoodTendencies>(low), nullptr) << "the roll has seen him";
		hours(10, 3);
		EXPECT_EQ(thoughtsOf(content, "test_held"), 0U) << "at the line nothing rolls";
		const std::size_t episodes = thoughtsOf(low, "test_held");
		EXPECT_GE(episodes, 9U);
		EXPECT_LE(episodes, 10U) << "one look a game hour, though he was asked every 20 minutes";
		EXPECT_EQ(world->getComponent<MoodTendencies>(low)->inARow, episodes);

		world.reset();
		start(kSeed);
		load({thinker("hold", 30, "test_held", "", R"(rampStart="100" rampFull="0")", "", "4")});
		const EntityID resting = colonist(0.0F);
		world->update(0.016F);
		hours(20);
		const std::size_t cooled = thoughtsOf(resting, "test_held");
		EXPECT_GE(cooled, 3U);
		EXPECT_LE(cooled, 5U) << "the behavior's 4-hour cooldown after each of its episodes";

		// The cooldown holds off his next episode whatever behavior it would be.
		world.reset();
		start(kSeed);
		load({
			thinker("hold", 30, "test_held", R"(<requires when="mood &lt; 10"/>)", R"(rampStart="100" rampFull="0")", "", "4"),
			thinker("sigh", 30, "test_sighed", R"(<requires when="mood &gt;= 10"/>)"),
		});
		const EntityID both = colonist(0.0F);
		world->update(0.016F);
		lookNow(both);
		world->update(0.016F);
		ASSERT_EQ(thoughtsOf(both, "test_held"), 1U);
		world->getComponent<Mood>(both)->value = 20.0F;
		hours(3);
		EXPECT_EQ(thoughtsOf(both, "test_sighed"), 0U) << "hold's 4-hour cooldown holds off sigh too";
		hours(10);
		EXPECT_GE(thoughtsOf(both, "test_sighed"), 1U) << "and sigh rolls once it is over";
		world.reset();
	}

	// One behavior is picked in proportion to its weight; a requirement false or Unknown keeps a behavior out, a weight
	// whose condition is false or Unknown is not applied, a per row raises its multiplier to its term's value, and a
	// behavior with a target and none drawn is out.
	TEST_F(LowMoodTest, TheWeightsDecideThePick) {
		useEpisodes(1.0F, 0.0F);
		load({
			thinker("hold", 30, "test_held", R"(<weight when="need(hunger) &lt; 0" multiply="100"/><weight when="in_room" multiply="100"/>)"),
			thinker("sigh", 10, "test_sighed", R"(<weight per="carried_food" multiply="3"/>)"),
			thinker("never", 1000, "test_out", R"(<requires when="need(hunger) &lt; 0"/>)"),
			thinker("unknown", 1000, "test_out", R"(<requires when="in_room"/>)"),
			{"beds", R"(<behavior id="beds" label="Test"><lowMood )" + kSpoken + R"( rampStart="100" rampFull="0" base="1000" cooldownHours="0.5"><target query="bed"/>
  <effect chain="beds_chain"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="beds_chain"><think thought="test_out" to="self"/></chain>
  <query id="bed" pick="weighted"><from capability="sleepable"/><exclude fact="distance" above="15"/></query></behavior>)"},
		});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		hours(100);
		EXPECT_EQ(thoughtsOf(low, "test_out"), 0U) << "kept out: a requirement false, one Unknown, a target none drawn";
		const std::size_t sighs = thoughtsOf(low, "test_sighed");
		EXPECT_EQ(thoughtsOf(low, "test_held") + sighs, 100U) << "one episode a game hour";
		EXPECT_GE(sighs, 13U);
		EXPECT_LE(sighs, 37U) << "about a quarter: 10 against 30";

		addItem(*world->getComponent<Inventory>(low), "Berry", 2);
		hours(100);
		const std::size_t raised = thoughtsOf(low, "test_sighed") - sighs;
		EXPECT_GE(raised, 60U);
		EXPECT_LE(raised, 90U) << "about three quarters: 10 x 3^2 against 30";
		world.reset();
	}

	// The episode is held like an order on the low_mood rung: it outranks an order he holds, which waits behind it; a
	// critical need takes him from it, and an episode left is over, with no relief, never resumed; the order then runs.
	TEST_F(LowMoodTest, TheEpisodeOutranksAnOrderAndYieldsToACriticalNeed) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(low, loaded.library.findOrder("dawdle_here"), placeAt({3.0F, 0.0F})), AIDecisionSystem::OrderRefusal::None);
		lookNow(low);
		world->update(0.016F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr);
		EXPECT_TRUE(running(low, "test/sulk_here"));
		EXPECT_EQ(world->getComponent<Task>(low)->priorityTier, rungNamed("low_mood"));
		EXPECT_LT(rungNamed("low_mood"), rungNamed("player_order"));
		EXPECT_LT(rungNamed("low_mood"), rungNamed("committed_work"));
		ASSERT_NE(world->getComponent<PlayerOrder>(low), nullptr) << "the order waits behind the episode";
		EXPECT_EQ(world->getComponent<PlayerOrder>(low)->stage, OrderStage::Given);

		addItem(*world->getComponent<Inventory>(low), "Berry", 3);
		world->getComponent<NeedsComponent>(low)->get("hunger").value = 5.0F;
		world->update(0.016F);
		EXPECT_TRUE(running(low, "human/eat_a_meal")) << "a critical need takes him from the episode";
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "an episode left is over";
		bool ordered = false;
		for (int tick = 0; tick < 400 && !ordered; ++tick) {
			world->update(0.1F);
			EXPECT_FALSE(running(low, "test/sulk_here")) << "never resumed";
			ordered = running(low, "dawdle_at_target");
		}
		EXPECT_TRUE(ordered) << "the order runs once the episode is over";
		EXPECT_EQ(heldThought(low, "test_relieved"), nullptr) << "no relief from an episode left unfinished";
		world.reset();
	}

	// Relief comes from a finished chain: a timed thought sized by the relief table (small: +3 for 6 h), its words the
	// behavior's thought type; it ends every held bottled_up, and the behavior's own cooldown begins.
	TEST_F(LowMoodTest, AFinishedEpisodeGivesItsReliefAndEndsTheBottledUpStack) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		auto& thoughts = world->getSystem<ThoughtSystem>();
		for (int stack = 0; stack < 3; ++stack) {
			thoughts.create({.colonist = low, .eventType = thoughtTypes->type("bottled_up")});
		}
		ASSERT_NE(heldThought(low, "bottled_up"), nullptr);
		EXPECT_EQ(heldThought(low, "bottled_up")->count, 3U);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/sulk_here"));
		for (int second = 0; second < 40 && world->getComponent<LowMoodEpisode>(low) != nullptr; ++second) {
			world->update(1.0F);
		}
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		const Thought* relief = heldThought(low, "test_relieved");
		ASSERT_NE(relief, nullptr);
		ASSERT_TRUE(relief->moodEffect.has_value());
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 3.0F);
		EXPECT_FLOAT_EQ(relief->moodEffect->durationGameHours, 6.0F);
		EXPECT_EQ(heldThought(low, "bottled_up"), nullptr) << "relief ends the stack";
		EXPECT_NEAR(world->getComponent<MoodTendencies>(low)->cooldownEndsAt, time->simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 2.0);

		// A relief size tuned to no mood still gives its thought and ends the stack for a behavior without bursts.
		start(kSeed);
		useEpisodes(1.0F, 0.15F, 45, 40, "0");
		load({kSulk});
		const EntityID calm = colonist(0.0F);
		world->update(0.016F);
		world->getSystem<ThoughtSystem>().create({.colonist = calm, .eventType = thoughtTypes->type("bottled_up")});
		lookNow(calm);
		world->update(0.016F);
		ASSERT_TRUE(running(calm, "test/sulk_here"));
		for (int second = 0; second < 40 && world->getComponent<LowMoodEpisode>(calm) != nullptr; ++second) {
			world->update(1.0F);
		}
		EXPECT_EQ(thoughtsOf(calm, "test_relieved"), 1U) << "a relief of no mood is still given";
		EXPECT_EQ(heldThought(calm, "bottled_up"), nullptr);
		world.reset();
	}

	// A colonist's baseline affinity is 1.0 with the behavior's shifts his attributes and traits give, worked out at each
	// read: low Civility on a row from 10 to 0 adds its share of 0.5, a trait the tuning's 0.5, and together they stop at
	// 1.5. The picked behavior rises by 0.15 from there; every other drifts back to its baseline, not to 1.0, while the
	// last picked holds; and a changed attribute or trait moves the baseline at the next look.
	TEST_F(LowMoodTest, TheBaselineFollowsHisAttributesAndTraitsAndDriftReturnsToIt) {
		useEpisodes(1.0F);
		load({
			thinker("hold", 30, "test_held", R"(<requires when="mood &lt; 10"/><affinity attribute="civility" from="10" to="0" add="0.5"/>)"),
			thinker("sigh", 30, "test_sighed", R"(<affinity trait="volatile"/>)"),
		});
		const EntityID low = colonist(0.0F);
		world->addComponent<Attributes>(low, testing::attributesAt(10.0F, {{&Attributes::civility, 4.0F}}));
		world->update(0.016F);
		ASSERT_NE(world->getComponent<MoodTendencies>(low), nullptr);
		EXPECT_FLOAT_EQ(affinityOf(low, "test/hold"), 1.3F) << "Civility 4 is 0.6 of the way from 10 to 0: 0.6 of 0.5";
		EXPECT_FLOAT_EQ(affinityOf(low, "test/sigh"), 1.0F) << "he is not volatile";

		// Both are picked at mood 0, then only sigh at 20, where hold's requirement keeps it out.
		hours(12);
		world->getComponent<Mood>(low)->value = 20.0F;
		hours(12);
		const MoodTendencies& tendencies = *world->getComponent<MoodTendencies>(low);
		ASSERT_EQ(tendencies.lastPicked, loaded.library.findBehavior("test/sigh"));
		EXPECT_GT(thoughtsOf(low, "test_held"), 0U);
		world->getComponent<Mood>(low)->value = 80.0F;
		const float sighed = affinityOf(low, "test/sigh");
		EXPECT_GE(sighed, 1.15F - 1e-5F) << "at least one rise of 0.15";
		// At most 1.7 learned (to the cap of 3.0), which 0.002 a game hour takes 850 game hours to undo.
		hours(900);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.3F, 1e-5) << "drifted back to his baseline, not to 1.0";
		EXPECT_FLOAT_EQ(affinityOf(low, "test/sigh"), sighed) << "the last picked holds";

		world->getComponent<Attributes>(low)->civility = 0.0F;
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.5F, 1e-5) << "Civility 0 gives all of 0.5";
		world->getComponent<Attributes>(low)->civility = 16.0F;
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.0F, 1e-5) << "none on the far side of 10";
		world->addComponent<Traits>(low, Traits{.ids = {"volatile"}});
		EXPECT_NEAR(affinityOf(low, "test/sigh"), std::min(sighed + 0.5F, 3.0F), 1e-5) << "a trait gained shifts it by 0.5";
		world.reset();
	}

	// The shifts add, an attribute's and a trait's, and a baseline stops at the tuning's 1.5 however many apply.
	TEST_F(LowMoodTest, TheShiftsAddAndTheBaselineStopsAtItsCap) {
		useEpisodes(1.0F);
		load({thinker(
			"hold", 30, "test_held", R"(<affinity attribute="civility" from="10" to="0" add="0.5"/><affinity trait="volatile"/><affinity trait="gourmand"/>)"
		)});
		const EntityID low = colonist(0.0F);
		world->addComponent<Attributes>(low, testing::attributesAt(10.0F, {{&Attributes::civility, 8.0F}}));
		world->update(0.016F);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.1F, 1e-5) << "Civility 8: 0.2 of 0.5";
		world->addComponent<Traits>(low, Traits{.ids = {"volatile"}});
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.5F, 1e-5) << "0.1 and 0.5 add to 0.6, held at 1.5";
		world->getComponent<Traits>(low)->ids = {"volatile", "gourmand"};
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.5F, 1e-5) << "two traits are held at 1.5 too";
		world.reset();
	}

	// A pick raises the picked behavior's affinity by exactly the shipped 0.15, and each game hour every other behavior
	// drifts back by exactly the shipped 0.002, the last picked holding. Mood decides which may be picked: hold below 10,
	// sigh at 10 and above; every look rolls.
	TEST_F(LowMoodTest, ThePickRisesByItsStepAndTheOthersDriftByTheHour) {
		useEpisodes(1.0F, 0.15F, 100, 1);
		load({
			thinker("hold", 30, "test_held", R"(<requires when="mood &lt; 10"/>)"),
			thinker("sigh", 30, "test_sighed", R"(<requires when="mood &gt;= 10"/>)"),
		});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.15F, 1e-5);
		hours(1);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.30F, 1e-5) << "two picks";
		world->getComponent<Mood>(low)->value = 20.0F;
		hours(1);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.30F, 1e-5) << "the last picked held as sigh was picked";
		EXPECT_NEAR(affinityOf(low, "test/sigh"), 1.15F, 1e-5);
		hours(3);
		EXPECT_NEAR(affinityOf(low, "test/hold"), 1.294F, 1e-4) << "three game hours, 0.002 each";
		EXPECT_NEAR(affinityOf(low, "test/sigh"), 1.60F, 1e-5) << "three more picks";
		world.reset();
	}

	// The affinity, baseline and learned together, weighs the pick: learned 2.0 on hold's baseline of 1.0 against sigh's
	// 1.0 picks hold about three times in four, where without it the two would be even and learned alone would leave sigh
	// none.
	TEST_F(LowMoodTest, TheAffinityWeighsThePick) {
		useEpisodes(1.0F, 0.0F);
		load({thinker("hold", 30, "test_held"), thinker("sigh", 30, "test_sighed")});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		world->getComponent<MoodTendencies>(low)->affinities.push_back({.behavior = loaded.library.findBehavior("test/hold"), .learned = 2.0F});
		hours(100);
		const std::size_t held = thoughtsOf(low, "test_held");
		EXPECT_EQ(held + thoughtsOf(low, "test_sighed"), 100U);
		EXPECT_GE(held, 62U);
		EXPECT_LE(held, 88U) << "3.0 against 1.0";
		EXPECT_GE(thoughtsOf(low, "test_sighed"), 12U);
		world.reset();
	}

	// A behavior library wired again ends the episode it cut as interrupted, resting him for its behavior's cooldown, and
	// keeps his roll's clock and his cooldown; what he learned names the replaced library's behaviors and goes.
	TEST_F(LowMoodTest, ALibraryWiredAgainKeepsHisCooldown) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr);
		const double lookedAt = world->getComponent<MoodTendencies>(low)->lookedAt;
		testing::wireChains(*world, loaded.library, wired);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		const auto* tendencies = world->getComponent<MoodTendencies>(low);
		ASSERT_NE(tendencies, nullptr) << "his tendencies stay";
		EXPECT_NEAR(tendencies->cooldownEndsAt, time->simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 2.0) << "sulking's cooldown";
		EXPECT_DOUBLE_EQ(tendencies->lookedAt, lookedAt);
		EXPECT_TRUE(tendencies->affinities.empty());
		EXPECT_FALSE(tendencies->lastPicked.valid());
		EXPECT_EQ(heldThought(low, "test_relieved"), nullptr) << "interrupted, no relief";
		world.reset();
	}

	// The roll's draws are its own (DrawPurpose::EpisodeRoll): the same seed rolls the same episodes, and the decision's draws (a
	// wander's places) come out as they would with no episode at all.
	TEST_F(LowMoodTest, TheSameSeedRollsTheSameEpisodesAndTheWanderDrawsAreUnchanged) {
		useEpisodes(1.0F, 0.0F);
		struct Run {
			std::vector<ThoughtEventTypeId> episodes;
			std::vector<glm::vec2>			wanders;
			double							firstHourIn = 0.0;
			double							firstHourDrawn = 0.0;
		};
		const auto run = [&](uint32_t seed, bool withEpisodes) {
			start(seed);
			if (withEpisodes) {
				load({thinker("hold", 30, "test_held"), thinker("sigh", 20, "test_sighed")});
			} else {
				load({});
			}
			const EntityID low = colonist(0.0F);
			for (auto need : {"hunger", "thirst", "energy", "bladder"}) {
				world->getComponent<NeedsComponent>(low)->get(need).value = 100.0F;
			}
			Run result;
			for (int step = 0; step < 80 && result.wanders.size() < 8; ++step) {
				time->skipTime(15.0 * kSimulationSecondsPerGameMinute);
				world->update(0.6F);
				if (const auto* tendencies = world->getComponent<MoodTendencies>(low); step == 0 && tendencies != nullptr) {
					result.firstHourDrawn = entityDraws(seed, low, 1, DrawPurpose::EpisodeRoll).nextDouble() * kSimulationSecondsPerGameHour;
					result.firstHourIn = tendencies->lookedAt - (time->simulationSeconds() - kSimulationSecondsPerGameHour);
				}
				Task& task = *world->getComponent<Task>(low);
				if (running(low, "common/wander")) {
					result.wanders.push_back(world::offset(kLanding, task.targetPosition));
					task.state = TaskState::Arrived;
				}
			}
			if (const auto* thoughts = world->getComponent<Thoughts>(low)) {
				for (const Thought& thought : thoughts->record) {
					result.episodes.push_back(thought.eventType);
				}
			}
			world.reset();
			return result;
		};
		const Run quiet = run(kSeed, false);
		const Run moody = run(kSeed, true);
		ASSERT_EQ(quiet.wanders.size(), 8U);
		ASSERT_GE(moody.episodes.size(), 5U) << "episodes came between the wanders";
		EXPECT_EQ(moody.wanders, quiet.wanders) << "the wanders drew the same places";
		EXPECT_EQ(run(kSeed, true).episodes, moody.episodes) << "the same seed rolls the same episodes";
		EXPECT_NEAR(moody.firstHourIn, moody.firstHourDrawn, 0.001) << "the roll's first draw, the same on every machine";
	}

	// Each colonist's rolls are his own: one who rolls before him, in the same update or an earlier one, changes none of his.
	TEST_F(LowMoodTest, OneColonistsRollsChangeNoOtherColonistsEpisodes) {
		useEpisodes(1.0F, 0.0F);
		const auto episodes = [&](float firstsMood) {
			start(kSeed);
			load({thinker("hold", 30, "test_held"), thinker("sigh", 20, "test_sighed")});
			const EntityID first = colonist(firstsMood);
			const EntityID second = colonist(0.0F, {20.0F, 0.0F});
			world->update(0.016F);
			hours(12);
			EXPECT_EQ(thoughtsOf(first, "test_held") + thoughtsOf(first, "test_sighed") > 0, firstsMood == 0.0F) << "test setup: only a low one rolls";
			std::vector<ThoughtEventTypeId> seconds;
			for (const Thought& thought : world->getComponent<Thoughts>(second)->record) {
				if (thought.eventType == thoughtTypes->type("test_held") || thought.eventType == thoughtTypes->type("test_sighed")) {
					seconds.push_back(thought.eventType);
				}
			}
			world.reset();
			return seconds;
		};
		const std::vector<ThoughtEventTypeId> alone = episodes(100.0F);
		ASSERT_GE(alone.size(), 10U);
		EXPECT_EQ(episodes(0.0F), alone);
	}

	// An episode beginning while his order waits put down (here for a meal) ends the order, as one taking him off a running
	// order does: it is not taken up again after.
	TEST_F(LowMoodTest, AnEpisodeBeginningWhileAnOrderIsPutDownEndsIt) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(100.0F);
		world->update(0.016F);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(low, loaded.library.findOrder("dawdle_here"), placeAt({0.0F, 0.0F})), AIDecisionSystem::OrderRefusal::None);
		const auto dawdling = [&] { return testing::isPerforming(*world->getComponent<Action>(low), "dawdle"); };
		for (int tick = 0; tick < 10 && !dawdling(); ++tick) {
			world->update(0.016F);
		}
		ASSERT_TRUE(dawdling()) << "he never took up the order";
		world->update(0.016F);

		addItem(*world->getComponent<Inventory>(low), "Berry", 3);
		world->getComponent<NeedsComponent>(low)->get("hunger").value = 20.0F;
		world->update(0.016F);
		ASSERT_TRUE(running(low, "human/eat_a_meal")) << "the urgent hunger waited for the ordered work";
		ASSERT_NE(world->getComponent<PlayerOrder>(low), nullptr);
		ASSERT_EQ(world->getComponent<PlayerOrder>(low)->stage, OrderStage::PutDown);

		world->getComponent<Mood>(low)->value = 0.0F;
		lookNow(low);
		bool sulked = false;
		for (int tick = 0; tick < 400 && !sulked; ++tick) {
			world->update(0.1F);
			sulked = running(low, "test/sulk_here");
		}
		ASSERT_TRUE(sulked) << "no episode began";
		EXPECT_EQ(world->getComponent<PlayerOrder>(low), nullptr) << "the put-down order outlived the episode's start";
		world.reset();
	}

	// An episode over while its act runs lets go of him in the next update, at 1x and at 10x, however lately he looked.
	TEST_F(LowMoodTest, AnEpisodeOverMidActStopsItInTheNextUpdate) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(80.0F);
		for (const GameSpeed speed : {GameSpeed::Normal, GameSpeed::VeryFast}) {
			time->setSpeed(speed);
			world->update(0.016F);
			ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/sulk", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
			// So few that no look is due in the next at 10x.
			for (int update = 0; update < 3; ++update) {
				world->update(0.016F);
			}
			ASSERT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "sulk"));
			world->removeComponent<LowMoodEpisode>(low);
			world->update(0.016F);
			EXPECT_FALSE(running(low, "test/sulk_here"));
			world->getComponent<MoodTendencies>(low)->cooldownEndsAt = 0.0;
		}
		world.reset();
	}

	// While an episode is held, orders and direct control are refused, and nothing about him changes.
	TEST_F(LowMoodTest, OrdersAndDirectControlAreRefusedDuringAnEpisode) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/sulk_here"));
		auto& decisions = world->getSystem<AIDecisionSystem>();
		EXPECT_EQ(decisions.issueOrder(low, loaded.library.findOrder("dawdle_here"), placeAt({3.0F, 0.0F})), AIDecisionSystem::OrderRefusal::InEpisode);
		EXPECT_EQ(world->getComponent<PlayerOrder>(low), nullptr);
		EXPECT_EQ(decisions.enterControl(low), AIDecisionSystem::OrderRefusal::InEpisode);
		EXPECT_EQ(world->getComponent<PlayerControlled>(low), nullptr);
		EXPECT_TRUE(running(low, "test/sulk_here")) << "he goes on with the episode";
		EXPECT_EQ(world->getComponent<Task>(low)->reason, "Sulking") << "his task line reads the behavior's label";
		const std::string* card = decisions.lowMoodCardOf(*world->getComponent<Task>(low));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Having a moment") << "his card reads its card";
		world.reset();
	}

	// An episode offered while a higher rung wins the decision is over before it began, as one taken over after it began
	// is: no relief, and the cooldown starts. One a non-interruptable action on a lower rung holds off waits for it alone.
	TEST_F(LowMoodTest, AnEpisodeAHigherRungBeatsIsOverAndOneAnActionHoldsOffWaits) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID starving = colonist(0.0F);
		const EntityID peckish = colonist(0.0F, {30.0F, 0.0F});
		addItem(*world->getComponent<Inventory>(starving), "Berry", 3);
		addItem(*world->getComponent<Inventory>(peckish), "Berry", 3);
		world->getComponent<NeedsComponent>(starving)->get("hunger").value = 5.0F;
		world->getComponent<NeedsComponent>(peckish)->get("hunger").value = 40.0F;
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_TRUE(running(starving, "human/eat_a_meal"));
		ASSERT_TRUE(running(peckish, "human/eat_a_meal"));
		const Action& eating = *world->getComponent<Action>(peckish);
		ASSERT_TRUE(eating.isActive());
		ASSERT_FALSE(eating.interruptable);

		lookNow(starving);
		lookNow(peckish);
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(starving), nullptr) << "a critical need won the decision: the episode is over";
		EXPECT_GT(world->getComponent<MoodTendencies>(starving)->cooldownEndsAt, time->simulationSeconds()) << "and the cooldown runs";
		EXPECT_EQ(heldThought(starving, "test_relieved"), nullptr);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(peckish), nullptr) << "it waits for his meal to end";
		EXPECT_FALSE(world->getComponent<LowMoodEpisode>(peckish)->started);
		bool sulked = false;
		for (int tick = 0; tick < 300 && !sulked; ++tick) {
			world->update(0.1F);
			sulked = running(peckish, "test/sulk_here");
		}
		EXPECT_TRUE(sulked) << "the episode starts once the action that held it off is done";
		world.reset();
	}

	// A colonist under the player's direct control rolls as any other, and an episode picked for him takes him from the
	// player: control is released, whoever drives him is told once, and he goes into the episode. The episode ends when he
	// leaves the colony.
	TEST_F(LowMoodTest, AnEpisodeTakesHimFromDirectControlAndEndsWhenHeLeavesTheColony) {
		useEpisodes(1.0F, 0.0F);
		load({kSulk});
		const EntityID driven = colonist(0.0F);
		const EntityID leaving = colonist(0.0F, {30.0F, 0.0F});
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		std::vector<EntityID> taken;
		decisions.setControlTakenCallback([&taken](EntityID colonist) { taken.push_back(colonist); });
		world->update(0.016F);
		ASSERT_EQ(decisions.enterControl(driven), AIDecisionSystem::OrderRefusal::None);
		ASSERT_TRUE(decisions.issuePlayerMoveOrder(driven, fromLanding(5.0F, 0.0F)).has_value());
		lookNow(driven);
		lookNow(leaving);
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<PlayerControlled>(driven), nullptr) << "the episode took him from the player";
		ASSERT_NE(world->getComponent<LowMoodEpisode>(driven), nullptr);
		EXPECT_TRUE(running(driven, "test/sulk_here")) << "his walk order is gone and he sulks";
		EXPECT_EQ(taken, std::vector<EntityID>{driven}) << "told once, of him alone";
		EXPECT_EQ(decisions.enterControl(driven), AIDecisionSystem::OrderRefusal::InEpisode) << "and he is not the player's until it ends";
		ASSERT_TRUE(running(leaving, "test/sulk_here"));

		ASSERT_NE(world->getComponent<LowMoodEpisode>(leaving), nullptr);
		leaveColony(*world, leaving);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(leaving), nullptr) << "a colonist who left holds no episode";
		world.reset();
	}

	// An episode whose chain fails part way is over: no relief, and the cooldown starts.
	TEST_F(LowMoodTest, AnEpisodeWhoseChainFailsPartWayGivesNoRelief) {
		useEpisodes(1.0F);
		load({{"sulk_then_lie_down", R"(<behavior id="sulk_then_lie_down" label="Sulking">
  <lowMood announce="test_announced" toast="none" tendency="Sulks" card="Sulking" rampStart="100" rampFull="0" base="10" cooldownHours="4"><effect chain="sulk_then_bed"/><ends after="task"/><relief amount="small" thought="test_relieved"/></lowMood>
  <chain id="sulk_then_bed"><do action="sulk"/><go query="bed"/></chain>
  <query id="bed"><from capability="sleepable"/><weigh fact="distance" by="-1"/></query>
</behavior>)"}});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/sulk_then_bed"));
		for (int second = 0; second < 40 && world->getComponent<LowMoodEpisode>(low) != nullptr; ++second) {
			world->update(1.0F);
		}
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "no bed is known, so its walk fails and the episode is over";
		EXPECT_EQ(heldThought(low, "test_relieved"), nullptr) << "no relief from a chain that did not finish";
		EXPECT_NEAR(world->getComponent<MoodTendencies>(low)->cooldownEndsAt, time->simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 2.0)
			<< "an interrupted episode starts its behavior's cooldown too";
		world.reset();
	}

	// An affinity stops at its cap of 3.0, and in_a_row counts the episodes in a row that picked a behavior, starting over
	// at 1 when another is picked.
	TEST_F(LowMoodTest, AffinityStopsAtItsCapAndARunStartsOverWhenAnotherIsPicked) {
		useEpisodes(1.0F, 1.0F);
		load({thinker("hold", 30, "test_held"), thinker("sigh", 30, "test_sighed")});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		const MoodTendencies& tendencies = *world->getComponent<MoodTendencies>(low);
		assets::EntryHandle<assets::BehaviorEntry> previous;
		uint32_t								   run = 0;
		bool									   switched = false;
		for (int hour = 0; hour < 24; ++hour) {
			hours(1);
			ASSERT_TRUE(tendencies.lastPicked.valid());
			const bool same = tendencies.lastPicked == previous;
			switched = switched || (previous.valid() && !same);
			EXPECT_EQ(tendencies.inARow, same ? run + 1 : 1U);
			previous = tendencies.lastPicked;
			run = tendencies.inARow;
		}
		EXPECT_TRUE(switched) << "the picks changed behavior at least once";
		float highest = 0.0F;
		for (const char* behavior : {"test/hold", "test/sigh"}) {
			EXPECT_LE(affinityOf(low, behavior), 3.0F);
			highest = std::max(highest, affinityOf(low, behavior));
		}
		EXPECT_FLOAT_EQ(highest, 3.0F) << "a rise of 1.0 a pick reaches the cap and stops there";
		world.reset();
	}

	// An affinity at the shipped 2.0 or above is a tendency, read by its behavior's name: from 1.0, seven picks at 0.15
	// make one and six do not. His picks of a behavior are counted over the last 15 days, each dropping out of the count
	// 15 days after it.
	TEST_F(LowMoodTest, ATendencyIsNamedAtTwoAndCountsThePicksOfTheLastFifteenDays) {
		useEpisodes(1.0F);
		load({thinker("hold", 30, "test_held"), thinker("sigh", 30, "test_sighed")});
		const EntityID content = colonist(80.0F);
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		const auto	   reading = [&](std::size_t index) { return decisions.affinitiesOf(content).at(index); };
		for (int pick = 0; pick < 6; ++pick) {
			ASSERT_EQ(decisions.startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		}
		EXPECT_NEAR(reading(0).affinity, 1.9F, 1e-5);
		EXPECT_EQ(reading(0).tendency, nullptr) << "1.9 is no tendency";
		EXPECT_EQ(reading(0).recentPicks, 6U);
		ASSERT_EQ(decisions.startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		ASSERT_NE(reading(0).tendency, nullptr) << "2.05 is one";
		EXPECT_EQ(*reading(0).tendency, "Has moments");
		EXPECT_EQ(reading(0).recentPicks, 7U);
		EXPECT_EQ(reading(1).tendency, nullptr) << "sigh, never picked, is at its baseline";
		EXPECT_EQ(reading(1).recentPicks, 0U);

		time->skipTime(15.0 * kSimulationSecondsPerGameDay - 1.0);
		EXPECT_EQ(reading(0).recentPicks, 7U) << "still within 15 days";
		ASSERT_EQ(decisions.startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		EXPECT_EQ(reading(0).recentPicks, 8U);
		time->skipTime(2.0);
		EXPECT_NE(reading(0).tendency, nullptr) << "a tendency outlasts the picks that made it";
		EXPECT_EQ(reading(0).recentPicks, 1U) << "the first seven are 15 days old";
		time->skipTime(15.0 * kSimulationSecondsPerGameDay);
		EXPECT_EQ(reading(0).recentPicks, 0U);
		world.reset();
	}

	// A tendency begins at 2.0 itself: with a rise of 0.25, exact in binary, four picks land on 2.0 and name it, three
	// do not.
	TEST_F(LowMoodTest, AnAffinityOfExactlyTwoIsATendency) {
		useEpisodes(1.0F, 0.25F);
		load({thinker("hold", 30, "test_held")});
		const EntityID content = colonist(80.0F);
		auto&		   decisions = world->getSystem<AIDecisionSystem>();
		for (int pick = 0; pick < 3; ++pick) {
			ASSERT_EQ(decisions.startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		}
		EXPECT_EQ(decisions.affinitiesOf(content).at(0).tendency, nullptr) << "1.75";
		ASSERT_EQ(decisions.startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		const AIDecisionSystem::AffinityReading reading = decisions.affinitiesOf(content).at(0);
		ASSERT_EQ(reading.affinity, 2.0F) << "exactly";
		EXPECT_NE(reading.tendency, nullptr);
		world.reset();
	}

	// A behavior with both ramp attributes left out is full at every mood (mood.md's "Ramp: any"); one with a ramp takes no
	// part above its start and its full weight at or below its full.
	TEST_F(LowMoodTest, ABehaviorWithNoRampIsFullAtEveryMood) {
		useEpisodes(1.0F, 0.0F, 100, 1);
		load({thinker("hold", 10, "test_held", "", ""), thinker("sigh", 1000, "test_sighed", "", R"(rampStart="50" rampFull="40")")});
		const EntityID content = colonist(90.0F);
		const EntityID low = colonist(30.0F, {20.0F, 0.0F});
		world->update(0.016F);
		hours(10);
		EXPECT_EQ(thoughtsOf(content, "test_held"), 10U) << "full at 90, where the ramped behavior takes no part";
		EXPECT_EQ(thoughtsOf(content, "test_sighed"), 0U);
		EXPECT_GE(thoughtsOf(low, "test_sighed"), 9U) << "below its full, 1000 against 10";
		world.reset();
	}

	// count_of counts what survives a query's exclusions for the colonist where he stands, in a weight row.
	TEST_F(LowMoodTest, CountOfWeighsThePick) {
		useEpisodes(1.0F, 0.0F);
		load({
			thinker("hold", 30, "test_held"),
			thinker(
				"forage", 10, "test_sighed", R"(<weight when="count_of(test/berries_known) &gt; 2" multiply="100"/>)",
				R"(rampStart="100" rampFull="0")", R"(<query id="berries_known"><from item="Berry"/></query>)"
			),
		});
		const EntityID knowing = colonist(0.0F);
		const EntityID unknowing = colonist(0.0F, {500.0F, 0.0F});
		const uint32_t berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		const auto edible = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Edible));
		for (int at = 1; at <= 3; ++at) {
			world->getComponent<Memory>(knowing)->rememberWorldEntity(kLanding + glm::vec2{static_cast<float>(at), 2.0F}, berry, edible);
		}
		world->update(0.016F);
		hours(100);
		EXPECT_GE(thoughtsOf(knowing, "test_sighed"), 90U) << "three berries known: 10 x 100 against 30";
		EXPECT_GE(thoughtsOf(unknowing, "test_sighed"), 13U);
		EXPECT_LE(thoughtsOf(unknowing, "test_sighed"), 37U) << "about a quarter: 10 against 30";
		world.reset();
	}

	// The facts of the drawn target are read as its query weighed them: human_mood weighs a glum colonist nearby, and a
	// requirement on distance keeps the behavior out while he is 5 m or more away.
	TEST_F(LowMoodTest, TheFactsOfTheDrawnTargetWeighThePick) {
		useEpisodes(1.0F, 0.0F);
		load({
			thinker("hold", 30, "test_held"),
			thinker(
				"glare", 10, "test_sighed",
				R"(<target query="someone"/><weight when="human_mood(target) &lt; 0.3" multiply="100"/><requires when="distance(target) &lt; 5"/>)",
				R"(rampStart="100" rampFull="0")",
				R"(<query id="someone" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="10"/></query>)"
			),
		});
		const EntityID low = colonist(0.0F);
		const EntityID peer = world->createEntity();
		world->addComponent<Mood>(peer, Mood{.value = 10.0F});
		joinColony(*world, peer);
		const uint32_t human = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
		world->update(0.016F);
		// He sees the peer at `at` just before each roll, an hour apart so each behavior's cooldown is over, and the sighting
		// is always recent.
		const auto glaresOver = [&](int count, glm::vec2 at) {
			const std::size_t before = thoughtsOf(low, "test_sighed");
			for (int hour = 0; hour < count; ++hour) {
				time->skipTime(60.0 * kSimulationSecondsPerGameMinute);
				world->getComponent<Memory>(low)->rememberDynamicEntity(MoverName(peer), human, kLanding + at, time->simulationSeconds());
				lookNow(low);
				world->update(0.016F);
			}
			return thoughtsOf(low, "test_sighed") - before;
		};
		EXPECT_GE(glaresOver(40, {3.0F, 0.0F}), 34U) << "a glum peer at 3 m: 10 x 100 against 30";
		world->getComponent<Mood>(peer)->value = 80.0F;
		const std::size_t cheerful = glaresOver(40, {3.0F, 0.0F});
		EXPECT_GE(cheerful, 3U);
		EXPECT_LE(cheerful, 20U) << "a cheerful one: about a quarter, 10 against 30";
		world->getComponent<Mood>(peer)->value = 10.0F;
		EXPECT_EQ(glaresOver(20, {7.0F, 0.0F}), 0U) << "drawn at 7 m, so the requirement keeps it out";
		world.reset();
	}

	// An episode ends when its <ends hours> are up from when its chain started: it ran its course, so it gives its relief,
	// his task leaves the chain, and the cooldown begins; before then it goes on.
	TEST_F(LowMoodTest, AnEpisodeEndsWhenItsHoursAreUp) {
		useEpisodes(1.0F);
		load({brooder(R"(<ends after="task"/><ends hours="1"/>)")});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_here"));
		time->skipTime(50.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "50 game minutes in";
		EXPECT_TRUE(running(low, "test/brood_here"));
		time->skipTime(11.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "an hour in, it is over";
		EXPECT_FALSE(running(low, "test/brood_here")) << "and his task with it";
		const Thought* relief = heldThought(low, "test_relieved");
		ASSERT_NE(relief, nullptr) << "a run that reached its own end ran its course";
		ASSERT_TRUE(relief->moodEffect.has_value());
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 3.0F);
		EXPECT_NEAR(world->getComponent<MoodTendencies>(low)->cooldownEndsAt, time->simulationSeconds() + (6.0 * kSimulationSecondsPerGameHour), 2.0)
			<< "brooding's own 6-hour cooldown";
		world.reset();
	}

	// An episode's hours count from its act, the first action its chain starts outside a fetch: neither a nap fetched
	// under a `have` nor the walk to a far target uses any of them.
	TEST_F(LowMoodTest, TheFetchAndTheWalkUseNoneOfTheHours) {
		useEpisodes(1.0F);
		load({farBrooder(true)});
		const EntityID low = colonist(0.0F);
		const glm::vec2 berryAt{30.0F, 0.0F};
		world->getComponent<Memory>(low)->rememberWorldEntity(
			kLanding + berryAt, assets::AssetRegistry::Get().getDefNameId("Berry"), static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Edible))
		);
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_there"));
		ASSERT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "nap")) << "the fetch first";
		EXPECT_FALSE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value()) << "a fetch's action is no act";
		for (int tick = 0; tick < 8; ++tick) {
			world->update(1.0F);
		}
		EXPECT_FALSE(testing::isPerforming(*world->getComponent<Action>(low), "nap"));
		time->skipTime(50.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "50 game minutes napping and walking";
		EXPECT_FALSE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value());

		ecs::setPosition(*world, low, kLanding + berryAt);
		world->getComponent<Task>(low)->state = TaskState::Arrived;
		world->update(0.016F);
		ASSERT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "brood"));
		ASSERT_TRUE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value()) << "the act begins with the brood";
		time->skipTime(50.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "50 game minutes into the act, 100 from the pick";
		time->skipTime(11.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "an hour into the act, it is over";
		EXPECT_NE(heldThought(low, "test_relieved"), nullptr);
		world.reset();
	}

	// An act that has not begun within the tuning's hour of the pick is over, so a walk that neither arrives nor fails
	// holds no episode longer; and a walk that finds no way ends its episode at the decision that failure asks for. Both
	// give no relief and start the behavior's cooldown.
	TEST_F(LowMoodTest, AWalkThatNeverReachesTheActIsOver) {
		useEpisodes(1.0F);
		load({farBrooder(false)});
		const EntityID wandering = colonist(0.0F);
		const EntityID stopped = colonist(0.0F, {0.0F, 10.0F});
		const glm::vec2 berryAt{30.0F, 0.0F};
		for (const EntityID entity : {wandering, stopped}) {
			world->getComponent<Memory>(entity)->rememberWorldEntity(
				kLanding + berryAt, assets::AssetRegistry::Get().getDefNameId("Berry"), static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Edible))
			);
		}
		world->update(0.016F);
		lookNow(wandering);
		lookNow(stopped);
		world->update(0.016F);
		ASSERT_TRUE(running(wandering, "test/brood_there"));
		ASSERT_TRUE(running(stopped, "test/brood_there"));

		Task& stoppedTask = *world->getComponent<Task>(stopped);
		stoppedTask.navState = NavState::CantFindWayTo;
		world->getComponent<MovementTarget>(stopped)->active = false;
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(stopped), nullptr) << "no way to the target: over";
		EXPECT_EQ(heldThought(stopped, "test_relieved"), nullptr);
		EXPECT_NEAR(world->getComponent<MoodTendencies>(stopped)->cooldownEndsAt, time->simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 2.0);

		time->skipTime(50.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(wandering), nullptr) << "50 game minutes on the way";
		time->skipTime(11.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(wandering), nullptr) << "an hour from the pick with no act begun: over";
		EXPECT_FALSE(running(wandering, "test/brood_there"));
		EXPECT_EQ(heldThought(wandering, "test_relieved"), nullptr);
		EXPECT_NEAR(world->getComponent<MoodTendencies>(wandering)->cooldownEndsAt, time->simulationSeconds() + (4.0 * kSimulationSecondsPerGameHour), 2.0);
		world.reset();
	}

	// An <ends when> row is asked only once the act has begun, as the hours are counted: one that comes true on the walk
	// does not end the episode with relief for nothing done.
	TEST_F(LowMoodTest, AnEndIsNotAskedOnTheWalk) {
		useEpisodes(1.0F);
		load({farBrooder(false, R"(<ends when="any_need_urgent"/>)")});
		const EntityID low = colonist(0.0F);
		const glm::vec2 berryAt{30.0F, 0.0F};
		world->getComponent<Memory>(low)->rememberWorldEntity(
			kLanding + berryAt, assets::AssetRegistry::Get().getDefNameId("Berry"), static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Edible))
		);
		for (Need& need : world->getComponent<NeedsComponent>(low)->all()) {
			need.value = 100.0F;
		}
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_there"));
		Need& thirst = world->getComponent<NeedsComponent>(low)->get("thirst");
		thirst.value = thirst.urgentThreshold - 1.0F;
		for (int tick = 0; tick < 5; ++tick) {
			world->update(0.6F);
		}
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "urgent on the walk, and not asked";
		ecs::setPosition(*world, low, kLanding + berryAt);
		world->getComponent<Task>(low)->state = TaskState::Arrived;
		world->update(0.016F);
		ASSERT_TRUE(world->getComponent<LowMoodEpisode>(low)->actStartedAt.has_value());
		world->update(0.6F);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "asked once the act began, it ends";
		EXPECT_NE(heldThought(low, "test_relieved"), nullptr);
		world.reset();
	}

	// An <ends when> row is asked once the episode has begun, so one already true at the pick does not stop it before it
	// starts; it then ends the run with its relief. any_need_urgent reads the urgent level, and the need here is not
	// critical, so no critical need took him.
	TEST_F(LowMoodTest, AnEpisodeEndsWhenAnEndItNamesComes) {
		useEpisodes(1.0F);
		load({brooder(R"(<ends after="task"/><ends when="any_need_urgent"/>)")});
		const EntityID low = colonist(0.0F);
		NeedsComponent& needs = *world->getComponent<NeedsComponent>(low);
		for (Need& need : needs.all()) {
			need.value = 100.0F;
		}
		Need& thirst = needs.get("thirst");
		thirst.value = thirst.urgentThreshold - 1.0F;
		ASSERT_GT(thirst.value, thirst.criticalThreshold) << "urgent, not critical";
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_here")) << "an end true at the pick does not stop it before it begins";
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "asked once begun, the urgent need ends it";
		EXPECT_FALSE(running(low, "test/brood_here"));
		EXPECT_NE(heldThought(low, "test_relieved"), nullptr) << "it reached its own end, so its relief";
		world.reset();
	}

	// An episode's <ends when> rows are asked at most once a game minute, so what they read costs that and no more.
	TEST_F(LowMoodTest, AnEndIsAskedAtMostOnceAGameMinute) {
		useEpisodes(1.0F);
		load({brooder(R"(<ends after="task"/><ends when="any_need_urgent"/>)")});
		const EntityID low = colonist(0.0F);
		NeedsComponent& needs = *world->getComponent<NeedsComponent>(low);
		for (Need& need : needs.all()) {
			need.value = 100.0F;
		}
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_here"));
		world->update(0.6F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "asked, and no need is urgent";
		Need& thirst = world->getComponent<NeedsComponent>(low)->get("thirst");
		thirst.value = thirst.urgentThreshold - 1.0F;
		world->update(0.6F);
		EXPECT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "0.6 game minutes since it was asked";
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "a game minute on, it is asked again";
		world.reset();
	}

	// An end that comes while an action that cannot be interrupted runs ends the episode at once, with its relief; the
	// action runs on, and when it ends no further step of the chain starts.
	TEST_F(LowMoodTest, AnEndDuringAnUninterruptableActionStartsNoFurtherStep) {
		useEpisodes(1.0F);
		load({{"nap", R"(<behavior id="nap" label="Napping"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><effect chain="nap_then_sigh"/><ends after="task"/>
  <ends when="any_need_urgent"/><relief amount="small" thought="test_relieved"/></lowMood>
  <chain id="nap_then_sigh"><do action="nap"/><think thought="test_out" to="self"/></chain></behavior>)"}});
		const EntityID low = colonist(0.0F);
		NeedsComponent& needs = *world->getComponent<NeedsComponent>(low);
		for (Need& need : needs.all()) {
			need.value = 100.0F;
		}
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/nap_then_sigh"));
		ASSERT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "nap"));
		Need& thirst = world->getComponent<NeedsComponent>(low)->get("thirst");
		thirst.value = thirst.urgentThreshold - 1.0F;
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "the end ends the episode at once";
		EXPECT_NE(heldThought(low, "test_relieved"), nullptr);
		EXPECT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "nap")) << "the nap cannot be interrupted";
		for (int tick = 0; tick < 40; ++tick) {
			world->update(0.6F);
		}
		EXPECT_FALSE(testing::isPerforming(*world->getComponent<Action>(low), "nap"));
		EXPECT_FALSE(running(low, "test/nap_then_sigh")) << "his task left the chain";
		EXPECT_EQ(thoughtsOf(low, "test_out"), 0U) << "no further step started";
		world.reset();
	}

	// A fact read on the drawn target reads what it means whatever its own query reads: colony_stock counts the storage
	// containers the colony knows though the target query lists none.
	TEST_F(LowMoodTest, AFactOfTheTargetReadsWhatTheFactNeeds) {
		useEpisodes(1.0F, 0.0F);
		load({
			thinker("hold", 30, "test_held"),
			thinker(
				"hoard", 10, "test_sighed", R"(<target query="berry"/><weight when="colony_stock(target) &gt; 4" multiply="100"/>)",
				R"(rampStart="100" rampFull="0")", R"(<query id="berry" pick="weighted"><from item="Berry"/><exclude fact="distance" above="10"/></query>)"
			),
		});
		const EntityID low = colonist(0.0F);
		const uint32_t berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		world->getComponent<Memory>(low)->rememberWorldEntity(
			fromLanding(2.0F, 0.0F), berry, static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Edible))
		);
		const uint16_t storageBit = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
		assets::AssetRegistry::Get().registerSyntheticDefinition("Test_LowMoodStorage", storageBit);
		const glm::vec2 shelfAt{5.0F, 5.0F};
		const EntityID	shelf = world->createEntity();
		ecs::setPosition(*world, shelf, kLanding + shelfAt);
		world->addComponent<Appearance>(shelf, Appearance{"Test_LowMoodStorage"});
		world->addComponent<Inventory>(shelf, Inventory::createForStorage());
		world->addComponent<StorageConfiguration>(shelf, StorageConfiguration{});
		addItem(*world->getComponent<Inventory>(shelf), "Berry", 5);
		const uint32_t shelfDefinition = assets::AssetRegistry::Get().getDefNameId("Test_LowMoodStorage");
		world->getComponent<Memory>(low)->rememberWorldEntity(kLanding + shelfAt, shelfDefinition, storageBit);
		world->update(0.016F);
		hours(40);
		EXPECT_GE(thoughtsOf(low, "test_sighed"), 34U) << "five berries in store: 10 x 100 against 30";
		world.reset();
	}

	// A pick an action that cannot be interrupted holds off waits for it only so long: one not started within the tuning's
	// hour is over, with no relief and the cooldown begun, and the action runs on.
	TEST_F(LowMoodTest, APickHeldOffPastItsTimeIsOver) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(low, loaded.library.findOrder("slumber_here"), placeAt({0.0F, 0.0F})), AIDecisionSystem::OrderRefusal::None);
		bool slumbering = false;
		for (int tick = 0; tick < 200 && !slumbering; ++tick) {
			world->update(0.1F);
			slumbering = testing::isPerforming(*world->getComponent<Action>(low), "slumber");
		}
		ASSERT_TRUE(slumbering);
		lookNow(low);
		world->update(0.016F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr);
		time->skipTime(50.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "it waits for the slumber 50 game minutes in";
		EXPECT_FALSE(world->getComponent<LowMoodEpisode>(low)->started);
		time->skipTime(11.0 * kSimulationSecondsPerGameMinute);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "an hour after the pick it is over";
		EXPECT_EQ(heldThought(low, "test_relieved"), nullptr);
		EXPECT_GT(world->getComponent<MoodTendencies>(low)->cooldownEndsAt, time->simulationSeconds());
		EXPECT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "slumber")) << "the slumber runs on";
		world.reset();
	}

	// Bumping (task-claims.md, Bumping). An episode's target query draws a bush a hungry colonist on a lower rung is walking
	// to, and the episode's selection takes it: his claim on it leaves his task and the index at once, his task is marked
	// with the bumper, and his next decision ends it and passes the bush over, food or not.
	TEST_F(LowMoodTest, AnEpisodeBumpsAHolderOnALowerRungAsItsChainTakesTheTarget) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const PlaceKey bush = berryBush({20.0F, 0.0F}, {hungry, low});
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		ASSERT_EQ(useHolderOf(bush), hungry);
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;

		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_bush"));
		EXPECT_EQ(useHolderOf(bush), low) << "the episode holds the bush";
		const auto onTheBush = [bush](const Claim& claim) {
			return claim.target() == ClaimTarget::worldKey(bush);
		};
		EXPECT_TRUE(std::ranges::none_of(world->getComponent<Task>(hungry)->claims, onTheBush)) << "his claim on it left his task";
		bool indexed = false;
		world->getSystem<AIDecisionSystem>().claimIndex().forEachClaim([&](const Claim& claim, const ClaimHolder& holder) {
			indexed = indexed || (holder.instanceId == walkedFor && onTheBush(claim));
		});
		EXPECT_FALSE(indexed) << "and the index";
		// The bush his walk heads for is taken, so his chain ends at its next step, or waits, marked, for his decision.
		const Task& bumped = *world->getComponent<Task>(hungry);
		EXPECT_TRUE(!bumped.isActive() || bumped.bumpedBy == low);

		world->update(0.016F);
		const Task& again = *world->getComponent<Task>(hungry);
		EXPECT_NE(again.instanceId, walkedFor) << "he decided again";
		EXPECT_EQ(again.bumpedBy, kInvalidEntity);
		EXPECT_FALSE(running(hungry, "human/fetch_food")) << "what the episode took, he passes over, food included, and he knows no other";
		EXPECT_TRUE(std::ranges::none_of(again.claims, onTheBush));
		EXPECT_EQ(useHolderOf(bush), low);
		EXPECT_TRUE(running(low, "test/brood_by_bush")) << "the episode goes on";
		world.reset();
	}

	// A bumped colonist who decides later in the same update ends his task there, through the switch path, and takes
	// other work at once: his bumped task holds nothing against a lower rung.
	TEST_F(LowMoodTest, ABumpedColonistLaterInTheUpdateEndsHisTaskThroughTheSwitchPath) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		berryBush({20.0F, 0.0F}, {hungry, low});
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;

		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_bush"));
		const Task& after = *world->getComponent<Task>(hungry);
		EXPECT_TRUE(after.isActive()) << "he decided in the same update and took other work";
		EXPECT_NE(after.instanceId, walkedFor);
		EXPECT_EQ(after.bumpedBy, kInvalidEntity);
		EXPECT_FALSE(running(hungry, "human/fetch_food"));
		world.reset();
	}

	// A colonist walking to the thing the player ordered him to loses it to an episode, and the order is cancelled, not
	// delayed: it is dropped, and nothing gives it back to him once the episode is over.
	TEST_F(LowMoodTest, AnEpisodeTakingAnOrderedColonistsTargetCancelsTheOrder) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const EntityID ordered = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const glm::vec2 bushAt{20.0F, 0.0F};
		const PlaceKey	bush = berryBush(bushAt, {ordered, low});
		hungerAt(ordered, 100.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ChainTarget target;
		target.identity = bush;
		target.position = kLanding + bushAt;
		target.goal = kLanding + bushAt;
		target.defNameId = assets::AssetRegistry::Get().getDefNameId("Test_BerryBush");
		target.claimKind = assets::ClaimKind::Use;
		target.claimTarget = ClaimTarget::worldKey(bush);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(ordered, loaded.library.findOrder("sit_by"), target), AIDecisionSystem::OrderRefusal::None);
		world->update(0.016F);
		ASSERT_TRUE(running(ordered, "sit_by_target"));
		ASSERT_EQ(useHolderOf(bush), ordered);

		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_bush"));
		EXPECT_EQ(useHolderOf(bush), low);
		for (int tick = 0; tick < 5; ++tick) {
			world->update(0.016F);
		}
		EXPECT_EQ(world->getComponent<PlayerOrder>(ordered), nullptr) << "the order is cancelled";
		EXPECT_FALSE(running(ordered, "sit_by_target"));
		world->removeComponent<LowMoodEpisode>(low);
		world->getComponent<Task>(low)->clear();
		for (int tick = 0; tick < 5; ++tick) {
			world->update(0.6F);
		}
		EXPECT_EQ(world->getComponent<PlayerOrder>(ordered), nullptr) << "and not taken up again once the bush is free";
		EXPECT_FALSE(running(ordered, "sit_by_target"));
		world.reset();
	}

	// A holder who has walked to the target and begun his work there is not bumped, though the bumper decides before him
	// in the same update: the target is passed over as taken.
	TEST_F(LowMoodTest, AHolderWhoReachedTheTargetByWalkingIsNotBumped) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		world->registerSystem<MovementSystem>();
		world->registerSystem<PhysicsSystem>();
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const EntityID hungry = colonist(80.0F, {18.0F, 0.0F});
		const PlaceKey bush = berryBush({20.0F, 0.0F}, {hungry, low});
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;
		bool working = false;
		for (int tick = 0; tick < 100 && !working; ++tick) {
			world->update(0.05F);
			working = world->getComponent<Task>(hungry)->state == TaskState::Arrived && world->getComponent<Action>(hungry)->isActive();
		}
		ASSERT_TRUE(working) << "he walked there and began " << world::offset(kLanding, world->getComponent<ecs::Location>(hungry)->point).x << " state "
							 << static_cast<int>(world->getComponent<Task>(hungry)->state) << " "
							 << world->getComponent<MovementTarget>(hungry)->active << " " << world->getComponent<Task>(hungry)->reason;

		lookNow(low);
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "the bush is his, at work there";
		EXPECT_EQ(useHolderOf(bush), hungry);
		EXPECT_EQ(world->getComponent<Task>(hungry)->instanceId, walkedFor);
		EXPECT_EQ(world->getComponent<Task>(hungry)->bumpedBy, kInvalidEntity);
		world.reset();
	}

	// A chain on a bumping rung takes a target a later leg's query finds as its selection does: sulking first, then
	// finding the bush a hungry colonist walks to, the episode takes it from him.
	TEST_F(LowMoodTest, ALaterLegOfABumpingChainBumpsAsItsSelectionDoes) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({sulkThenBushBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const PlaceKey bush = berryBush({20.0F, 0.0F}, {hungry, low});
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/sulk_then_brood"));
		ASSERT_EQ(useHolderOf(bush), hungry) << "sulking, he claims nothing";
		for (int tick = 0; tick < 40 && useHolderOf(bush) != low; ++tick) {
			// Nothing moves in this world, so the hungry colonist never reaches the bush.
			world->update(1.0F);
		}
		EXPECT_EQ(useHolderOf(bush), low) << "the later leg's query found the bush and took it";
		EXPECT_EQ(world->getComponent<Task>(hungry)->bumpedBy, low);
		world.reset();
	}

	// A source whose count the world does not hold (a remembered pile that is gone) is short of nothing as a bumping reading
	// reads it, so the episode shares it with the hungry colonist and bumps nobody.
	TEST_F(LowMoodTest, ASourceOfUnknownCountIsSharedAndBumpsNobody) {
		useEpisodes(1.0F);
		load({pileBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const uint32_t berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		const glm::vec2 pileAt{20.0F, 0.0F};
		for (const EntityID entity : {hungry, low}) {
			world->getComponent<Memory>(entity)->rememberWorldEntity(
				kLanding + pileAt, berry,
				static_cast<uint16_t>(
					(1U << static_cast<unsigned>(assets::CapabilityType::Carryable)) | (1U << static_cast<unsigned>(assets::CapabilityType::Edible))
				)
			);
		}
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_pile"));
		EXPECT_EQ(world->getComponent<Task>(hungry)->bumpedBy, kInvalidEntity);
		EXPECT_TRUE(running(hungry, "human/fetch_food"));
		const ClaimTarget pile = ClaimTarget::worldKey(placeKey(kLanding + pileAt, berry));
		EXPECT_EQ(world->getSystem<AIDecisionSystem>().claimIndex().sourceClaimed(pile, berry, {}), 3U)
			<< "both hold their share: his meal of two, from 40 to 95, and the brooder's one";
		world.reset();
	}

	// A holder on the episode's own rung or a higher one keeps his target: another episode's claim, and a critical need's,
	// are passed over as any claim is. Two episodes rolled in one update: the first bumps the hungry colonist, and the
	// second, finding the bush the first's, draws nothing.
	TEST_F(LowMoodTest, TwoEpisodesInOneUpdateBumpOnceAndPassOverTheSameAndAHigherRung) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID starving = colonist(80.0F, {-10.0F, 0.0F});
		const EntityID first = colonist(0.0F, {0.0F, 5.0F});
		const EntityID second = colonist(0.0F, {0.0F, -5.0F});
		const PlaceKey bush = berryBush({20.0F, 0.0F}, {hungry, first, second});
		const PlaceKey farBush = berryBush({-20.0F, 0.0F}, {starving, first, second});
		hungerAt(hungry, 40.0F);
		hungerAt(starving, 5.0F);
		hungerAt(first, 100.0F);
		hungerAt(second, 100.0F);
		world->update(0.016F);
		ASSERT_EQ(useHolderOf(bush), hungry);
		ASSERT_EQ(useHolderOf(farBush), starving) << "a critical need, on a rung above the episode's";
		const uint64_t starvingFor = world->getComponent<Task>(starving)->instanceId;

		lookNow(first);
		lookNow(second);
		world->update(0.016F);
		EXPECT_TRUE(running(first, "test/brood_by_bush"));
		EXPECT_EQ(useHolderOf(bush), first) << "the first bumped the hungry colonist";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(second), nullptr) << "the second drew nothing: one bush is the first's, the other a critical need's";
		EXPECT_EQ(useHolderOf(farBush), starving);
		EXPECT_EQ(world->getComponent<Task>(starving)->instanceId, starvingFor) << "the critical need is untouched";
		world.reset();
	}

	// A holder whose work at the target has begun is not bumped: the target is passed over as taken.
	TEST_F(LowMoodTest, AHolderAtWorkOnTheTargetIsNotBumped) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const glm::vec2 bushAt{20.0F, 0.0F};
		const PlaceKey	bush = berryBush(bushAt, {hungry, low});
		hungerAt(hungry, 40.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;
		ecs::setPosition(*world, hungry, kLanding + bushAt);
		world->getComponent<Task>(hungry)->state = TaskState::Arrived;

		lookNow(low);
		world->update(0.016F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "the bush is his, at work there";
		EXPECT_EQ(useHolderOf(bush), hungry);
		EXPECT_EQ(world->getComponent<Task>(hungry)->instanceId, walkedFor);
		world.reset();
	}

	// A use a holder it may not bump keeps is not freed by bumping the rest of its holders: a pick a meal held off is
	// selected only after a gatherer began at the bush and a hungry colonist followed, and it bumps nobody.
	TEST_F(LowMoodTest, AUseAHolderItMayNotBumpStillHoldsBumpsNobody) {
		useEpisodes(1.0F);
		registerBerryBush();
		load({bushBrooder()});
		const glm::vec2 bushAt{20.0F, 0.0F};
		const EntityID	eating = colonist(0.0F, {0.0F, 5.0F});
		const EntityID	working = colonist(80.0F, {10.0F, 0.0F});
		const EntityID	hungry = colonist(80.0F, {50.0F, 0.0F});
		berryBush(bushAt, {eating, working, hungry});
		hungerAt(eating, 40.0F);
		hungerAt(working, 100.0F);
		hungerAt(hungry, 100.0F);
		addItem(*world->getComponent<Inventory>(eating), "Berry", 1);
		addItem(*world->getComponent<Inventory>(hungry), "Berry", 1);
		world->update(0.016F);
		ASSERT_TRUE(running(eating, "human/eat_a_meal"));
		ASSERT_FALSE(world->getComponent<Action>(eating)->interruptable);
		ASSERT_TRUE(running(working, "human/gather_food"));

		lookNow(eating);
		world->update(0.016F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(eating), nullptr) << "picked, held off by the meal";
		// He reaches the bush and begins gathering, and a hungry colonist, whom idle gathering only holds food against,
		// follows.
		ecs::setPosition(*world, working, kLanding + bushAt);
		world->getComponent<Task>(working)->state = TaskState::Arrived;
		world->update(0.016F);
		ASSERT_TRUE(world->getComponent<Action>(working)->isActive());
		removeItem(*world->getComponent<Inventory>(hungry), "Berry", 1);
		hungerAt(hungry, 40.0F);
		for (int tick = 0; tick < 10 && !running(hungry, "human/fetch_food"); ++tick) {
			world->update(0.1F);
		}
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;

		// The meal over, the episode is selected while the one at work keeps the bush, and it bumps nobody.
		for (int tick = 0; tick < 100 && world->getComponent<LowMoodEpisode>(eating) != nullptr &&
						   !running(eating, "test/brood_by_bush");
			 ++tick) {
			world->update(0.1F);
		}
		ASSERT_TRUE(world->getComponent<Action>(working)->isActive()) << "still at work when the episode was selected";
		EXPECT_EQ(world->getComponent<Task>(hungry)->bumpedBy, kInvalidEntity);
		EXPECT_EQ(world->getComponent<Task>(hungry)->instanceId, walkedFor);
		world.reset();
	}

	// A holder is bumped whole: a hungry colonist whose meal of two takes both berries in a store gives way to an episode
	// wanting one, though one is still there for him. His walk finds the store not taken and runs on, and his option is
	// offered again with the same store, so it is his bumped task alone that his next decision ends; he then takes the
	// berry left.
	TEST_F(LowMoodTest, AHolderBumpedFromAStoreStillHoldingSomeStartsAgainAtHisDecision) {
		useEpisodes(1.0F);
		load({storeBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const EntityID store = berryStore({39.9F, 5.0F}, 2, {hungry, low});
		hungerAt(hungry, 15.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const ClaimTarget stored = ClaimTarget::entity(static_cast<uint64_t>(store));
		const uint32_t	  berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().claimIndex().sourceClaimed(stored, berry, {}), 2U) << "a meal of two";
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;

		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_store"));
		ASSERT_EQ(world->getComponent<Task>(hungry)->bumpedBy, low) << "his walk runs on, the store not taken from him";
		ASSERT_EQ(world->getComponent<Task>(hungry)->instanceId, walkedFor);

		world->update(0.016F);
		const Task& again = *world->getComponent<Task>(hungry);
		EXPECT_NE(again.instanceId, walkedFor) << "his decision ended the bumped task";
		EXPECT_EQ(again.bumpedBy, kInvalidEntity);
		EXPECT_TRUE(running(hungry, "human/fetch_food"));
		EXPECT_EQ(world->getSystem<AIDecisionSystem>().claimIndex().sourceClaimed(stored, berry, {}), 2U) << "the episode's one and the one left";
		world.reset();
	}

	// A bumped holder who reaches the source and begins taking before he decides is not kept at it by the action: it began
	// after the bump, on a share no longer his, and his decision ends it with the task.
	TEST_F(LowMoodTest, AnActionBegunAfterTheBumpDoesNotKeepTheBumpedTask) {
		useEpisodes(1.0F);
		load({storeBrooder()});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const glm::vec2 storeAt{39.9F, 5.0F};
		berryStore(storeAt, 2, {hungry, low});
		hungerAt(hungry, 15.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		const uint64_t walkedFor = world->getComponent<Task>(hungry)->instanceId;

		// He stands at the store, still walking, when the episode bumps him; the chain runner then has him arrive and
		// begin the withdraw, an action that cannot be interrupted.
		ecs::setPosition(*world, hungry, kLanding + storeAt);
		lookNow(low);
		world->update(0.016F);
		ASSERT_EQ(world->getComponent<Task>(hungry)->bumpedBy, low);
		ASSERT_TRUE(world->getComponent<Action>(hungry)->isActive());
		ASSERT_FALSE(world->getComponent<Action>(hungry)->interruptable);

		world->update(0.016F);
		EXPECT_NE(world->getComponent<Task>(hungry)->instanceId, walkedFor);
		EXPECT_EQ(world->getComponent<Task>(hungry)->bumpedBy, kInvalidEntity) << "the decision acted on the bump";
		world.reset();
	}

	// A share is taken back only when the bumpable shares cover what the source falls short by: a store emptied while the
	// pick waited bumps nobody.
	TEST_F(LowMoodTest, AShortfallTheBumpableSharesCannotCoverBumpsNobody) {
		useEpisodes(1.0F);
		load({storeBrooder()});
		const EntityID eating = colonist(0.0F, {0.0F, 5.0F});
		const EntityID hungry = colonist(80.0F, {10.0F, 0.0F});
		const EntityID store = berryStore({39.9F, 5.0F}, 2, {eating, hungry});
		hungerAt(eating, 40.0F);
		hungerAt(hungry, 40.0F);
		addItem(*world->getComponent<Inventory>(eating), "Berry", 1);
		world->update(0.016F);
		ASSERT_TRUE(running(eating, "human/eat_a_meal"));
		ASSERT_TRUE(running(hungry, "human/fetch_food"));
		lookNow(eating);
		world->update(0.016F);
		ASSERT_NE(world->getComponent<LowMoodEpisode>(eating), nullptr) << "picked, held off by the meal";

		removeItem(*world->getComponent<Inventory>(store), "Berry", 2);
		bool bumped = false;
		for (int tick = 0; tick < 100 && world->getComponent<LowMoodEpisode>(eating) != nullptr && !running(eating, "test/brood_by_store"); ++tick) {
			world->update(0.1F);
			bumped = bumped || world->getComponent<Task>(hungry)->bumpedBy != kInvalidEntity;
		}
		EXPECT_FALSE(bumped) << "one share cannot cover a store with none";
		world.reset();
	}

	// A share of a source is taken back only as far as the source falls short: two hungry colonists claim the three berries
	// in a store, a meal of two and the one left, and the episode's one takes the later of the two claims, the lowest
	// ranked, alone.
	TEST_F(LowMoodTest, AShareOfASourceIsBumpedFromTheLowestRankedLatestHolderOnly) {
		useEpisodes(1.0F);
		load({storeBrooder()});
		const EntityID earlier = colonist(80.0F, {10.0F, 0.0F});
		const EntityID later = colonist(80.0F, {-10.0F, 0.0F});
		const EntityID low = colonist(0.0F, {0.0F, 5.0F});
		const EntityID store = berryStore({20.0F, 5.0F}, 3, {earlier, later, low});
		hungerAt(earlier, 40.0F);
		hungerAt(later, 100.0F);
		hungerAt(low, 100.0F);
		world->update(0.016F);
		ASSERT_TRUE(running(earlier, "human/fetch_food"));
		hungerAt(later, 40.0F);
		requestDecision(*world->getComponent<Task>(later));
		world->update(0.016F);
		ASSERT_TRUE(running(later, "human/fetch_food"));
		const ClaimTarget stored = ClaimTarget::entity(static_cast<uint64_t>(store));
		const uint32_t	  berry = assets::AssetRegistry::Get().getDefNameId("Berry");
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().claimIndex().sourceClaimed(stored, berry, {}), 3U) << "all three berries claimed";
		const uint64_t earlierFor = world->getComponent<Task>(earlier)->instanceId;
		const uint64_t laterFor = world->getComponent<Task>(later)->instanceId;

		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_store"));
		EXPECT_TRUE(indexHolds(earlierFor)) << "the earlier claim still fits beside the episode's";
		EXPECT_EQ(world->getComponent<Task>(earlier)->instanceId, earlierFor);
		EXPECT_FALSE(indexHolds(laterFor)) << "the later one was taken back";
		EXPECT_FALSE(world->getComponent<Task>(later)->isActive());
		EXPECT_EQ(world->getSystem<AIDecisionSystem>().claimIndex().sourceClaimed(stored, berry, {}), 3U) << "the store is claimed no further than it holds";
		world.reset();
	}

	// No episode wakes a sleeper: the hourly look while his action is an asleep one records his mood and rolls nothing, and
	// once he is up he rolls.
	TEST_F(LowMoodTest, NoRollWhileHeSleeps) {
		useEpisodes(1.0F);
		load({kSulk});
		const EntityID low = colonist(0.0F);
		world->update(0.016F);
		auto& decisions = world->getSystem<AIDecisionSystem>();
		ASSERT_EQ(decisions.issueOrder(low, loaded.library.findOrder("doze_here"), placeAt({0.0F, 0.0F})), AIDecisionSystem::OrderRefusal::None);
		bool dozing = false;
		for (int tick = 0; tick < 200 && !dozing; ++tick) {
			world->update(0.1F);
			dozing = testing::isPerforming(*world->getComponent<Action>(low), "doze");
		}
		ASSERT_TRUE(dozing);
		ASSERT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		lookNow(low);
		const double lookedBefore = world->getComponent<MoodTendencies>(low)->lookedAt;
		world->update(0.016F);
		EXPECT_GT(world->getComponent<MoodTendencies>(low)->lookedAt, lookedBefore) << "he was looked at";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr) << "asleep, he rolls nothing";
		EXPECT_TRUE(testing::isPerforming(*world->getComponent<Action>(low), "doze")) << "and sleeps on";
		for (int tick = 0; tick < 400 && testing::isPerforming(*world->getComponent<Action>(low), "doze"); ++tick) {
			world->update(0.1F);
		}
		ASSERT_FALSE(testing::isPerforming(*world->getComponent<Action>(low), "doze"));
		lookNow(low);
		world->update(0.016F);
		EXPECT_NE(world->getComponent<LowMoodEpisode>(low), nullptr) << "awake, he rolls";
		world.reset();
	}

	// The pick gives his announcement, about the target his episode drew, with the mood cause of the moment kept on it for
	// the Log; and his label names that target, a storage container by the food it holds, on his card and his task line.
	TEST_F(LowMoodTest, AnEpisodeIsAnnouncedAboutItsTargetWithHisMoodCause) {
		useEpisodes(1.0F);
		load({storeBrooder("Brooding by the {target}")});
		const EntityID low = colonist(0.0F);
		berryStore({6.0F, 0.0F}, 5, {low});
		const NeedsComponent& needs = *world->getComponent<NeedsComponent>(low);
		uint8_t				  hunger = 0;
		while (hunger < needs.all().size() && needs.nameOf(hunger) != "hunger") {
			++hunger;
		}
		ASSERT_LT(hunger, needs.all().size());
		world->getComponent<Mood>(low)->cause = {.kind = MoodCauseKind::Need, .needSlot = hunger};
		world->update(0.016F);
		lookNow(low);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/brood_by_store"));

		ASSERT_EQ(thoughtsOf(low, "test_announced"), 1U);
		const Thoughts& thoughts = *world->getComponent<Thoughts>(low);
		const auto		announced = std::ranges::find(thoughts.record, thoughtTypes->type("test_announced"), &Thought::eventType);
		ASSERT_NE(announced, thoughts.record.end());
		EXPECT_EQ(announced->subject, ThoughtSubject::aboutKind(assets::AssetRegistry::Get().getDefNameId("Berry")))
			<< "about the target his episode drew: the food the storage container holds, as his label names it";
		ASSERT_TRUE(announced->moodCause.has_value());
		EXPECT_EQ(thoughts.causeNames[*announced->moodCause], "Hunger") << "what set it off";

		EXPECT_EQ(world->getComponent<Task>(low)->reason, "Brooding by the Berry") << "his task line names the food the storage container holds";
		const std::string* card = world->getSystem<AIDecisionSystem>().lowMoodCardOf(*world->getComponent<Task>(low));
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Having a moment") << "his card names none, whatever the target is called";

		world.reset();
	}

	// Asked for again and again between two updates, an episode draws its target anew each time.
	TEST_F(LowMoodTest, EpisodesAskedForAtOneMomentDrawTheirOwnTargets) {
		useEpisodes(1.0F);
		load({thinker(
			"glare", 10, "test_sighed", R"(<target query="someone"/>)", R"(rampStart="100" rampFull="0")",
			R"(<query id="someone" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="20"/></query>)"
		)});
		const EntityID low = colonist(80.0F);
		for (const auto& [name, at] : {std::pair{"Ann", glm::vec2{2.0F, 0.0F}}, {"Ben", {0.0F, 2.0F}}, {"Cat", {-2.0F, 0.0F}}, {"Dan", {0.0F, -2.0F}}}) {
			listener(name, at, low);
		}
		world->update(0.016F);
		for (int asked = 0; asked < 12; ++asked) {
			ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/glare", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		}
		EXPECT_GE(world->getComponent<Thoughts>(low)->subjectNames.size(), 3U) << "of four as likely";
		world.reset();
	}

	// A colonist drawn as the target is named in the label as the pick found him, and stays named if he dies mid-episode.
	TEST_F(LowMoodTest, ATargetWhoDiesMidEpisodeKeepsHisNameInTheLabel) {
		useEpisodes(1.0F);
		load({{"glare", R"(<behavior id="glare" label="Glaring at {target}"><lowMood )" + kSpoken + R"( base="10" cooldownHours="4"><target query="someone"/>
  <effect chain="glare_at"/><ends after="task"/><relief amount="none"/></lowMood>
  <chain id="glare_at"><go to="target"/><do action="brood"/></chain>
  <query id="someone" pick="weighted"><from kind="colonist"/><exclude fact="distance" above="20"/></query></behavior>)"}});
		const EntityID low = colonist(0.0F);
		const EntityID rin = colonist(80.0F, {6.0F, 0.0F});
		world->addComponent<Colonist>(rin, Colonist{.name = "Rin"});
		world->getComponent<Appearance>(rin)->defName = std::string(kHumanDefinition);
		const uint32_t human = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
		world->getComponent<Memory>(low)->rememberDynamicEntity(MoverName(rin), human, fromLanding(6.0F, 0.0F), time->simulationSeconds());
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/glare", rin), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/glare_at"));
		EXPECT_EQ(world->getComponent<Task>(low)->reason, "Glaring at Rin");

		world->destroyEntity(rin);
		const LowMoodEpisode* held = world->getComponent<LowMoodEpisode>(low);
		ASSERT_NE(held, nullptr);
		ASSERT_NE(held->targetName, nullptr);
		EXPECT_EQ(*held->targetName, "Rin") << "read at the pick, not looked up again";
		world.reset();
	}

	// A behavior in bursts runs its chain again in the one task while fewer than its count have landed: the thought it gives grows in
	// place by each burst's share (-6 over 6 bursts, -1 a burst), held as one Log entry that counts the bursts behind it, and
	// its whole relief (medium, +8) comes with the last. Each burst begins at its act, the time the marker flashes from;
	// the episode's toast is raised once, at the first.
	TEST_F(LowMoodTest, ABehaviorInBurstsRunsItsChainUntilItsCountHasLanded) {
		useEpisodes(1.0F);
		load({ranter("6")});
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		int			   toasts = 0;
		world->getSystem<ActionSystem>().setEpisodeActCallback([&toasts](EntityID) { ++toasts; });
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		world->update(0.016F);
		ASSERT_TRUE(running(low, "test/rant_at"));
		const uint64_t		instance = world->getComponent<Task>(low)->instanceId;
		std::vector<float>	stings;
		std::vector<double> burstsBegan;
		throughEpisode(low, [&](const LowMoodEpisode& episode) {
			if (episode.landed > stings.size()) {
				const Thought* ranted = heldThought(rin, "test_ranted_at");
				stings.push_back(ranted != nullptr ? ranted->moodEffect->amount : 0.0F);
				if (episode.landed < episode.bursts) {
					EXPECT_EQ(world->getComponent<Task>(low)->instanceId, instance) << "one task, its chain run again";
				}
			}
			if (episode.burstBeganAt.has_value() && (burstsBegan.empty() || burstsBegan.back() != *episode.burstBeganAt)) {
				burstsBegan.push_back(*episode.burstBeganAt);
			}
		});
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		EXPECT_EQ(stings, (std::vector<float>{-1.0F, -2.0F, -3.0F, -4.0F, -5.0F, -6.0F}));
		EXPECT_EQ(burstsBegan.size(), 6U) << "each burst begins once, at its act";
		EXPECT_EQ(toasts, 1) << "one toast across the bursts";
		EXPECT_EQ(thoughtsOf(rin, "test_ranted_at"), 1U) << "one Log entry";
		const Thought* ranted = heldThought(rin, "test_ranted_at");
		ASSERT_NE(ranted, nullptr);
		EXPECT_EQ(ranted->burstsHeard, 6U);
		EXPECT_EQ(ranted->count, 1U);
		const Thought* relief = heldThought(low, "test_relieved");
		ASSERT_NE(relief, nullptr);
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 8.0F);
		world.reset();
	}

	// An episode in bursts gives relief for the bursts that landed however it ended: three of six landed before his listener
	// died gives half the medium relief, +4; five of six rounds +6.7 to +7, one of six +1.3 to +1; none landed gives none.
	TEST_F(LowMoodTest, AnEpisodeInBurstsGivesReliefForTheBurstsThatLanded) {
		useEpisodes(1.0F);
		const auto reliefAfter = [&](uint32_t landedBeforeDeath) -> std::optional<float> {
			start(kSeed);
			load({ranter("6")});
			const EntityID low = colonist(0.0F);
			const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
			world->update(0.016F);
			EXPECT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
			for (int update = 0; update < 400; ++update) {
				const auto* episode = world->getComponent<LowMoodEpisode>(low);
				if (episode == nullptr) {
					break;
				}
				const bool dies = episode->landed == landedBeforeDeath && world->isAlive(rin);
				if (dies) {
					world->destroyEntity(rin);
				}
				world->update(0.5F);
			}
			EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
			const Thought* relief = heldThought(low, "test_relieved");
			return relief != nullptr ? std::optional<float>(relief->moodEffect->amount) : std::nullopt;
		};
		EXPECT_EQ(reliefAfter(3), std::optional<float>(4.0F)) << "half the bursts, half the relief";
		EXPECT_EQ(reliefAfter(5), std::optional<float>(7.0F)) << "40 / 6 rounds to 7";
		EXPECT_EQ(reliefAfter(1), std::optional<float>(1.0F)) << "8 / 6 rounds to 1";
		EXPECT_EQ(reliefAfter(0), std::nullopt) << "nothing landed, no relief";
		world.reset();
	}

	// A relief whose label names someone, after bursts, names whom he got most off his chest to: Rin with two of three; on
	// two each, Tom, who had the latest. A relief whose label names nobody is about nobody.
	TEST_F(LowMoodTest, ABurstsReliefNamesWhoReceivedTheMostOfThemTheLatestOnATie) {
		useEpisodes(1.0F);
		const auto reliefSubject = [&](const std::string& count, uint32_t rinsBursts, const char* relief) -> std::pair<ThoughtSubject, std::array<EntityID, 2>> {
			start(kSeed);
			std::pair<std::string, std::string> behavior =
				ranter(count, R"(<go query="someone"/><do action="rant"/><think thought="test_ranted_at" to="target"/>)");
			behavior.second.replace(behavior.second.find("test_relieved"), std::string("test_relieved").size(), relief);
			load({behavior});
			const EntityID low = colonist(0.0F);
			const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
			const EntityID tom = colonist(80.0F, {-0.5F, 0.0F});
			world->addComponent<Colonist>(tom, Colonist{.name = "Tom"});
			world->getComponent<Appearance>(tom)->defName = std::string(kHumanDefinition);
			world->update(0.016F);
			EXPECT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
			bool turned = false;
			throughEpisode(low, [&](const LowMoodEpisode& episode) {
				// As her last burst is under way (its next is drawn in the update it lands), Rin walks off past his 20 m,
				// unseen, and Tom, beside him, is seen.
				if (episode.landed + 1 == rinsBursts && episode.runActed && !turned) {
					turned = true;
					ecs::setPosition(*world, rin, fromLanding(100.0F, 0.0F));
					const uint32_t human = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
					world->getComponent<Memory>(low)->rememberDynamicEntity(MoverName(tom), human, fromLanding(-0.5F, 0.0F), time->simulationSeconds());
				}
			});
			EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
			const Thought* given = heldThought(low, relief);
			EXPECT_NE(given, nullptr);
			return {given != nullptr ? given->subject : ThoughtSubject::aboutNothing(), {rin, tom}};
		};
		const auto [mostlyRin, rinAndTom] = reliefSubject("3", 2, "test_relieved_about");
		EXPECT_EQ(mostlyRin, ThoughtSubject::aboutEntity(rinAndTom[0])) << "two of three to Rin";
		const auto [tied, tiedPair] = reliefSubject("4", 2, "test_relieved_about");
		EXPECT_EQ(tied, ThoughtSubject::aboutEntity(tiedPair[1])) << "two each, Tom had the latest";
		const auto [plain, plainPair] = reliefSubject("4", 2, "test_relieved");
		EXPECT_EQ(plain, ThoughtSubject::aboutNothing()) << "\"Felt better\" names nobody";
		world.reset();
	}

	// Witnesses each receive a burst's thought as they see it: the episode counts the burst once, and each receiver by how
	// many he heard; a colonist who sees it from the second burst on holds two of the three bursts' share.
	TEST_F(LowMoodTest, ABurstToWitnessesLandsOnceAndCountsEachReceiver) {
		useEpisodes(1.0F);
		load({ranter("3", kRantToWitnesses)});
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		const EntityID tom = listener("Tom", {0.0F, 3.0F}, low);
		const EntityID late = listener("Ada", {400.0F, 0.0F}, low);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		for (int update = 0; update < 400; ++update) {
			const auto* episode = world->getComponent<LowMoodEpisode>(low);
			if (episode == nullptr) {
				break;
			}
			const bool arrives = episode->landed == 1 && world::offset(kLanding, world->getComponent<ecs::Location>(late)->point).x > 100.0F;
			if (arrives) {
				ecs::setPosition(*world, late, fromLanding(-3.0F, 0.0F));
			}
			if (episode->landed == 3) {
				EXPECT_EQ(episode->heardBy(rin), 3U);
				EXPECT_EQ(episode->heardBy(tom), 3U);
				EXPECT_EQ(episode->heardBy(late), 2U);
				EXPECT_EQ(episode->receivers.size(), 3U) << "he is no receiver of his own";
			}
			world->update(0.5F);
		}
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		ASSERT_NE(heldThought(tom, "test_ranted_at"), nullptr);
		EXPECT_FLOAT_EQ(heldThought(tom, "test_ranted_at")->moodEffect->amount, -6.0F);
		ASSERT_NE(heldThought(late, "test_ranted_at"), nullptr);
		EXPECT_FLOAT_EQ(heldThought(late, "test_ranted_at")->moodEffect->amount, -4.0F) << "two of three bursts";
		EXPECT_FLOAT_EQ(heldThought(low, "test_relieved")->moodEffect->amount, 8.0F) << "three bursts landed";
		world.reset();
	}

	// A run lands once and each receiver hears it once, however many of its steps give a thought: here one to Rin as its
	// target, one to each who sees it (Rin among them), and one through a chain it runs, so Rin's sting grows by one
	// burst's share a run. A thought given under a fetch, which readies the act, lands nothing and counts nobody.
	TEST_F(LowMoodTest, ARunLandsOnceAndEachReceiverHearsItOnce) {
		useEpisodes(1.0F);
		load({ranter(
			"3",
			R"(<have capability="edible" fetch="grumble_first"/><go to="target"/><do action="rant"/><think thought="test_ranted_at" to="target"/>)"
			R"(<think thought="test_ranted_at" to="witnesses"/><run chain="rant_again"/>)",
			"1",
			R"(<chain id="grumble_first"><think thought="test_sighed" to="target"/><do action="nap"/></chain>)"
			R"(<chain id="rant_again"><think thought="test_ranted_at" to="target"/></chain>)"
		)});
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		world->update(0.016F);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		bool			   sawFetch = false;
		std::vector<float> stings;
		throughEpisode(low, [&](const LowMoodEpisode& episode) {
			if (!sawFetch && testing::isPerforming(*world->getComponent<Action>(low), "nap")) {
				sawFetch = true;
				EXPECT_EQ(thoughtsOf(rin, "test_sighed"), 1U) << "the fetch's thought was given";
				EXPECT_EQ(episode.landed, 0U) << "a fetch's thought lands nothing";
				EXPECT_TRUE(episode.receivers.empty());
			}
			if (episode.landed > stings.size()) {
				EXPECT_EQ(episode.landed, stings.size() + 1) << "one landing a run";
				EXPECT_EQ(episode.heardBy(rin), episode.landed) << "Rin hears each run once";
				const Thought* ranted = heldThought(rin, "test_ranted_at");
				stings.push_back(ranted != nullptr ? ranted->moodEffect->amount : 0.0F);
			}
		});
		EXPECT_TRUE(sawFetch);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		EXPECT_EQ(stings, (std::vector<float>{-2.0F, -4.0F, -6.0F}));
		world.reset();
	}

	// Bursts are bounded: an action starts at most once an update, so however short the act no two bursts land in one
	// update; and a run whose every act is skipped by its `when` ends the chain once it has landed, with the relief for
	// what landed, rather than land again with no act, no clock, and no end.
	TEST_F(LowMoodTest, BurstsLandAtMostOneAnUpdateAndARunWithNoActEndsTheChain) {
		useEpisodes(1.0F);
		const auto run = [&](const std::string& steps, uint32_t& landed, uint32_t& mostInAnUpdate) -> std::optional<float> {
			start(kSeed);
			load({ranter("5", steps)});
			const EntityID low = colonist(0.0F);
			const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
			world->update(0.016F);
			EXPECT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
			landed = 0;
			mostInAnUpdate = 0;
			throughEpisode(low, [&](const LowMoodEpisode& episode) {
				mostInAnUpdate = std::max(mostInAnUpdate, episode.landed - landed);
				landed = episode.landed;
			});
			EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
			const Thought* relief = heldThought(low, "test_relieved");
			return relief != nullptr ? std::optional<float>(relief->moodEffect->amount) : std::nullopt;
		};
		uint32_t landed = 0;
		uint32_t mostInAnUpdate = 0;
		EXPECT_EQ(run(R"(<go to="target"/><do action="blurt"/><think thought="test_ranted_at" to="target"/>)", landed, mostInAnUpdate), std::optional<float>(8.0F));
		EXPECT_EQ(landed, 5U);
		EXPECT_EQ(mostInAnUpdate, 1U) << "instant bursts, one an update";
		EXPECT_EQ(
			run(R"(<go to="target"/><do action="rant" when="need(hunger) &lt; 0"/><think thought="test_ranted_at" to="target"/>)", landed, mostInAnUpdate),
			std::optional<float>(2.0F)
		) << "the run with no act lands once and ends: 8 / 5 rounds to 2";
		world.reset();
	}

	// An episode in bursts is bounded by its hours from the first burst's act; a later burst starts no clock of its own.
	// Ten 2-minute rants outlast its six game minutes, so it ends with fewer landed, six game minutes after the first act.
	TEST_F(LowMoodTest, TheTimeLimitCountsFromTheFirstBurst) {
		useEpisodes(1.0F);
		load({ranter("10", kRantAt, "0.1")});
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		std::optional<double> firstAct;
		uint32_t			  landed = 0;
		double				  lastHeld = 0.0;
		throughEpisode(low, [&](const LowMoodEpisode& episode) {
			if (!firstAct.has_value() && episode.actStartedAt.has_value()) {
				firstAct = episode.actStartedAt;
			}
			if (episode.actStartedAt.has_value()) {
				EXPECT_EQ(episode.actStartedAt, firstAct) << "a later burst does not start the clock again";
			}
			landed = episode.landed;
			lastHeld = time->simulationSeconds();
		});
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		ASSERT_TRUE(firstAct.has_value());
		EXPECT_GE(landed, 2U) << "bursts ran again";
		EXPECT_LT(landed, 10U) << "its hours ended it";
		EXPECT_NEAR(lastHeld - *firstAct, 360.0, 60.0) << "six game minutes from the first act";
		world.reset();
	}

	// An episode its hours end gives relief for the bursts that landed: 7.5 game minutes hold three 2-minute rants of ten, and
	// three tenths of the medium +8 is +2.
	TEST_F(LowMoodTest, AnEpisodeItsHoursEndGivesReliefForTheBurstsThatLanded) {
		useEpisodes(1.0F);
		load({ranter("10", kRantAt, "0.125")});
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		uint32_t landed = 0;
		throughEpisode(low, [&](const LowMoodEpisode& episode) { landed = episode.landed; });
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		EXPECT_EQ(landed, 3U);
		const Thought* relief = heldThought(low, "test_relieved");
		ASSERT_NE(relief, nullptr);
		EXPECT_FLOAT_EQ(relief->moodEffect->amount, 2.0F);
		world.reset();
	}

	// An episode in bursts gives relief for the bursts that landed however it ends: left for a critical need, or ended
	// as its receiver falls asleep (its walk ends on target_asleep). A behavior without bursts left for a critical need
	// gives none.
	TEST_F(LowMoodTest, AnEpisodeInBurstsLeftOrEndedEarlyGivesReliefForWhatLanded) {
		useEpisodes(1.0F);
		const auto reliefFor = [](uint32_t landed) { return std::round(8.0F * static_cast<float>(landed) / 6.0F); };
		const auto ranUntil = [&](const std::string& steps, auto&& atTwo) {
			start(kSeed);
			load({ranter("6", steps)});
			const EntityID low = colonist(0.0F);
			const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
			world->update(0.016F);
			EXPECT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
			uint32_t landed = 0;
			bool	 done = false;
			throughEpisode(low, [&](const LowMoodEpisode& episode) {
				landed = episode.landed;
				if (landed == 2 && !done) {
					done = true;
					atTwo(low, rin);
				}
			});
			EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
			EXPECT_GE(landed, 2U);
			EXPECT_LT(landed, 6U);
			const Thought* relief = heldThought(low, "test_relieved");
			EXPECT_NE(relief, nullptr);
			if (relief != nullptr) {
				EXPECT_FLOAT_EQ(relief->moodEffect->amount, reliefFor(landed)) << landed << " of 6 landed";
			}
		};
		ranUntil(kRantAt, [&](EntityID low, EntityID) {
			addItem(*world->getComponent<Inventory>(low), "Berry", 3);
			world->getComponent<NeedsComponent>(low)->get("hunger").value = 5.0F;
		});
		ranUntil(
			R"(<go to="target"><ends on="target_asleep"/></go><do action="rant"/><think thought="test_ranted_at" to="target"/>)",
			[&](EntityID, EntityID rin) {
				const ChainTarget whereSheStands = placeAt(world::offset(kLanding, world->getComponent<ecs::Location>(rin)->point));
				EXPECT_EQ(
					world->getSystem<AIDecisionSystem>().issueOrder(rin, loaded.library.findOrder("doze_here"), whereSheStands), AIDecisionSystem::OrderRefusal::None
				);
			}
		);

		start(kSeed);
		load({kSulk});
		const EntityID sulker = colonist(0.0F);
		world->update(0.016F);
		lookNow(sulker);
		world->update(0.016F);
		ASSERT_TRUE(running(sulker, "test/sulk_here"));
		addItem(*world->getComponent<Inventory>(sulker), "Berry", 3);
		world->getComponent<NeedsComponent>(sulker)->get("hunger").value = 5.0F;
		world->update(0.016F);
		world->update(0.6F);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(sulker), nullptr);
		EXPECT_EQ(heldThought(sulker, "test_relieved"), nullptr) << "without bursts, an episode left gives no relief";
		world.reset();
	}

	// A burst's walk follows a target who has moved since the last: Rin walks off during the second burst, his third
	// walk heads to where she stands, and the burst lands there. No vision runs here, so this also holds that a fellow
	// colonist is followed where she stands, not where he last saw her (ActionSystem::sightedAt).
	TEST_F(LowMoodTest, ABurstFollowsATargetWhoMovedAndLandsWhereSheStands) {
		useEpisodes(1.0F);
		load({ranter("3")});
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		world->update(0.016F);
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		const glm::vec2 walkedTo{8.0F, 6.0F};
		bool			moved = false;
		bool			followed = false;
		uint32_t		landed = 0;
		throughEpisode(low, [&](const LowMoodEpisode& episode) {
			landed = episode.landed;
			if (episode.landed == 1 && !moved) {
				moved = true;
				ecs::setPosition(*world, rin, kLanding + walkedTo);
			}
			const Task& task = *world->getComponent<Task>(low);
			if (moved && episode.landed == 2 && task.state == TaskState::Moving) {
				followed = followed || glm::distance(world::offset(kLanding, task.targetPosition), walkedTo) < 1.5F;
				ecs::setPosition(*world, low, kLanding + (walkedTo - glm::vec2{0.9F, 0.0F}));
			}
		});
		EXPECT_TRUE(followed) << "the walk headed to where she stands";
		EXPECT_EQ(landed, 3U) << "the burst after she moved landed";
		ASSERT_NE(heldThought(rin, "test_ranted_at"), nullptr);
		EXPECT_FLOAT_EQ(heldThought(rin, "test_ranted_at")->moodEffect->amount, -6.0F);
		world.reset();
	}

	// A run whose witnesses' thought reaches nobody (the only other colonist asleep, who sees nothing) lands on nobody and
	// ends the chain: the episode is over with nothing landed and no relief.
	TEST_F(LowMoodTest, ABurstThatLandsOnNobodyEndsTheChain) {
		useEpisodes(1.0F);
		load({ranter("3", R"(<do action="rant"/><think thought="test_ranted_at" to="witnesses"/>)")});
		VisionSystem& vision = world->registerSystem<VisionSystem>();
		vision.setUpdateInterval(1);
		const EntityID low = colonist(0.0F);
		const EntityID rin = listener("Rin", {0.5F, 0.0F}, low);
		world->update(0.016F);
		ASSERT_EQ(
			world->getSystem<AIDecisionSystem>().issueOrder(rin, loaded.library.findOrder("doze_here"), placeAt({0.5F, 0.0F})), AIDecisionSystem::OrderRefusal::None
		);
		for (int update = 0; update < 10 && !world->getComponent<Action>(rin)->asleep(); ++update) {
			world->update(0.1F);
		}
		ASSERT_TRUE(world->getComponent<Action>(rin)->asleep());
		ASSERT_EQ(world->getSystem<AIDecisionSystem>().startEpisode(low, "test/rant", rin), AIDecisionSystem::EpisodeRefusal::None);
		uint32_t landed = 0;
		int		 updates = 0;
		throughEpisode(low, [&](const LowMoodEpisode& episode) {
			landed = episode.landed;
			++updates;
		});
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(low), nullptr);
		EXPECT_EQ(landed, 0U);
		EXPECT_LT(updates, 10) << "one rant, then over";
		EXPECT_EQ(heldThought(rin, "test_ranted_at"), nullptr);
		EXPECT_EQ(heldThought(low, "test_relieved"), nullptr);
		world.reset();
	}

	// `{target}` names a colonist by his name and any other thing by its definition's label; a label without it reads whole.
	TEST_F(LowMoodTest, ALabelNamesAColonistByNameAndAThingByItsLabel) {
		const EntityID rin = world->createEntity();
		world->addComponent<Colonist>(rin, Colonist{.name = "Rin"});
		ChainTarget mover;
		mover.identity = MoverKey{rin};
		mover.defNameId = assets::AssetRegistry::Get().getDefNameId(std::string(kHumanDefinition));
		EXPECT_EQ(lowMoodTargetName(*world, mover), "Rin");
		ChainTarget thing;
		thing.identity = PlaceKey{};
		thing.defNameId = assets::AssetRegistry::Get().getDefNameId("Berry");
		EXPECT_EQ(lowMoodTargetName(*world, thing), "Berry");
		const std::string rinName = "Rin";
		EXPECT_EQ(lowMoodLabelText("Venting to {target}", &rinName), "Venting to Rin");
		EXPECT_EQ(lowMoodLabelText("Moping", nullptr), "Moping");
		world.reset();
	}

	// The dev verb starts an episode whatever its requirements, his mood, and his cooldown, as a pick does: his affinity
	// rises and he is given its announcement. It refuses when nothing is loaded, for a behavior he lacks, while he is in an
	// episode, for a target given to a behavior with none, for a target its query does not find for him, and on a sleeper
	// for a behavior that would wake him.
	TEST_F(LowMoodTest, TheDevVerbStartsAnEpisodeWhateverItsRequirementsAndCooldown) {
		useEpisodes(1.0F, 0.15F);
		load({});
		const EntityID bare = colonist(80.0F);
		auto*		   decisions = &world->getSystem<AIDecisionSystem>();
		EXPECT_EQ(decisions->startEpisode(bare, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::NoLowMoodBehavior);

		world.reset();
		start(kSeed);
		load({thinker("hold", 30, "test_held", R"(<requires when="need(hunger) &lt; 0"/>)", R"(rampStart="40" rampFull="30")"), storeBrooder()});
		decisions = &world->getSystem<AIDecisionSystem>();
		const EntityID content = colonist(80.0F);
		const EntityID stranger = colonist(80.0F, {10.0F, 0.0F});
		leaveColony(*world, stranger);
		world->update(0.016F);
		world->getComponent<MoodTendencies>(content)->cooldownEndsAt = time->simulationSeconds() + (10.0 * kSimulationSecondsPerGameHour);
		EXPECT_EQ(decisions->startEpisode(stranger, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::NotAMember);
		EXPECT_EQ(decisions->startEpisode(content, "test/sulk", std::nullopt), AIDecisionSystem::EpisodeRefusal::NoSuchBehavior);
		EXPECT_EQ(decisions->startEpisode(content, "test/hold", content), AIDecisionSystem::EpisodeRefusal::TakesNoTarget);
		EXPECT_EQ(decisions->startEpisode(content, "test/by_store", std::nullopt), AIDecisionSystem::EpisodeRefusal::NoTarget) << "no store he knows";
		const EntityID gone = colonist(80.0F, {-10.0F, 0.0F});
		world->destroyEntity(gone);
		EXPECT_EQ(decisions->startEpisode(gone, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::NotAMember) << "a dead colonist";
		*world->getComponent<Action>(content) = Action::fromEntry(actions.actions.of(loaded.library.findAction("doze")));
		EXPECT_EQ(decisions->startEpisode(content, "test/by_store", std::nullopt), AIDecisionSystem::EpisodeRefusal::Asleep)
			<< "no episode that would wake a sleeper starts";

		// Content, in his cooldown, its requirement false, and asleep: one that only gives thoughts wakes nobody, and is
		// over as it is given.
		ASSERT_EQ(decisions->startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::None);
		EXPECT_TRUE(testing::isPerforming(*world->getComponent<Action>(content), "doze")) << "he sleeps on";
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(content), nullptr);
		EXPECT_EQ(thoughtsOf(content, "test_announced"), 1U);
		EXPECT_EQ(thoughtsOf(content, "test_held"), 1U) << "its chain's thought, given at once";
		EXPECT_NEAR(affinityOf(content, "test/hold"), 1.15F, 1e-5);
		*world->getComponent<Action>(content) = Action{};

		// A target named is taken when its query finds it for him, and refused when it does not.
		const EntityID store = berryStore({6.0F, 0.0F}, 5, {content});
		const EntityID unknown = berryStore({-6.0F, 0.0F}, 5, {});
		EXPECT_EQ(decisions->startEpisode(content, "test/by_store", unknown), AIDecisionSystem::EpisodeRefusal::NoTarget);
		ASSERT_EQ(decisions->startEpisode(content, "test/by_store", store), AIDecisionSystem::EpisodeRefusal::None);
		EXPECT_EQ(world->getComponent<LowMoodEpisode>(content)->target.entity(), store);
		EXPECT_EQ(decisions->startEpisode(content, "test/hold", std::nullopt), AIDecisionSystem::EpisodeRefusal::InEpisode);
		const std::vector<AIDecisionSystem::AffinityReading> readings = decisions->affinitiesOf(content);
		ASSERT_EQ(readings.size(), 2U);
		EXPECT_EQ(*readings[0].behavior, "test/hold");
		EXPECT_NEAR(readings[0].affinity, 1.15F, 1e-5);
		EXPECT_FLOAT_EQ(readings[0].baseline, 1.0F);
		world.reset();
	}

} // namespace ecs::test
