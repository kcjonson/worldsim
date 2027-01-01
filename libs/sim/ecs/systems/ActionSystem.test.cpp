// Tests for ActionSystem - Colonist need fulfillment actions
// Tests actions built from their entries, state machine progression, need restoration, and side effects.

#include "ActionSystem.h"
#include <construction/ConstructionPoints.test.h>
#include "BuildGoalSystem.h"
#include "ColonyStock.h"
#include "ChainWiring.test.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../Ownership.h"
#include "../StoreOrDrop.h"
#include "../UniqueItems.h"
#include "../World.h"
#include "../WorldSource.h"
#include "TimeSystem.h"
#include "NavigationSystem.h"
#include "../components/Action.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../ShippedConfig.test.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/Skills.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WorkQueue.h"

#include "assets/AssetRegistry.h"
#include "assets/ConstructionRegistry.h"
#include "assets/RecipeDef.h"
#include "assets/RecipeDef.test.h"
#include "assets/RecipeRegistry.h"
#include "assets/placement/PlacementExecutor.h"

#include <ecs/EntityPosition.h>
#include <cedar/utils/Log.h>
#include <construction/ConstructionWorld.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/NearPlaces.test.h>

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;

namespace ecs::test {

/// A take of `quantity` of `item` from `sourceDefName` at `at` with the shipped action entry `id` (harvest, pickup), as
/// a chain's `do` step starts it: its source set as its target, its duration the entry's (a harvest's, `durability` in
/// work units).
Action shippedTake(const char* id, const std::string& item, uint32_t quantity, glm::vec2 at, const std::string& sourceDefName, bool destroySource) {
	Action take = Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction(id)));
	take.targetPosition = kLanding + at;
	TakeSource source;
	source.itemDefName = item;
	source.quantity = quantity;
	source.sourcePosition = kLanding + at;
	source.sourceDefName = sourceDefName;
	source.destroySource = destroySource;
	take.rowTarget = source;
	return take;
}

/// A deposit of `quantity` of `item` into `storage` at `at` with the shipped deposit entry, as a chain's `do` step starts
/// it.
Action shippedDeposit(const std::string& item, uint32_t quantity, uint64_t storage, glm::vec2 at) {
	Action deposit =
		Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction("deposit")));
	deposit.targetPosition = kLanding + at;
	PutReceiver receiver;
	receiver.itemDefName = item;
	receiver.quantity = quantity;
	receiver.receiverEntityId = storage;
	deposit.rowTarget = receiver;
	return deposit;
}

/// A withdraw of `quantity` of `item` from the storage container `container` at `at` with the shipped withdraw entry, as
/// a chain's `do` step starts it.
Action shippedWithdraw(const std::string& item, uint32_t quantity, EntityID container, glm::vec2 at) {
	Action withdraw = shippedTake("withdraw", item, quantity, at, item, /*destroySource=*/false);
	withdraw.takeSource().sourceStorageId = static_cast<uint64_t>(container);
	return withdraw;
}

/// The shipped chains wired into the world's ActionSystem, the first time a test asks.
void wireShippedChains(World& world, ecs::testing::WiredChains& chains) {
	if (chains.evaluator != nullptr) {
		return;
	}
	chains = ecs::testing::WiredChains::of(ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary());
	EXPECT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
	ecs::testing::wireChains(world, ecs::testing::shippedEntries(), chains);
}

/// The shipped work entry `work`'s chain started on `colonist` at its first step, with the targets and goal its option
/// would carry, as the decision's work option starts it.
ChainRun startShippedWork(World& world, ecs::testing::WiredChains& chains, EntityID colonist, const char* work, ChainStart option) {
	wireShippedChains(world, chains);
	const assets::EntryLibrary&						library = ecs::testing::shippedEntries();
	const assets::EntryHandle<assets::WorkEntry>	entry = library.findWork(work);
	const assets::EntryHandle<assets::ChainEntry> chain = library.work[entry.index].chain.handle;
	option.entryKind = ChainEntryKind::Work;
	option.work = entry;
	return ecs::testing::startChainAt(world, library, colonist, library.chains[chain.index].id, 0, option);
}

/// A loose pile of `item` the colonist remembers at `at` as a work chain's source, its pickup claiming `quantity` units.
ChainTarget pileSource(uint32_t item, glm::vec2 at, uint32_t quantity) {
	ChainTarget pile;
		pile.identity = placeKey(kLanding + at, item);
	pile.defNameId = item;
	pile.item = item;
	pile.position = kLanding + at;
	pile.goal = kLanding + at;
	pile.claimKind = assets::ClaimKind::SourceQuantity;
		pile.claimTarget = ClaimTarget::worldKey(std::get<PlaceKey>(pile.identity));
	pile.claimQuantity = quantity;
	return pile;
}

/// `quantity` of `item` in the storage container `container` at `at` as a work chain's source.
ChainTarget containerSource(EntityID container, uint32_t item, glm::vec2 at, uint32_t quantity) {
	ChainTarget source;
		source.identity = StorageContainerKey{.place = placeKey(kLanding + at, 0), .container = container};
	source.item = item;
	source.position = kLanding + at;
	source.goal = kLanding + at;
	source.claimKind = assets::ClaimKind::SourceQuantity;
		source.claimTarget = ClaimTarget::entity(container);
	source.claimQuantity = quantity;
	return source;
}

/// The harvestable `definition` the colonist remembers at `at`, yielding `item`, as a cut's source, reached from `standAt`.
ChainTarget harvestSource(uint32_t definition, uint32_t item, glm::vec2 at, glm::vec2 standAt) {
	ChainTarget source;
		source.identity = placeKey(kLanding + at, definition);
	source.defNameId = definition;
	source.item = item;
	source.position = kLanding + at;
	source.goal = kLanding + standAt;
		source.claimTarget = ClaimTarget::worldKey(std::get<PlaceKey>(source.identity));
	return source;
}

/// The goal's destination `entity` at `at` as a work chain's destination.
ChainTarget destinationAt(EntityID entity, glm::vec2 at) {
	ChainTarget destination;
		destination.identity = EntityKey{entity};
	destination.position = kLanding + at;
	destination.goal = kLanding + at;
	return destination;
}

/// `action`, built as a chain's `do` builds it, run on `colonist` in the place of the shipped chain `chain`'s `do` at
/// `step`: the chain started there, its action the one given.
void runAsDo(World& world, ecs::testing::WiredChains& chains, EntityID colonist, std::string_view chain, uint8_t step, Action action) {
	wireShippedChains(world, chains);
	ASSERT_EQ(ecs::testing::startChainAt(world, ecs::testing::shippedEntries(), colonist, chain, step), ChainRun::Running);
	*world.getComponent<Action>(colonist) = std::move(action);
}

/// The shipped craft started on `colonist`, standing at `station`, as the decision's craft option starts it: its action
/// starts at the next update.
ChainRun startCraft(World& world, ecs::testing::WiredChains& chains, EntityID colonist, EntityID station) {
	return startShippedWork(world, chains, colonist, "craft", {.destination = destinationAt(station, world::offset(kLanding, world.getComponent<ecs::Location>(station)->point))});
}

/// The task walks its chain's goods to the destination: its outermost chain is at its `go to="destination"`, past any
/// take.
bool walksToDestination(const Task& task) {
	if (task.chain.depth != 1) {
		return false;
	}
	const ChainFrame&		  frame = task.chain.frames[0];
	const assets::ChainEntry& chain = ecs::testing::shippedEntries().chains[frame.chain.index];
	const auto*				  go = frame.step < chain.steps.size() ? std::get_if<assets::GoStep>(&chain.steps[frame.step].step) : nullptr;
	return go != nullptr && go->to == assets::StepTarget::Destination;
}

/// The shipped placing chain started on `colonist` for the packaged `thing`, as the decision's placement option starts
/// it: the thing where it lies is the target, `spot` and `turn` the destination. `chains` is wired into the world's
/// ActionSystem the first time.
ChainRun startPlacing(
	World& world, ecs::testing::WiredChains& chains, EntityID colonist, EntityID thing, glm::vec2 spot, std::optional<float> turn = std::nullopt
) {
	wireShippedChains(world, chains);
	const glm::vec2 at = world::offset(kLanding, world.getComponent<ecs::Location>(thing)->point);
	ChainTarget		target;
		target.identity = EntityKey{thing};
	target.position = kLanding + at;
	target.goal = kLanding + at;
	ChainTarget destination;
		destination.identity = PointPlace{};
	destination.position = kLanding + spot;
	destination.goal = kLanding + spot;
	destination.turn = turn;
	return ecs::testing::startChainAt(
		world, ecs::testing::shippedEntries(), colonist, "place_packaged", 0,
		{.target = target, .destination = destination, .entryKind = ChainEntryKind::Work}
	);
}

// =============================================================================
// harvestWorkRate (pure helper)
// =============================================================================
// Harvest time is work-based: chop seconds = harvestable durability / harvestWorkRate(skill).
// Mirrors constructionWorkRate, but driven by the Harvesting skill.

TEST(HarvestWorkRateTest, UntrainedForagerWorksAtBaseRate) {
	// Level-0 chops at the base rate (not zero), 10 work units a game minute, so a durability-40 bush takes 4 game minutes.
	EXPECT_FLOAT_EQ(harvestWorkRate(0.0F), 10.0F / 60.0F);
}

TEST(HarvestWorkRateTest, RateScalesWithSkill) {
	// Higher Harvesting skill chops faster: base * (1 + 0.08 * level).
	EXPECT_FLOAT_EQ(harvestWorkRate(10.0F), harvestWorkRate(0.0F) * 1.8F);
	EXPECT_FLOAT_EQ(harvestWorkRate(20.0F), harvestWorkRate(0.0F) * 2.6F);
}

TEST(HarvestWorkRateTest, SkillClampedToValidRange) {
	EXPECT_FLOAT_EQ(harvestWorkRate(-5.0F), harvestWorkRate(0.0F));
	EXPECT_FLOAT_EQ(harvestWorkRate(99.0F), harvestWorkRate(20.0F));
}

// =============================================================================
// Actions built from their entries (unit tests of the Action struct)
// =============================================================================

// The food an eat sets out to eat, as an asset id.
constexpr uint32_t kBerryId = 7;

/// The `<restore>` row at `index` of the action's entry.
static const RestoreRow& restoreRowOf(const Action& action, std::size_t index) {
	return std::get<RestoreRow>(action.values->effects[index]);
}

/// The shipped library's interned id for the need `need` (hunger), which the shipped action entries' rows name.
static assets::NeedId shippedNeed(std::string_view need) {
	return ecs::testing::shippedEntries().findNeed(need).value();
}

/// A chain's action, built from the shipped entry `id` as the chain's `do` builds it.
static Action chainAction(const char* id) {
	return Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction(id)));
}

/// human/eat as a chain's `do` starts it, setting out to eat `food` of `nutrition`.
static Action eatAction(uint32_t food, float nutrition) {
	Action action = chainAction("human/eat");
	action.context.consumedDefNameId = food;
	action.context.nutrition = nutrition;
	return action;
}

TEST(ActionFromEntryTest,EatActionCreation) {
	auto action = eatAction(kBerryId, 0.5F);

	EXPECT_TRUE(ecs::testing::isPerforming(action, "human/eat"));
	EXPECT_EQ(action.state, ActionState::Starting);
	EXPECT_FLOAT_EQ(action.duration, 0.0F) << "open-ended: it eats a unit a round until hunger reaches its bound";
	EXPECT_EQ(action.values->bound, ActionBound::Consume);
	EXPECT_FLOAT_EQ(action.elapsed, 0.0F);

	// The eat's rows: a consume, then hunger restored by the food's nutrition.
	ASSERT_TRUE(std::holds_alternative<ConsumeRow>(action.values->effects[0]));
	EXPECT_EQ(action.context.consumedDefNameId, kBerryId);
	EXPECT_EQ(restoreRowOf(action, 1).need, shippedNeed("hunger"));
	EXPECT_FLOAT_EQ(restoredAmount(restoreRowOf(action, 1), action.context), 50.0F); // 0.5 * 100
}

TEST(ActionFromEntryTest,DrinkActionCreation) {
	// A chain's action, built from the shipped entry as the chain's `do` builds it.
	const auto action = Action::fromEntry(ecs::testing::shippedActions().of(ecs::testing::shippedEntries().findAction("common/drink")));

	EXPECT_TRUE(ecs::testing::isPerforming(action, "common/drink"));
	EXPECT_EQ(action.state, ActionState::Starting);
	EXPECT_FLOAT_EQ(action.duration, 180.0F);

	// The drink's rows: thirst, then its side effect
	ASSERT_EQ(action.values->effects.size(), 2U);
	EXPECT_EQ(restoreRowOf(action, 0).need, shippedNeed("thirst"));
	EXPECT_FLOAT_EQ(restoreRowOf(action, 0).amount, 100.0F); // Full thirst restoration from water
	EXPECT_EQ(restoreRowOf(action, 1).need, shippedNeed("bladder"));
	EXPECT_FLOAT_EQ(restoreRowOf(action, 1).amount, -15.0F); // negative = drains bladder
}

TEST(ActionFromEntryTest,SleepActionCreation) {
	auto action = chainAction("human/sleep");
	action.context.sleepQuality = ecs::testing::shippedActions().groundSleepQuality; // Ground quality, as on the ground

	EXPECT_TRUE(ecs::testing::isPerforming(action, "human/sleep"));
	EXPECT_EQ(action.state, ActionState::Starting);
	EXPECT_FLOAT_EQ(action.duration, 28800.0F);
	EXPECT_EQ(action.values->label, "Sleep");
	EXPECT_TRUE(action.interruptable);
	EXPECT_TRUE(action.values->asleep);

	// The sleep's row, scaled by the place's quality
	ASSERT_EQ(action.values->effects.size(), 1U);
	EXPECT_EQ(restoreRowOf(action, 0).need, shippedNeed("energy"));
	EXPECT_FLOAT_EQ(restoredAmount(restoreRowOf(action, 0), action.context), 50.0F); // 100% * 0.5 quality
}

TEST(ActionFromEntryTest,ToiletActionCreation_PeeOnly) {
	auto action = chainAction("human/urinate"); // Pee only

	EXPECT_TRUE(ecs::testing::isPerforming(action, "human/urinate"));
	EXPECT_EQ(action.state, ActionState::Starting);
	EXPECT_FLOAT_EQ(action.duration, 120.0F); // Pee only is quick
	EXPECT_EQ(action.values->label, "Toilet");
	EXPECT_FALSE(action.interruptable);
	EXPECT_FALSE(std::holds_alternative<SpawnRow>(action.values->effects.back())); // Pee doesn't create bio pile
	EXPECT_TRUE(std::ranges::none_of(action.values->effects, [](const EffectRow& row) { return std::holds_alternative<SpawnRow>(row); }));

	ASSERT_EQ(action.values->effects.size(), 1U);
	EXPECT_EQ(restoreRowOf(action, 0).need, shippedNeed("bladder"));
	EXPECT_FLOAT_EQ(restoreRowOf(action, 0).amount, 100.0F);
}

TEST(ActionFromEntryTest,ToiletActionCreation_PoopOnly) {
	auto action = chainAction("human/defecate"); // Poop only

	EXPECT_TRUE(ecs::testing::isPerforming(action, "human/defecate"));
	EXPECT_FLOAT_EQ(action.duration, 240.0F); // Poop takes longer
	ASSERT_TRUE(std::holds_alternative<SpawnRow>(action.values->effects.back())); // Poop creates bio pile
	EXPECT_EQ(std::get<SpawnRow>(action.values->effects.back()).def, "Misc_BioPile");

	ASSERT_EQ(action.values->effects.size(), 2U);
	EXPECT_EQ(restoreRowOf(action, 0).need, shippedNeed("digestion"));
	EXPECT_FLOAT_EQ(restoreRowOf(action, 0).amount, 100.0F);
}

TEST(ActionFromEntryTest,ToiletActionCreation_Both) {
	auto action = chainAction("human/relieve_both"); // Both

	EXPECT_TRUE(ecs::testing::isPerforming(action, "human/relieve_both"));
	EXPECT_FLOAT_EQ(action.duration, 300.0F); // Both takes longest
	ASSERT_TRUE(std::holds_alternative<SpawnRow>(action.values->effects.back())); // Poop creates bio pile
	EXPECT_EQ(std::get<SpawnRow>(action.values->effects.back()).def, "Misc_BioPile");

	ASSERT_EQ(action.values->effects.size(), 3U);
	EXPECT_EQ(restoreRowOf(action, 0).need, shippedNeed("bladder")); // Primary is bladder
	EXPECT_FLOAT_EQ(restoreRowOf(action, 0).amount, 100.0F);
	EXPECT_EQ(restoreRowOf(action, 1).need, shippedNeed("digestion")); // Side effect is digestion
	EXPECT_FLOAT_EQ(restoreRowOf(action, 1).amount, 100.0F);	  // Full relief
}

TEST(ActionFromEntryTest,ActionClear) {
	auto action = eatAction(kBerryId, 0.8F);
	action.elapsed = 1.5F;
	action.state = ActionState::InProgress;

	action.clear();

	EXPECT_FALSE(action.isActive());
	EXPECT_EQ(action.state, ActionState::Starting);
	EXPECT_FLOAT_EQ(action.duration, 0.0F);
	EXPECT_FLOAT_EQ(action.elapsed, 0.0F);
	EXPECT_EQ(action.values, nullptr); // No entry runs
	EXPECT_TRUE(std::holds_alternative<std::monostate>(action.rowTarget)); // Row target reset to monostate
	EXPECT_EQ(action.context.consumedDefNameId, 0U);					// The food it set out to eat is gone with it
}

TEST(ActionFromEntryTest,ActionIsActive) {
	Action action{};
	EXPECT_FALSE(action.isActive());

	action = eatAction(kBerryId, 0.5F);
	EXPECT_TRUE(action.isActive());
}

TEST(ActionFromEntryTest,ActionProgress) {
	auto action = chainAction("common/drink");
	EXPECT_FLOAT_EQ(action.progress(), 0.0F);

	action.elapsed = 90.0F;
	EXPECT_FLOAT_EQ(action.progress(), 0.5F); // 90 of its 180 game seconds

	action.elapsed = 180.0F;
	EXPECT_FLOAT_EQ(action.progress(), 1.0F);
}

// =============================================================================
// ActionSystem Tests
// =============================================================================

class ActionSystemTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();

		// Register Berry as edible entity for testing (unified entity/item model)
		assets::AssetDefinition berryDef;
		berryDef.defName = "Berry";
		berryDef.label = "Berry";
		berryDef.itemProperties = assets::ItemProperties{};
		berryDef.itemProperties->stackSize = 20;
		berryDef.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(berryDef));
		// A bed at 70 and a sleeping spot at 55, as the Straw Bed and the Sleeping Spot ship.
		assets::AssetDefinition bed;
		bed.defName = "Bed";
		bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));
		assets::AssetDefinition spot;
		spot.defName = "SleepingSpot";
		spot.capabilities.sleepable = assets::SleepableCapability{.quality = 55.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(spot));

		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		shippedChains = ecs::testing::WiredChains::of(
			ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
		);
		ASSERT_TRUE(shippedChains.errors.empty()) << ::testing::PrintToString(shippedChains.errors);
		ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
	}

	void TearDown() override {
		// Clean up test definitions
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	/// Create a colonist entity with all required components for action processing
	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	/// A colonist on the shipped drinking chain toward water he remembers at `waterAt`, where he stands when none is
	/// given: there its walk ends at once.
	void setupOnDrinkingChain(EntityID entity, std::optional<glm::vec2> waterAt = std::nullopt) {
		const glm::vec2 at = waterAt.value_or(world::offset(kLanding, world->getComponent<ecs::Location>(entity)->point));
		const auto		drinkable = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Drinkable));
		world->getComponent<Memory>(entity)->rememberWorldEntity(kLanding + at, kWaterDefId, drinkable);
		ChainTarget water;
			water.identity = placeKey(kLanding + at, kWaterDefId);
		water.defNameId = kWaterDefId;
		water.position = kLanding + at;
		water.goal = kLanding + at;
		const NeedMask thirst = world->getComponent<NeedsComponent>(entity)->bitOf("thirst");
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world,
				ecs::testing::shippedEntries(),
				entity,
				"common/drink_at_water",
				0,
				{.target = water, .entryKind = ChainEntryKind::Need, .needs = thirst}
			),
			ChainRun::Running
		);
	}

	/// A colonist on the shipped need chain `chain` for `need`, at `target` where he stands (the ground when none is
	/// given): its walk ends at once.
	void setupArrivedOnChain(
		EntityID entity, const char* chain, std::string_view need, std::optional<ChainTarget> target = std::nullopt, uint8_t step = 0
	) {
		const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(entity)->point);
		ChainTarget		ground;
			ground.identity = PointPlace{};
		ground.position = kLanding + at;
		ground.goal = kLanding + at;
		const NeedMask needs = world->getComponent<NeedsComponent>(entity)->bitOf(need);
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world,
				ecs::testing::shippedEntries(),
				entity,
				chain,
				step,
				{.target = target.value_or(ground), .entryKind = ChainEntryKind::Need, .needs = needs}
			),
			ChainRun::Running
		);
	}

	/// A bed the colonist remembers where he stands.
	ChainTarget bedWhereHeStands(EntityID entity, const std::string& defName = "Bed") {
		auto&			registry = assets::AssetRegistry::Get();
		const glm::vec2 at = world::offset(kLanding, world->getComponent<ecs::Location>(entity)->point);
		const uint32_t	bed = registry.getDefNameId(defName);
		world->getComponent<Memory>(entity)->rememberWorldEntity(kLanding + at, bed, registry.getCapabilityMask(bed));
		ChainTarget target;
			target.identity = placeKey(kLanding + at, bed);
		target.defNameId = bed;
		target.position = kLanding + at;
		target.goal = kLanding + at;
		return target;
	}

	/// Set a specific need value (0-100)
	void setNeedValue(EntityID entity, std::string_view need, float value) {
		auto* needs = world->getComponent<NeedsComponent>(entity);
		ASSERT_NE(needs, nullptr);
		needs->get(need).value = value;
	}

	static constexpr uint32_t kWaterDefId = 1002;

	// The ActionSystem holds the shipped chains, so they go after the world.
	ecs::testing::WiredChains shippedChains;

	std::unique_ptr<World> world;
};

TEST_F(ActionSystemTest, DoesNotProcessNonArrivedEntities) {
	auto colonist = createColonist();

	// On the drinking chain, walking to water 30 m off: he has not arrived.
	setupOnDrinkingChain(colonist, glm::vec2{30.0F, 0.0F});
	const Task& task = *world->getComponent<Task>(colonist);
	ASSERT_EQ(task.state, TaskState::Moving);

	world->update(1.0F);

	EXPECT_TRUE(task.chain.active()) << "the chain is still running";
	EXPECT_EQ(task.state, TaskState::Moving);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_FALSE(action->isActive()); // No action started
}

TEST_F(ActionSystemTest, ClearsWanderTaskOnArrival) {
	auto colonist = createColonist();
	ChainTarget point;
		point.identity = PointPlace{};
	point.position = kLanding + (world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point) + glm::vec2{5.0F, 0.0F});
	point.goal = point.position;
	ASSERT_EQ(
		ecs::testing::startChainAt(
			*world, ecs::testing::shippedEntries(), colonist, "human/stroll", 0, {.target = point, .entryKind = ChainEntryKind::Idle}
		),
		ChainRun::Running
	);

	auto* task = world->getComponent<Task>(colonist);
	task->state = TaskState::Arrived;

	world->update(1.0F);

	EXPECT_FALSE(task->isActive());
	EXPECT_EQ(task->state, TaskState::Pending);
}

// A player's move order is a task with no chain: arrived, the update clears it, and he decides at once.
TEST_F(ActionSystemTest, ClearsAnArrivedMoveOrder) {
	auto  colonist = createColonist();
	auto* task = world->getComponent<Task>(colonist);
	task->targetPosition = kLanding + world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point);
	task->state = TaskState::Arrived;
	task->timeSinceEvaluation = 3.0F;
	ASSERT_FALSE(task->chain.active());

	world->update(1.0F);

	EXPECT_FALSE(task->isActive());
	EXPECT_EQ(task->state, TaskState::Pending);
	EXPECT_FLOAT_EQ(task->timeSinceEvaluation, 0.0F);
	EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
}

// The eat takes a unit each 2 game minutes until hunger reaches 95: from 20, three of his four berries (30 points each),
// with one start and one finish for the whole meal.
TEST_F(ActionSystemTest, EatStartsOnArrivalAndFinishesOnceFed) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/eat_a_meal", "hunger", std::nullopt, 2);
	setNeedValue(colonist, "hunger", 20.0F);

	auto* inventory = world->getComponent<Inventory>(colonist);
	addItem(*inventory, "Berry", 4);

	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_TRUE(action->isActive());
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/eat"));

	world->update(3.0F); // 3 game minutes: one round
	EXPECT_EQ(inventory->getQuantity("Berry"), 3U) << "a unit a round";
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/eat")) << "hunger is still short of 95";

	world->update(4.0F); // 7 game minutes in all: past the third round
	EXPECT_EQ(inventory->getQuantity("Berry"), 1U) << "he stops once hunger reaches 95, with a berry left";
	EXPECT_GE(world->getComponent<NeedsComponent>(colonist)->get("hunger").value, 95.0F);
	EXPECT_FALSE(action->isActive());
	ASSERT_EQ(heard.size(), 2U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
	EXPECT_EQ(heard[1].moment, ActionMoment::Finished);
	EXPECT_EQ(heard[1].aboutDefinition, assets::AssetRegistry::Get().getDefNameId("Berry"));
}

namespace {
	struct ConsumeWarnings {
		int count = 0;
		ConsumeWarnings() { cedar::Logger::setSink(&ConsumeWarnings::sink, this); }
		~ConsumeWarnings() { cedar::Logger::setSink(nullptr, nullptr); }
		ConsumeWarnings(const ConsumeWarnings&) = delete;
		ConsumeWarnings& operator=(const ConsumeWarnings&) = delete;
		static void sink(void* context, const cedar::LogRecord& record) {
			if (record.level == cedar::LogLevel::Warning && std::strstr(record.message, "Failed to consume") != nullptr) {
				++static_cast<ConsumeWarnings*>(context)->count;
			}
		}
	};
} // namespace

// The last unit ends the meal in the round that eats it: from 20, two berries leave him short of full with nothing to eat.
TEST_F(ActionSystemTest, EatEndsWithTheLastUnitHeld) {
	const ConsumeWarnings	 warnings;
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/eat_a_meal", "hunger", std::nullopt, 2);
	setNeedValue(colonist, "hunger", 20.0F);
	auto* inventory = world->getComponent<Inventory>(colonist);
	addItem(*inventory, "Berry", 2);

	world->update(0.1F);
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_TRUE(ecs::testing::isPerforming(*action, "human/eat"));
	world->update(4.0F); // just past the second round

	EXPECT_EQ(inventory->getQuantity("Berry"), 0U);
	EXPECT_FALSE(action->isActive()) << "no round with nothing left to eat";
	world->update(4.0F);
	EXPECT_NEAR(world->getComponent<NeedsComponent>(colonist)->get("hunger").value, 80.0F, 2.0F);
	ASSERT_EQ(heard.size(), 2U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
	EXPECT_EQ(heard[1].moment, ActionMoment::Finished);
	EXPECT_EQ(warnings.count, 0);
}

// Food gone from the pack by the time the meal ends feeds nothing and finishes nothing.
TEST_F(ActionSystemTest, EatWhoseFoodVanishedFinishesNothing) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/eat_a_meal", "hunger", std::nullopt, 2);
	setNeedValue(colonist, "hunger", 20.0F);
	setNeedValue(colonist, "digestion", 80.0F);
	auto* inventory = world->getComponent<Inventory>(colonist);
	addItem(*inventory, "Berry", 1);

	world->update(0.1F);
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "human/eat"));
	removeItem(*inventory, "Berry", 1);
	world->update(25.0F);

	const auto* needs = world->getComponent<NeedsComponent>(colonist);
	EXPECT_LE(needs->get("hunger").value, 20.0F) << "no hunger restored";
	EXPECT_FLOAT_EQ(needs->get("digestion").value, 80.0F) << "nothing reached the gut";
	EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
	ASSERT_EQ(heard.size(), 1U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
}

// Goods a low-mood episode took to set down are not his food: holding three berries, two of them the episode's, a meal
// from 20 eats the one and ends there, and the episode's two stay for it to set down.
TEST_F(ActionSystemTest, AMealLeavesTheBerriesAnEpisodeSetAside) {
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/eat_a_meal", "hunger", std::nullopt, 2);
	setNeedValue(colonist, "hunger", 20.0F);
	auto* inventory = world->getComponent<Inventory>(colonist);
	addItem(*inventory, "Berry", 3);
	LowMoodEpisode episode;
	episode.setsDownTaken = true;
	episode.takenItem = assets::AssetRegistry::Get().getDefNameId("Berry");
	episode.takenQuantity = 2;
	world->addComponent<LowMoodEpisode>(colonist, std::move(episode));

	world->update(0.1F);
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "human/eat"));
	world->update(10.0F);

	EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive()) << "the meal ends with only the episode's left";
	EXPECT_EQ(inventory->getQuantity("Berry"), 2U) << "he ate exactly one";
	EXPECT_NEAR(world->getComponent<NeedsComponent>(colonist)->get("hunger").value, 50.0F, 2.0F);
	EXPECT_EQ(world->getComponent<LowMoodEpisode>(colonist)->takenQuantity, 2U) << "the episode's two, still its to set down";
}

// With an empty pack, the colonist harvests the food source its decision named by Memory key, even
// with another edible bush remembered on the same spot.
TEST_F(ActionSystemTest, HungerHarvestsTheSourceTheDecisionNamed) {
	auto& registry = assets::AssetRegistry::Get();
	for (const char* name : {"Flora_TestBushA", "Flora_TestBushB"}) {
		assets::AssetDefinition bush;
		bush.defName = name;
		bush.capabilities.harvestable = assets::HarvestableCapability{};
		bush.capabilities.harvestable->yieldDefName = "Berry";
		registry.registerTestDefinition(std::move(bush));
	}
	const glm::vec2 spot{5.0F, 5.0F};
	auto			colonist = createColonist(spot);
	auto*			memory = world->getComponent<Memory>(colonist);
	for (const char* name : {"Flora_TestBushA", "Flora_TestBushB"}) {
		const uint32_t id = registry.getDefNameId(name);
		memory->rememberWorldEntity(kLanding + spot, id, registry.getCapabilityMask(id));
	}
	ChainTarget named;
	named.defNameId = registry.getDefNameId("Flora_TestBushB");
		named.identity = placeKey(kLanding + spot, named.defNameId);
	named.item = registry.getDefNameId("Berry");
	named.position = kLanding + spot;
	named.goal = kLanding + spot;
	setupArrivedOnChain(colonist, "human/fetch_food", "hunger", named);

	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	ASSERT_TRUE(ecs::testing::isPerforming(*action, "harvest"));
	EXPECT_EQ(action->takeSource().sourceDefName, "Flora_TestBushB");
}

TEST_F(ActionSystemTest, StartsDrinkActionOnArrival) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);

	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_TRUE(action->isActive());
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "common/drink"));
}

TEST_F(ActionSystemTest, StartsSleepActionOnArrival) {
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/sleep", "energy");

	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_TRUE(action->isActive());
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/sleep"));
}

TEST_F(ActionSystemTest, StartsToiletActionOnArrival) {
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/relieve_bladder", "bladder");

	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_TRUE(action->isActive());
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/urinate"));
}

TEST_F(ActionSystemTest, ActionProgressesOverTime) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);

	// Start the action
	world->update(0.1F);

	auto* action = world->getComponent<Action>(colonist);
	EXPECT_EQ(action->state, ActionState::InProgress);
	float initialElapsed = action->elapsed;

	// Progress the action
	world->update(0.5F);

	EXPECT_GT(action->elapsed, initialElapsed);
}

TEST_F(ActionSystemTest, ActionCompletesAfterDuration) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);
	setNeedValue(colonist, "thirst", 50.0F);

	// Start and complete the action (a drink is 3 game minutes, 3 real seconds at 1x)
	world->update(0.1F); // Start
	world->update(3.0F); // Complete

	auto* action = world->getComponent<Action>(colonist);
	auto* task = world->getComponent<Task>(colonist);

	// Action should be cleared after completion
	EXPECT_FALSE(action->isActive());
	EXPECT_FALSE(task->isActive());
}

TEST_F(ActionSystemTest, NeedRestoredOnCompletion) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);
	setNeedValue(colonist, "thirst", 50.0F);

	// Complete the drink action
	world->update(0.1F);
	world->update(3.0F);

	auto* needs = world->getComponent<NeedsComponent>(colonist);
	// Thirst should be fully restored (water is inexhaustible)
	EXPECT_GT(needs->get("thirst").value, 50.0F);
	EXPECT_FLOAT_EQ(needs->get("thirst").value, 100.0F); // Full restoration
}

TEST_F(ActionSystemTest, DrinkFillsBladder) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);
	setNeedValue(colonist, "thirst", 50.0F);
	setNeedValue(colonist, "bladder", 80.0F);

	// Complete the drink action
	world->update(0.1F);
	world->update(3.0F);

	auto* needs = world->getComponent<NeedsComponent>(colonist);
	// Bladder should decrease by 15% (side effect)
	EXPECT_LT(needs->get("bladder").value, 80.0F);
	EXPECT_FLOAT_EQ(needs->get("bladder").value, 65.0F); // 80 - 15
}

TEST_F(ActionSystemTest, BladderDoesNotGoBelowZero) {
	auto colonist = createColonist();
	setupOnDrinkingChain(colonist);
	setNeedValue(colonist, "bladder", 5.0F); // Low bladder

	// Complete the drink action
	world->update(0.1F);
	world->update(3.0F);

	auto* needs = world->getComponent<NeedsComponent>(colonist);
	// Bladder should clamp to 0, not go negative
	EXPECT_GE(needs->get("bladder").value, 0.0F);
}

TEST_F(ActionSystemTest, ToiletFullyRelievesBladder) {
	auto colonist = createColonist();
	setupArrivedOnChain(colonist, "human/relieve_bladder", "bladder");
	setNeedValue(colonist, "bladder", 20.0F); // Low bladder

	// Complete the toilet action (2 game minutes)
	world->update(0.1F);
	world->update(3.0F);

	auto* needs = world->getComponent<NeedsComponent>(colonist);
	// Bladder should be fully restored
	EXPECT_FLOAT_EQ(needs->get("bladder").value, 100.0F);
}

TEST_F(ActionSystemTest, SleepRestorationAffectedByQuality) {
	// Ground sleep (quality 0.5) - colonist sleeping at current position
	auto colonist = createColonist({0.0F, 0.0F});
	setupArrivedOnChain(colonist, "human/sleep", "energy");

	setNeedValue(colonist, "energy", 40.0F);

	// Complete the sleep action (8 game hours)
	world->update(0.1F);
	world->update(480.0F);

	auto* needs = world->getComponent<NeedsComponent>(colonist);
	// Ground sleep restores 50% (100 * 0.5 quality)
	EXPECT_FLOAT_EQ(needs->get("energy").value, 90.0F); // 40 + 50

	// On a sleeping spot (55) the same sleep restores 55, and in a bed (70) 70: 100 at the place's quality.
	setupArrivedOnChain(colonist, "human/sleep", "energy", bedWhereHeStands(colonist, "SleepingSpot"));
	setNeedValue(colonist, "energy", 20.0F);
	world->update(0.1F);
	world->update(480.0F);
	EXPECT_NEAR(needs->get("energy").value, 75.0F, 1e-4F); // 20 + 55

	setupArrivedOnChain(colonist, "human/sleep", "energy", bedWhereHeStands(colonist));
	setNeedValue(colonist, "energy", 20.0F);
	world->update(0.1F);
	world->update(480.0F);
	EXPECT_NEAR(needs->get("energy").value, 90.0F, 1e-4F); // 20 + 70
}

// The relief for both, Bladder at 20 and Digestion at 25: both relieved, 5 game minutes, a pile where he stands. The bowels
// alone, Digestion at 60 and Bladder at 35: 4 game minutes, Bladder untouched. Which relief he takes where his walk ends is the decision's
// (AIDecisionSystemTest's relief on arrival tests).
TEST_F(ActionSystemTest, EachReliefRelievesItsNeedsAndTakesItsTime) {
	const glm::vec2 bothAt{0.0F, 0.0F};
	auto			both = createColonist(bothAt);
	setNeedValue(both, "bladder", 20.0F);
	setNeedValue(both, "digestion", 25.0F);
	setupArrivedOnChain(both, "human/relieve_both", "bladder");
	auto poopOnly = createColonist({10.0F, 0.0F});
	setNeedValue(poopOnly, "digestion", 60.0F);
	setNeedValue(poopOnly, "bladder", 35.0F);
	setupArrivedOnChain(poopOnly, "human/relieve_bowels", "digestion");

	world->update(0.1F);
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(both), "human/relieve_both"));
	EXPECT_FLOAT_EQ(world->getComponent<Action>(both)->duration, 300.0F);
	EXPECT_FLOAT_EQ(world->getComponent<Action>(poopOnly)->duration, 240.0F);
	world->update(5.0F);

	const auto* bothNeeds = world->getComponent<NeedsComponent>(both);
	EXPECT_FLOAT_EQ(bothNeeds->get("bladder").value, 100.0F);
	EXPECT_FLOAT_EQ(bothNeeds->get("digestion").value, 100.0F);
	bool pileWhereBothStood = false;
	for (auto [entity, position, appearance] : world->view<Location, Appearance>()) {
		pileWhereBothStood = pileWhereBothStood || (appearance.defName == "Misc_BioPile" && isNear(position.point, bothAt));
	}
	EXPECT_TRUE(pileWhereBothStood);
	const auto* poopNeeds = world->getComponent<NeedsComponent>(poopOnly);
	EXPECT_FLOAT_EQ(poopNeeds->get("digestion").value, 100.0F);
	EXPECT_FLOAT_EQ(poopNeeds->get("bladder").value, 35.0F) << "the bowels' relief leaves the bladder";
}

TEST_F(ActionSystemTest, PoopingSpawnsBioPile) {
	assets::AssetDefinition bioPileDef;
	bioPileDef.defName = "Misc_BioPile";
	bioPileDef.category = assets::ItemCategory::Waste;
	bioPileDef.capabilities.waste = assets::WasteCapability{};
	bioPileDef.capabilities.carryable = assets::CarryableCapability{1};
	bioPileDef.itemProperties = assets::ItemProperties{.stackSize = 20, .massKg = 0.5F};
	assets::AssetRegistry::Get().registerTestDefinition(std::move(bioPileDef));
	auto colonist = createColonist({0.0F, 0.0F});
	setupArrivedOnChain(colonist, "human/relieve_bowels", "digestion");
	setNeedValue(colonist, "digestion", 20.0F); // Low digestion

	// Count entities before (just the colonist)
	int entitiesBefore = 0;
	for (auto [entity, location] : world->view<Location>()) {
		(void)entity;
		(void)location;
		++entitiesBefore;
	}
	EXPECT_EQ(entitiesBefore, 1); // Just the colonist

	// Complete the toilet/poop action (4s for poop-only)
	world->update(0.1F);
	world->update(4.0F);

	// Count entities after (colonist + bio pile)
	int entitiesAfter = 0;
	for (auto [entity, location] : world->view<Location>()) {
		(void)entity;
		(void)location;
		++entitiesAfter;
	}
	EXPECT_EQ(entitiesAfter, 2); // Colonist + Bio Pile

	// Verify bio pile has correct appearance and position
	bool foundBioPile = false;
	for (auto [entity, location, appearance] : world->view<Location, Appearance>()) {
		if (appearance.defName == "Misc_BioPile") {
			foundBioPile = true;
			// Bio pile should be at the action's target position (colonist position in this test)
			// The colonist was set up at (0.0, 0.0) which becomes the action's target
			EXPECT_TRUE(isNear(location.point, glm::vec2(0.0F, 0.0F)));
			const auto* stack = world->getComponent<ResourceStack>(entity);
			ASSERT_NE(stack, nullptr) << "a loose pile, to be hauled as any other";
			EXPECT_EQ(stack->quantity, 1U);
			const uint32_t item = assets::AssetRegistry::Get().getDefNameId("Misc_BioPile");
			EXPECT_EQ(world->getSystem<ActionSystem>().loosePiles().find(*world, item, location.point), entity);
		}
	}
	EXPECT_TRUE(foundBioPile);
}

TEST_F(ActionSystemTest, PeeingDoesNotSpawnBioPile) {
	auto colonist = createColonist({0.0F, 0.0F});
	setupArrivedOnChain(colonist, "human/relieve_bladder", "bladder");
	setNeedValue(colonist, "bladder", 20.0F);	// Low bladder
	setNeedValue(colonist, "digestion", 100.0F); // Full digestion (no poop needed)

	// Count entities before
	int entitiesBefore = 0;
	for (auto [entity, location] : world->view<Location>()) {
		(void)entity;
		(void)location;
		++entitiesBefore;
	}
	EXPECT_EQ(entitiesBefore, 1);

	// Complete the toilet/pee action (2s for pee-only)
	world->update(0.1F);
	world->update(2.0F);

	// Count entities after (should still be just colonist)
	int entitiesAfter = 0;
	for (auto [entity, location] : world->view<Location>()) {
		(void)entity;
		(void)location;
		++entitiesAfter;
	}
	EXPECT_EQ(entitiesAfter, 1); // Just the colonist, no bio pile
}

// =============================================================================
// Goal-driven craft pipeline integration (harvest -> inventory-haul -> craft credit)
// =============================================================================

// Fixture variant that wires the GoalTaskRegistry so we can drive the goal-driven
// harvest/haul completion paths through ActionSystem deterministically. This exercises the
// exact ActionSystem code the runtime app would, without depending on world geography
// (Reed/WoodyBush only spawn in Wetland/Grassland/Forest, not Beach).
class ActionSystemGoalTest : public ::testing::Test {
  protected:
	void SetUp() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		world = std::make_unique<World>();
		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	/// The shipped chains, wired into the actions by the first chain a test starts; kept past the world.
	ecs::testing::WiredChains shippedChains;
	std::unique_ptr<World>	  world;
};

// A cut toward a root becomes its own deposit leg the moment it lands: the cut's chain walks on to the root's
// destination, its Use drops, and it brings what the root still needs (In-flight and Inbound). No Haul goal is spawned
// and the yield never sits uncommitted in the pack. The deposit then MOVES the materials into the station's store.
TEST_F(ActionSystemGoalTest, HarvestBecomesItsDepositLegAndDeliversTheYield) {
	auto& registry = GoalTaskRegistry::Get();
	assets::AssetDefinition stick;
	stick.defName = "Stick";
	stick.label = "Stick";
	stick.category = assets::ItemCategory::RawMaterial;
	stick.itemProperties = assets::ItemProperties{};
	stick.itemProperties->stackSize = 20;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stick));
	const uint32_t stickId = assets::AssetRegistry::Get().getDefNameId("Stick");
	// A bush of three sticks a cut takes 4 s at the untrained rate (durability 40).
	assets::AssetDefinition bush;
	bush.defName = "Flora_WoodyBush";
	assets::HarvestableCapability cut;
	cut.yieldDefName = "Stick";
	cut.amountMin = 3;
	cut.amountMax = 3;
	cut.durability = 40.0F;
	cut.destructive = false;
	cut.regrowthTime = 0.0F;
	bush.capabilities.harvestable = cut;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(bush));
	const uint32_t bushId = assets::AssetRegistry::Get().getDefNameId("Flora_WoodyBush");

	assets::RecipeDef recipe;
	recipe.defName = "Recipe_TwoStick";
	recipe.label = "Two Stick";
	recipe.inputs.push_back({"Stick", 2});
	recipe.workAmount = assets::kTestRecipeWorkAmount;
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	// A crafting station entity: WorkQueue marks it a station; Inventory is its material store.
	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(5.0F, 0.0F));
	WorkQueue stationQueue;
	stationQueue.addJob("Recipe_TwoStick", 1);
	world->addComponent<WorkQueue>(station, std::move(stationQueue));
	world->addComponent<Inventory>(station, Inventory::createForStorage());

	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = fromLanding(5.0F, 0.0F);
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask harvest;
	harvest.destinationPosition = world::test::origin();
	harvest.type = GoalType::Harvest;
	harvest.owner = GoalOwner::CraftingGoalSystem;
	harvest.destinationEntity = station;
	harvest.destinationPosition = kLanding;
	harvest.parentGoalId = craftId;
	harvest.yieldDefNameId = stickId;
	const uint64_t harvestId = registry.createGoal(std::move(harvest));

	// The cut's chain as its selection starts it: Use on the bush and the cut's expected yield toward the root.
	auto colonist = createColonist({1.0F, 1.0F});
	world->getComponent<Memory>(colonist)->rememberWorldEntity(
		fromLanding(1.0F, 1.0F), bushId, assets::AssetRegistry::Get().getCapabilityMask(bushId)
	);
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "cut_for_goal",
			{.source = harvestSource(bushId, stickId, {1.0F, 1.0F}, {1.0F, 1.0F}),
			 .destination = destinationAt(station, {5.0F, 0.0F}),
			 .goal = {.goalId = harvestId, .rootGoalId = craftId, .item = stickId, .quantity = 3, .expectedYield = 3}}
		),
		ChainRun::Running
	);
	auto*		   task = world->getComponent<Task>(colonist);
	const uint64_t instance = task->instanceId;
	ASSERT_EQ(task->claims.size(), 2);
	ASSERT_EQ(task->claims[0].kind(), ClaimKind::Use);
	ASSERT_EQ(task->claims[1].kind(), ClaimKind::InFlight);
	ASSERT_EQ(task->claims[1].quantity(), 3U);

	world->update(0.1F); // start
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "harvest"));
	world->update(5.0F); // complete (duration 4s)

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(inventory->getQuantity("Stick"), 3U) << "the cut lands in the pack";
	ASSERT_TRUE(ecs::testing::isRunning(ecs::testing::shippedEntries(), *task, "cut_and_carry_in")) << "the task carries on as its deposit leg";
	EXPECT_TRUE(walksToDestination(*task));
	EXPECT_EQ(task->chain.goal.rootGoalId, craftId);
		EXPECT_EQ(task->chain.destination.entity(), station);
	EXPECT_EQ(task->chain.goodsClaimed, 2U) << "capped at what the root still needs; the third stick is uncommitted";
	EXPECT_EQ(task->state, TaskState::Moving);
	EXPECT_TRUE(isNear(task->targetPosition, glm::vec2(5.0F, 0.0F)));
	EXPECT_EQ(task->instanceId, instance) << "the same task, so the same claims holder";
	ASSERT_EQ(task->claims.size(), 2);
	for (const Claim& claim : task->claims) {
		EXPECT_NE(claim.kind(), ClaimKind::Use);
		EXPECT_EQ(claim.quantity(), 2U);
	}
	EXPECT_EQ(registry.getChildGoals(craftId).size(), 1U) << "no Haul goal is spawned for the yield";

	// Arrive and deposit: the store gets exactly the recipe's two, the colonist keeps the third.
	ecs::setPosition(*world, colonist, fromLanding(5.0F, 0.0F));
	task->state = TaskState::Arrived;
	world->update(0.1F);
	world->update(2.0F);

	EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Stick"), 2U);
	EXPECT_EQ(inventory->getQuantity("Stick"), 1U);
	EXPECT_FALSE(task->isActive());
	EXPECT_TRUE(task->claims.empty());
	EXPECT_EQ(registry.remainingNeed(*world, craftId, stickId, NeedBasis::Stock), 0U);
}

// Storage-to-storage pull (storage priority): the pull's chain withdraws, then deposits. Its withdraw takes the item
// OUT of the source storage container's Inventory and into the colonist's; the chain walks on to its deposit, which
// lands it in the destination storage container and credits the umbrella goal. Mirrors the loose-pickup haul test but
// the source is a storage container.
TEST_F(ActionSystemGoalTest, WithdrawPullsFromSourceContainerThenDepositsIntoDestinationContainer) {
	// PlantFiber: a 1-hand carryable that lives in the pack (simpler than two-hand Wood).
	assets::AssetDefinition fiberDef;
	fiberDef.defName = "PlantFiber";
	fiberDef.label = "Plant Fiber";
	fiberDef.handsRequired = 1;
	fiberDef.category = assets::ItemCategory::RawMaterial;
	fiberDef.itemProperties = assets::ItemProperties{};
	fiberDef.itemProperties->stackSize = 50;
	fiberDef.itemProperties->massKg = 0.1F; // light: carry weight never binds
	assets::AssetRegistry::Get().registerTestDefinition(std::move(fiberDef));
	const std::string item = "PlantFiber";

	auto& registry = GoalTaskRegistry::Get();
	const glm::vec2 srcPos{1.0F, 1.0F};
	const glm::vec2 destPos{20.0F, 20.0F};

	// Source storage container (lower priority) holding 8 PlantFiber.
	const EntityID sourceContainer = world->createEntity();
	ecs::setPosition(*world, sourceContainer, kLanding + srcPos);
	world->addComponent<Inventory>(sourceContainer, Inventory::createForStorage());
	addItem(*world->getComponent<Inventory>(sourceContainer), item, 8);

	// Destination storage container (higher priority), empty.
	const EntityID destinationContainer = world->createEntity();
	ecs::setPosition(*world, destinationContainer, kLanding + destPos);
	world->addComponent<Inventory>(destinationContainer, Inventory::createForStorage());

	// The umbrella Haul goal (StorageGoalSystem) wanting PlantFiber in the dest storage container.
	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::StorageGoalSystem;
	haul.destinationEntity = destinationContainer;
	haul.destinationPosition = kLanding + destPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId(item)};
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// Colonist standing on the source storage container, the pull's chain started at its withdraw.
	auto		   colonist = createColonist(srcPos);
	const uint32_t itemId = assets::AssetRegistry::Get().getDefNameId(item);
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "pull_from_container",
			{.source = containerSource(sourceContainer, itemId, srcPos, 5),
			 .destination = destinationAt(destinationContainer, destPos),
			 .goal = {.goalId = haulId, .rootGoalId = haulId, .item = itemId, .quantity = 5}}
		),
		ChainRun::Running
	);
	auto* task = world->getComponent<Task>(colonist);

	// --- Phase 1: Withdraw removes from the source storage container and adds to the colonist. ---
	world->update(0.1F); // the chain starts its withdraw where he stands
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_NE(action, nullptr);
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "withdraw")) << "phase-1 of a pull is a Withdraw, not a ground Pickup";
	world->update(1.0F); // complete the Withdraw (duration 0.5s) -> chain hands off to deposit

	auto* inventory = world->getComponent<Inventory>(colonist);
	auto* srcStore = world->getComponent<Inventory>(sourceContainer);
	ASSERT_NE(inventory, nullptr);
	ASSERT_NE(srcStore, nullptr);
	EXPECT_EQ(inventory->getQuantity(item), 5U) << "Withdraw moved 5 into the colonist";
	EXPECT_EQ(srcStore->getQuantity(item), 3U) << "source storage container drained by exactly the withdrawn 5 (8 - 5)";

	// The chain handed off to the deposit leg (same as a Pickup): task re-pointed at the dest storage container.
	EXPECT_EQ(task->state, TaskState::Moving) << "Withdraw triggers the Pickup-style handoff to deposit";
	EXPECT_TRUE(isNear(task->targetPosition, destPos));
	EXPECT_TRUE(walksToDestination(*task)) << "chain advanced toward the deposit leg";

	// --- Phase 2: arrive at the dest storage container; the carried item deposits + credits the umbrella. ---
	ecs::setPosition(*world, colonist, kLanding + destPos);
	task->state = TaskState::Arrived;

	world->update(0.1F); // start Deposit
	world->update(2.0F); // complete (Deposit duration 1s)

	auto* destStore = world->getComponent<Inventory>(destinationContainer);
	ASSERT_NE(destStore, nullptr);
	EXPECT_EQ(destStore->getQuantity(item), 5U) << "the withdrawn item landed in the destination storage container";
	EXPECT_EQ(inventory->getQuantity(item), 0U) << "colonist's pack emptied on deposit";
	// The umbrella goal stays live while the storage container
	// has free slots; it is NOT removed after a single stack.
	ASSERT_NE(registry.getGoal(haulId), nullptr) << "umbrella goal persists while the dest storage container has room";
}

// Storage-to-storage pull of a REAL two-hand good (Wood, handsRequired==2). Unlike the one-hand
// PlantFiber pull above, Wood cannot enter the backpack: the Withdraw must seat it into the HANDS
// as an armful, or the deposit leg's removeFromHands finds empty hands and strands the good. This
// is the spec's headline Wood storage-container-to-storage-container case (storage-system.md). Assert: the source storage container drains by
// the pulled qty, the good rides in the hands during carry (getQuantity backpack == 0), and the
// deposit lands it in the dest storage container with the umbrella credited.
TEST_F(ActionSystemGoalTest, WithdrawTwoHandWoodRidesInHandsThenDepositsIntoDestinationContainer) {
	// Wood: a two-hand bulk material at 2.5 kg/unit, stackSize 40. handsRequired==2 routes it to the
	// hands as an armful, never the pack (the 35 kg cap allows 14 units, well above the 5 pulled here).
	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.handsRequired = 2;
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	woodDef.itemProperties->massKg = 2.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));
	const std::string item = "Wood";

	auto& registry = GoalTaskRegistry::Get();
	const glm::vec2 srcPos{1.0F, 1.0F};
	const glm::vec2 destPos{20.0F, 20.0F};

	// Source storage container (lower priority) holding 8 Wood. A storage container holds goods in slots regardless of
	// the colonist hand rule, so seeding two-hand Wood here is fine.
	const EntityID sourceContainer = world->createEntity();
	ecs::setPosition(*world, sourceContainer, kLanding + srcPos);
	world->addComponent<Inventory>(sourceContainer, Inventory::createForStorage());
	addItem(*world->getComponent<Inventory>(sourceContainer), item, 8);

	// Destination storage container (higher priority), empty.
	const EntityID destinationContainer = world->createEntity();
	ecs::setPosition(*world, destinationContainer, kLanding + destPos);
	world->addComponent<Inventory>(destinationContainer, Inventory::createForStorage());

	// The umbrella Haul goal (StorageGoalSystem) wanting Wood in the dest storage container.
	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::StorageGoalSystem;
	haul.destinationEntity = destinationContainer;
	haul.destinationPosition = kLanding + destPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId(item)};
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// Colonist standing on the source storage container, the pull's chain started at its withdraw.
	auto		   colonist = createColonist(srcPos);
	const uint32_t itemId = assets::AssetRegistry::Get().getDefNameId(item);
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "pull_from_container",
			{.source = containerSource(sourceContainer, itemId, srcPos, 5),
			 .destination = destinationAt(destinationContainer, destPos),
			 .goal = {.goalId = haulId, .rootGoalId = haulId, .item = itemId, .quantity = 5}}
		),
		ChainRun::Running
	);
	auto* task = world->getComponent<Task>(colonist);

	// --- Phase 1: Withdraw removes from the source storage container and seats the armful into the hands. ---
	world->update(0.1F); // the chain starts its withdraw where he stands
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_NE(action, nullptr);
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "withdraw")) << "phase-1 of a pull is a Withdraw, not a ground Pickup";
	world->update(1.0F); // complete the Withdraw (duration 0.5s) -> chain hands off to deposit

	auto* inventory = world->getComponent<Inventory>(colonist);
	auto* srcStore = world->getComponent<Inventory>(sourceContainer);
	ASSERT_NE(inventory, nullptr);
	ASSERT_NE(srcStore, nullptr);
	// The good rides in the HANDS, not the pack: a two-hand armful. getQuantity counts only the
	// backpack, so it must read 0 while handHeldQuantity reads the withdrawn 5.
	EXPECT_EQ(ecs::handHeldQuantity(*inventory, item), 5U) << "two-hand Wood withdrawn into the hands as an armful";
	EXPECT_EQ(inventory->getQuantity(item), 0U) << "two-hand Wood never enters the backpack";
	EXPECT_TRUE(inventory->isHolding(item)) << "the armful occupies the hands during carry";
	EXPECT_EQ(srcStore->getQuantity(item), 3U) << "source storage container drained by exactly the withdrawn 5 (8 - 5)";

	// The chain handed off to the deposit leg (same as a Pickup): task re-pointed at the dest storage container.
	EXPECT_EQ(task->state, TaskState::Moving) << "Withdraw triggers the Pickup-style handoff to deposit";
	EXPECT_TRUE(isNear(task->targetPosition, destPos));
	EXPECT_TRUE(walksToDestination(*task)) << "chain advanced toward the deposit leg";

	// --- Phase 2: arrive at the dest storage container; the hand-carried armful deposits + credits the umbrella. ---
	ecs::setPosition(*world, colonist, kLanding + destPos);
	task->state = TaskState::Arrived;

	world->update(0.1F); // start Deposit
	world->update(2.0F); // complete (Deposit duration 1s)

	auto* destStore = world->getComponent<Inventory>(destinationContainer);
	ASSERT_NE(destStore, nullptr);
	EXPECT_EQ(destStore->getQuantity(item), 5U) << "the hand-carried two-hand Wood landed in the destination storage container";
	EXPECT_EQ(ecs::handHeldQuantity(*inventory, item), 0U) << "colonist's hands emptied on deposit (removeFromHands)";
	ASSERT_NE(registry.getGoal(haulId), nullptr) << "umbrella goal persists while the dest storage container has room";
}

// The craft-station deposit is METERED to the recipe's remaining need: a colonist carrying more
// than the recipe wants deposits only the shortfall and KEEPS the surplus. The station store
// therefore never banks excess beyond its bill of materials (same invariant as a build site).
TEST_F(ActionSystemGoalTest, CraftDepositMetersToRecipeNeedAndKeepsSurplus) {
	// PlantFiber: a 1-hand carryable. Recipe wants 1; the colonist will carry 3.
	assets::AssetDefinition fiberDef;
	fiberDef.defName = "PlantFiber";
	fiberDef.label = "Plant Fiber";
	fiberDef.handsRequired = 1;
	fiberDef.category = assets::ItemCategory::RawMaterial;
	fiberDef.capabilities.carryable = assets::CarryableCapability{1};
	fiberDef.itemProperties = assets::ItemProperties{};
	fiberDef.itemProperties->stackSize = 10;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(fiberDef));

	assets::RecipeDef recipe;
	recipe.defName = "Recipe_OneFiber";
	recipe.label = "One Fiber";
	recipe.inputs.push_back({"PlantFiber", 1}); // recipe needs exactly 1
	recipe.workAmount = assets::kTestRecipeWorkAmount;
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	auto&			registry = GoalTaskRegistry::Get();
	const glm::vec2 stationPos{5.0F, 0.0F};

	const EntityID station = world->createEntity();
	ecs::setPosition(*world, station, kLanding + stationPos);
	WorkQueue stationQueue;
	stationQueue.addJob("Recipe_OneFiber", 1);
	world->addComponent<WorkQueue>(station, std::move(stationQueue));
	world->addComponent<Inventory>(station, Inventory::createForStorage());

	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = kLanding + stationPos;
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::CraftingGoalSystem;
	haul.destinationEntity = station;
	haul.destinationPosition = kLanding + stationPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("PlantFiber")};
	haul.parentGoalId = craftId;
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// Colonist carries 3 PlantFiber (over-cut a Reed), standing at the station, delivering.
	auto colonist = createColonist(stationPos);
	addItem(*world->getComponent<Inventory>(colonist), "PlantFiber", 3);
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "carry_in",
			{.destination = destinationAt(station, stationPos),
			 .goal = {.goalId = haulId, .rootGoalId = craftId, .item = assets::AssetRegistry::Get().getDefNameId("PlantFiber"), .quantity = 1, .carried = true}}
		),
		ChainRun::Running
	);

	world->update(0.1F); // start deposit
	world->update(2.0F); // complete

	auto* store = world->getComponent<Inventory>(station);
	ASSERT_NE(store, nullptr);
	EXPECT_EQ(store->getQuantity("PlantFiber"), 1U) << "Station holds exactly the recipe need, no surplus";
	EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("PlantFiber"), 2U)
	    << "The 2 surplus units stay on the colonist";
}

/// A crafting station at `at` whose one job is `recipe`, with its material store, the destination a craft's goods go to.
EntityID addStation(World& world, glm::vec2 at, const char* recipe) {
	const EntityID station = world.createEntity();
	ecs::setPosition(world, station, kLanding + at);
	WorkQueue queue;
	queue.addJob(recipe, 1);
	world.addComponent<WorkQueue>(station, std::move(queue));
	world.addComponent<Inventory>(station, Inventory::createForStorage());
	return station;
}

// A craft fetch from a multi-unit ground PILE takes only the remaining recipe need and leaves the
// rest in the pile (the pile is at a known, reachable spot). Pile of 7, recipe needs 2 -> pick up
// 2, pile keeps 5. (Contrast with a harvest, which takes all it can carry; see the harvest tests.)
TEST_F(ActionSystemGoalTest, CraftFetchFromPileTakesOnlyRemainingNeedLeavesRest) {
	assets::AssetDefinition stoneDef;
	stoneDef.defName = "SmallStone";
	stoneDef.label = "Small Stone";
	stoneDef.handsRequired = 1;
	stoneDef.category = assets::ItemCategory::RawMaterial;
	stoneDef.capabilities.carryable = assets::CarryableCapability{1};
	stoneDef.itemProperties = assets::ItemProperties{};
	stoneDef.itemProperties->stackSize = 10;
	stoneDef.itemProperties->massKg = 0.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stoneDef));
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_TwoStone";
	recipe.label = "Two Stone";
	recipe.inputs.push_back({"SmallStone", 2});
	recipe.workAmount = assets::kTestRecipeWorkAmount;
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	auto&			registry = GoalTaskRegistry::Get();
	const glm::vec2 pilePos{1.0F, 1.0F};
	const glm::vec2 stationPos{5.0F, 0.0F};
	const EntityID	station = addStation(*world, stationPos, "Recipe_TwoStone");

	// Craft goal needs 2 SmallStone; the child craft-haul fetches them.
	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = kLanding + stationPos;
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::CraftingGoalSystem;
	haul.destinationEntity = station;
	haul.destinationPosition = kLanding + stationPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("SmallStone")};
	haul.parentGoalId = craftId;
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// A loose ResourceStack PILE of 7 SmallStone at the source.
	auto pile = world->createEntity();
	ecs::setPosition(*world, pile, kLanding + pilePos);
	world->addComponent<Appearance>(pile, Appearance{"SmallStone", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId("SmallStone"), kLanding + pilePos, 7);

	auto colonist = createColonist(pilePos);
	auto* memory = world->getComponent<Memory>(colonist);
	const uint32_t stoneId = assets::AssetRegistry::Get().getDefNameId("SmallStone");
	memory->rememberWorldEntity(kLanding + pilePos, stoneId, assets::AssetRegistry::Get().getCapabilityMask(stoneId));
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "haul_pile",
			{.source = pileSource(stoneId, pilePos, 2),
			 .destination = destinationAt(station, stationPos),
			 .goal = {.goalId = haulId, .rootGoalId = craftId, .item = stoneId, .quantity = 2}}
		),
		ChainRun::Running
	);

	world->update(0.1F); // start Pickup
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "pickup"));
	world->update(1.0F); // complete

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(inventory->getQuantity("SmallStone"), 2U) << "Picked up exactly the recipe need (2)";
	auto* stack = world->getComponent<ResourceStack>(pile);
	ASSERT_NE(stack, nullptr) << "Pile survives -- it still holds the surplus";
	EXPECT_EQ(stack->quantity, 5U) << "The other 5 stay in the pile";
}

// A HARVEST takes the whole yield up to carry capacity even when it exceeds the recipe need: a
// far harvest spot shouldn't strand cut resources, so the surplus rides along (the deposit later
// meters only the need into the station). Yield 5 for a recipe wanting 2 -> the colonist carries 5.
TEST_F(ActionSystemGoalTest, HarvestTakesFullYieldEvenAboveRecipeNeed) {
	assets::AssetDefinition fiberDef;
	fiberDef.defName = "PlantFiber";
	fiberDef.label = "Plant Fiber";
	fiberDef.handsRequired = 1;
	fiberDef.category = assets::ItemCategory::RawMaterial;
	fiberDef.itemProperties = assets::ItemProperties{};
	fiberDef.itemProperties->stackSize = 10;
	fiberDef.itemProperties->massKg = 0.1F; // light: weight never binds below 5
	assets::AssetRegistry::Get().registerTestDefinition(std::move(fiberDef));
	// Reed yields 5 PlantFiber (source defName differs from the yield -> harvest path, not a pickup), cut in 4 s.
	assets::AssetDefinition reed;
	reed.defName = "Flora_Reed";
	assets::HarvestableCapability cut;
	cut.yieldDefName = "PlantFiber";
	cut.amountMin = 5;
	cut.amountMax = 5;
	cut.durability = 40.0F;
	cut.destructive = true;
	cut.regrowthTime = 0.0F;
	reed.capabilities.harvestable = cut;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(reed));
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_TwoFiber";
	recipe.label = "Two Fiber";
	recipe.inputs.push_back({"PlantFiber", 2});
	recipe.workAmount = assets::kTestRecipeWorkAmount;
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	auto&		   registry = GoalTaskRegistry::Get();
	const glm::vec2 reedPos{1.0F, 1.0F};
	const glm::vec2 stationPos{5.0F, 0.0F};
	const EntityID	station = addStation(*world, stationPos, "Recipe_TwoFiber");

	// Craft goal needs only 2 PlantFiber; the child Harvest cuts a Reed that yields 5.
	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = kLanding + stationPos;
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask harvest;
	harvest.type = GoalType::Harvest;
	harvest.owner = GoalOwner::CraftingGoalSystem;
	harvest.destinationEntity = station;
	harvest.destinationPosition = kLanding + stationPos;
	harvest.parentGoalId = craftId;
	harvest.status = GoalStatus::Available;
	const uint64_t harvestId = registry.createGoal(std::move(harvest));

	auto		   colonist = createColonist(reedPos);
	const uint32_t reedId = assets::AssetRegistry::Get().getDefNameId("Flora_Reed");
	const uint32_t fiberId = assets::AssetRegistry::Get().getDefNameId("PlantFiber");
	world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + reedPos, reedId, assets::AssetRegistry::Get().getCapabilityMask(reedId));
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "cut_for_goal",
			{.source = harvestSource(reedId, fiberId, reedPos, reedPos),
			 .destination = destinationAt(station, stationPos),
			 .goal = {.goalId = harvestId, .rootGoalId = craftId, .item = fiberId, .quantity = 2, .expectedYield = 2}}
		),
		ChainRun::Running
	);

	world->update(0.1F); // start
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "harvest"));
	world->update(5.0F); // complete (4s)

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(inventory->getQuantity("PlantFiber"), 5U)
	    << "Harvest carries the full yield (5), not just the recipe need (2)";
}

// Two-phase loose-ground craft fetch haul: pick a loose SmallStone off the ground, then deposit
// it INTO the crafting station's store. Two rules are guarded here:
//
//  1. Deposit-leg commitment. The pickup must re-arm movement (state Moving + active
//     MovementTarget pointed at the station) so the colonist drives itself to the deposit: the
//     deposit leg is the SAME task, which no decision re-paths, so a pickup that left movement off
//     would freeze the colonist on the pickup spot.
//
//  2. Per-trip credit. Each fetch+deposit MOVES one stone from the pack into the station store
//     (the pack empties) and credits the goal once. A recipe needing 2 takes two trips; the second
//     deposit can't double-count the first stone because that stone already left the pack.
TEST_F(ActionSystemGoalTest, LooseFetchHaulCommitsToDepositAndCreditsCraftStationOnce) {
	// SmallStone: a 1-hand carryable raw material (rides in the backpack).
	assets::AssetDefinition stoneDef;
	stoneDef.defName = "SmallStone";
	stoneDef.label = "Small Stone";
	stoneDef.handsRequired = 1;
	stoneDef.category = assets::ItemCategory::RawMaterial;
	stoneDef.capabilities.carryable = assets::CarryableCapability{1};
	stoneDef.itemProperties = assets::ItemProperties{};
	stoneDef.itemProperties->stackSize = 10;
	stoneDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stoneDef));

	// The deposit meters to the station's remaining recipe need, so queue a real recipe (2 stone).
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_TwoStone";
	recipe.label = "Two Stone";
	recipe.inputs.push_back({"SmallStone", 2});
	recipe.workAmount = assets::kTestRecipeWorkAmount;
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	auto&			registry = GoalTaskRegistry::Get();
	const glm::vec2 sourcePos{1.0F, 1.0F};
	const glm::vec2 stationPos{5.0F, 0.0F};

	// A crafting station entity with a material store.
	const EntityID station = world->createEntity();
	ecs::setPosition(*world, station, kLanding + stationPos);
	WorkQueue stationQueue;
	stationQueue.addJob("Recipe_TwoStone", 1);
	world->addComponent<WorkQueue>(station, std::move(stationQueue));
	world->addComponent<Inventory>(station, Inventory::createForStorage());

	// Craft goal needs 2 SmallStone; child craft-haul goal is available to fetch.
	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = kLanding + stationPos;
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::CraftingGoalSystem;
	haul.destinationEntity = station;
	haul.destinationPosition = kLanding + stationPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("SmallStone")};
	haul.parentGoalId = craftId;
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// A loose SmallStone the colonist remembers at the source.
	auto colonist = createColonist(sourcePos);
	auto* memory = world->getComponent<Memory>(colonist);
	memory->rememberWorldEntity(
		kLanding + sourcePos, assets::AssetRegistry::Get().getDefNameId("SmallStone"),
		assets::AssetRegistry::Get().getCapabilityMask(assets::AssetRegistry::Get().getDefNameId("SmallStone")));
	// The pile entity the Pickup will find at the source (Appearance defName == the material).
	auto pile = world->createEntity();
	ecs::setPosition(*world, pile, kLanding + sourcePos);
	world->addComponent<Appearance>(pile, Appearance{"SmallStone", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});

	const uint32_t stoneId = assets::AssetRegistry::Get().getDefNameId("SmallStone");
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "haul_pile",
			{.source = pileSource(stoneId, sourcePos, 1),
			 .destination = destinationAt(station, stationPos),
			 .goal = {.goalId = haulId, .rootGoalId = craftId, .item = stoneId, .quantity = 1}}
		),
		ChainRun::Running
	);
	auto* task = world->getComponent<Task>(colonist);

	// --- Phase 1: Pickup the loose stone ---
	world->update(0.1F); // start Pickup
	world->update(1.0F); // complete (Pickup duration 0.5s)

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(inventory->getQuantity("SmallStone"), 1U) << "Loose stone collected into the backpack";

	// Deposit-leg commitment: the pickup must hand off to a self-driving deposit, NOT freeze.
	EXPECT_EQ(task->state, TaskState::Moving) << "Pickup re-arms the task to drive to the station";
	EXPECT_TRUE(walksToDestination(*task)) << "Chain advanced: pickup (0) -> deposit (1)";
	auto* movement = world->getComponent<MovementTarget>(colonist);
	ASSERT_NE(movement, nullptr);
	EXPECT_TRUE(movement->active) << "Movement re-armed toward the station";
	EXPECT_TRUE(isNear(movement->target, stationPos));

	// --- Phase 2: arrive at the station and deposit ---
	ecs::setPosition(*world, colonist, kLanding + stationPos);
	task->state = TaskState::Arrived;

	world->update(0.1F); // start Deposit
	world->update(2.0F); // complete (Deposit duration 1s)

	auto* stationStore = world->getComponent<Inventory>(station);
	ASSERT_NE(stationStore, nullptr);
	EXPECT_EQ(inventory->getQuantity("SmallStone"), 0U) << "Craft delivery moves the stone out of the pack";
	EXPECT_EQ(stationStore->getQuantity("SmallStone"), 1U) << "The stone now lives in the station store";
	ASSERT_NE(registry.getGoal(haulId), nullptr) << "Goal still wants a 2nd stone, not yet retired";

	// --- No double-count: a carry-in of what he carries, started with an EMPTY pack, stages nothing
	// (the first stone already left for the station). The colonist must fetch a 2nd unit. ---
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "carry_in",
			{.destination = destinationAt(station, stationPos),
			 .goal = {.goalId = haulId, .rootGoalId = craftId, .item = stoneId, .quantity = 1, .carried = true}}
		),
		ChainRun::Running
	);

	world->update(0.1F);
	world->update(2.0F);

	ASSERT_NE(registry.getGoal(haulId), nullptr) << "Goal must survive an empty-pack deposit attempt";
	EXPECT_EQ(stationStore->getQuantity("SmallStone"), 1U) << "Empty-pack deposit adds nothing to the station";
}

// A pickup whose source another colonist took first collects nothing, so the haul ends at the source
// instead of walking to storage to deposit an empty pack.
TEST_F(ActionSystemGoalTest, PickupFromAGoneSourceEndsTheHaul) {
	assets::AssetDefinition stoneDef;
	stoneDef.defName = "SmallStone";
	stoneDef.label = "Small Stone";
	stoneDef.handsRequired = 1;
	stoneDef.category = assets::ItemCategory::RawMaterial;
	stoneDef.capabilities.carryable = assets::CarryableCapability{1};
	stoneDef.itemProperties = assets::ItemProperties{};
	stoneDef.itemProperties->stackSize = 10;
	stoneDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stoneDef));
	world->getSystem<ActionSystem>().setTakeSourceCallback(
		[](const std::string& /*defName*/, world::WorldPoint /*at*/, ActionSystem::SourceTake /*take*/, float /*seconds*/) {
			return ActionSystem::SourceState::Gone;
		}
	);

	const glm::vec2 sourcePos{1.0F, 1.0F};
	const glm::vec2 storagePos{5.0F, 0.0F};
	auto			colonist = createColonist(sourcePos);
	const uint32_t	stoneId = assets::AssetRegistry::Get().getDefNameId("SmallStone");
	world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + sourcePos, stoneId, assets::AssetRegistry::Get().getCapabilityMask(stoneId));
	// The storage container the haul would carry the stone to.
	const EntityID container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + storagePos);
	world->addComponent<Inventory>(container, Inventory::createForStorage());
	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::StorageGoalSystem;
	haul.destinationEntity = container;
	haul.destinationPosition = kLanding + storagePos;
	haul.acceptedDefNameIds = {stoneId};
	haul.status = GoalStatus::Available;
	const uint64_t haulId = GoalTaskRegistry::Get().createGoal(std::move(haul));
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "haul_pile",
			{.source = pileSource(stoneId, sourcePos, 1),
			 .destination = destinationAt(container, storagePos),
			 .goal = {.goalId = haulId, .rootGoalId = haulId, .item = stoneId, .quantity = 1}}
		),
		ChainRun::Running
	);
	auto* task = world->getComponent<Task>(colonist);

	world->update(0.1F); // start Pickup
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "pickup")) << "precondition: the pickup started";
	world->update(1.0F); // complete

	EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("SmallStone"), 0U);
	EXPECT_FALSE(task->isActive()) << "the haul ends at the source";
	EXPECT_FALSE(world->getComponent<MovementTarget>(colonist)->active) << "no walk to storage";
}

// A loose fetch where the source pile sits right beside the crafting station -- within arrival
// tolerance, so the colonist standing on the source is ALSO "at" the station. A position-only
// phase check would skip the pickup and deposit an EMPTY pack, fail, and re-issue the same fetch
// every tick -- an infinite loop that strands the craft with the material still on the ground.
// The leg is carry-state-first: not carrying -> pick up, even when also in range of the destination.
TEST_F(ActionSystemGoalTest, LooseFetchPicksUpWhenSourceOverlapsStation) {
	assets::AssetDefinition stoneDef;
	stoneDef.defName = "SmallStone";
	stoneDef.label = "Small Stone";
	stoneDef.handsRequired = 1;
	stoneDef.category = assets::ItemCategory::RawMaterial;
	stoneDef.capabilities.carryable = assets::CarryableCapability{1};
	stoneDef.itemProperties = assets::ItemProperties{};
	stoneDef.itemProperties->stackSize = 10;
	stoneDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stoneDef));

	auto& registry = GoalTaskRegistry::Get();
	// Source and station overlap: 0.3 m apart, inside the 0.5 m arrival tolerance. The colonist
	// standing on the source is simultaneously atSource and atTarget.
	const glm::vec2 sourcePos{1.0F, 1.0F};
	const glm::vec2 stationPos{1.3F, 1.0F};

	const EntityID station = world->createEntity();
	ecs::setPosition(*world, station, kLanding + stationPos);
	world->addComponent<WorkQueue>(station, WorkQueue{});
	world->addComponent<Inventory>(station, Inventory::createForStorage());

	GoalTask craft;
	craft.type = GoalType::Craft;
	craft.owner = GoalOwner::CraftingGoalSystem;
	craft.destinationEntity = station;
	craft.destinationPosition = kLanding + stationPos;
	craft.status = GoalStatus::Blocked;
	const uint64_t craftId = registry.createGoal(std::move(craft));

	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::CraftingGoalSystem;
	haul.destinationEntity = station;
	haul.destinationPosition = kLanding + stationPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("SmallStone")};
	haul.parentGoalId = craftId;
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// Colonist standing on the loose stone (which it remembers), empty pack.
	auto  colonist = createColonist(sourcePos);
	auto* memory = world->getComponent<Memory>(colonist);
	memory->rememberWorldEntity(
		kLanding + sourcePos, assets::AssetRegistry::Get().getDefNameId("SmallStone"),
		assets::AssetRegistry::Get().getCapabilityMask(
			assets::AssetRegistry::Get().getDefNameId("SmallStone")));
	auto pile = world->createEntity();
	ecs::setPosition(*world, pile, kLanding + sourcePos);
	world->addComponent<Appearance>(pile, Appearance{"SmallStone", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});

	const uint32_t stoneId = assets::AssetRegistry::Get().getDefNameId("SmallStone");
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "haul_pile",
			{.source = pileSource(stoneId, sourcePos, 1),
			 .destination = destinationAt(station, stationPos),
			 .goal = {.goalId = haulId, .rootGoalId = craftId, .item = stoneId, .quantity = 1}}
		),
		ChainRun::Running
	);

	world->update(0.1F); // start: empty pack at an overlapping source -> must Pickup, not Deposit
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_NE(action, nullptr);
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "pickup"))
		<< "An empty-pack fetch at a source overlapping the station picks up, it must not deposit nothing";

	world->update(1.0F); // complete Pickup (0.5s)
	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(inventory->getQuantity("SmallStone"), 1U)
		<< "The overlapping-source fetch actually collected the stone (no empty-deposit loop)";
}

// =============================================================================
// Loose-pile haul deadlock: a colonist stands at a loose-item SOURCE pile while ALREADY carrying
// that same two-hand item (a Wood armful at carry cap, left over from over-chopping for a
// foundation). The source and the storage container are far apart. A leg read from where he
// stands rather than from what he carries would leave the action None and send him back to the
// source forever, the storage container never filling. The leg is read from the real carry state:
// the task is pointed at the storage container, Moving, MovementTarget re-armed, chain advanced, and
// the colonist walks the carried wood to the storage container and deposits it.
TEST_F(ActionSystemGoalTest, CarryingAtSourceRedirectsToDepositInsteadOfDeadlock) {
	// Wood: two-hand bulk material, rides in the hands (never the pack).
	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.handsRequired = 2;
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	woodDef.itemProperties->massKg = 2.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));

	auto& registry = GoalTaskRegistry::Get();
	// Source pile and the storage container are far apart: the colonist is at the source, NOT the storage container.
	const glm::vec2 sourcePos{1.0F, 1.0F};
	const glm::vec2 containerPos{20.0F, 20.0F};

	// A storage container: an Inventory store with NO WorkQueue (a plain container, not a station).
	const EntityID container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + containerPos);
	world->addComponent<Inventory>(container, Inventory::createForStorage());

	// An ordinary storage Haul goal (StorageGoalSystem) wanting Wood in the storage container.
	GoalTask haul;
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::StorageGoalSystem;
	haul.destinationEntity = container;
	haul.destinationPosition = kLanding + containerPos;
	haul.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("Wood")};
	haul.status = GoalStatus::Available;
	const uint64_t haulId = registry.createGoal(std::move(haul));

	// Colonist standing ON the loose Wood pile, already carrying a Wood armful in its hands
	// (the leftover from chopping -- simulating the at-carry-cap state).
	auto  colonist = createColonist(sourcePos);
	auto* inventory = world->getComponent<Inventory>(colonist);
	const uint32_t carried = ecs::liftArmful(*inventory, assets::AssetRegistry::Get(), "Wood", 14);
	ASSERT_GT(carried, 0U) << "Colonist must actually be holding a Wood armful for this repro";
	ASSERT_TRUE(inventory->isHolding("Wood"));

	// A loose Wood pile entity at the source (so a naive pickup path would 'see' a source).
	auto pile = world->createEntity();
	ecs::setPosition(*world, pile, kLanding + sourcePos);
	world->addComponent<Appearance>(pile, Appearance{"Wood", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});

	// The pile haul's chain started at its pickup leg, the source where he stands, for ten of the wood.
	const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
	ASSERT_EQ(
		startShippedWork(
			*world, shippedChains, colonist, "haul_pile",
			{.source = pileSource(woodId, sourcePos, 10),
			 .destination = destinationAt(container, containerPos),
			 .goal = {.goalId = haulId, .rootGoalId = haulId, .item = woodId, .quantity = 10}}
		),
		ChainRun::Running
	);
	auto* task = world->getComponent<Task>(colonist);

	world->update(0.1F); // carrying at the source, away from the storage container

	// The action must NOT be left stuck at None: the colonist redirects to the deposit leg.
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_NE(action, nullptr);
	EXPECT_FALSE(action->isActive())
		<< "No deposit action yet (not at the storage container), but it must not be a Pickup/Deposit at the source";
	EXPECT_FALSE(ecs::testing::isPerforming(*action, "pickup")) << "Carrying at cap -- it cannot pick up more, it must deliver";

	// Task re-pointed at the storage container and re-armed to move there (the chain-leg handoff).
	EXPECT_EQ(task->state, TaskState::Moving) << "Redirected to drive to the storage container, not stalled";
	EXPECT_TRUE(isNear(task->targetPosition, containerPos));
	EXPECT_TRUE(walksToDestination(*task)) << "Chain advanced toward the deposit leg";

	auto* movement = world->getComponent<MovementTarget>(colonist);
	ASSERT_NE(movement, nullptr);
	EXPECT_TRUE(movement->active) << "Movement re-armed toward the storage container";
	EXPECT_TRUE(isNear(movement->target, containerPos));

	// --- Drive it home: arrive at the storage container, the carried wood deposits, the storage container fills. ---
	ecs::setPosition(*world, colonist, kLanding + containerPos);
	task->state = TaskState::Arrived;

	world->update(0.1F); // start Deposit
	world->update(2.0F); // complete (Deposit duration 1s)

	// The deposit moves the haul's ten of the carried wood into the storage container -- the deadlock is
	// resolved and the storage container fills. The colonist keeps the remainder of its armful (14 - 10 = 4),
	// which it carries off to deposit on the next trip; the point is that wood reached the storage container
	// instead of the colonist spinning forever at the source.
	auto* containerStore = world->getComponent<Inventory>(container);
	ASSERT_NE(containerStore, nullptr);
	EXPECT_EQ(containerStore->getQuantity("Wood"), 10U)
		<< "The carried wood landed in the storage container (deadlock resolved, storage container fills)";
	EXPECT_GT(containerStore->getQuantity("Wood"), 0U) << "Storage container received wood -- no longer stuck empty";
	EXPECT_EQ(ecs::handHeldQuantity(*inventory, "Wood"), carried - 10U)
		<< "Colonist keeps the armful remainder beyond the haul quantity";
}

// End-to-end placing: a crate the player has placed (its targetPosition set) gets a goal from BuildGoalSystem, then the
// placing chain lifts and installs it -- the Packaged component is removed and the entity's Location ends at the target.
TEST_F(ActionSystemGoalTest, PlacePackagedInstallsAtTargetAndUnpackages) {
	auto& registry = GoalTaskRegistry::Get();
	world->registerSystem<BuildGoalSystem>(); // raises the PlacePackaged goal from the Packaged entity

	// A crafted StorageBox sits crated by the station, and the player has placed it a short walk away.
	const glm::vec2 sourcePos{2.0F, 2.0F};
	const glm::vec2 targetPos{3.0F, 2.0F};
	EntityID		container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + sourcePos);
	world->addComponent<Appearance>(container, Appearance{"StorageBox", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	world->addComponent<Rotation>(container, Rotation{0.0F});
	// The turn the player gave it at its target (rotatable-placed-items 14.1) is the turn it is installed at.
	constexpr float kTargetTurn = 1.25F;
	ecs::Packaged	packaged;
	packaged.targetPosition = kLanding + targetPos;
	packaged.targetRotation = kTargetTurn;
	world->addComponent<ecs::Packaged>(container, packaged);

	// Pump a few frames, as the game runs, so BuildGoalSystem raises the place goal from the placed crate.
	for (int i = 0; i < 35; ++i) {
		world->update(0.016F);
	}
	const auto* placeGoal = registry.getGoalByDestination(container);
	ASSERT_NE(placeGoal, nullptr) << "BuildGoalSystem must raise a PlacePackaged goal from the Packaged entity";
	EXPECT_EQ(placeGoal->type, GoalType::PlacePackaged);

	// Drive the placing chain. A colonist standing at the storage container lifts it, then (teleported to the target,
	// as the movement layer would deliver it) installs it. This is the chain the AI would start from the goal above; we
	// step it deterministically.
	auto  colonist = createColonist(sourcePos);
	auto* task = world->getComponent<Task>(colonist);
	ASSERT_EQ(startPlacing(*world, shippedChains, colonist, container, targetPos, kTargetTurn), ChainRun::Running);

	// --- The lift ---
	world->update(0.1F); // start the lift
	world->update(2.0F); // complete it (clears hands, marks beingCarried, walks on to the spot)
	auto* inventory = world->getComponent<Inventory>(colonist);
	ASSERT_TRUE(inventory->carryingPackagedEntity.has_value()) << "phase 1 must pick the storage container up";
	EXPECT_EQ(inventory->carryingPackagedEntity.value(), static_cast<uint64_t>(container));

	// --- Arrive at the target and install ---
	ecs::setPosition(*world, colonist, kLanding + targetPos);
	task->state = TaskState::Arrived;
	task->targetPosition = kLanding + targetPos;
	world->getComponent<Action>(colonist)->clear();

	world->update(0.1F); // start the install
	world->update(2.0F); // complete it (installs: moves entity to target, removes Packaged)

	// Installed: the Packaged component is gone and the entity sits at the target.
	EXPECT_EQ(world->getComponent<ecs::Packaged>(container), nullptr) << "install must remove the Packaged component";
	const auto* containerPos = world->getComponent<Location>(container);
	ASSERT_NE(containerPos, nullptr);
	EXPECT_TRUE(isNear(containerPos->point, targetPos)) << "the storage container must end at its install target";
	EXPECT_EQ(world->getComponent<Rotation>(container)->radians, kTargetTurn) << "installed at the turn taken with its position";
	EXPECT_FALSE(inventory->carryingPackagedEntity.has_value()) << "the carried storage container leaves the hands on install";
	EXPECT_FALSE(inventory->leftHand.has_value());
	EXPECT_FALSE(inventory->rightHand.has_value());
}

// Regression: a storage container placed on the spot where its crate already sits skips the pickup phase, so
// the colonist never carries it. Installing it must leave whatever the colonist holds alone --
// here an axe.
TEST_F(ActionSystemGoalTest, PlacePackagedWithoutPickupKeepsHeldTool) {
	world->registerSystem<BuildGoalSystem>();

	const glm::vec2 targetPos{3.0F, 2.0F};
	EntityID		container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + targetPos);
	world->addComponent<Appearance>(container, Appearance{"StorageBox", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	ecs::Packaged packaged;
	packaged.targetPosition = kLanding + targetPos;
	world->addComponent<ecs::Packaged>(container, packaged);
	for (int i = 0; i < 35; ++i) {
		world->update(0.016F);
	}

	auto  colonist = createColonist(targetPos);
	auto* inventory = world->getComponent<Inventory>(colonist);
	inventory->rightHand = ItemStack{"AxePrimitive", 1};

	ASSERT_EQ(startPlacing(*world, shippedChains, colonist, container, targetPos), ChainRun::Running);

	world->update(0.1F); // source == target: starts the install directly, no lift
	world->update(2.0F); // complete the install

	EXPECT_EQ(world->getComponent<ecs::Packaged>(container), nullptr) << "the storage container still installs";
	ASSERT_TRUE(inventory->rightHand.has_value()) << "the held axe must survive installing a storage container it never carried";
	EXPECT_EQ(inventory->rightHand->defName, "AxePrimitive");
	EXPECT_FALSE(inventory->leftHand.has_value());
}

// A package placed by someone else while this colonist carried it is left where it is: the hands
// are released, the task ends, and the install does not finish.
TEST_F(ActionSystemGoalTest, PlacePackagedOfAnAlreadyPlacedStorageContainerLeavesItAndReleasesTheHands) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
	const glm::vec2 containerPos{8.0F, 8.0F};
	const glm::vec2 targetPos{3.0F, 2.0F};
	EntityID		container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + containerPos);
	world->addComponent<Appearance>(container, Appearance{"StorageBox", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});

	auto  colonist = createColonist(targetPos);
	auto* inventory = world->getComponent<Inventory>(colonist);
	inventory->carryingPackagedEntity = static_cast<uint64_t>(container);
	inventory->leftHand = ItemStack{"StorageBox", 1};
	inventory->rightHand = ItemStack{"StorageBox", 1};

	auto* task = world->getComponent<Task>(colonist);
	ASSERT_EQ(startPlacing(*world, shippedChains, colonist, container, targetPos), ChainRun::Running);

	world->update(0.1F);
	world->update(2.0F);

	EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(container)->point, containerPos)) << "the storage container stays where it is";
	EXPECT_FALSE(inventory->carryingPackagedEntity.has_value());
	EXPECT_FALSE(inventory->leftHand.has_value());
	EXPECT_FALSE(inventory->rightHand.has_value());
	EXPECT_FALSE(task->isActive());
	for (const ActionEvent& event : heard) {
		EXPECT_NE(event.moment, ActionMoment::Finished);
	}
}

// A package another colonist lifted while this one was bending for it is not there to pick up: the
// task ends, the colonist's hands keep what they held, and the pickup does not finish.
TEST_F(ActionSystemGoalTest, PickupPackagedOfAStorageContainerAlreadyCarriedTakesNothing) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });
	const glm::vec2 sourcePos{2.0F, 2.0F};
	const glm::vec2 targetPos{3.0F, 2.0F};
	EntityID		container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + sourcePos);
	world->addComponent<Appearance>(container, Appearance{"StorageBox", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
	ecs::Packaged packaged;
	packaged.targetPosition = kLanding + targetPos;
	world->addComponent<ecs::Packaged>(container, packaged);

	auto  colonist = createColonist(sourcePos);
	auto* inventory = world->getComponent<Inventory>(colonist);
	inventory->rightHand = ItemStack{"AxePrimitive", 1};
	auto* task = world->getComponent<Task>(colonist);
	ASSERT_EQ(startPlacing(*world, shippedChains, colonist, container, targetPos), ChainRun::Running);

	world->update(0.1F);
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "pickup_packaged"));
	world->getComponent<ecs::Packaged>(container)->beingCarried = true;
	world->update(2.0F);

	EXPECT_FALSE(inventory->carryingPackagedEntity.has_value());
	ASSERT_TRUE(inventory->rightHand.has_value()) << "nothing cleared the hands for a storage container not lifted";
	EXPECT_EQ(inventory->rightHand->defName, "AxePrimitive");
	EXPECT_FALSE(task->isActive()) << "the task ends so the colonist decides again";
	ASSERT_EQ(heard.size(), 1U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
}

// =============================================================================
// Tree felling: a two-hand bulk material (Wood) destructive harvest
// =============================================================================
// Felling is one destructive action. The colonist takes a weight-limited armful
// of Wood into the hands (never the backpack), the remainder drops as a loose,
// haulable ground pile via the drop-resource callback, and the tree always falls
// -- even when the colonist's hands were already full, so no wood is lost and no
// stump lingers.

class FellingTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();

		// Wood: a two-hand bulk material at 2.5 kg/unit. handsRequired==2 routes it to the
		// hands as an armful; mass drives how much fits under the 35 kg colonist cap (14 units).
		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.handsRequired = 2;
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 2.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));

		world->registerSystem<TimeSystem>(testPlanetClock());
		auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		action.setDropResourceCallback(countedDrops(
			[this](const std::string& defName, world::WorldPoint /*at*/, uint32_t quantity, world::WorldPoint) {
				++dropCalls;
				lastDropDef = defName;
				lastDropQty = quantity;
			}
		));
		action.setTakeSourceCallback(
			[this](const std::string& defName, world::WorldPoint /*at*/, ActionSystem::SourceTake take, float /*seconds*/) {
				if (take == ActionSystem::SourceTake::Remove) {
					++removeCalls;
					lastRemoveDef = defName;
				}
				return ActionSystem::SourceState::Ready;
			}
		);
	}

	void TearDown() override {
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	// Drive a pre-built destructive two-hand Harvest of `yield` Wood to completion, run as the cut's `do` runs it.
	void fell(EntityID colonist, uint32_t yield) {
		Action harvest = shippedTake("harvest", "Wood", yield, {1.0F, 1.0F}, "Flora_TreeOak", /*destroySource=*/true);
		harvest.duration = 1.0F;
		runAsDo(*world, placing, colonist, "cut_and_carry_in", 2, std::move(harvest));

		world->update(0.1F); // start
		world->update(2.0F); // complete (duration 1s)
	}

	// Seat a 14-unit Wood armful (mirrored across both hands) on the colonist at (1, 1), then run
	// the placing chain's lift of a shelf there, which has to free both hands of the wood. Returns the shelf.
	EntityID pickUpPackagedHoldingWood(EntityID colonist) {
		auto* inventory = world->getComponent<Inventory>(colonist);
		inventory->leftHand = ItemStack{"Wood", 14};
		inventory->rightHand = ItemStack{"Wood", 14};

		auto packaged = world->createEntity();
		ecs::setPosition(*world, packaged, world->getComponent<Location>(colonist)->point);
		world->addComponent<Appearance>(packaged, Appearance{"Shelf", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world->addComponent<Packaged>(packaged, Packaged{fromLanding(5.0F, 5.0F), false});

		EXPECT_EQ(startPlacing(*world, placing, colonist, packaged, {5.0F, 5.0F}), ChainRun::Running);

		world->update(0.1F); // start
		world->update(2.0F); // complete (the lift's 1.5s) -> clears hands, picks up shelf
		return packaged;
	}

	// A placed storage container at `position` taking RawMaterial, with `slots` slots.
	EntityID createStorageContainer(glm::vec2 position, uint32_t slots) {
		auto container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + position);
		Inventory store;
		store.maxCapacity = slots;
		world->addComponent<Inventory>(container, std::move(store));
		world->addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial}));
		return container;
	}

	ecs::testing::WiredChains placing;
	std::unique_ptr<World>	  world;
	int					   dropCalls = 0;
	int					   removeCalls = 0;
	uint32_t			   lastDropQty = 0;
	std::string			   lastDropDef;
	std::string			   lastRemoveDef;
};

// Empty hands, yield 30, cap 35 -> 14 to hands (floor(35/2.5)), 16 dropped, tree removed.
TEST_F(FellingTest, ArmfulToHandsRemainderDroppedTreeRemoved) {
	auto colonist = createColonist({1.0F, 1.0F});
	fell(colonist, 30);

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "Armful clamped to the 35 kg carry cap";
	EXPECT_EQ(inventory->getQuantity("Wood"), 0U) << "Wood never enters the backpack";

	EXPECT_EQ(dropCalls, 1) << "Remainder dropped exactly once";
	EXPECT_EQ(lastDropDef, "Wood");
	EXPECT_EQ(lastDropQty, 16U) << "30 yield - 14 carried = 16 dropped";

	EXPECT_EQ(removeCalls, 1) << "The tree falls in one action";
	EXPECT_EQ(lastRemoveDef, "Flora_TreeOak");
}

// Hands pre-filled to capacity (added == 0): the whole yield still drops and the
// tree still falls. The destroy is NOT gated on having collected, so no wood is
// lost and no stump remains even when the colonist couldn't carry any.
TEST_F(FellingTest, HandsFullStillDropsWholeYieldAndRemovesTree) {
	auto  colonist = createColonist({1.0F, 1.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	// Seat a full 14-unit armful first, mirrored across both hands.
	inventory->leftHand = ItemStack{"Wood", 14};
	inventory->rightHand = ItemStack{"Wood", 14};
	ASSERT_EQ(handHeldQuantity(*inventory, "Wood"), 14U);

	fell(colonist, 30);

	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "No room for more; armful unchanged";
	EXPECT_EQ(dropCalls, 1) << "Whole yield dropped as a pile";
	EXPECT_EQ(lastDropQty, 30U) << "added == 0, so all 30 drop";
	EXPECT_EQ(removeCalls, 1) << "Tree removed despite full hands";
}

// Combined-flow blocker: a colonist who CRAFTS an axe gets it seated in a HAND. When he then
// fells a tree (two-hand Wood armful), the held axe must be stowed (belt -> pack -> drop) so the
// wood goes INTO the hands instead of all dropping for want of a free hand. Belt has a free slot,
// so the axe lands there; both hands fill with the armful; the axe stays valid for the next chop.
TEST_F(FellingTest, HeldAxeStowedToBeltFreeingHandsForWoodArmful) {
	// An Axe: a ONE-hand tool. Tools don't count as cargo weight and are stowable to the belt.
	assets::AssetDefinition axeDef;
	axeDef.defName = "Axe";
	axeDef.label = "Axe";
	axeDef.handsRequired = 1;
	axeDef.category = assets::ItemCategory::Tool;
	axeDef.toolType = "Axe";
	axeDef.itemProperties = assets::ItemProperties{};
	axeDef.itemProperties->stackSize = 1;
	axeDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axeDef));

	auto  colonist = createColonist({1.0F, 1.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	// Simulate the crafted axe seated in a hand (giveItemToColonist's hand-first cascade).
	inventory->rightHand = stackOf(*world, "Axe");
	ASSERT_TRUE(inventory->isHolding("Axe"));
	ASSERT_FALSE(inventory->hasHandsFree(2)) << "Axe in hand: only one hand free, an armful would otherwise drop";

	fell(colonist, 30);

	// The axe was stowed to the belt (a slot was free), freeing both hands for the wood.
	EXPECT_TRUE(inventory->belt[0].has_value() && inventory->belt[0]->defName == "Axe")
		<< "Held axe stowed to the belt to free the hands";
	EXPECT_FALSE(inventory->isHolding("Axe")) << "Axe no longer in a hand";

	// Both hands now carry the wood armful (14 units, the 35 kg cap), not zero.
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "Wood went INTO the hands (axe was out of the way)";
	EXPECT_EQ(inventory->getQuantity("Wood"), 0U) << "Wood never enters the backpack";

	// The remainder dropped as a loose pile, and the tree fell -- the normal felling outcome.
	EXPECT_EQ(dropCalls, 1) << "16-unit remainder dropped once";
	EXPECT_EQ(lastDropDef, "Wood");
	EXPECT_EQ(lastDropQty, 16U) << "30 yield - 14 carried = 16";
	EXPECT_EQ(removeCalls, 1) << "Tree felled in one action";
}

// Stow fallback: hands hold an axe but the belt is already FULL (both slots). The axe can't be
// belted, so it falls back to the pack, still freeing the hands for the wood armful.
TEST_F(FellingTest, HeldAxeFallsBackToPackWhenBeltFull) {
	assets::AssetDefinition axeDef;
	axeDef.defName = "Axe";
	axeDef.label = "Axe";
	axeDef.handsRequired = 1;
	axeDef.category = assets::ItemCategory::Tool;
	axeDef.toolType = "Axe";
	axeDef.itemProperties = assets::ItemProperties{};
	axeDef.itemProperties->stackSize = 1;
	axeDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axeDef));

	auto  colonist = createColonist({1.0F, 1.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	inventory->rightHand = stackOf(*world, "Axe");
	// Fill both belt slots with junk one-hand items so the axe has nowhere to belt.
	inventory->belt[0] = ItemStack{"Filler", 1};
	inventory->belt[1] = ItemStack{"Filler", 1};

	fell(colonist, 30);

	EXPECT_EQ(inventory->getQuantity("Axe"), 1U) << "Belt full -> axe stowed to the pack instead";
	EXPECT_FALSE(inventory->isHolding("Axe"));
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "Hands freed -> wood armful lifted";
	EXPECT_EQ(removeCalls, 1) << "Tree felled";
}

// Regression: a wood-carrying colonist placing a packaged thing (no empty-hands
// precondition) must not duplicate the armful. A 14-Wood armful is one stack mirrored across
// both hands, so clearing each hand on its own would get rid of 28. The armful is put away or,
// with no storage in reach (as here), dropped ONCE, as one loose pile of exactly 14.
TEST_F(FellingTest, PickupPackagedDropsHeldWoodArmfulOnceNotTwice) {
	auto  colonist = createColonist({1.0F, 1.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	const EntityID packaged = pickUpPackagedHoldingWood(colonist);

	// The held Wood dropped exactly once, as a single loose pile of all 14 units.
	EXPECT_EQ(dropCalls, 1) << "Armful dropped once, not once per hand";
	EXPECT_EQ(lastDropDef, "Wood");
	EXPECT_EQ(lastDropQty, 14U) << "Exactly 14 dropped (not 28 from double-clearing the mirror)";

	// Hands now hold the packaged shelf for display, the Wood is gone from them.
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 0U) << "Wood cleared from both hands";
	ASSERT_TRUE(inventory->carryingPackagedEntity.has_value());
	EXPECT_EQ(inventory->carryingPackagedEntity.value(), static_cast<uint64_t>(packaged));
}

// Store-first: a storage container within reach with room takes the freed armful; nothing lands on the ground.
TEST_F(FellingTest, FreedArmfulGoesIntoStorageContainerWithinReach) {
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID container = createStorageContainer({2.0F, 1.0F}, 4);
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 14U);
	EXPECT_EQ(dropCalls, 0) << "Stored, not dropped";
}

// A full storage container, or one whose rules don't take the item, leaves the drop as the only option.
TEST_F(FellingTest, FullOrNonAcceptingStorageContainerInReachStillDrops) {
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID full = createStorageContainer({1.5F, 1.0F}, 1);
	addItem(*world->getComponent<Inventory>(full), "Wood", 40);
	EntityID picky = createStorageContainer({1.0F, 1.5F}, 4);
	*world->getComponent<StorageConfiguration>(picky) = StorageConfiguration::createAcceptAll({assets::ItemCategory::Food});
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(full)->getQuantity("Wood"), 40U);
	EXPECT_EQ(world->getComponent<Inventory>(picky)->getQuantity("Wood"), 0U);
	EXPECT_EQ(dropCalls, 1);
	EXPECT_EQ(lastDropQty, 14U);
}

// Store-first past built walls: the fixture owns the ConstructionWorld (it outlives the world's
// NavigationSystem, which holds a pointer to it) and the global ConstructionRegistry it needs.
class FellingWallTest : public FellingTest {
  protected:
	void SetUp() override {
		FellingTest::SetUp();
		const std::filesystem::path root = test_support::repoRoot();
		assets::ConstructionRegistry::Get().clear();
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((root / "assets" / "config" / "construction").string()));
		world->registerSystem<NavigationSystem>().setConstructionWorld(&constructionWorld);
	}

	void TearDown() override {
		FellingTest::TearDown();
		assets::ConstructionRegistry::Get().clear();
	}

	construction::SegmentId buildWall(geometry::Vec2i64 a, geometry::Vec2i64 b) {
		const auto wall =
			constructionWorld.commitSegment(construction::test::landingFrame(), a, b, "Wood", "Standard", construction::kInvalidFoundation, constructionWorld.version());
		EXPECT_TRUE(wall.ok());
		for (construction::SegmentId id : wall.createdSegments) {
			constructionWorld.setSegmentState(id, construction::FoundationState::Built);
		}
		return wall.id;
	}

	construction::ConstructionWorld constructionWorld;
};

// A storage container within reach but on the far side of a built wall can't be reached, so the armful drops.
TEST_F(FellingWallTest, StorageContainerBehindWallIsIgnored) {
	buildWall({1500, 0}, {1500, 3000});
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID container = createStorageContainer({2.0F, 1.0F}, 4);
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 0U);
	EXPECT_EQ(dropCalls, 1);
	EXPECT_EQ(lastDropQty, 14U);
}

// A built door or window in the wall is a gap he reaches through; one not built yet is wall.
TEST_F(FellingWallTest, AStorageContainerBehindABuiltOpeningIsReached) {
	const construction::SegmentId wall = buildWall({1500, 0}, {1500, 4000});
	const construction::OpeningId window = constructionWorld.addOpening(wall, 0.25F, "Window", "Wood", "Regular");
	const construction::OpeningId door = constructionWorld.addOpening(wall, 0.75F, "Door", "Wood", "Regular");
	ASSERT_NE(window, construction::kInvalidOpening);
	ASSERT_NE(door, construction::kInvalidOpening);
	const auto	   byTheWindow = createColonist({1.0F, 1.0F});
	const EntityID pastTheWindow = createStorageContainer({2.0F, 1.0F}, 4);
	const auto	   byTheDoor = createColonist({1.0F, 3.0F});
	const EntityID pastTheDoor = createStorageContainer({2.0F, 3.0F}, 4);
	const auto	   storedPast = [&](EntityID container) { return world->getComponent<Inventory>(container)->getQuantity("Wood"); };

	pickUpPackagedHoldingWood(byTheWindow);
	EXPECT_EQ(storedPast(pastTheWindow), 0U);
	EXPECT_EQ(dropCalls, 1);

	ASSERT_TRUE(constructionWorld.setOpeningState(window, construction::FoundationState::Built));
	ASSERT_TRUE(constructionWorld.setOpeningState(door, construction::FoundationState::Built));
	pickUpPackagedHoldingWood(byTheDoor);
	EXPECT_EQ(storedPast(pastTheDoor), 14U);
	pickUpPackagedHoldingWood(createColonist({1.0F, 1.0F}));
	EXPECT_EQ(storedPast(pastTheWindow), 14U);
	EXPECT_EQ(dropCalls, 1);
}

// A wall nearby that doesn't stand between the colonist and the storage container leaves the storage container reachable.
TEST_F(FellingWallTest, WallNotBetweenColonistAndStorageContainerKeepsItReachable) {
	buildWall({0, 2000}, {3000, 2000});
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID container = createStorageContainer({2.0F, 1.0F}, 4);
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 14U);
	EXPECT_EQ(dropCalls, 0);
}

// Reach for a tool stowed to free the hands starts at the colonist, not at the tree: a storage container at the
// colonist's feet takes the axe even though the tree stands well out of reach.
TEST_F(FellingTest, StowedAxeGoesIntoStorageContainerNearColonistNotNearTree) {
	assets::AssetDefinition axeDef;
	axeDef.defName = "Axe";
	axeDef.label = "Axe";
	axeDef.handsRequired = 1;
	axeDef.category = assets::ItemCategory::Tool;
	axeDef.toolType = "Axe";
	axeDef.itemProperties = assets::ItemProperties{};
	axeDef.itemProperties->stackSize = 1;
	axeDef.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axeDef));

	auto  colonist = createColonist({5.0F, 5.0F}); // fell() puts the tree at (1, 1)
	auto* inventory = world->getComponent<Inventory>(colonist);
	inventory->rightHand = stackOf(*world, "Axe");
	inventory->belt[0] = ItemStack{"Filler", 1};
	inventory->belt[1] = ItemStack{"Filler", 1};
	inventory->maxCapacity = 0; // no pack room: the axe has to be put away or dropped
	EntityID container = createStorageContainer({5.5F, 5.0F}, 4);
	*world->getComponent<StorageConfiguration>(container) = StorageConfiguration::createAcceptAll({assets::ItemCategory::Tool});

	fell(colonist, 30);

	inventory = world->getComponent<Inventory>(colonist); // the storage container's Inventory may have moved the storage
	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Axe"), 1U) << "Axe put in the storage container beside the colonist";
	EXPECT_FALSE(inventory->isHolding("Axe"));
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U);
	EXPECT_EQ(dropCalls, 1) << "Only the wood remainder drops";
	EXPECT_EQ(lastDropDef, "Wood");
}

// A storage container beyond reach is ignored: the colonist doesn't walk to put the armful away.
TEST_F(FellingTest, StorageContainerOutOfReachIsIgnored) {
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID far = createStorageContainer({1.0F + kStoreWithinReachMeters + 0.5F, 1.0F}, 4);
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(far)->getQuantity("Wood"), 0U);
	EXPECT_EQ(dropCalls, 1);
	EXPECT_EQ(lastDropQty, 14U);
}

// Partial room splits the armful: the storage container fills to its stack cap and the rest drops. A packaged
// storage container right at the colonist's feet isn't set down yet, so it takes nothing.
TEST_F(FellingTest, PartialRoomSplitsBetweenStorageContainerAndGround) {
	auto	 colonist = createColonist({1.0F, 1.0F});
	EntityID container = createStorageContainer({1.5F, 1.0F}, 1);
	addItem(*world->getComponent<Inventory>(container), "Wood", 30);
	EntityID packagedContainer = createStorageContainer({1.0F, 1.0F}, 4);
	world->addComponent<Packaged>(packagedContainer, Packaged{});
	pickUpPackagedHoldingWood(colonist);

	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 40U) << "Storage container filled to Wood's 40 cap";
	EXPECT_EQ(world->getComponent<Inventory>(packagedContainer)->getQuantity("Wood"), 0U);
	EXPECT_EQ(dropCalls, 1);
	EXPECT_EQ(lastDropQty, 4U) << "14 - 10 stored = 4 dropped";
}

// =============================================================================
// Loose ground pile haul: per-entity ResourceStack drains across armfuls
// =============================================================================
// The remainder a fell drops is a single ground entity (Appearance defName == the
// material + a ResourceStack count), spawned WITHOUT Packaged so it is immediately
// haulable. A Pickup lifts a weight-limited armful from the LIVE ResourceStack and
// decrements it; the entity is removed only when the count hits zero. A Pickup's
// TakeSource carries destroySource=true, but the loose-pile branch must
// intercept and decrement instead of full-destroying a still-loaded pile.

class LoosePileHaulTest : public ::testing::Test {
  protected:
	void SetUp() override {
		GoalTaskRegistry::Get().clear();
		world = std::make_unique<World>();

		// Wood: two-hand bulk material, 2.5 kg/unit. At the 35 kg colonist cap an armful is
		// floor(35/2.5) = 14 units, so a 16-unit pile drains in 14 + 2.
		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.handsRequired = 2;
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 2.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));

		world->registerSystem<TimeSystem>(testPlanetClock());
		auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		// Mirror GameScene: a drained pile is removed by its exact entity id (not a position
		// scan), so two same-material piles can never alias. The game queues it and its drain
		// destroys it the same way, after the update.
		action.setRemoveEntityByIdCallback([this](EntityID entity) {
			++removeCalls;
			lastRemovedEntity = entity;
			pendingRemoval.push_back(entity);
		});
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	/// The shipped pile haul started on `colonist` at its pickup of `quantity` Wood from the pile it remembers at
	/// `pilePos`, for a storage container at `containerAt` that wants Wood.
	ChainRun startPileHaul(EntityID colonist, glm::vec2 pilePos, uint32_t quantity, glm::vec2 containerAt) {
		const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerAt);
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		GoalTask haul;
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::StorageGoalSystem;
		haul.destinationEntity = container;
		haul.destinationPosition = kLanding + containerAt;
		haul.acceptedDefNameIds = {woodId};
		haul.status = GoalStatus::Available;
		const uint64_t haulId = GoalTaskRegistry::Get().createGoal(std::move(haul));
		return startShippedWork(
			*world, chains, colonist, "haul_pile",
			{.source = pileSource(woodId, pilePos, quantity),
			 .destination = destinationAt(container, containerAt),
			 .goal = {.goalId = haulId, .rootGoalId = haulId, .item = woodId, .quantity = quantity}}
		);
	}

	// A loose Wood pile of `count` units at `pos`: Appearance defName == material + a
	// ResourceStack, no Packaged (immediately haulable). Mirrors the drop-resource callback.
	EntityID spawnPile(uint32_t count, glm::vec2 pos) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + pos);
		world->addComponent<Appearance>(entity, Appearance{"Wood", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		makeLoosePile(*world, entity, assets::AssetRegistry::Get().getDefNameId("Wood"), kLanding + pos, count);
		return entity;
	}

	// A spot whose place key is also that of the one 4 cm east of it.
	static glm::vec2 westInACell() {
		for (int step = 0; step < 100; ++step) {
			const glm::vec2 at{1.0F + 0.01F * static_cast<float>(step), 1.0F};
			if (placeKey(kLanding + at, 0) == placeKey(kLanding + at + glm::vec2{0.04F, 0.0F}, 0)) {
				return at;
			}
		}
		ADD_FAILURE() << "no such cell";
		return {};
	}

	// Drive one Pickup of the loose pile at `pilePos` to completion. The loose-pile branch takes
	// min(requested, pile, carry-fit); pass UINT32_MAX to request "a full armful" so the weight
	// cap is what binds (the storage-haul / take-what-you-can-carry case). A metered craft fetch
	// would instead pass its exact remaining need here.
	void pickUpPile(EntityID colonist, glm::vec2 pilePos) {
		runAsDo(*world, chains, colonist, "pick_up_for_goal", 1, shippedTake("pickup", "Wood", UINT32_MAX, pilePos, "Wood", /*destroySource=*/true));

		world->update(0.1F); // start
		world->update(1.0F); // complete (Pickup duration 0.5s)
		drainRemovals();
	}

	/// The game's deferred removal drain.
	void drainRemovals() {
		for (EntityID entity : pendingRemoval) {
			destroyWorldEntity(*world, entity);
		}
		pendingRemoval.clear();
	}

	/// The shipped chains, wired into the actions by the first chain a test starts; kept past the world.
	ecs::testing::WiredChains chains;
	std::unique_ptr<World>	  world;
	int						  removeCalls = 0;
	EntityID				  lastRemovedEntity = kInvalidEntity;
	std::vector<EntityID>	  pendingRemoval;
};

// A two-hand good rides in the hands, so a pack with every slot taken by other goods doesn't stop
// it. With empty hands and a full pack, the no-room gate offers Wood, and the real Withdraw and the
// real ground Pickup each lift the armful the gate promised (weight binds: 10 kg of pack leaves 25 kg,
// 10 Wood). A Withdraw that took nothing here would end the haul and the AI would offer it again forever.
TEST_F(LoosePileHaulTest, FullPackStillTakesATwoHandArmful) {
	auto&		   registry = assets::AssetRegistry::Get();
	const auto fillPack = [](Inventory& inventory) {
		for (uint32_t slot = 0; slot < inventory.maxCapacity; ++slot) {
			ASSERT_EQ(addItem(inventory, "PackFiller" + std::to_string(slot), 1), 1U); // unregistered: 1 kg each
		}
		ASSERT_EQ(inventory.getSlotCount(), inventory.maxCapacity);
		ASSERT_EQ(inventory.addableCount("Wood"), 0U) << "precondition: no pack slot takes Wood";
	};
	constexpr uint32_t kArmful = 10; // (35 kg - 10 kg of filler) / 2.5 kg

	// Storage-container-to-storage-container pull leg: the Withdraw.
	const glm::vec2 containerPos{1.0F, 1.0F};
	const EntityID	container = world->createEntity();
	ecs::setPosition(*world, container, kLanding + containerPos);
	world->addComponent<Inventory>(container, Inventory::createForStorage());
	addItem(*world->getComponent<Inventory>(container), "Wood", 30);

	const EntityID puller = createColonist(containerPos);
	auto*		   pullerInventory = world->getComponent<Inventory>(puller);
	fillPack(*pullerInventory);
	EXPECT_EQ(pickupUnitsThatFit(*pullerInventory, registry, "Wood", carriedCargoMassKg(*pullerInventory, registry)), kArmful)
		<< "the gate offers the pull";

	runAsDo(*world, chains, puller, "withdraw_for_goal", 1, shippedWithdraw("Wood", UINT32_MAX, container, containerPos));
	world->update(0.1F);
	world->update(1.0F);
	EXPECT_EQ(handHeldQuantity(*pullerInventory, "Wood"), kArmful) << "the Withdraw lifts the armful the gate promised";
	EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Wood"), 30U - kArmful) << "the storage container gives up exactly that";

	// Loose-pile haul leg: the ground Pickup.
	const glm::vec2 pilePos{8.0F, 8.0F};
	const EntityID	pile = spawnPile(16, pilePos);
	const EntityID	hauler = createColonist(pilePos);
	auto*			haulerInventory = world->getComponent<Inventory>(hauler);
	fillPack(*haulerInventory);
	EXPECT_EQ(pickupUnitsThatFit(*haulerInventory, registry, "Wood", carriedCargoMassKg(*haulerInventory, registry)), kArmful);
	pickUpPile(hauler, pilePos);
	EXPECT_EQ(handHeldQuantity(*haulerInventory, "Wood"), kArmful) << "the Pickup lifts the armful the gate promised";
	EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 16U - kArmful);
}

// Withdrawing an armful with a tool in the hand, no room for it on the belt or in the pack, and every slot of the
// container taken: the tool goes into the slot the wood leaves, or on the ground when the wood leaves none, and all the
// wood is in the hands or still in the container.
TEST_F(LoosePileHaulTest, WithdrawFromAFullContainerWithAToolInHandLosesNothing) {
	assets::AssetDefinition mallet;
	mallet.defName = "Mallet";
	mallet.label = "Mallet";
	mallet.handsRequired = 1;
	mallet.category = assets::ItemCategory::Tool;
	mallet.itemProperties = assets::ItemProperties{};
	mallet.itemProperties->stackSize = 5;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(mallet));
	uint32_t dropped = 0;
	world->getSystem<ActionSystem>().setDropResourceCallback(
		countedDrops([&dropped](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			EXPECT_EQ(defName, "Mallet");
			dropped += quantity;
		})
	);
	constexpr uint32_t kArmful = 10; // (35 kg - 10 kg in the pack) / 2.5 kg
	glm::vec2		   at{1.0F, 1.0F};
	for (const uint32_t stored : {kArmful, 40U}) {
		dropped = 0;
		at.x += 10.0F;
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + at);
		Inventory store;
		store.maxCapacity = 1;
		ASSERT_EQ(addItem(store, "Wood", stored), stored);
		world->addComponent<Inventory>(container, std::move(store));
		world->addComponent<StorageConfiguration>(
			container, StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial, assets::ItemCategory::Tool})
		);

		const EntityID colonist = createColonist(at);
		auto*		   inventory = world->getComponent<Inventory>(colonist);
		for (uint32_t slot = 0; slot < inventory->maxCapacity; ++slot) {
			ASSERT_EQ(addItem(*inventory, "PackFiller" + std::to_string(slot), 1), 1U); // unregistered: 1 kg each
		}
		ASSERT_TRUE(stowToBelt(*inventory, "Mallet"));
		ASSERT_TRUE(stowToBelt(*inventory, "Mallet"));
		ASSERT_TRUE(pickUp(*inventory, "Mallet"));

		runAsDo(*world, chains, colonist, "withdraw_for_goal", 1, shippedWithdraw("Wood", UINT32_MAX, container, at));
		world->update(0.1F);
		world->update(1.0F);

		const auto* left = world->getComponent<Inventory>(container);
		EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), kArmful);
		EXPECT_EQ(left->getQuantity("Wood"), stored - kArmful);
		EXPECT_EQ(left->getQuantity("Mallet") + dropped, 1U) << stored << " stored";
		EXPECT_EQ(left->getQuantity("Mallet"), stored == kArmful ? 1U : 0U);
	}
}

// A 16-unit pile, colonist cap 35: the first Pickup lifts 14 (floor(35/2.5)) into the hands and
// the pile drops to 2 with the entity still present; a second Pickup lifts the last 2, the stack
// hits 0, and the pile entity is removed.
TEST_F(LoosePileHaulTest, ArmfulDrainsPileAcrossTwoPickupsThenRemoves) {
	const glm::vec2 pilePos{1.0F, 1.0F};
	EntityID		pile = spawnPile(16, pilePos);
	auto			colonist = createColonist(pilePos);

	// --- First pickup: an armful of 14, pile drops to 2, entity stays ---
	pickUpPile(colonist, pilePos);

	auto* inventory = world->getComponent<Inventory>(colonist);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "Armful clamped to the 35 kg carry cap";
	EXPECT_EQ(inventory->getQuantity("Wood"), 0U) << "Two-hand Wood never enters the backpack";

	ASSERT_TRUE(world->isAlive(pile)) << "Pile remains while it still holds wood";
	auto* stack = world->getComponent<ResourceStack>(pile);
	ASSERT_NE(stack, nullptr);
	EXPECT_EQ(stack->quantity, 2U) << "16 - 14 carried = 2 left in the pile";
	EXPECT_EQ(removeCalls, 0) << "A partially-emptied pile is not removed";

	// Clear the hands so the second pickup can seat a fresh armful.
	inventory->leftHand.reset();
	inventory->rightHand.reset();

	// --- Second pickup: lift the last 2, stack hits 0, entity removed ---
	pickUpPile(colonist, pilePos);

	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 2U) << "Last 2 units lifted into the hands";
	EXPECT_EQ(removeCalls, 1) << "Depleted pile fires the remove callback exactly once";
	EXPECT_EQ(lastRemovedEntity, pile) << "Removal targets the exact drained pile entity";
	EXPECT_FALSE(world->isAlive(pile)) << "Pile entity destroyed once drained to zero";
}

// Whoever takes the last of a pile somebody else remembers knows it is gone, and nobody else learns of it. With units left,
// or once nobody remembers the place, there is nothing to know (WOR-1674).
TEST_F(LoosePileHaulTest, WhoeverTakesTheLastOfAPileKnowsItIsGone) {
	auto&					registry = assets::AssetRegistry::Get();
	assets::AssetDefinition wood = *registry.getDefinition("Wood");
	wood.capabilities.carryable = assets::CarryableCapability{1};
	registry.registerTestDefinition(std::move(wood));
	const uint32_t	woodId = registry.getDefNameId("Wood");
	const glm::vec2 pilePos{1.0F, 1.0F};
	const PlaceKey	key = placeKey(kLanding + pilePos, woodId);
	const EntityID	ann = createColonist({40.0F, 0.0F});
	const EntityID	bob = createColonist(pilePos);
	for (const EntityID who : {ann, bob}) {
		joinColony(*world, who);
		world->getComponent<Memory>(who)->rememberWorldEntity(kLanding + pilePos, woodId, registry.getCapabilityMask(woodId));
	}
	spawnPile(16, pilePos);

	pickUpPile(bob, pilePos);
	EXPECT_TRUE(world->getComponent<Memory>(bob)->knownGone.empty()) << "two are left";
	world->getComponent<Inventory>(bob)->leftHand.reset();
	world->getComponent<Inventory>(bob)->rightHand.reset();
	pickUpPile(bob, pilePos);
	EXPECT_EQ(world->getComponent<Memory>(bob)->knownGone, std::vector<PlaceKey>{key});
	EXPECT_TRUE(world->getComponent<Memory>(ann)->knownGone.empty());
	EXPECT_NE(world->getComponent<Memory>(ann)->getWorldEntity(key), nullptr) << "she still believes in it";

	forgetGone(*world, *world->getComponent<Memory>(ann), kLanding + pilePos, woodId);
	EXPECT_TRUE(world->getComponent<Memory>(ann)->knownGone.empty());
	EXPECT_TRUE(world->getComponent<Memory>(bob)->knownGone.empty()) << "nobody remembers it any more";

	// With as many places noted as he keeps, one nobody else remembers drops none of them, and makes room if noted before.
	const auto placeOf = [](size_t index) { return kLanding + glm::vec2{static_cast<float>(index), 20.0F}; };
	const auto rememberedBy = [&](EntityID who, size_t index) {
		world->getComponent<Memory>(who)->rememberWorldEntity(placeOf(index), woodId, registry.getCapabilityMask(woodId));
	};
	std::vector<PlaceKey> noted;
	for (size_t index = 0; index < Memory::kMaxKnownGone; ++index) {
		rememberedBy(ann, index);
		forgetGone(*world, *world->getComponent<Memory>(bob), placeOf(index), woodId);
		noted.push_back(placeKey(placeOf(index), woodId));
	}
	ASSERT_EQ(world->getComponent<Memory>(bob)->knownGone, noted);
	forgetGone(*world, *world->getComponent<Memory>(bob), placeOf(100), woodId);
	EXPECT_EQ(world->getComponent<Memory>(bob)->knownGone, noted);

	world->getComponent<Memory>(ann)->forgetWorldEntity(placeOf(5), woodId);
	rememberedBy(ann, 101);
	forgetGone(*world, *world->getComponent<Memory>(bob), placeOf(101), woodId);
	noted.erase(noted.begin() + 5);
	noted.push_back(placeKey(placeOf(101), woodId));
	EXPECT_EQ(world->getComponent<Memory>(bob)->knownGone, noted);
}

// Two Wood piles in one 0.1 m cell share the world key a colonist remembers that spot by. Both stay
// filed: the first pickup drains one and removes exactly it, the second pickup finds the other, and
// only then is the cell empty. An index that let the later pile replace the earlier lost it for good.
TEST_F(LoosePileHaulTest, TwoPilesInOneCellDrainOneAfterTheOther) {
	const glm::vec2 pilePos = westInACell();
	const EntityID	pileA = spawnPile(5, pilePos);
	const EntityID	pileB = spawnPile(5, {pilePos.x + 0.04F, pilePos.y});
	const uint32_t	woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
	const auto&		piles = world->getSystem<ActionSystem>().loosePiles();
	ASSERT_EQ(placeKey(kLanding + pilePos, woodId), placeKey(kLanding + glm::vec2{pilePos.x + 0.04F, pilePos.y}, woodId));
	ASSERT_EQ(piles.size(), 2U);

	auto  colonist = createColonist(pilePos);
	auto* inventory = world->getComponent<Inventory>(colonist);

	// 5 is under the 14-unit armful cap, so one pickup empties whichever pile the index gives first.
	pickUpPile(colonist, pilePos);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 5U);
	const EntityID drained = world->isAlive(pileA) ? pileB : pileA;
	const EntityID survivor = drained == pileA ? pileB : pileA;
	EXPECT_EQ(removeCalls, 1);
	EXPECT_EQ(lastRemovedEntity, drained) << "the removal names the pile that drained";
	EXPECT_FALSE(world->isAlive(drained));
	ASSERT_TRUE(world->isAlive(survivor));
	EXPECT_EQ(world->getComponent<ResourceStack>(survivor)->quantity, 5U) << "the other pile is untouched";
	EXPECT_EQ(piles.find(*world, woodId, kLanding + pilePos), survivor) << "and still filed under the cell";

	inventory->leftHand.reset();
	inventory->rightHand.reset();
	pickUpPile(colonist, pilePos);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 5U);
	EXPECT_EQ(removeCalls, 2);
	EXPECT_EQ(lastRemovedEntity, survivor);
	EXPECT_FALSE(world->isAlive(survivor));
	EXPECT_EQ(piles.size(), 0U);
}

// A pile drained earlier in the same update stays filed until the removal drain runs. A second pickup
// on that cell before then lifts from the live pile beside it, not 0 from the drained one (which also
// forgot the cell's memory entry while a live pile was still filed there).
TEST_F(LoosePileHaulTest, DrainedPileAwaitingRemovalDoesNotHideALivePile) {
	const glm::vec2 pilePos = westInACell();
	const EntityID	drained = spawnPile(5, pilePos);
	const EntityID	live = spawnPile(5, {pilePos.x + 0.04F, pilePos.y});
	const uint32_t	woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
	world->getComponent<ResourceStack>(drained)->quantity = 0;

	EXPECT_EQ(world->getSystem<ActionSystem>().loosePiles().find(*world, woodId, kLanding + pilePos), live);

	auto  colonist = createColonist(pilePos);
	auto* inventory = world->getComponent<Inventory>(colonist);
	pickUpPile(colonist, pilePos);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 5U) << "the live pile pays";
	EXPECT_FALSE(world->isAlive(live));
}

// The game files a dropped pile and unfiles it in its deferred removal drain through the same two
// functions this fixture uses, whatever queued the removal: a drained pile, a dev kill, or an
// entity that was never a pile.
TEST_F(LoosePileHaulTest, DropFilesAPileAndTheDrainUnfilesIt) {
	const glm::vec2 pilePos{3.0F, 3.0F};
	const uint32_t	woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
	const auto&		piles = world->getSystem<ActionSystem>().loosePiles();

	const EntityID pile = spawnPile(7, pilePos);
	EXPECT_EQ(piles.find(*world, woodId, kLanding + pilePos), pile);
	EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 7U);

	const EntityID other = world->createEntity();
	pendingRemoval = {other, pile};
	drainRemovals();
	EXPECT_FALSE(world->isAlive(pile));
	EXPECT_FALSE(world->isAlive(other));
	EXPECT_EQ(piles.find(*world, woodId, kLanding + pilePos), kInvalidEntity);
	EXPECT_EQ(piles.size(), 0U);
}

// The remembered pile is gone (another hauler emptied it) and a second Wood pile stands 0.2 m away,
// inside the reach the world's source lookup gives a spawned source. The pickup misses the pile index,
// so it takes nothing: the neighbour is neither removed nor paid out, the stale memory entry is
// forgotten, and the haul ends instead of walking to storage empty.
TEST_F(LoosePileHaulTest, PileIndexMissTakesNothingFromANeighbour) {
	auto&					registry = assets::AssetRegistry::Get();
	assets::AssetDefinition wood = *registry.getDefinition("Wood");
	wood.capabilities.carryable = assets::CarryableCapability{1};
	registry.registerTestDefinition(std::move(wood));
	const uint32_t woodId = registry.getDefNameId("Wood");

	assets::PlacementExecutor executor{registry};
	world->getSystem<ActionSystem>().setTakeSourceCallback(
		[&](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
			return takeWorldSource(executor, *world, pendingRemoval, defName, kLanding + glm::vec2{x, y}, take, seconds);
		}
	);

	const glm::vec2 rememberedAt{1.0F, 1.0F};
	const EntityID	neighbour = spawnPile(5, {1.2F, 1.0F});
	const EntityID	colonist = createColonist(rememberedAt);
	auto*			memory = world->getComponent<Memory>(colonist);
	memory->rememberWorldEntity(kLanding + rememberedAt, woodId, registry.getCapabilityMask(woodId));
	ASSERT_EQ(startPileHaul(colonist, rememberedAt, 5, {5.0F, 0.0F}), ChainRun::Running);
	auto* task = world->getComponent<Task>(colonist);

	world->update(0.1F); // start Pickup
	ASSERT_TRUE(ecs::testing::isPerforming(*world->getComponent<Action>(colonist), "pickup"));
	world->update(1.0F); // complete

	EXPECT_TRUE(pendingRemoval.empty()) << "nothing is queued for removal";
	ASSERT_TRUE(world->isAlive(neighbour));
	EXPECT_EQ(world->getComponent<ResourceStack>(neighbour)->quantity, 5U) << "the neighbour keeps every unit";
	EXPECT_EQ(handHeldQuantity(*world->getComponent<Inventory>(colonist), "Wood"), 0U);
	EXPECT_FALSE(memory->knowsWorldEntity(kLanding + rememberedAt, woodId)) << "the stale entry is forgotten";
	EXPECT_FALSE(task->isActive()) << "the haul ends at the source";
}

// =============================================================================
// Hand-aware deposit and craft seams for two-hand bulk material (Wood)
// =============================================================================
// Wood rides in BOTH hands as a mirrored armful, never the backpack. A deposit must
// pull from the hands, leave any storage-full or destroyed-storage remainder in them
// (mirror intact), and credit the haul goal only by what actually landed in
// storage. A craft consumes its Wood input from the station's store.

class HandMaterialActionTest : public ::testing::Test {
  protected:
	void SetUp() override {
		GoalTaskRegistry::Get().clear();
		world = std::make_unique<World>();

		// Wood: two-hand bulk material, 2.5 kg/unit -> an empty colonist's 35 kg cap holds 14.
		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.handsRequired = 2;
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 2.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(woodDef));

		// Plank: a one-hand craft output. Through the canonical give-to-colonist cascade it lands
		// in an empty hand first (then belt, then backpack), so the test reads it via availableQuantity.
		assets::AssetDefinition plankDef;
		plankDef.defName = "Plank";
		plankDef.label = "Plank";
		plankDef.handsRequired = 1;
		plankDef.category = assets::ItemCategory::RawMaterial;
		plankDef.itemProperties = assets::ItemProperties{};
		plankDef.itemProperties->stackSize = 40;
		plankDef.itemProperties->massKg = 0.5F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(plankDef));

		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	// Seat a mirrored two-hand Wood armful of `count` units in both hands.
	static void seatArmful(Inventory& inventory, uint32_t count) {
		inventory.leftHand = ItemStack{"Wood", count};
		inventory.rightHand = ItemStack{"Wood", count};
	}

	// The shipped deposit of `quantity` Wood into `storage` at the colonist's feet, run as a carry-in's `do` runs it.
	void deposit(EntityID colonist, uint32_t quantity, uint64_t storage) {
		runAsDo(*world, chains, colonist, "carry_in", 1, shippedDeposit("Wood", quantity, storage, {0.0F, 0.0F}));
	}

	/// The shipped chains, wired into the actions by the first chain a test starts; kept past the world.
	ecs::testing::WiredChains chains;
	std::unique_ptr<World>	  world;
};

// 14-Wood armful deposited into a single-slot storage already holding 32 Wood (Wood's stack
// size is 40, so only 8 headroom remains): 8 land, the other 6 stay mirrored across both
// hands, and no wood is lost. This drives the slot-cap
// overflow path: addItem tops the lone stack to 40 and the rest stays.
TEST_F(HandMaterialActionTest, DepositFromHandsLeavesWhatTheStorageHasNoRoomForInBothHands) {
	// One slot, pre-seeded to 8-below Wood's 40 stack cap, so it can take exactly 8 more.
	auto storage = world->createEntity();
	Inventory storageInv;
	storageInv.maxCapacity = 1;
	addItem(storageInv, "Wood", 32);
	world->addComponent<Inventory>(storage, storageInv);

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 14);

	deposit(colonist, 14, static_cast<uint64_t>(storage));

	world->update(0.1F); // start
	world->update(2.0F); // complete (deposit duration 1s)

	auto* storedInv = world->getComponent<Inventory>(storage);
	EXPECT_EQ(storedInv->getQuantity("Wood"), 40U) << "Storage's lone slot filled to Wood's 40 stack cap (32 + 8)";

	// The 6-unit remainder stays a mirrored armful.
	ASSERT_TRUE(inventory->leftHand.has_value());
	ASSERT_TRUE(inventory->rightHand.has_value());
	EXPECT_EQ(inventory->leftHand->quantity, 6U);
	EXPECT_EQ(inventory->rightHand->quantity, 6U) << "Remainder stays mirrored across both hands";
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 6U);
	EXPECT_EQ(inventory->getQuantity("Wood"), 0U) << "Two-hand Wood never goes into the backpack";


	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U - 8U) << "No wood lost: 8 landed + 6 held == the original 14";
}

// A storage with no room takes none of it: the goods stay with the colonist and the deposit does not
// finish.
TEST_F(HandMaterialActionTest, DepositIntoAFullStorageKeepsTheGoodsAndDoesNotFinish) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });

	auto	  storage = world->createEntity();
	Inventory storageInv;
	storageInv.maxCapacity = 1;
	addItem(storageInv, "Wood", 40);
	world->addComponent<Inventory>(storage, storageInv);

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 14);

	deposit(colonist, 14, static_cast<uint64_t>(storage));

	world->update(0.1F);
	world->update(2.0F);

	EXPECT_EQ(world->getComponent<Inventory>(storage)->getQuantity("Wood"), 40U);
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "all 14 stay with the colonist";
	for (const ActionEvent& event : heard) {
		EXPECT_NE(event.moment, ActionMoment::Finished);
	}
}

// Deposit targeting a non-existent storage entity: all 14 stay in the hands
// (mirrored), and nothing is lost.
TEST_F(HandMaterialActionTest, DepositFromHandsToMissingStorageReturnsAllToBothHands) {
	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });

	constexpr uint64_t kMissingStorage = 999999ULL;
	ASSERT_FALSE(world->isAlive(static_cast<EntityID>(kMissingStorage)));

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 14);

	deposit(colonist, 14, kMissingStorage);

	world->update(0.1F);
	world->update(2.0F);

	ASSERT_TRUE(inventory->leftHand.has_value());
	ASSERT_TRUE(inventory->rightHand.has_value());
	EXPECT_EQ(inventory->leftHand->quantity, 14U);
	EXPECT_EQ(inventory->rightHand->quantity, 14U) << "All 14 return mirrored across both hands";
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "Nothing lost when storage is gone";
	for (const ActionEvent& event : heard) {
		EXPECT_NE(event.moment, ActionMoment::Finished) << "a deposit nothing took does not finish";
	}
}

// A build site holds NO Inventory: a deposit records straight onto the blueprint's delivered[]
// manifest, capped at its requirement. A 14-Wood armful onto a site needing only 10 records 10,
// leaves the 4-unit surplus mirrored across both hands, and credits the haul goal 10.
TEST_F(HandMaterialActionTest, DepositToBuildSiteRecordsOnManifestAndLeavesTheSurplusInHand) {
	auto& registry = GoalTaskRegistry::Get();

	// A build site: Structure + StructureBlueprint requiring 10 Wood, no Inventory component.
	auto buildSite = world->createEntity();
	world->addComponent<Structure>(buildSite, Structure{StructureKind::Foundation, /*graphId=*/0});
	StructureBlueprint bp;
	bp.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
	bp.required = {{"Wood", 10}};
	bp.workTotal = 20.0F;
	world->addComponent<StructureBlueprint>(buildSite, bp);
	ASSERT_FALSE(world->hasComponent<Inventory>(buildSite)) << "a build site carries no Inventory";

	GoalTask haul;
	haul.destinationPosition = world::test::origin();
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::ConstructionGoalSystem;
	haul.destinationEntity = buildSite;
	haul.destinationPosition = kLanding;
	haul.status = GoalStatus::Available;
	uint64_t haulId = registry.createGoal(std::move(haul));

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 14);

	deposit(colonist, 14, static_cast<uint64_t>(buildSite));

	world->update(0.1F); // start
	world->update(2.0F); // complete (deposit duration 1s)

	const auto* recorded = world->getComponent<StructureBlueprint>(buildSite);
	ASSERT_NE(recorded, nullptr);
	EXPECT_EQ(recorded->remaining("Wood"), 0U) << "manifest filled to its 10 requirement";
	EXPECT_TRUE(recorded->materialsComplete()) << "10 recorded >= 10 required";

	// The 4-unit surplus stays a mirrored armful (two-hand Wood never enters the backpack).
	ASSERT_TRUE(inventory->leftHand.has_value());
	ASSERT_TRUE(inventory->rightHand.has_value());
	EXPECT_EQ(inventory->leftHand->quantity, 4U);
	EXPECT_EQ(inventory->rightHand->quantity, 4U) << "surplus stays mirrored across both hands";
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 4U);
	EXPECT_EQ(inventory->getQuantity("Wood"), 0U) << "no surplus spilled into the backpack";

	// A deposit never touches goals: the manifest is the record, and ConstructionSystem retires
	// what it satisfies on its own poll.
	EXPECT_NE(registry.getGoal(haulId), nullptr);
}

// A storage haul is item-sized, not slot-count-capped. A 5-slot storage accepting
// RawMaterial gets a 50-Wood armful (Wood stackSize 40): all 50 land, spilling across two
// slots (40 + 10), NOT a 5-item trickle, and the deposit leaves the goal alone (storage need is
// counted in items at the root; a slot count once retired the goal after a single stack).
TEST_F(HandMaterialActionTest, StorageHaulFillsAcrossStacksAndGoalSurvivesWhileSlotsFree) {
	auto& registry = GoalTaskRegistry::Get();

	auto	  storage = world->createEntity();
	Inventory storageInv;
	storageInv.maxCapacity = 5; // five slots, empty
	world->addComponent<Inventory>(storage, storageInv);

	// A storage-owned haul goal.
	GoalTask haul;
	haul.destinationPosition = world::test::origin();
	haul.type = GoalType::Haul;
	haul.owner = GoalOwner::StorageGoalSystem;
	haul.destinationEntity = storage;
	haul.destinationPosition = kLanding;
	haul.status = GoalStatus::Available;
	uint64_t haulId = registry.createGoal(std::move(haul));

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 50); // 50 Wood in hands (more than one 40-stack)

	deposit(colonist, 50, static_cast<uint64_t>(storage));

	world->update(0.1F); // start
	world->update(2.0F); // complete (deposit duration 1s)

	auto* storedInv = world->getComponent<Inventory>(storage);
	EXPECT_EQ(storedInv->getQuantity("Wood"), 50U) << "All 50 landed -- item capacity, not a 5-item slot cap";
	EXPECT_EQ(storedInv->getSlotCount(), 2U) << "50 Wood spilled across two slots (40 + 10)";
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 0U) << "the storage had room for all of it";
	ASSERT_NE(registry.getGoal(haulId), nullptr) << "Goal stays open: three slots are still free";
}

// A genuinely full storage accepts nothing more. The last slot here is filled to Wood's 40 cap
// (5 slots x 40 = 200 already stored), so it takes none and the whole armful stays.
// StorageGoalSystem, not the deposit, retires the storage container's goal.
TEST_F(HandMaterialActionTest, FullStorageAcceptsNothing) {
	auto	  storage = world->createEntity();
	Inventory storageInv;
	storageInv.maxCapacity = 5;
	addItem(storageInv, "Wood", 200); // 5 slots x 40 = exactly full, no headroom
	ASSERT_FALSE(storageInv.hasSpace());
	world->addComponent<Inventory>(storage, storageInv);

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);
	seatArmful(*inventory, 14);

	deposit(colonist, 14, static_cast<uint64_t>(storage));

	world->update(0.1F);
	world->update(2.0F);

	auto* storedInv = world->getComponent<Inventory>(storage);
	EXPECT_EQ(storedInv->getQuantity("Wood"), 200U) << "Full storage took nothing";
	EXPECT_EQ(handHeldQuantity(*inventory, "Wood"), 14U) << "The whole armful stays, nothing lost";
}

// A craft consumes its inputs from the STATION's store (where provisioning hauled them), not
// from the colonist: the station's Wood decrements by the input count and the output is produced
// into the colonist's inventory. Mirrors construction consuming from the on-site manifest.
TEST_F(HandMaterialActionTest, CraftConsumesWoodFromStationStoreAndProducesOutput) {
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_Plank";
	recipe.label = "Plank";
	recipe.stationDefName = "CraftingArea";
	recipe.workAmount = 50.0F; // -> 0.5s craft
	recipe.inputs.push_back({"Wood", 4});
	recipe.outputs.push_back({"Plank", 0, 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	// A crafting station holding 10 Wood in its store (hauled in during provisioning).
	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
	WorkQueue queue;
	queue.addJob("Recipe_Plank", 2);
	world->addComponent<WorkQueue>(station, queue);
	auto stationInv = Inventory::createForStorage();
	addItem(stationInv, "Wood", 10);
	world->addComponent<Inventory>(station, stationInv);

	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);

	const auto craftOne = [&] {
		ASSERT_EQ(startCraft(*world, chains, colonist, station), ChainRun::Running);
		world->update(0.1F); // the craft's `do` builds the craft action (readiness gate sees station Wood)
	};

	craftOne();
	auto* action = world->getComponent<Action>(colonist);
	ASSERT_TRUE(action->hasCraftAtStation()) << "Station-stored Wood satisfies the craft readiness gate";

	world->update(1.0F); // complete the 0.5s craft

	auto* storeAfter = world->getComponent<Inventory>(station);
	ASSERT_NE(storeAfter, nullptr);
	EXPECT_EQ(storeAfter->getQuantity("Wood"), 6U) << "4 Wood consumed from the station store (10 - 4)";
	// The canonical cascade seats a one-hand output in an empty hand first, so count hands + backpack.
	EXPECT_EQ(ecs::availableQuantity(*inventory, "Plank"), 1U) << "Craft produced its output into the colonist";
	EXPECT_TRUE(inventory->isHolding("Plank")) << "Output seats in an empty hand before the backpack";

	const uint32_t plank = assets::AssetRegistry::Get().getDefNameId("Plank");
	ASSERT_EQ(heard.size(), 2U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
	EXPECT_EQ(heard[1].moment, ActionMoment::Finished);
	EXPECT_EQ(heard[0].aboutDefinition, plank) << "a craft is about what it makes";
	EXPECT_EQ(heard[1].aboutDefinition, plank);

	craftOne();
	world->update(1.0F);
	ASSERT_EQ(heard.size(), 3U) << "the batch's second unit finishes but does not start the batch again";
	EXPECT_EQ(heard[2].moment, ActionMoment::Finished);
}

// A recipe listing one item on two lines needs the sum of them: a store holding less than the total
// makes nothing and spends nothing, rather than passing each line alone and spending part.
TEST_F(HandMaterialActionTest, CraftWhoseRecipeListsAnItemTwiceNeedsTheTotal) {
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_Plank";
	recipe.label = "Plank";
	recipe.stationDefName = "CraftingArea";
	recipe.workAmount = 50.0F;
	recipe.inputs.push_back({"Wood", 2});
	recipe.inputs.push_back({"Wood", 2});
	recipe.outputs.push_back({"Plank", 0, 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
	WorkQueue queue;
	queue.addJob("Recipe_Plank", 1);
	world->addComponent<WorkQueue>(station, queue);
	auto stationInv = Inventory::createForStorage();
	addItem(stationInv, "Wood", 3);
	world->addComponent<Inventory>(station, stationInv);

	auto colonist = createColonist({0.0F, 0.0F});
	startCraft(*world, chains, colonist, station);
	world->update(0.1F);
	EXPECT_FALSE(world->getComponent<Action>(colonist)->hasCraftAtStation()) << "3 Wood is short of the 4 the two lines total";
	EXPECT_FALSE(world->getComponent<Task>(colonist)->isActive()) << "a craft with nothing to make ends";
	EXPECT_FALSE(world->getComponent<Task>(colonist)->decideAtInterval) << "with no refusal: he decides again at once";

	addItem(*world->getComponent<Inventory>(station), "Wood", 1);
	startCraft(*world, chains, colonist, station);
	world->update(0.1F);
	ASSERT_TRUE(world->getComponent<Action>(colonist)->hasCraftAtStation());
	removeItem(*world->getComponent<Inventory>(station), "Wood", 1);
	world->update(1.0F);

	EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Wood"), 3U) << "nothing spent";
	EXPECT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Plank"), 0U) << "nothing made";
}

// A craft whose station lost an input before the work ended makes nothing, spends nothing, counts no
// unit, and does not finish.
TEST_F(HandMaterialActionTest, CraftWhoseInputsLeftTheStationMakesNothing) {
	assets::RecipeDef recipe;
	recipe.defName = "Recipe_Plank";
	recipe.label = "Plank";
	recipe.stationDefName = "CraftingArea";
	recipe.workAmount = 50.0F;
	recipe.inputs.push_back({"Wood", 4});
	recipe.outputs.push_back({"Plank", 0, 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
	WorkQueue queue;
	queue.addJob("Recipe_Plank", 1);
	world->addComponent<WorkQueue>(station, queue);
	auto stationInv = Inventory::createForStorage();
	addItem(stationInv, "Wood", 4);
	world->addComponent<Inventory>(station, stationInv);

	std::vector<ActionEvent> heard;
	world->getSystem<ActionSystem>().addActionObserver([&heard](const ActionEvent& event) { heard.push_back(event); });

	auto colonist = createColonist({0.0F, 0.0F});
	startCraft(*world, chains, colonist, station);
	world->update(0.1F);
	ASSERT_TRUE(world->getComponent<Action>(colonist)->hasCraftAtStation());

	removeItem(*world->getComponent<Inventory>(station), "Wood", 1);
	world->update(1.0F);

	EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Wood"), 3U) << "nothing spent";
	EXPECT_EQ(ecs::availableQuantity(*world->getComponent<Inventory>(colonist), "Plank"), 0U) << "nothing made";
	EXPECT_EQ(world->getComponent<WorkQueue>(station)->jobs.front().completed, 0U);
	EXPECT_FLOAT_EQ(world->getComponent<WorkQueue>(station)->jobs.front().workDone, recipe.workAmount) << "the job keeps its work";
	EXPECT_FALSE(world->getComponent<Action>(colonist)->isActive());
	EXPECT_FALSE(world->getComponent<Task>(colonist)->isActive());
	ASSERT_EQ(heard.size(), 1U);
	EXPECT_EQ(heard[0].moment, ActionMoment::Started);
}

// A crafted FURNITURE output (StorageBox) does NOT seat in the colonist's hands: it routes to the
// spawn-packaged callback with the station position, leaving both hands empty, and the crafted
// notice says it came out crated.
TEST_F(HandMaterialActionTest, CraftFurnitureOutputLeavesHandsEmptyAndFiresSpawnPackaged) {
	// StorageBox: a furniture output (two-hand, like the real packaged items).
	assets::AssetDefinition containerDef;
	containerDef.defName = "StorageBox";
	containerDef.label = "Storage Box";
	containerDef.handsRequired = 2;
	containerDef.category = assets::ItemCategory::Furniture;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(containerDef));

	assets::RecipeDef recipe;
	recipe.defName = "StorageBox";
	recipe.label = "Storage Box";
	recipe.stationDefName = "CraftingArea";
	recipe.workAmount = 50.0F; // -> 0.5s craft
	recipe.inputs.push_back({"Wood", 4});
	recipe.outputs.push_back({"StorageBox", 0, 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	// Capture the spawn-packaged callback (the app would enqueue a crate to set down).
	int		  spawnFires = 0;
	std::string spawnedDef;
	world::WorldPoint spawnedAt;
	world->getSystem<ActionSystem>().setSpawnPackagedAtCallback(
		[&](const std::string& defName, world::WorldPoint stationPos) {
			++spawnFires;
			spawnedDef = defName;
			spawnedAt = stationPos;
		});
	std::optional<bool> craftedCrated;
	world->getSystem<ActionSystem>().setItemCraftedCallback([&](const std::string&, bool crated) { craftedCrated = crated; });

	const glm::vec2 stationPos{3.0F, 7.0F};
	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, kLanding + stationPos);
	world->addComponent<WorkQueue>(station).addJob("StorageBox", 1);
	auto stationInv = Inventory::createForStorage();
	addItem(stationInv, "Wood", 10);
	world->addComponent<Inventory>(station, stationInv);

	auto  colonist = createColonist(stationPos);
	auto* inventory = world->getComponent<Inventory>(colonist);

	startCraft(*world, chains, colonist, station);

	world->update(0.1F); // the craft's `do` starts it
	world->update(1.0F); // complete the 0.5s craft

	// The storage container is NOT in the colonist's inventory -- it went out packaged via the callback.
	EXPECT_FALSE(inventory->leftHand.has_value()) << "left hand must stay empty (container is not carried)";
	EXPECT_FALSE(inventory->rightHand.has_value()) << "right hand must stay empty (container is not carried)";
	EXPECT_EQ(ecs::availableQuantity(*inventory, "StorageBox"), 0U) << "furniture output must not enter inventory";

	// And the spawn-packaged callback fired once, with the station's position.
	EXPECT_EQ(spawnFires, 1) << "the furniture output must fire the spawn-packaged callback exactly once";
	EXPECT_EQ(spawnedDef, "StorageBox");
	EXPECT_EQ(spawnedAt, kLanding + stationPos);
	EXPECT_EQ(craftedCrated, std::optional<bool>{true}) << "the crafted notice says it came out crated";

	// The station's Wood was still consumed (the craft ran).
	EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Wood"), 6U) << "4 Wood consumed (10 - 4)";
}

// The tools a craft makes are nobody's: all three are set down where he stands at the station, loose and not crated, and
// none is on the crafter.
TEST_F(HandMaterialActionTest, CraftedToolsAreSetDownByTheStation) {
	assets::AssetDefinition axeDef;
	axeDef.defName = "AxePrimitive";
	axeDef.label = "Primitive Axe";
	axeDef.handsRequired = 1;
	axeDef.category = assets::ItemCategory::Tool;
	axeDef.itemProperties = assets::ItemProperties{};
	axeDef.itemProperties->stackSize = 1;
	axeDef.itemProperties->massKg = 1.0F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axeDef));

	assets::RecipeDef recipe;
	recipe.defName = "Recipe_AxePrimitive";
	recipe.label = "Primitive Axe";
	recipe.stationDefName = "CraftingArea";
	recipe.workAmount = 50.0F;
	recipe.inputs.push_back({"Wood", 4});
	recipe.outputs.push_back({"AxePrimitive", 0, 3});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	// Wire the spawn-packaged callback too, to PROVE it does NOT fire for a tool.
	int spawnFires = 0;
	world->getSystem<ActionSystem>().setSpawnPackagedAtCallback(
		[&](const std::string&, world::WorldPoint) { ++spawnFires; });
	std::optional<bool> craftedCrated;
	world->getSystem<ActionSystem>().setItemCraftedCallback([&](const std::string&, bool crated) { craftedCrated = crated; });
	uint32_t setDown = 0;
	world->getSystem<ActionSystem>().setDropResourceCallback(countedDrops([&](const std::string& item, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
		EXPECT_EQ(item, "AxePrimitive");
		EXPECT_EQ(at, fromLanding(0.0F, 0.0F));
		setDown += quantity;
	}));

	EntityID station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
	world->addComponent<WorkQueue>(station).addJob("Recipe_AxePrimitive", 1);
	auto stationInv = Inventory::createForStorage();
	addItem(stationInv, "Wood", 10);
	world->addComponent<Inventory>(station, stationInv);

	auto  colonist = createColonist({0.0F, 0.0F});
	auto* inventory = world->getComponent<Inventory>(colonist);

	startCraft(*world, chains, colonist, station);

	world->update(0.1F);
	world->update(1.0F);

	EXPECT_EQ(spawnFires, 0) << "a tool output must NOT fire the furniture spawn-packaged callback";
	EXPECT_EQ(craftedCrated, std::optional<bool>{false}) << "a tool is not crated";
	EXPECT_EQ(setDown, 3U);
	EXPECT_TRUE(forEachHeldItem(*inventory, [](const std::string& held) { return held != "AxePrimitive"; }));
}

// =============================================================================
// An item that is its own thing, by the real actions
// =============================================================================

class UniqueItemActionTest : public HandMaterialActionTest {
  protected:
	void SetUp() override {
		HandMaterialActionTest::SetUp();
		registerItem("Coat", 1);
		registerItem("Rag", 40);
		followDestroyedHoldersAndOwners(*world);
		auto& actions = world->getSystem<ActionSystem>();
		actions.setDropResourceCallback([this](Goods goods, world::WorldPoint at, world::WorldPoint) {
			dropped.push_back({std::move(goods), at});
		});
		actions.setRemoveEntityByIdCallback([this](EntityID entity) { drained.push_back(entity); });
	}

	static void registerItem(const char* name, uint32_t stackSize) {
		assets::AssetDefinition definition;
		definition.defName = name;
		definition.label = name;
		definition.handsRequired = 1;
		definition.itemProperties = assets::ItemProperties{};
		definition.itemProperties->stackSize = stackSize;
		definition.itemProperties->massKg = 1.0F;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(definition));
	}

	/// The action under way, to its end, and then what the game's deferred edits do: drained piles go, drops land.
	void finish() {
		world->update(0.1F);
		world->update(1.0F);
		for (const EntityID pile : std::exchange(drained, {})) {
			destroyWorldEntity(*world, pile);
		}
		for (auto& [goods, at] : std::exchange(dropped, {})) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, at);
			world->addComponent<Appearance>(pile, Appearance{goods.defName(), 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			makeLoosePile(*world, pile, at, std::move(goods));
		}
	}

	EntityID container(uint32_t slots) {
		const EntityID made = world->createEntity();
		ecs::setPosition(*world, made, kLanding);
		Inventory store = Inventory::createForStorage();
		store.maxCapacity = slots;
		world->addComponent<Inventory>(made, std::move(store));
		return made;
	}

	EntityID station(const char* input, uint32_t count, const char* output) {
		assets::RecipeDef recipe;
		recipe.defName = std::string("Recipe_") + output;
		recipe.label = output;
		recipe.stationDefName = "CraftingArea";
		recipe.workAmount = 50.0F;
		recipe.inputs.push_back({input, count});
		recipe.outputs.push_back({output, 0, 1});
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const EntityID made = container(10);
		world->addComponent<WorkQueue>(made).addJob(recipe.defName, 1);
		return made;
	}

	Inventory& held(EntityID holder) { return *world->getComponent<Inventory>(holder); }

	void craftAt(EntityID colonist, EntityID at) {
		startCraft(*world, chains, colonist, at);
		finish();
	}
	void withdraw(EntityID colonist, const char* item, uint32_t quantity, EntityID from) {
		runAsDo(*world, chains, colonist, "withdraw_for_goal", 1, shippedWithdraw(item, quantity, from, {0.0F, 0.0F}));
		finish();
	}
	void put(EntityID colonist, const char* item, uint32_t quantity, EntityID into) {
		runAsDo(*world, chains, colonist, "carry_in", 1, shippedDeposit(item, quantity, static_cast<uint64_t>(into), {0.0F, 0.0F}));
		finish();
	}
	void pickUpFromGround(EntityID colonist, const char* item) {
		runAsDo(
			*world, chains, colonist, "pick_up_for_goal", 1,
			shippedTake("pickup", item, UINT32_MAX, {0.0F, 0.0F}, item, /*destroySource=*/true)
		);
		finish();
	}

	/// Where `item` is, with every rule holding and what it is made of and whose it is as they were.
	std::string placeOf(EntityID item, EntityID owner) {
		EXPECT_EQ(uniqueItemFaults(*world), std::vector<std::string>{});
		const auto* data = world->getComponent<UniqueItem>(item);
		EXPECT_TRUE(data != nullptr && data->material == "Wool");
		EXPECT_EQ(ownerOf(*world, item), owner);
		std::string place = "nowhere";
		forEachPlacedStack(*world, [&](const PlacedStack& stack) {
			if (stack.uniqueItem == item) {
				place = itemPlaceName(stack.place);
			}
		});
		return place;
	}

	/// A coat of wool in a pile at the landing point: the pile.
	EntityID coatOnTheGround() {
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, kLanding);
		world->addComponent<Appearance>(pile, Appearance{"Coat", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		makeLoosePile(*world, pile, kLanding, makeGoods(*world, "Coat", 1, "Wool"));
		return pile;
	}

	struct Dropped {
		Goods			  goods;
		world::WorldPoint at;
	};
	std::vector<Dropped>  dropped;
	std::vector<EntityID> drained;
};

// One coat from the craft that makes it to the craft that uses it up, the same coat all the way.
TEST_F(UniqueItemActionTest, OneCoatIsTheSameCoatWhereverItGoes) {
	const EntityID tailor = station("Wood", 4, "Coat");
	addItem(held(tailor), "Wood", 4);
	const EntityID ragPicker = station("Coat", 1, "Rag");
	const EntityID box = container(1);
	const EntityID woodpile = container(4);
	addItem(held(woodpile), "Wood", 80);
	const EntityID colonist = createColonist();
	const EntityID owner = createColonist({9.0F, 9.0F});

	craftAt(colonist, tailor);
	ASSERT_TRUE(held(colonist).rightHand.has_value());
	const EntityID coat = held(colonist).rightHand->uniqueItem;
	ASSERT_TRUE(world->isAlive(coat));
	world->getComponent<UniqueItem>(coat)->material = "Wool";
	setOwner(*world, coat, owner);
	EXPECT_EQ(placeOf(coat, owner), "right hand");

	// Wood needs both hands, so the coat goes to the belt, and with the belt full, to the pack.
	withdraw(colonist, "Wood", 4, woodpile);
	EXPECT_EQ(placeOf(coat, owner), "belt");
	put(colonist, "Wood", 4, woodpile);
	ASSERT_TRUE(held(colonist).pickUp(liftFrom(held(colonist).belt[0], 1)).empty()) << "no action takes from the belt";
	ASSERT_TRUE(stowToBelt(held(colonist), "Rag"));
	ASSERT_TRUE(stowToBelt(held(colonist), "Rag"));
	withdraw(colonist, "Wood", 4, woodpile);
	EXPECT_EQ(placeOf(coat, owner), "pack");

	// By name it goes nowhere while it is somebody's, and is taken once it is shared.
	put(colonist, "Coat", 1, box);
	EXPECT_EQ(held(box).getQuantity("Coat"), 0U);
	setOwner(*world, coat, kInvalidEntity);
	put(colonist, "Coat", 1, box);
	EXPECT_EQ(placeOf(coat, kInvalidEntity), "pack");
	EXPECT_EQ(held(box).getQuantity("Coat"), 1U);

	// A put into a full container leaves it in the pack, and a withdraw with no room leaves it.
	const EntityID other = createColonist();
	ASSERT_EQ(addItem(*world, held(other), "Coat", 1), 1U);
	const EntityID spare = held(other).items[0].uniqueItem;
	put(other, "Coat", 1, box);
	ASSERT_EQ(held(other).getQuantity("Coat"), 1U);
	EXPECT_EQ(held(other).items[0].uniqueItem, spare);
	held(other).maxCapacity = 1;
	withdraw(other, "Coat", 1, box);
	EXPECT_EQ(held(other).items[0].uniqueItem, spare);
	EXPECT_EQ(held(box).items[0].uniqueItem, coat);
	EXPECT_EQ(placeOf(coat, kInvalidEntity), "pack");

	// Out of the box, onto the ground because the pack has no room and the belt is full, and up again.
	withdraw(colonist, "Coat", 1, box);
	EXPECT_EQ(held(colonist).items[0].uniqueItem, coat);
	put(colonist, "Wood", 4, woodpile);
	held(colonist).pickUp(held(colonist).removeItem("Coat", 1));
	held(colonist).maxCapacity = 0;
	withdraw(colonist, "Wood", 4, woodpile);
	EXPECT_EQ(placeOf(coat, kInvalidEntity), "pile");
	put(colonist, "Wood", 4, woodpile);
	held(colonist).maxCapacity = 10;
	pickUpFromGround(colonist, "Coat");
	EXPECT_EQ(placeOf(coat, kInvalidEntity), "pack");

	// Into the station, and used up by its craft.
	put(colonist, "Coat", 1, ragPicker);
	EXPECT_EQ(held(ragPicker).items[0].uniqueItem, coat);
	craftAt(colonist, ragPicker);
	EXPECT_FALSE(world->isAlive(coat));
	EXPECT_EQ(uniqueItemFaults(*world), std::vector<std::string>{});
}

TEST_F(UniqueItemActionTest, APickupWithNoRoomLeavesTheItemInItsPile) {
	const EntityID colonist = createColonist();
	held(colonist).maxCapacity = 0;
	const EntityID pile = coatOnTheGround();
	const EntityID coat = world->getComponent<ResourceStack>(pile)->uniqueItem;
	pickUpFromGround(colonist, "Coat");
	ASSERT_TRUE(world->isAlive(pile));
	EXPECT_EQ(world->getComponent<ResourceStack>(pile)->uniqueItem, coat);
	EXPECT_EQ(placeOf(coat, kInvalidEntity), "pile");
}

// What the target has no room for never leaves the hand or the pack it is in.
TEST_F(UniqueItemActionTest, APutNothingTakesLeavesEachItemWhereItIs) {
	const EntityID full = container(0);
	const EntityID gone = container(1);
	world->destroyEntity(gone);
	const EntityID colonist = createColonist();
	for (const EntityID target : {full, gone}) {
		for (const bool rightHand : {true, false}) {
			Inventory& inventory = held(colonist);
			inventory = Inventory::createForColonist();
			std::optional<ItemStack>& hand = rightHand ? inventory.rightHand : inventory.leftHand;
			Goods					  coats = makeGoods(*world, "Coat", 2, "Wool");
			hand = stackFrom(coats, 1);
			ASSERT_TRUE(inventory.addItem(std::move(coats)).empty());
			const EntityID inHand = hand->uniqueItem;
			const EntityID inPack = inventory.items[0].uniqueItem;

			put(colonist, "Coat", 2, target);
			ASSERT_TRUE(hand.has_value());
			EXPECT_EQ(hand->uniqueItem, inHand);
			ASSERT_EQ(inventory.items.size(), 1U);
			EXPECT_EQ(inventory.items[0].uniqueItem, inPack);
			spend(*world, removeShared(*world, inventory, "Coat", 2));
		}
	}
	EXPECT_EQ(uniqueItemFaults(*world), std::vector<std::string>{});
}

// =============================================================================
// Game-speed scaling (ActionSystem reads TimeSystem::gameTimeScale)
// =============================================================================

// Fixture that registers BOTH TimeSystem and ActionSystem so action timing can be
// driven at different game speeds. World::update sorts systems by priority, so
// TimeSystem (10) always runs before ActionSystem (350) regardless of registration
// order - gameTimeScale() is up to date when the action system reads it.
class ActionSystemTimeTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();

		assets::AssetDefinition berryDef;
		berryDef.defName = "Berry";
		berryDef.label = "Berry";
		berryDef.itemProperties = assets::ItemProperties{};
		berryDef.itemProperties->stackSize = 20;
		berryDef.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(berryDef));

		timeSystem = &world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		shippedChains = ecs::testing::WiredChains::of(
			ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
		);
		ASSERT_TRUE(shippedChains.errors.empty()) << ::testing::PrintToString(shippedChains.errors);
		ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), shippedChains);
	}

	void TearDown() override {
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + position);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(entity, Memory{});
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Task>(entity, Task{});
		world->addComponent<Action>(entity, Action{});
		return entity;
	}

	/// A colonist with berries in the pack, hunger pre-set low, on the shipped chain that eats them where he stands, ready
	/// to start its eat.
	EntityID createHungryEater(float hungerValue) {
		auto colonist = createColonist();
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 3);
		auto* needs = world->getComponent<NeedsComponent>(colonist);
		needs->get("hunger").value = hungerValue;
		ChainTarget here;
			here.identity = PointPlace{};
		const ChainRun run = ecs::testing::startChainAt(
			*world, ecs::testing::shippedEntries(), colonist, "human/eat_a_meal", 2,
			{.target = here, .entryKind = ChainEntryKind::Need, .needs = needs->bitOf("hunger")}
		);
		EXPECT_EQ(run, ChainRun::Running);
		return colonist;
	}

	// The ActionSystem holds the shipped chains, so they go after the world.
	ecs::testing::WiredChains shippedChains;

	std::unique_ptr<World> world;
	TimeSystem*			   timeSystem = nullptr;
};

// Paused freezes actions: an Eat starts (the start block isn't gated on dt) but never
// progresses, because scaledDt = deltaTime * gameTimeScale() and the pause scale is 0.
// The hunger need stays exactly where it was even after a huge real-time step.
TEST_F(ActionSystemTimeTest, PausedFreezesActionProgress) {
	timeSystem->setSpeed(GameSpeed::Paused);
	ASSERT_FLOAT_EQ(timeSystem->gameTimeScale(), 0.0F);

	auto  colonist = createHungryEater(30.0F);
	auto* action = world->getComponent<Action>(colonist);
	auto* needs = world->getComponent<NeedsComponent>(colonist);

	world->update(100.0F); // a giant step that would finish any action at normal speed

	EXPECT_TRUE(action->isActive()) << "Action starts even while paused";
	EXPECT_TRUE(ecs::testing::isPerforming(*action, "human/eat"));
	EXPECT_FLOAT_EQ(action->elapsed, 0.0F) << "Paused scaledDt is 0, so no progress accrues";
	EXPECT_EQ(action->rounds, 0U) << "no unit eaten";
	EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Berry"), 3U);
	EXPECT_FLOAT_EQ(needs->get("hunger").value, 30.0F) << "Need not restored - action never completed";
}

// Resuming from pause lets a frozen action progress again.
TEST_F(ActionSystemTimeTest, ResumeUnfreezesActionProgress) {
	timeSystem->setSpeed(GameSpeed::Paused);
	auto  colonist = createHungryEater(30.0F);
	auto* action = world->getComponent<Action>(colonist);

	world->update(1.0F); // starts but frozen
	ASSERT_FLOAT_EQ(action->elapsed, 0.0F);

	timeSystem->setSpeed(GameSpeed::Normal);
	world->update(0.5F);
	EXPECT_GT(action->elapsed, 0.0F) << "Progress resumes once unpaused";
}

// A faster game speed completes the same action in proportionally fewer real seconds.
// The eat takes a berry each 120 game seconds; three take hunger from 30 past its bound of 95, so the meal lasts 360
// game seconds, and the real seconds needed scale by 1/gameTimeScale.
// We assert the boundary on both sides of the threshold rather than a fixed frame count, and
// confirm the faster tier needs strictly less real time than Normal.
TEST_F(ActionSystemTimeTest, FasterSpeedCompletesActionInLessRealTime) {
	constexpr float kEatDuration = 360.0F; // three of the shipped eat's 120-second rounds (game seconds)
	constexpr float kEps = 0.01F;

	// --- Normal (1x): needs ~kEatDuration real seconds ---
	timeSystem->setSpeed(GameSpeed::Normal);
	const float normalScale = timeSystem->gameTimeScale();
	ASSERT_GT(normalScale, 0.0F);
	const float normalRealSeconds = kEatDuration / normalScale;

	{
		auto  colonist = createHungryEater(30.0F);
		auto* action = world->getComponent<Action>(colonist);
		world->update(0.0F);							 // start the action (no progress)
		world->update(normalRealSeconds - kEps);		 // just shy of completion
		EXPECT_TRUE(action->isActive()) << "Not done before its (scaled) duration at Normal";
		world->update(2.0F * kEps);						 // cross the threshold
		EXPECT_FALSE(action->isActive()) << "Completed once scaled elapsed reached duration";
	}

	// --- Fastest tier: needs strictly fewer real seconds ---
	timeSystem->setSpeed(GameSpeed::VeryFast);
	const float fastScale = timeSystem->gameTimeScale();
	ASSERT_GT(fastScale, normalScale) << "VeryFast must be a higher multiplier than Normal";
	const float fastRealSeconds = kEatDuration / fastScale;
	EXPECT_LT(fastRealSeconds, normalRealSeconds) << "Faster speed => fewer real seconds to finish";

	{
		auto  colonist = createHungryEater(30.0F);
		auto* action = world->getComponent<Action>(colonist);
		world->update(0.0F);						   // start
		world->update(fastRealSeconds - kEps);		   // just shy
		EXPECT_TRUE(action->isActive()) << "Not done before its (scaled) duration at VeryFast";
		world->update(2.0F * kEps);					   // cross
		EXPECT_FALSE(action->isActive()) << "Completed at the faster speed too";
	}
}

// =============================================================================
// Harvest durability -> seconds conversion (driven through ActionSystem's start path)
// =============================================================================

// The conversion `action.duration /= harvestWorkRate(skill)` runs only when a harvest is freshly
// STARTED by its chain's `do` step: a pre-built action is already active, so it skips the start and
// the divide. So the cut's chain is started at the tree with the world memory and capability data
// its take reads, then one update runs and the converted seconds must equal
// durability / harvestWorkRate(skill).
class ActionSystemHarvestTimeTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();

		// Yield item (so getDefNameId("TestWood") resolves and matches the harvestable's yield).
		assets::AssetDefinition wood;
		wood.defName = "TestWood";
		wood.label = "Test Wood";
		wood.itemProperties = assets::ItemProperties{};
		wood.itemProperties->stackSize = 50;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(wood));

		// Harvestable tree. The capability must be set BEFORE registering so the registry's
		// capability mask (built in registerTestDefinition) marks it Harvestable; otherwise
		// the harvest action's `on="harvestable"` refuses it. durability 60 with the work
		// rates (10/18 units per second at skill 0/10) gives clean expected seconds: 6.0 and 3.333.
		assets::AssetDefinition tree;
		tree.defName = "Flora_TestTree";
		tree.label = "Test Tree";
		assets::HarvestableCapability cap;
		cap.yieldDefName = "TestWood";
		cap.amountMin = 1; // amountMin == amountMax => deterministic yield, no RNG
		cap.amountMax = 1;
		cap.durability = 60.0F;
		cap.destructive = true;
		cap.regrowthTime = 0.0F;
		cap.requiredToolType = ""; // empty => no tool needed
		tree.capabilities.harvestable = cap;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));

		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
	}

	void TearDown() override {
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	/// Create a colonist set up to start harvesting Flora_TestTree at `treePos`, with the
	/// given Harvesting skill. Seeds memory with the tree (the take finds its source in memory,
	/// not among live world entities) and starts the cut's chain on it where he stands.
	EntityID createHarvester(glm::vec2 treePos, float harvestingSkill) {
		auto& registry = assets::AssetRegistry::Get();

		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + treePos);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Action>(entity, Action{});
		world->addComponent<Task>(entity, Task{});

		Skills skills;
		skills.setLevel("Harvesting", harvestingSkill);
		world->addComponent<Skills>(entity, std::move(skills));

		Memory memory;
		const uint32_t treeId = registry.getDefNameId("Flora_TestTree");
		memory.rememberWorldEntity(kLanding + treePos, treeId, registry.getCapabilityMask(treeId));
		world->addComponent<Memory>(entity, std::move(memory));

		EXPECT_EQ(
			startShippedWork(
				*world, chains, entity, "cut_for_goal", {.source = harvestSource(treeId, registry.getDefNameId("TestWood"), treePos, treePos)}
			),
			ChainRun::Running
		);
		return entity;
	}

	/// The shipped chains, wired into the actions by the first harvester; kept past the world.
	ecs::testing::WiredChains chains;
	std::unique_ptr<World>	  world;
};

// Untrained forager: 60 work units at 10 a game minute = 6 game minutes, 360 game seconds.
TEST_F(ActionSystemHarvestTimeTest, ConvertsDurabilityToSecondsAtSkillZero) {
	const glm::vec2 treePos{3.0F, 4.0F};
	auto			harvester = createHarvester(treePos, 0.0F);

	world->update(0.1F); // the chain starts its harvest, converting the duration

	auto* action = world->getComponent<Action>(harvester);
	ASSERT_TRUE(ecs::testing::isPerforming(*action, "harvest")) << "Harvest action started by the chain";
	EXPECT_NEAR(action->duration, 60.0F / harvestWorkRate(0.0F), 0.01F);
	EXPECT_NEAR(action->duration, 360.0F, 0.01F);
}

// Skilled forager: 60 work units at 18 a game minute = 200 game seconds. Proves the divide samples the
// colonist's Harvesting skill, not a constant.
TEST_F(ActionSystemHarvestTimeTest, ConvertsDurabilityToSecondsAtSkillTen) {
	const glm::vec2 treePos{3.0F, 4.0F};
	auto			harvester = createHarvester(treePos, 10.0F);

	world->update(0.1F);

	auto* action = world->getComponent<Action>(harvester);
	ASSERT_TRUE(ecs::testing::isPerforming(*action, "harvest"));
	EXPECT_NEAR(action->duration, 60.0F / harvestWorkRate(10.0F), 0.01F);
	EXPECT_NEAR(action->duration, 200.0F, 0.01F);
}

// =============================================================================
// Harvest locate-by-entity-id, not by nearness to the stand point
// =============================================================================
//
// The harvest locates its harvestable by the memory key the decision chose (the source's
// knownWorldEntities key), not by scanning memory for an entity near where the colonist stands. A
// harvest target is reached from an ADJACENT reachable nav point (tree centers are navmesh holes),
// well over 0.5 m from the tree, so a nearness scan would find nothing, forget the (live) entry,
// and the AI would re-select in a loop.
class ActionSystemHarvestLocateTest : public ::testing::Test {
  protected:
	void SetUp() override {
		world = std::make_unique<World>();

		assets::AssetDefinition wood;
		wood.defName = "TestWood";
		wood.label = "Test Wood";
		wood.itemProperties = assets::ItemProperties{};
		wood.itemProperties->stackSize = 50;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(wood));

		assets::AssetDefinition tree;
		tree.defName = "Flora_TestTree";
		tree.label = "Test Tree";
		assets::HarvestableCapability cap;
		cap.yieldDefName = "TestWood";
		cap.amountMin = 1; // deterministic yield, no RNG
		cap.amountMax = 1;
		cap.durability = 60.0F;
		cap.destructive = true;
		cap.regrowthTime = 0.0F;
		cap.requiredToolType = ""; // tool-less colonist passes the gate
		tree.capabilities.harvestable = cap;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));

		world->registerSystem<TimeSystem>(testPlanetClock());
		world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
	}

	void TearDown() override {
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	/// A colonist on the cut's chain for the tree at `treePos` by its memory key, standing at the stand point
	/// `standPos` (>0.5 m from the tree) its walk ends at. Seeds memory with the tree so the lookup resolves.
	EntityID createHarvesterTargetingId(glm::vec2 treePos, glm::vec2 standPos) {
		auto& registry = assets::AssetRegistry::Get();

		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + standPos);
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Action>(entity, Action{});
		world->addComponent<Task>(entity, Task{});

		Skills skills;
		skills.setLevel("Harvesting", 0.0F);
		world->addComponent<Skills>(entity, std::move(skills));

		const uint32_t treeDefNameId = registry.getDefNameId("Flora_TestTree");

		Memory memory;
		memory.rememberWorldEntity(kLanding + treePos, treeDefNameId, registry.getCapabilityMask(treeDefNameId));
		world->addComponent<Memory>(entity, std::move(memory));

		// The source is keyed to the tree; its walk ends at the stand point, NOT the tree.
		EXPECT_EQ(
			startShippedWork(
				*world, chains, entity, "cut_for_goal",
				{.source = harvestSource(treeDefNameId, registry.getDefNameId("TestWood"), treePos, standPos)}
			),
			ChainRun::Running
		);
		return entity;
	}

	/// The shipped chains, wired into the actions by the first harvester; kept past the world.
	ecs::testing::WiredChains chains;
	std::unique_ptr<World>	  world;
};

// The keystone: the tree is 5 m from the stand point (10x a 0.5 m nearness window), yet the
// harvest must still start, sourcing from the tree's position -- proving the locate keys on the
// memory key, not nearness to where he stands.
TEST_F(ActionSystemHarvestLocateTest, HarvestsByEntityIdWhenTargetPositionIsSnappedAway) {
	const glm::vec2 treePos{20.0F, 20.0F};
	const glm::vec2 standPos{25.0F, 20.0F}; // 5 m away -- far outside a 0.5 m nearness window
	auto			harvester = createHarvesterTargetingId(treePos, standPos);

	world->update(0.1F); // the chain starts its harvest

	auto* action = world->getComponent<Action>(harvester);
	ASSERT_TRUE(ecs::testing::isPerforming(*action, "harvest"))
	    << "harvest must start from the entity id even though the tree is 5 m from the stand point";
	const auto& source = action->takeSource();
	EXPECT_EQ(source.sourceDefName, "Flora_TestTree");
	EXPECT_TRUE(isNear(source.sourcePosition, treePos)) << "source is the tree, not the snapped stand point";

	// Sanity: the stand distance asserted is well beyond a 0.5 m nearness window.
	EXPECT_GT(glm::distance(treePos, standPos), 0.5F);
}

// A vanished target id clears the action WITHOUT grabbing a nearby decoy harvestable. The decoy
// sits right at the stand point (distance 0) -- a nearness scan would chop it; the id-based
// locate must not, because the chosen id is gone from memory.
TEST_F(ActionSystemHarvestLocateTest, VanishedTargetIdClearsActionWithoutGrabbingDecoy) {
	auto& registry = assets::AssetRegistry::Get();

	const glm::vec2 treePos{20.0F, 20.0F};
	const glm::vec2 standPos{25.0F, 20.0F};
	auto			harvester = createHarvesterTargetingId(treePos, standPos);

	// A DECOY tree sitting exactly at the stand point, also in memory. The colonist's task id still
	// points at the original tree; we then forget the original so its id is absent.
	const uint32_t treeDefNameId = registry.getDefNameId("Flora_TestTree");
	auto*		   memory = world->getComponent<Memory>(harvester);
	memory->rememberWorldEntity(kLanding + standPos, treeDefNameId, registry.getCapabilityMask(treeDefNameId));
	// The original target id is now stale: forget the original tree entry.
	memory->forgetWorldEntity(kLanding + treePos, treeDefNameId);
	ASSERT_FALSE(memory->knowsWorldEntity(kLanding + treePos, treeDefNameId)) << "original target removed from memory";
	ASSERT_TRUE(memory->knowsWorldEntity(kLanding + standPos, treeDefNameId)) << "decoy remains in memory at the stand point";

	world->update(0.1F);

	auto* action = world->getComponent<Action>(harvester);
	EXPECT_FALSE(action->isActive())
	    << "vanished target id clears the action; the nearby decoy must NOT be chopped";
}

// =============================================================================
// Construction clear harvest
// =============================================================================
	// The marked cut for a foundation's mark (a region's mark) on a regrowing bush inside its footprint,
// beside the shipped cut chain on the same bush for a goal's materials.
class ClearHarvestTest : public ::testing::Test {
  protected:
	void SetUp() override {
		GoalTaskRegistry::Get().clear();
		world = std::make_unique<World>();
		auto& registry = assets::AssetRegistry::Get();

		assets::AssetDefinition berry;
		berry.defName = "TestBerry";
		berry.label = "Test Berry";
		berry.handsRequired = 1;
		berry.capabilities.carryable = assets::CarryableCapability{1};
		berry.itemProperties = assets::ItemProperties{};
		berry.itemProperties->stackSize = 200;
		berry.itemProperties->massKg = 0.15F;
		registry.registerTestDefinition(std::move(berry));

		assets::AssetDefinition bush;
		bush.defName = "Flora_TestBerryBush";
		bush.label = "Test Berry Bush";
		assets::HarvestableCapability cap;
		cap.yieldDefName = "TestBerry";
		cap.amountMin = 3; // deterministic yield, no RNG
		cap.amountMax = 3;
		cap.durability = 10.0F;
		cap.destructive = false;
		cap.regrowthTime = 60.0F;
		bush.capabilities.harvestable = cap;
		registry.registerTestDefinition(std::move(bush));

		// A pooled shrub (WoodyBush-style): non-destructive with a finite resource pool.
		assets::AssetDefinition shrub;
		shrub.defName = "Flora_TestPoolShrub";
		shrub.label = "Test Pool Shrub";
		cap.regrowthTime = 0.0F;
		cap.totalResourceMin = 5;
		cap.totalResourceMax = 5;
		shrub.capabilities.harvestable = cap;
		registry.registerTestDefinition(std::move(shrub));

		world->registerSystem<TimeSystem>(testPlanetClock());
		auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
		action.setDecrementResourceCallback([this](const std::string& /*defName*/, world::WorldPoint /*at*/, uint32_t requested) {
			const uint32_t removed = std::min(requested, pool);
			pool -= removed;
			return ActionSystem::ResourceDraw{removed, pool == 0};
		});
		// The bush as the world holds it: taking it changes what the next finisher finds.
		action.setTakeSourceCallback(
			[this](const std::string& /*defName*/, world::WorldPoint /*at*/, ActionSystem::SourceTake take, float /*seconds*/) {
				const ActionSystem::SourceState was = sourceState;
				if (was == ActionSystem::SourceState::Gone) {
					return was;
				}
				if (take == ActionSystem::SourceTake::Remove) {
					++removeCalls;
					sourceState = ActionSystem::SourceState::Gone;
				} else if (take == ActionSystem::SourceTake::Regrow && was == ActionSystem::SourceState::Ready) {
					++cooldownCalls;
					sourceState = ActionSystem::SourceState::OnCooldown;
				}
				return was;
			}
		);
		action.setDropResourceCallback(countedDrops([this](const std::string& /*defName*/, world::WorldPoint /*at*/, uint32_t qty, world::WorldPoint) {
			++dropCalls;
			droppedQuantity += qty;
		}));
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

		/// A colonist standing at the bush, cutting it for the site's mark on the shipped marked cut, as the site's region
		/// marks it (a child of the umbrella Build goal) and the decision's marked option starts the chain.
	EntityID createClearingColonist(const char* sourceDefName = "Flora_TestBerryBush") {
		auto& goals = GoalTaskRegistry::Get();

		site = world->createEntity();
		GoalTask umbrella;
		umbrella.destinationPosition = world::test::origin();
		umbrella.type = GoalType::Build;
		umbrella.owner = GoalOwner::ConstructionGoalSystem;
		umbrella.destinationEntity = site;
		umbrella.destinationPosition = kLanding;
		umbrella.status = GoalStatus::Blocked;
		umbrellaGoalId = goals.createGoal(std::move(umbrella));

			// Shaped as MarkRegistry places a region's mark: the site as its region, a destination on it.
			GoalTask mark;
			mark.type = GoalType::Marked;
			mark.owner = GoalOwner::MarkRegistry;
			mark.destinationPosition = kLanding + bushPos;
			mark.marked = MarkedThing{.key = std::get<PlaceKey>(bushTarget(sourceDefName).identity), .region = site};
			mark.parentGoalId = umbrellaGoalId;
			mark.status = GoalStatus::Available;
			clearGoalId = goals.createGoal(std::move(mark));
		return addClearer(sourceDefName);
	}

		/// Another colonist standing at the bush, cutting it for the site's mark.
	EntityID addClearer(const char* sourceDefName = "Flora_TestBerryBush") {
		wireShippedChains();
		const EntityID entity = addColonist(sourceDefName);
		world->addComponent<Task>(entity, Task{});
		EXPECT_EQ(
			ecs::testing::startChainAt(
				*world, ecs::testing::shippedEntries(), entity, "cut_marked", 0,
				{.source = bushTarget(sourceDefName),
				 .goal = {.goalId = clearGoalId, .rootGoalId = umbrellaGoalId},
				 .entryKind = ChainEntryKind::Work,
					 .work = ecs::testing::shippedEntries().findWork("harvest_marked")}
			),
			ChainRun::Running
		);
		return entity;
	}

	/// The shipped chains, wired into the actions once per test.
	void wireShippedChains() {
		if (chains.evaluator != nullptr) {
			return;
		}
		chains = ecs::testing::WiredChains::of(
			ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
		);
		EXPECT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
		ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
	}

	/// The bush as a chain's source.
	ChainTarget bushTarget(const char* sourceDefName) const {
		auto&		   assetRegistry = assets::AssetRegistry::Get();
		const uint32_t bushId = assetRegistry.getDefNameId(sourceDefName);
		ChainTarget	   bush;
			bush.identity = placeKey(kLanding + bushPos, bushId);
		bush.defNameId = bushId;
		bush.item = assetRegistry.getDefNameId("TestBerry");
		bush.position = kLanding + bushPos;
		bush.goal = kLanding + (bushPos + glm::vec2{1.0F, 0.0F});
			bush.claimTarget = ClaimTarget::worldKey(std::get<PlaceKey>(bush.identity));
		return bush;
	}

	/// A colonist standing at the bush, remembering it, with no task.
	EntityID addColonist(const char* sourceDefName) {
		auto&	 assetRegistry = assets::AssetRegistry::Get();
		EntityID entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + (bushPos + glm::vec2{1.0F, 0.0F}));
		world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
		world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
		world->addComponent<Inventory>(entity, Inventory::createForColonist());
		world->addComponent<Action>(entity, Action{});

		const uint32_t bushId = assetRegistry.getDefNameId(sourceDefName);
		Memory memory;
		memory.rememberWorldEntity(kLanding + bushPos, bushId, assetRegistry.getCapabilityMask(bushId));
		world->addComponent<Memory>(entity, std::move(memory));
		return entity;
	}

	/// A colonist standing at the bush, cutting it for `goalId` on the shipped cut chain.
	EntityID addHarvester(uint64_t goalId, const char* sourceDefName = "Flora_TestBerryBush") {
		wireShippedChains();
		auto&		   assetRegistry = assets::AssetRegistry::Get();
		const uint32_t berryId = assetRegistry.getDefNameId("TestBerry");
		const EntityID entity = addColonist(sourceDefName);
		world->addComponent<Task>(entity, Task{});
		EXPECT_EQ(
			ecs::testing::startChainAt(
				*world, ecs::testing::shippedEntries(), entity, "cut_and_carry_in", 0,
				{.source = bushTarget(sourceDefName),
				 .goal = {.goalId = goalId, .rootGoalId = goalId, .item = berryId},
				 .entryKind = ChainEntryKind::Work,
				 .work = ecs::testing::shippedEntries().findWork("cut_for_goal")}
			),
			ChainRun::Running
		);
		return entity;
	}

	void harvest() {
		world->update(0.1F); // start
		world->update(5.0F); // complete (durability 10 at the untrained rate)
	}

	const glm::vec2 bushPos{10.0F, 10.0F};
	/// The shipped chains, wired into the actions by the first clearer; kept past the world.
	ecs::testing::WiredChains chains;
	std::unique_ptr<World>	  world;
	EntityID				  site = kInvalidEntity;
	uint64_t				  umbrellaGoalId = 0;
	uint64_t				  clearGoalId = 0;
	int					   removeCalls = 0;
	int					   cooldownCalls = 0;
	int					   dropCalls = 0;
	uint32_t			   droppedQuantity = 0;
	uint32_t			   pool = 5;
	ActionSystem::SourceState sourceState = ActionSystem::SourceState::Ready;
};

// Two colonists finish clearing the same bush in one update. The world pays the bush's yield once:
// the first to complete takes it, the second finds it gone and gets nothing.
TEST_F(ClearHarvestTest, TwoFinishersOnOneBushShareASingleYield) {
	auto first = createClearingColonist();
	auto second = addClearer();
	harvest();

	const uint32_t total = world->getComponent<Inventory>(first)->getQuantity("TestBerry") +
						   world->getComponent<Inventory>(second)->getQuantity("TestBerry");
	EXPECT_EQ(total, 3U) << "one yield between them";
	EXPECT_EQ(removeCalls, 1);
	EXPECT_EQ(dropCalls, 0) << "the late finisher drops nothing either";
	const uint32_t bushId = assets::AssetRegistry::Get().getDefNameId("Flora_TestBerryBush");
	EXPECT_FALSE(world->getComponent<Memory>(second)->knowsWorldEntity(kLanding + bushPos, bushId)) << "the late finisher forgets it";
}

// A bush on its regrowth cooldown has nothing to give: cutting it pays nothing and leaves its timer
// alone, and clearing it removes it, still with no yield.
TEST_F(ClearHarvestTest, RegrowingBushPaysNoYield) {
	GoalTask cut;
	cut.type = GoalType::Harvest;
	cut.destinationEntity = world->createEntity();
	cut.destinationPosition = kLanding;
	cut.yieldDefNameId = assets::AssetRegistry::Get().getDefNameId("TestBerry");
	cut.status = GoalStatus::Available;
	cut.owner = GoalOwner::CraftingGoalSystem;
	auto cutter = addHarvester(GoalTaskRegistry::Get().createGoal(std::move(cut)));

	sourceState = ActionSystem::SourceState::OnCooldown;
	harvest();
	EXPECT_EQ(world->getComponent<Inventory>(cutter)->getQuantity("TestBerry"), 0U) << "a cut of a regrowing bush";
	EXPECT_EQ(cooldownCalls, 0) << "its regrowth timer is left alone";

	auto clearer = createClearingColonist();
	harvest();
	EXPECT_EQ(removeCalls, 1) << "the clear still removes it";
	EXPECT_EQ(world->getComponent<Inventory>(clearer)->getQuantity("TestBerry"), 0U) << "a clear of a regrowing bush";
	EXPECT_EQ(dropCalls, 0) << "and nothing drops";
}

// Clearing a footprint removes what stands in it: a regrowing bush is removed (not put on a
// regrowth cooldown it would survive), the colonist yields once, and nothing drops to the ground.
TEST_F(ClearHarvestTest, ClearHarvestOfRegrowingBushRemovesItOnce) {
	auto colonist = createClearingColonist();
	harvest();

	EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("TestBerry"), 3U) << "one yield, into the pack";
	EXPECT_EQ(removeCalls, 1) << "the bush is removed from the footprint";
	EXPECT_EQ(cooldownCalls, 0) << "a removed bush gets no regrowth cooldown";
	EXPECT_EQ(dropCalls, 0) << "a one-hand yield that fits drops nothing";
	const uint32_t bushId = assets::AssetRegistry::Get().getDefNameId("Flora_TestBerryBush");
	EXPECT_FALSE(world->getComponent<Memory>(colonist)->knowsWorldEntity(kLanding + bushPos, bushId)) << "the harvester forgets it";
		EXPECT_NE(GoalTaskRegistry::Get().getGoal(clearGoalId), nullptr) << "the mark stands until the region's scan lets it go";
	EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Haul).empty()) << "a clear spawns no Haul";
}

// A clear doesn't depend on carry room: with the pack full, the bush is still removed, the whole
// yield drops as one pile.
TEST_F(ClearHarvestTest, ClearWithFullPackRemovesBushAndDropsTheYield) {
	auto  colonist = createClearingColonist();
	auto* inventory = world->getComponent<Inventory>(colonist);
	addItem(*inventory, "TestBerry", ecs::cargoUnitsThatFit(*inventory, assets::AssetRegistry::Get(), "TestBerry"));
	ASSERT_EQ(ecs::cargoUnitsThatFit(*inventory, assets::AssetRegistry::Get(), "TestBerry"), 0U) << "precondition: pack full";
	harvest();

	EXPECT_EQ(removeCalls, 1) << "the bush is removed with nothing carried off";
	EXPECT_EQ(dropCalls, 1);
	EXPECT_EQ(droppedQuantity, 3U) << "the whole yield drops as one pile";
}

// A pooled shrub is cleared in one pass: the clear takes the whole pool and removes the shrub,
// instead of one cut per pass until depleted. The pack takes all that fits, not one cut's yield (3
// here), so an empty-handed colonist pockets the whole pool of 5 and nothing drops.
TEST_F(ClearHarvestTest, PoolSourceClearRemovesShrubInOnePass) {
	auto colonist = createClearingColonist("Flora_TestPoolShrub");
	harvest();

	EXPECT_EQ(removeCalls, 1) << "the shrub is removed on the first clear";
	EXPECT_EQ(pool, 0U) << "the whole pool was taken";
	EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("TestBerry"), 5U) << "all of it fits in the pack";
	EXPECT_EQ(dropCalls, 0) << "nothing drops when it all fits";
}

// A pool pays only while its shrub stands: one removed some other way (another colonist's clear)
// gives a cut finishing on it nothing, and its pool is not drawn.
TEST_F(ClearHarvestTest, PoolOfAGoneShrubPaysNothing) {
	GoalTask cut;
	cut.type = GoalType::Harvest;
	cut.destinationEntity = world->createEntity();
	cut.destinationPosition = kLanding;
	cut.yieldDefNameId = assets::AssetRegistry::Get().getDefNameId("TestBerry");
	cut.status = GoalStatus::Available;
	cut.owner = GoalOwner::CraftingGoalSystem;
	auto cutter = addHarvester(GoalTaskRegistry::Get().createGoal(std::move(cut)), "Flora_TestPoolShrub");

	sourceState = ActionSystem::SourceState::Gone;
	harvest();
	EXPECT_EQ(world->getComponent<Inventory>(cutter)->getQuantity("TestBerry"), 0U);
	EXPECT_EQ(pool, 5U) << "the pool is not drawn";
	EXPECT_EQ(dropCalls, 0);
}

} // namespace ecs::test
