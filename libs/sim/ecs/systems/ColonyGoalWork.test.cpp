#include "ColonyGoalWork.h"

#include "ChainWiring.test.h"
#include "TimeSystem.h"

#include "../ClaimIndex.h"
#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../components/Colonist.h"
#include "../components/Action.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Needs.h"
#include "../components/Transform.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>

#include <gtest/gtest.h>

#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;

namespace ecs::test {

	// The task panel's colonists per goal, from each colonist's task and last decision, and its
	// quantities, from the claim index and the root's remaining need.
	class ColonyGoalWorkTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			auto& assets = assets::AssetRegistry::Get();
			assets.clearDefinitions();
			assets::AssetDefinition def;
			def.defName = "Stone";
			def.label = "Stone";
			def.category = assets::ItemCategory::RawMaterial;
			def.itemProperties = assets::ItemProperties{};
			def.itemProperties->stackSize = 10;
			assets.registerTestDefinition(std::move(def));
			stone = assets.getDefNameId("Stone");
		}
		void TearDown() override {
			assets::AssetRegistry::Get().clearDefinitions();
			GoalTaskRegistry::Get().clear();
		}

		static uint64_t make(GoalType type, GoalOwner owner, EntityID destination, std::optional<uint64_t> parent = std::nullopt) {
			GoalTask goal;
			goal.type = type;
			goal.owner = owner;
			goal.destinationEntity = destination;
			goal.parentGoalId = parent;
			return GoalTaskRegistry::Get().createGoal(std::move(goal));
		}

		/// A storage container taking Stone, and its storage umbrella, accepting Stone.
		uint64_t stoneStorageContainer(StorageRule rule) {
			const EntityID container = world.createEntity();
			world.addComponent<Inventory>(container, Inventory::createForStorage());
			StorageConfiguration config;
			config.setRule(rule);
			world.addComponent<StorageConfiguration>(container, std::move(config));
			const uint64_t root = make(GoalType::Haul, GoalOwner::StorageGoalSystem, container);
			GoalTaskRegistry::Get().updateGoal(root, [&](GoalTask& goal) { goal.acceptedDefNameIds = {stone}; });
			return root;
		}

		EntityID colonist(const Task& task, std::vector<EvaluatedOption> options) {
			const EntityID entity = world.createEntity();
			world.addComponent<Colonist>(entity, Colonist{.name = "Colonist"});
			world.addComponent<Task>(entity, task);
			DecisionTrace trace;
			trace.options = std::move(options);
			world.addComponent<DecisionTrace>(entity, std::move(trace));
			return entity;
		}

		/// A work chain fetching `item` for `goal`, a root, with `inFlight` of it on its way.
		static Task hauling(uint64_t goal, uint32_t item, uint32_t inFlight) {
			Task task;
			task.chain.depth = 1;
			task.chain.entryKind = ChainEntryKind::Work;
			task.chain.goal = {.goalId = goal, .rootGoalId = goal, .item = item};
			EXPECT_TRUE(task.claims.push(Claim::inFlight(goal, item, inFlight)));
			return task;
		}

		/// A work chain cutting for `goal`, a child of `root`, its expected yield on its way.
		static Task cutting(uint64_t goal, uint64_t root, uint32_t item, uint32_t expectedYield) {
			Task task;
			task.chain.depth = 1;
			task.chain.entryKind = ChainEntryKind::Work;
			task.chain.goal = {.goalId = goal, .rootGoalId = root, .item = item, .expectedYield = expectedYield};
			EXPECT_TRUE(task.claims.push(Claim::inFlight(root, item, expectedYield)));
			return task;
		}

		/// Seeing to `need` on a need chain, with a record of goods toward `root` set aside.
		static Task seeingTo(std::string_view need, uint64_t root, uint32_t item, uint32_t carried) {
			Task task;
			task.chain.depth = 1;
			task.chain.entryKind = ChainEntryKind::Need;
			task.chain.needs = testing::shippedNeeds().bitOf(need);
			task.suspended = SuspendedWork{.rootGoalId = root, .itemDefNameId = item};
			EXPECT_TRUE(task.suspended->claims.push(Claim::inFlight(root, item, carried)));
			return task;
		}

		/// The pile haul's option, offered for `goal`.
		static EvaluatedOption haulOption(uint64_t goal, OptionStatus status) { return workOption("haul_from_pile", goal, status); }

		static std::vector<EntityID> listed(std::span<const EntityID> colonists) { return {colonists.begin(), colonists.end()}; }

		/// A colonist with `options`, tearing `structure` down for `goal` on the shipped deconstruct chain, started as its
		/// option starts it.
		EntityID tearingDown(EntityID structure, uint64_t goal, std::vector<EvaluatedOption> options) {
			return working("deconstruct", structure, goal, std::move(options));
		}

		/// A colonist with `options`, on the shipped work entry `work` (whose chain has its id) on `structure` for `goal`,
		/// started at its first step as its option starts it.
		EntityID working(std::string_view work, EntityID structure, uint64_t goal, std::vector<EvaluatedOption> options) {
			if (world.tryGetSystem<ActionSystem>() == nullptr) {
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<ActionSystem>(testing::shippedActions(), 42);
				chains = testing::WiredChains::of(testing::shippedEntries(), testing::shippedActions(), &testing::shippedThoughtTypes(), testing::shippedVocabulary());
				EXPECT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				testing::wireChains(world, testing::shippedEntries(), chains);
			}
			const EntityID entity = colonist(Task{}, std::move(options));
			ecs::setPosition(world, entity, fromLanding(0.0F, 0.0F));
			world.addComponent<NeedsComponent>(entity, testing::shippedNeeds());
			world.addComponent<Memory>(entity, Memory{});
			world.addComponent<Inventory>(entity, Inventory::createForColonist());
			world.addComponent<Action>(entity, Action{});
			ChainTarget target;
			target.identity = EntityKey{structure};
			target.position = fromLanding(5.0F, 0.0F);
			target.goal = target.position;
			// The place a build is worked from: one of no foundation's spots, which no claim holds.
			ChainTarget place;
			place.identity = PointPlace{};
			place.position = target.position;
			place.goal = place.position;
			EXPECT_EQ(
				testing::startChainAt(
					world, testing::shippedEntries(), entity, work, 0,
					{.source = place,
					 .destination = target,
					 .goal = {.goalId = goal},
					 .entryKind = ChainEntryKind::Work,
					 .work = testing::shippedEntries().findWork(std::string(work))}
				),
				ChainRun::Running
			);
			return entity;
		}

		/// The option of the shipped work entry `work` (whose chain has its id), offered for `goal`.
		static EvaluatedOption workOption(std::string_view work, uint64_t goal, OptionStatus status) {
			EvaluatedOption option;
			option.chain = testing::shippedEntries().findChain(std::string(work));
			option.chainGoalId = goal;
			option.status = status;
			return option;
		}

		/// The shipped teardown's option, offered for `goal`.
		static EvaluatedOption teardownOption(uint64_t goal, OptionStatus status) { return workOption("deconstruct", goal, status); }

		testing::WiredChains chains;
		World				 world;
		ClaimIndex			 claims;
		uint32_t			 stone = 0;
	};

	TEST_F(ColonyGoalWorkTest, ListsEveryColonistOfferedAGoalAndCountsItsInFlight) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t root = stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .maxAmount = 20});

		const EntityID first = colonist(hauling(root, stone, 3), {haulOption(root, OptionStatus::Selected)});
		const EntityID second =
			colonist(hauling(root, stone, 4), {haulOption(root, OptionStatus::Selected), haulOption(root, OptionStatus::Available)});
		const EntityID idle = colonist(Task{}, {haulOption(root, OptionStatus::NoRoom)});
		const EntityID notAColonist = world.createEntity();
		world.addComponent<Task>(notAColonist, hauling(root, stone, 1));

		const ColonyGoalWork work(world, claims);
		const GoalTask&		 goal = *registry.getGoal(root);
		EXPECT_EQ(listed(work.offeredTo(root)), (std::vector<EntityID>{first, second, idle})) << "each once, in view order";
		EXPECT_EQ(listed(work.workersOf(goal)), (std::vector<EntityID>{first, second})) << "colonists only";
		EXPECT_TRUE(work.hasWork(goal));
		EXPECT_FALSE(work.allSourcesClaimed(root));
		const auto count = work.itemCount(world, goal);
		ASSERT_TRUE(count.has_value());
		EXPECT_EQ(count->onTheWay, claims.inFlight(root, stone, ClaimExclusion{})) << "the claim index's figure";
		EXPECT_EQ(count->onTheWay, 8U);
	}

	// Right after a cut lands, the cutter hauls toward the storage container's root goal before his next decision offers it.
	TEST_F(ColonyGoalWorkTest, AStorageGoalWithAWorkerHasWorkWithoutAnOffer) {
		const uint64_t root = stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .maxAmount = 20});
		EXPECT_FALSE(ColonyGoalWork(world, claims).hasWork(*GoalTaskRegistry::Get().getGoal(root)));

		colonist(hauling(root, stone, 2), {});
		EXPECT_TRUE(ColonyGoalWork(world, claims).hasWork(*GoalTaskRegistry::Get().getGoal(root)));
	}

	TEST_F(ColonyGoalWorkTest, ACutWaitsOnItsToolWhileItsNeedIsNotAllOnItsWay) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t root =
			stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
		const uint64_t cut = make(GoalType::Harvest, GoalOwner::StorageGoalSystem, registry.getGoal(root)->destinationEntity, root);
		registry.updateGoal(cut, [&](GoalTask& goal) { goal.acceptedDefNameIds = {stone}; });
		EXPECT_FALSE(ColonyGoalWork(world, claims).waitsOnTool(world, *registry.getGoal(cut)));

		registry.updateGoal(cut, [](GoalTask& goal) { goal.missingTool = "Axe"; });
		EXPECT_TRUE(ColonyGoalWork(world, claims).waitsOnTool(world, *registry.getGoal(cut)));

		colonist(hauling(root, stone, 4), {});
		EXPECT_TRUE(ColonyGoalWork(world, claims).waitsOnTool(world, *registry.getGoal(cut))) << "6 more to cut";
		colonist(hauling(root, stone, 6), {});
		EXPECT_FALSE(ColonyGoalWork(world, claims).waitsOnTool(world, *registry.getGoal(cut))) << "the rest is on its way";
	}

	// A storage container's room is no shortfall: a storage container with no maximum would read "needs 1987".
	TEST_F(ColonyGoalWorkTest, AStorageHaulReportsNoNeed) {
		const uint64_t root = stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial});
		ASSERT_GT(GoalTaskRegistry::Get().remainingNeed(world, root, stone, NeedBasis::Stock), 0U);
		colonist(hauling(root, stone, 2), {haulOption(root, OptionStatus::Selected)});

		const auto count = ColonyGoalWork(world, claims).itemCount(world, *GoalTaskRegistry::Get().getGoal(root));
		ASSERT_TRUE(count.has_value());
		EXPECT_EQ(count->needed, 0U);
		EXPECT_EQ(count->onTheWay, 2U);
	}

	// A cut stocking a storage container counts toward its minimum, net of what is on its way.
	TEST_F(ColonyGoalWorkTest, AStockingCutsNeedIsTheMinimumLessWhatIsOnItsWay) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t root =
			stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 6, .maxAmount = 20});
		const GoalTask& umbrella = *registry.getGoal(root);
		const uint64_t	cut = make(GoalType::Harvest, GoalOwner::StorageGoalSystem, umbrella.destinationEntity, root);
		registry.updateGoal(cut, [&](GoalTask& goal) { goal.acceptedDefNameIds = {stone}; });
		colonist(cutting(cut, root, stone, 2), {});

		const auto count = ColonyGoalWork(world, claims).itemCount(world, *registry.getGoal(cut));
		ASSERT_TRUE(count.has_value());
		EXPECT_EQ(registry.remainingNeed(world, root, stone, NeedBasis::Harvest), 6U);
		EXPECT_EQ(count->needed, 4U) << "the minimum 6 less the 2 on the way, not the max";
		EXPECT_EQ(count->onTheWay, 2U);
	}

	// What the AI counts as not coming is not on the way: a sleeping colonist's set-aside goods, and the
	// expected yield of a cutter who can't find a way to his tree.
	TEST_F(ColonyGoalWorkTest, ASleepersGoodsAndAStrandedCuttersYieldAreNotOnTheWay) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t root =
			stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 30, .maxAmount = 40});
		const uint64_t cut = make(GoalType::Harvest, GoalOwner::StorageGoalSystem, registry.getGoal(root)->destinationEntity, root);
		registry.updateGoal(cut, [&](GoalTask& goal) { goal.acceptedDefNameIds = {stone}; });

		colonist(seeingTo("thirst", root, stone, 4), {});
		// A sleeper is on the sleeping chain, bound for sleep.
		Task sleeping = seeingTo("energy", root, stone, 5);
		sleeping.boundForSleep = true;
		colonist(sleeping, {});
		colonist(cutting(cut, root, stone, 2), {});
		Task stranded = cutting(cut, root, stone, 3);
		stranded.navState = NavState::CantFindWayTo;
		colonist(stranded, {});

		const auto count = ColonyGoalWork(world, claims).itemCount(world, *registry.getGoal(cut));
		ASSERT_TRUE(count.has_value());
		EXPECT_EQ(count->onTheWay, 6U) << "the drinker's 4 and the walking cutter's 2";
		EXPECT_EQ(count->needed, 24U);
	}

	// All claimed is the reason only when nothing else is: a free source someone's load keeps him from,
	// or one regrowing, is a different wait.
	TEST_F(ColonyGoalWorkTest, AllClaimedOnlyWhenNoOptionFoundASourceFree) {
		const uint64_t goal = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 1);
		const uint64_t other = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 2);
		const uint64_t loaded = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 3);
		const uint64_t regrowing = make(GoalType::Haul, GoalOwner::StorageGoalSystem, 4);
		colonist(Task{}, {haulOption(goal, OptionStatus::Reserved), haulOption(loaded, OptionStatus::Reserved)});
		colonist(Task{}, {haulOption(other, OptionStatus::Available), haulOption(loaded, OptionStatus::NoRoom)});
		const EntityID waiting = colonist(Task{}, {haulOption(regrowing, OptionStatus::Reserved)});
		colonist(Task{}, {haulOption(regrowing, OptionStatus::Regrowing)});
		{
			const ColonyGoalWork work(world, claims);
			EXPECT_TRUE(work.allSourcesClaimed(goal));
			EXPECT_FALSE(work.allSourcesClaimed(other));
			EXPECT_FALSE(work.allSourcesClaimed(loaded)) << "a free source exists, his own load is in the way";
			EXPECT_FALSE(work.allSourcesClaimed(regrowing)) << "the wait is regrowth";
			EXPECT_EQ(listed(work.offeredTo(regrowing)), (std::vector<EntityID>{waiting})) << "a regrowing option is no offer";
		}

		colonist(Task{}, {haulOption(goal, OptionStatus::Available)});
		EXPECT_FALSE(ColonyGoalWork(world, claims).allSourcesClaimed(goal)) << "one colonist can take a source";
	}

	// A craft is an offer toward the goal it was offered for, its station's root and not its fetch child. A build is an
	// offer toward the goal it was offered for, its site's.
	TEST_F(ColonyGoalWorkTest, ACraftOrBuildOptionIsAnOfferTowardItsEntitysGoal) {
		const EntityID station = world.createEntity();
		const EntityID site = world.createEntity();
		const uint64_t craft = make(GoalType::Craft, GoalOwner::CraftingGoalSystem, station);
		const uint64_t fetch = make(GoalType::Haul, GoalOwner::CraftingGoalSystem, station, craft);
		const uint64_t build = make(GoalType::Build, GoalOwner::ConstructionGoalSystem, site);
		const EntityID crafter = colonist(Task{}, {workOption("craft_at_station", craft, OptionStatus::Selected)});
		const EntityID builder = colonist(Task{}, {workOption("build", build, OptionStatus::Reserved)});
		colonist(Task{}, {workOption("craft_at_station", craft, OptionStatus::NoSource)});

		const ColonyGoalWork work(world, claims);
		EXPECT_EQ(listed(work.offeredTo(craft)), (std::vector<EntityID>{crafter})) << "awaiting materials is no offer";
		EXPECT_TRUE(work.offeredTo(fetch).empty());
		EXPECT_EQ(listed(work.offeredTo(build)), (std::vector<EntityID>{builder}));
		EXPECT_TRUE(work.allSourcesClaimed(build));
	}

	// A teardown works its structure the way a build works its site: the Deconstruct goal on it names
	// those tearing it down, and whoever was offered the teardown while nobody works it.
	TEST_F(ColonyGoalWorkTest, ATeardownServesTheDeconstructGoalOnItsStructure) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID structure = world.createEntity();
		const uint64_t teardown = make(GoalType::Deconstruct, GoalOwner::ConstructionGoalSystem, structure);
		EvaluatedOption option = teardownOption(teardown, OptionStatus::Available);
		const EntityID	offered = colonist(Task{}, {option});
		{
			const ColonyGoalWork work(world, claims);
			EXPECT_TRUE(work.workersOf(*registry.getGoal(teardown)).empty());
			EXPECT_EQ(listed(work.offeredTo(teardown)), (std::vector<EntityID>{offered}));
			EXPECT_TRUE(work.hasWork(*registry.getGoal(teardown))) << "its goal system retires it when the teardown ends";
		}

		option.status = OptionStatus::Selected;
		const EntityID worker = tearingDown(structure, teardown, {option});
		EXPECT_EQ(listed(ColonyGoalWork(world, claims).workersOf(*registry.getGoal(teardown))), (std::vector<EntityID>{worker}));
	}

	// A site ordered demolished swaps its Build goal for a Deconstruct one while a builder's task runs on:
	// that builder is not a worker of the teardown, and a colonist tearing it down is.
	TEST_F(ColonyGoalWorkTest, AWorkerServesOnlyTheGoalOfItsOwnGoalType) {
		auto&		   registry = GoalTaskRegistry::Get();
		const EntityID structure = world.createEntity();
		const uint64_t build = make(GoalType::Build, GoalOwner::ConstructionGoalSystem, structure);
		working("build", structure, build, {});
		registry.removeGoal(build);
		const uint64_t teardown = make(GoalType::Deconstruct, GoalOwner::ConstructionGoalSystem, structure);
		EXPECT_TRUE(ColonyGoalWork(world, claims).workersOf(*registry.getGoal(teardown)).empty()) << "a builder is not tearing it down";

		const EntityID demolisher = tearingDown(structure, teardown, {});
		EXPECT_EQ(listed(ColonyGoalWork(world, claims).workersOf(*registry.getGoal(teardown))), (std::vector<EntityID>{demolisher}));
	}

	// A cutter works for his cut's goal until the cut lands, then for its root, where he carries the goods: a work chain's
	// cut as a hand-written cut and the haul it becomes. A pickup's goods stay on its own goal.
	TEST_F(ColonyGoalWorkTest, ACutWorksForItsGoalUntilItLandsThenForItsRootAsTheHandWrittenCut) {
		auto&		   registry = GoalTaskRegistry::Get();
		const uint64_t root = stoneStorageContainer(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = 6});
		const uint64_t cut = make(GoalType::Harvest, GoalOwner::StorageGoalSystem, registry.getGoal(root)->destinationEntity, root);
		const auto	   chainCut = [&](bool landed) {
			Task task;
			task.chain.depth = 1;
			task.chain.entryKind = ChainEntryKind::Work;
			task.chain.goal = {.goalId = cut, .rootGoalId = root, .item = stone, .quantity = 3, .expectedYield = 3};
			task.chain.goodsTaken = landed;
			return task;
		};
		const EntityID handCutter = colonist(cutting(cut, root, stone, 3), {});
		const EntityID chainCutter = colonist(chainCut(false), {});
		const EntityID handHauler = colonist(hauling(root, stone, 3), {});
		const EntityID chainHauler = colonist(chainCut(true), {});
		Task pickup;
		pickup.chain.depth = 1;
		pickup.chain.entryKind = ChainEntryKind::Work;
		pickup.chain.goal = {.goalId = cut, .rootGoalId = root, .item = stone, .quantity = 3};
		pickup.chain.goodsTaken = true;
		const EntityID picker = colonist(pickup, {});

		const ColonyGoalWork work(world, claims);
		EXPECT_EQ(listed(work.workersOf(*registry.getGoal(cut))), (std::vector<EntityID>{handCutter, chainCutter, picker}));
		EXPECT_EQ(listed(work.workersOf(*registry.getGoal(root))), (std::vector<EntityID>{handHauler, chainHauler}));
	}

} // namespace ecs::test
