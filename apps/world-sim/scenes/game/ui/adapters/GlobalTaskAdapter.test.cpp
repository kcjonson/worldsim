#include "GlobalTaskAdapter.h"

#include "ColonistAdapter.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ClaimIndex.h>
#include <ecs/ColonyMembership.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ColonyStock.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WorkHistorySystem.h>
#include <ecs/systems/ChainWiring.test.h>

#include <ecs/ItemCounts.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

namespace world_sim::adapters {

	// The panel's and the Known work tab's rows for a structure being torn down.
	class GlobalTaskAdapterTest : public ::testing::Test {
	  protected:
		void SetUp() override { ecs::GoalTaskRegistry::Get().clear(); }
		void TearDown() override { ecs::GoalTaskRegistry::Get().clear(); }

		/// A structure with `workDone` of `workTotal` left to tear down, and its Deconstruct goal.
		ecs::EntityID structure(float workDone) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Structure>(entity);
			ecs::StructureBlueprint blueprint;
			blueprint.demolishing = true;
			blueprint.workTotal = 100.0F;
			blueprint.workDone = workDone;
			world.addComponent<ecs::StructureBlueprint>(entity, blueprint);
			ecs::GoalTask goal;
			goal.type = ecs::GoalType::Deconstruct;
			goal.owner = ecs::GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity = entity;
			goal.destinationPosition = world::test::origin();
			ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
			return entity;
		}

		/// A colonist tearing `target` down on the shipped deconstruct chain, started as its option starts it.
		ecs::EntityID tearingDown(ecs::EntityID target, const char* name) {
			if (world.tryGetSystem<ecs::ActionSystem>() == nullptr) {
				world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
				world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions());
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				EXPECT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(world, ecs::testing::shippedEntries(), chains);
			}
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{.name = name});
			ecs::setPosition(world, entity, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
			world.addComponent<ecs::NeedsComponent>(entity, ecs::testing::shippedNeeds());
			world.addComponent<ecs::Memory>(entity, ecs::Memory{});
			world.addComponent<ecs::Inventory>(entity, ecs::Inventory::createForColonist());
			world.addComponent<ecs::Task>(entity, ecs::Task{});
			world.addComponent<ecs::Action>(entity, ecs::Action{});
			ecs::ChainTarget structure;
			structure.identity = ecs::EntityKey{target};
			structure.position = ecs::test::pointFromLanding(glm::vec2{5.0F, 0.0F});
			structure.goal = structure.position;
			const ecs::GoalTask* goal = ecs::GoalTaskRegistry::Get().getGoalByDestination(target);
			EXPECT_EQ(
				ecs::testing::startChainAt(
					world, ecs::testing::shippedEntries(), entity, "deconstruct", 0,
					{.destination = structure,
					 .goal = {.goalId = goal != nullptr ? goal->id : 0U},
					 .entryKind = ecs::ChainEntryKind::Work,
					 .work = ecs::testing::shippedEntries().findWork("deconstruct")}
				),
				ecs::ChainRun::Running
			);
			return entity;
		}

		std::vector<GlobalTaskDisplayData> panel() { return getGlobalTasks(world, claims, world::test::origin()); }

		ecs::testing::WiredChains chains; // outlives the world whose actions read it
		ecs::World				  world;
		ecs::ClaimIndex			  claims;
	};

	TEST_F(GlobalTaskAdapterTest, ATeardownWithAWorkerIsOneRowReadingDeconstructing) {
		const ecs::EntityID target = structure(25.0F);
		const ecs::EntityID worker = tearingDown(target, "Mara");

		const auto rows = panel();
		ASSERT_EQ(rows.size(), 1U);
		EXPECT_EQ(rows[0].description, "Deconstruct structure");
		EXPECT_EQ(rows[0].status, "Deconstructing");
		EXPECT_EQ(rows[0].statusDetail, "Mara (75%)");

		const auto known = getKnownTasks(world, claims, worker, world::test::origin());
		ASSERT_EQ(known.size(), 1U) << "the tab lists it for the colonist tearing it down";
		EXPECT_EQ(known[0].status, "Deconstructing");
	}

	TEST_F(GlobalTaskAdapterTest, TakingAPlacedItemApartNamesIt) {
		assets::AssetDefinition chest;
		chest.defName = "Test_RowChest";
		chest.label = "Chest";
		assets::AssetRegistry::Get().registerTestDefinition(std::move(chest));
		const ecs::EntityID item = structure(25.0F);
		world.removeComponent<ecs::Structure>(item);
		world.addComponent<ecs::Appearance>(item, ecs::Appearance{.defName = "Test_RowChest"});
		const auto rows = panel();
		ASSERT_EQ(rows.size(), 1U);
		EXPECT_EQ(rows[0].description, "Deconstruct Chest");
	}

	TEST_F(GlobalTaskAdapterTest, ATeardownWithNoWorkLeftOrNoBlueprintIsNotListed) {
		const ecs::EntityID done = structure(0.0F);
		tearingDown(done, "Mara");
		EXPECT_TRUE(panel().empty()) << "the goal outlives the last tick until the next construction pass";

		const ecs::EntityID gone = structure(40.0F);
		world.removeComponent<ecs::StructureBlueprint>(gone);
		EXPECT_TRUE(panel().empty()) << "its blueprint is removed";
	}

	// The colonist card of one tearing a structure down reads "Deconstructing", its meter empty on the walk and, once at
	// work, the share of the structure taken down.
	TEST_F(GlobalTaskAdapterTest, ATeardownersCardReadsDeconstructingWithTheShareTakenDown) {
		world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		const ecs::EntityID target = structure(25.0F);
		const ecs::EntityID worker = tearingDown(target, "Mara");
		ColonistActivity	walking = getColonistActivity(world, worker);
		EXPECT_EQ(walking.label, "Deconstructing");
		EXPECT_FLOAT_EQ(walking.progress, -1.0F);

		ecs::setPosition(world, worker, ecs::test::pointFromLanding(glm::vec2{5.0F, 0.0F}));
		world.getComponent<ecs::Task>(worker)->state = ecs::TaskState::Arrived;
		world.getSystem<ecs::ActionSystem>().update(0.0F);
		const ColonistActivity working = getColonistActivity(world, worker);
		EXPECT_EQ(working.label, "Deconstructing");
		EXPECT_FLOAT_EQ(working.progress, 0.75F);
	}

	// One searching for a need's source runs an idle row on the need's rung: his card is the row's own, not the behavior's,
	// which a need's chain with no row reads.
	TEST_F(GlobalTaskAdapterTest, ASearchersCardIsItsIdleRowsOwn) {
		world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const auto&					rows = library.behaviors[library.findBehavior("human/idling").index].idle;
		const auto					search = std::ranges::find_if(rows, [](const assets::IdleRow& row) { return !row.searchesFor.empty(); });
		ASSERT_NE(search, rows.end());
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = "Mara"});
		ecs::Task task;
		ASSERT_TRUE(ecs::testing::holdChain(task, library, "common/wander"));
		task.chain.entryKind = ecs::ChainEntryKind::Need;
		task.chain.needs = ecs::testing::shippedNeeds().bitOf("thirst");
		world.addComponent<ecs::NeedsComponent>(colonist, ecs::testing::shippedNeeds());
		world.addComponent<ecs::Task>(colonist, std::move(task));
		EXPECT_EQ(getColonistActivity(world, colonist).label, "Drinking");
		world.getComponent<ecs::Task>(colonist)->chain.idleRow = &*search;
		EXPECT_EQ(getColonistActivity(world, colonist).label, "Seeking food/water");
	}

	// A mark's goal is no row of the panel or the Known work tab, offered or not: a decision offers only the marks that could
	// be its pick, so which marks it offered says nothing about the rest. A mark shows on the map and in the marks view.
	TEST_F(GlobalTaskAdapterTest, AMarksGoalIsListedNeitherOnThePanelNorTheKnownWorkTab) {
		ecs::GoalTask goal;
		goal.destinationPosition = world::test::origin();
		goal.type = ecs::GoalType::Marked;
		goal.owner = ecs::GoalOwner::MarkRegistry;
		goal.destinationPosition = ecs::test::pointFromLanding(glm::vec2{3.0F, 0.0F});
		goal.marked = ecs::MarkedThing{
			.key = ecs::placeKey(goal.destinationPosition, 1U), .kind = ecs::testing::shippedEntries().findMark("chop")
		};
		const uint64_t mark = ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
		const ecs::EntityID colonist = world.createEntity();
		world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = "Mara"});
		world.addComponent<ecs::Task>(colonist, ecs::Task{});
		ecs::EvaluatedOption offered;
		offered.chain = ecs::testing::shippedEntries().findChain("cut_marked");
		offered.chainGoalId = mark;
		offered.status = ecs::OptionStatus::Available;
		ecs::DecisionTrace trace;
		trace.options = {offered};
		world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));

		EXPECT_TRUE(panel().empty());
		EXPECT_TRUE(getKnownTasks(world, claims, colonist, world::test::origin()).empty());
	}

	// A cut for Wood in a colony whose one member knows a tree that needs an axe.
	class GlobalTaskAdapterCutTest : public GlobalTaskAdapterTest {
	  protected:
		void SetUp() override {
			GlobalTaskAdapterTest::SetUp();
			auto&					registry = assets::AssetRegistry::Get();
			assets::AssetDefinition woodItem;
			woodItem.defName = "Test_TaskWood";
			woodItem.label = "Wood";
			woodItem.category = assets::ItemCategory::RawMaterial;
			woodItem.itemProperties = assets::ItemProperties{};
			woodItem.itemProperties->stackSize = 40;
			woodItem.capabilities.carryable = assets::CarryableCapability{};
			registry.registerTestDefinition(std::move(woodItem));
			wood = registry.getDefNameId("Test_TaskWood");
			assets::AssetDefinition tree;
			tree.defName = "Test_TaskTree";
			tree.capabilities.harvestable = assets::HarvestableCapability{};
			tree.capabilities.harvestable->yieldDefName = "Test_TaskWood";
			tree.capabilities.harvestable->requiredToolType = "Axe";
			registry.registerTestDefinition(std::move(tree));
			assets::AssetDefinition axe;
			axe.defName = "Test_TaskAxe";
			axe.toolType = "Axe";
			axe.category = assets::ItemCategory::Tool;
			axe.itemProperties = assets::ItemProperties{};
			registry.registerTestDefinition(std::move(axe));

			colonist = world.createEntity();
			world.addComponent<ecs::Colonist>(colonist, ecs::Colonist{.name = "Mara"});
			world.addComponent<ecs::Task>(colonist, ecs::Task{});
			world.addComponent<ecs::Inventory>(colonist, ecs::Inventory::createForColonist());
			const uint32_t treeId = registry.getDefNameId("Test_TaskTree");
			world.addComponent<ecs::Memory>(colonist).rememberWorldEntity(
				ecs::test::pointFromLanding(glm::vec2{5.0F, 5.0F}), treeId, registry.getCapabilityMask(treeId)
			);
			ecs::joinColony(world, colonist);
			world.registerSystem<ecs::WorkHistorySystem>().setEntries(&ecs::testing::shippedEntries());
		}
		void TearDown() override {
			assets::AssetRegistry::Get().clearDefinitions();
			GlobalTaskAdapterTest::TearDown();
		}

		void giveAxe() { ASSERT_EQ(addItem(world, *world.getComponent<ecs::Inventory>(colonist), "Test_TaskAxe", 1), 1U); }

		/// `destination`'s root goal of `type`, wanting Wood, and its cut, as `owner` raises them. Returns the root.
		uint64_t rootWithCut(ecs::GoalOwner owner, ecs::GoalType type, ecs::EntityID destination) {
			ecs::GoalTask root;
			root.type = type;
			root.owner = owner;
			root.destinationEntity = destination;
			root.destinationPosition = world::test::origin();
			root.acceptedDefNameIds = {wood};
			const uint64_t rootId = ecs::GoalTaskRegistry::Get().createGoal(std::move(root));
			ecs::GoalTask  cut;
			cut.type = ecs::GoalType::Harvest;
			cut.owner = owner;
			cut.destinationEntity = destination;
			cut.destinationPosition = world::test::origin();
			cut.acceptedDefNameIds = {wood};
			cut.yieldDefNameId = wood;
			cut.parentGoalId = rootId;
			ecs::GoalTaskRegistry::Get().createGoal(std::move(cut));
			return rootId;
		}

		/// `root`'s Haul of Wood, beside its cut. Returns it.
		uint64_t addHaul(uint64_t root) {
			auto&				goals = ecs::GoalTaskRegistry::Get();
			const ecs::GoalTask parent = *goals.getGoal(root);
			ecs::GoalTask		haul;
			haul.type = ecs::GoalType::Haul;
			haul.owner = parent.owner;
			haul.destinationEntity = parent.destinationEntity;
			haul.destinationPosition = world::test::origin();
			haul.acceptedDefNameIds = {wood};
			haul.parentGoalId = root;
			return goals.createGoal(std::move(haul));
		}

		/// The panel's cut rows, by status.
		std::vector<std::string> cutRows() {
			std::vector<std::string> statuses;
			for (const GlobalTaskDisplayData& row : panel()) {
				if (row.description.starts_with("Cut for Wood")) {
					statuses.push_back(row.status);
				}
			}
			return statuses;
		}

		/// With no axe, `root`'s cut is a row only while its Haul can't bring the `needed` Wood instead.
		void expectTheCutListedOnlyWhenTheHaulCannotServe(uint64_t root, uint32_t needed) {
			using Rows = std::vector<std::string>;
			const Rows	   blocked{"Blocked: needs a tool"};
			auto&		   goals = ecs::GoalTaskRegistry::Get();
			const uint64_t haul = addHaul(root);
			const auto	   setHaul = [&](ecs::GoalStatus status) { goals.updateGoal(haul, [&](ecs::GoalTask& goal) { goal.status = status; }); };
			const auto	   bring = [&](uint32_t quantity) {
				ASSERT_TRUE(world.getComponent<ecs::Task>(colonist)->claims.push(ecs::Claim::inFlight(root, wood, quantity)));
			};
			bring(needed - 1);
			EXPECT_EQ(cutRows(), blocked) << "he carries the last Wood there is, and one more is wanted";

			auto&		   registry = assets::AssetRegistry::Get();
			const uint32_t woodPile = registry.getDefNameId("Test_TaskWood");
			world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
				ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), woodPile, registry.getCapabilityMask(woodPile)
			);
			EXPECT_EQ(cutRows(), Rows{}) << "more Wood lies loose";
			const ecs::EntityID taker = world.createEntity();
			world.addComponent<ecs::Memory>(taker);
			ecs::joinColony(world, taker);
			ecs::forgetGone(world, *world.getComponent<ecs::Memory>(taker), ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), woodPile);
			EXPECT_EQ(cutRows(), blocked) << "another colonist knows it is gone";
			world.destroyEntity(taker);
			EXPECT_EQ(cutRows(), Rows{});
			setHaul(ecs::GoalStatus::NoSource);
			EXPECT_EQ(cutRows(), blocked);
			setHaul(ecs::GoalStatus::Available);
			goals.removeGoal(haul);
			EXPECT_EQ(cutRows(), blocked) << "the cut is the only way";
			addHaul(root);
			giveAxe();
			EXPECT_EQ(cutRows().size(), 1U) << "he can cut it";
		}

		uint32_t	  wood = 0;
		ecs::EntityID colonist = ecs::kInvalidEntity;
	};

	// A Storage Box's Haul lists every category it takes; the items a goal names are counted after the first two.
	TEST_F(GlobalTaskAdapterCutTest, AHaulNamesEveryCategoryAndTheFirstItems) {
		auto& goals = ecs::GoalTaskRegistry::Get();
		ecs::GoalTask haul;
		haul.type = ecs::GoalType::Haul;
		haul.owner = ecs::GoalOwner::StorageGoalSystem;
		haul.destinationEntity = world.createEntity();
		haul.destinationPosition = world::test::origin();
		haul.acceptedCategories = {assets::ItemCategory::RawMaterial, assets::ItemCategory::Food, assets::ItemCategory::Clothing};
		const uint64_t		 id = goals.createGoal(std::move(haul));
		ecs::EvaluatedOption offered;
		offered.chainGoalId = id;
		offered.status = ecs::OptionStatus::Available;
		ecs::DecisionTrace trace;
		trace.options = {offered};
		world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));
		const auto	   named = [&] {
			  const auto rows = panel();
			  return rows.size() == 1U ? rows[0].description : std::to_string(rows.size()) + " rows";
		};
		EXPECT_EQ(named(), "Haul Raw Materials, Food, Clothing");
		auto& registry = assets::AssetRegistry::Get();
		goals.updateGoal(id, [&](ecs::GoalTask& goal) {
			goal.acceptedDefNameIds = {wood, registry.getDefNameId("Test_TaskTree"), registry.getDefNameId("Test_TaskAxe")};
			goal.acceptedCategories = {assets::ItemCategory::Clothing};
		});
		EXPECT_TRUE(named().starts_with("Haul Wood, ") && named().ends_with(" +1, Clothing")) << named();
	}

	// No colonist was offered the cut, so the row is there only to say what it waits on; no colonist's own tab lists it.
	TEST_F(GlobalTaskAdapterCutTest, AStockingCutNobodyHoldsTheToolForReadsBlocked) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		world.addComponent<ecs::StorageConfiguration>(container).setRule(
			{.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		const uint64_t root = rootWithCut(ecs::GoalOwner::StorageGoalSystem, ecs::GoalType::Haul, container);

		auto rows = panel();
		ASSERT_EQ(rows.size(), 1U);
		EXPECT_EQ(rows[0].description, "Cut for Wood");
		EXPECT_EQ(rows[0].status, "Blocked: needs a tool");
		EXPECT_EQ(rows[0].statusDetail, "Axe; needs 10");
		EXPECT_TRUE(rows[0].isBlocked);
		EXPECT_FALSE(rows[0].isUnassigned);
		EXPECT_TRUE(getKnownTasks(world, claims, colonist, world::test::origin()).empty());

		// Wood on its way counts against the cut, and once it is all coming there is nothing to cut.
		const auto bring = [&](uint32_t quantity) {
			const ecs::EntityID carrier = world.createEntity();
			ecs::Task			task;
			ASSERT_TRUE(task.claims.push(ecs::Claim::inFlight(root, wood, quantity)));
			world.addComponent<ecs::Colonist>(carrier, ecs::Colonist{.name = "Idris"});
			world.addComponent<ecs::Task>(carrier, std::move(task));
		};
		bring(4);
		rows = panel();
		ASSERT_EQ(rows.size(), 1U);
		EXPECT_EQ(rows[0].statusDetail, "Axe; needs 6, 4 on the way");
		bring(6);
		EXPECT_TRUE(panel().empty());
	}

	TEST_F(GlobalTaskAdapterCutTest, TakingTheToolUpUnblocksTheCutAtTheNextRefresh) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		world.addComponent<ecs::StorageConfiguration>(container).setRule(
			{.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		rootWithCut(ecs::GoalOwner::StorageGoalSystem, ecs::GoalType::Haul, container);
		ASSERT_EQ(panel().size(), 1U);
		giveAxe();
		const auto rows = panel();
		ASSERT_EQ(rows.size(), 1U) << "no goal system has polled, and no colonist has been offered the cut yet";
		EXPECT_EQ(rows[0].status, "Unassigned");
		EXPECT_EQ(rows[0].statusDetail, "needs 10");
	}

	// A storage container short of its minimum is a row whether or not anybody was offered the work, with what it waits on and
	// never where the goods are. One that only has room for more is none.
	TEST_F(GlobalTaskAdapterCutTest, AShortStorageContainerNobodyIsOfferedReadsWhatItWaitsOn) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		const auto stockTo = [&](uint32_t minimum) {
			world.getComponent<ecs::StorageConfiguration>(container)->setRule(
				{.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum}
			);
		};
		world.addComponent<ecs::StorageConfiguration>(container);
		stockTo(10);
		ecs::GoalTask stocking;
		stocking.type = ecs::GoalType::Haul;
		stocking.owner = ecs::GoalOwner::StorageGoalSystem;
		stocking.destinationEntity = container;
		stocking.destinationPosition = world::test::origin();
		stocking.acceptedDefNameIds = {wood};
		const uint64_t		root = ecs::GoalTaskRegistry::Get().createGoal(std::move(stocking));
		const ecs::EntityID hauler = world.createEntity();
		world.addComponent<ecs::Colonist>(hauler, ecs::Colonist{.name = "Idris"});
		world.addComponent<ecs::Task>(hauler, ecs::Task{});
		world.addComponent<ecs::Memory>(hauler);
		ecs::joinColony(world, hauler);
		const auto& entries = ecs::testing::shippedEntries();
		const auto	forbidHauling = [&](ecs::EntityID who) {
			 ecs::setWorkPriority(world, entries.workRows, who, entries.findWorkRow("hauling"), ecs::kWorkForbidden);
		};
		forbidHauling(colonist);
		const auto onlyRow = [&] {
			const auto rows = panel();
			EXPECT_TRUE(getKnownTasks(world, claims, hauler, world::test::origin()).empty());
			return rows.size() == 1 ? rows[0].description + " / " + rows[0].status + " / " + rows[0].statusDetail : std::format("{} rows", rows.size());
		};

		EXPECT_EQ(onlyRow(), "Haul Wood / Waiting (no known source) / needs 10");
		world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
			ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), wood, assets::AssetRegistry::Get().getCapabilityMask(wood)
		);
		EXPECT_EQ(onlyRow(), "Haul Wood / Waiting (nobody allowed has seen it) / needs 10");
		forbidHauling(hauler);
		EXPECT_EQ(onlyRow(), "Haul Wood / Waiting (nobody allowed) / needs 10");

		stockTo(0);
		EXPECT_EQ(onlyRow(), "0 rows") << "it has room for the Wood there is, and is short of none";
		stockTo(10);
		addItem(*world.getComponent<ecs::Inventory>(container), "Test_TaskWood", 6);
		EXPECT_EQ(onlyRow(), "Haul Wood / Waiting (nobody allowed) / needs 4");
		ASSERT_TRUE(world.getComponent<ecs::Task>(colonist)->claims.push(ecs::Claim::inFlight(root, wood, 4)));
		EXPECT_EQ(onlyRow(), "0 rows") << "the rest is on its way";
		world.getComponent<ecs::Task>(colonist)->claims.clear();
		addItem(*world.getComponent<ecs::Inventory>(container), "Test_TaskWood", 4);
		EXPECT_EQ(onlyRow(), "0 rows") << "it has its minimum";
	}

	// Those allowed the goods being on something else reads as the work table has it: all of them, or only those who could.
	TEST_F(GlobalTaskAdapterCutTest, AShortContainerSaysWhetherEveryoneIsBusyOrOnlyThoseWhoCould) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		world.addComponent<ecs::StorageConfiguration>(container).setRule(
			{.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		ecs::GoalTask stocking;
		stocking.type = ecs::GoalType::Haul;
		stocking.owner = ecs::GoalOwner::StorageGoalSystem;
		stocking.destinationEntity = container;
		stocking.destinationPosition = world::test::origin();
		stocking.acceptedDefNameIds = {wood};
		ecs::GoalTaskRegistry::Get().createGoal(std::move(stocking));
		const auto& entries = ecs::testing::shippedEntries();
		ecs::setWorkPriority(world, entries.workRows, colonist, entries.findWorkRow("hauling"), ecs::kWorkForbidden);
		const auto member = [&](const char* name) {
			const ecs::EntityID entity = world.createEntity();
			world.addComponent<ecs::Colonist>(entity, ecs::Colonist{.name = name});
			world.addComponent<ecs::Task>(entity, ecs::Task{});
			world.addComponent<ecs::Memory>(entity);
			world.addComponent<ecs::Inventory>(entity, ecs::Inventory::createForColonist());
			ecs::joinColony(world, entity);
			return entity;
		};

		const ecs::EntityID sleeper = member("Idris");
		world.getComponent<ecs::Memory>(sleeper)->rememberWorldEntity(
			ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), wood, assets::AssetRegistry::Get().getCapabilityMask(wood)
		);
		ecs::Task& asleep = *world.getComponent<ecs::Task>(sleeper);
		ASSERT_TRUE(ecs::testing::holdChain(asleep, entries, "human/sleep"));
		asleep.chain.entryKind = ecs::ChainEntryKind::Need;
		ASSERT_EQ(panel().size(), 1U);
		EXPECT_EQ(panel().front().status, "Waiting (everyone's busy)");

		const ecs::EntityID idler = member("Bram");
		ecs::DecisionTrace	looked;
		looked.rowsOff = ecs::forbiddenWorkRows(world, idler);
		world.addComponent<ecs::DecisionTrace>(idler, std::move(looked));
		ASSERT_EQ(panel().size(), 1U);
		EXPECT_EQ(panel().front().status, "Waiting (those who could are busy)");
	}

	// Work on one of its items doesn't hide that nobody is offered another, and each says why.
	TEST_F(GlobalTaskAdapterCutTest, AContainerOfferedOneOfItsItemsStillSaysWhyTheOthersWait) {
		auto& registry = assets::AssetRegistry::Get();
		const auto item = [&](const char* defName, const char* label) {
			assets::AssetDefinition definition;
			definition.defName = defName;
			definition.label = label;
			definition.category = assets::ItemCategory::RawMaterial;
			definition.itemProperties = assets::ItemProperties{};
			definition.capabilities.carryable = assets::CarryableCapability{};
			registry.registerTestDefinition(std::move(definition));
			return registry.getDefNameId(defName);
		};
		const uint32_t		stone = item("Test_TaskStone", "Stone");
		const uint32_t		clay = item("Test_TaskClay", "Clay");
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		auto&	   config = world.addComponent<ecs::StorageConfiguration>(container);
		const auto keep = [&](const char* defName, uint32_t minimum) {
			config.setRule({.defName = defName, .category = assets::ItemCategory::RawMaterial, .minAmount = minimum});
		};
		keep("Test_TaskWood", 10);
		keep("Test_TaskStone", 3);
		keep("Test_TaskClay", 0);
		ecs::GoalTask stocking;
		stocking.type = ecs::GoalType::Haul;
		stocking.owner = ecs::GoalOwner::StorageGoalSystem;
		stocking.destinationEntity = container;
		stocking.destinationPosition = world::test::origin();
		stocking.acceptedDefNameIds = {wood, stone, clay};
		const uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(stocking));
		const auto	   onlyRow = [&] {
			const auto rows = panel();
			return rows.size() == 1 ? rows[0].status + " / " + rows[0].statusDetail : std::format("{} rows", rows.size());
		};
		EXPECT_EQ(onlyRow(), "Waiting (no known source) / needs 10 Wood, 3 Stone");

		world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
			ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), stone, registry.getCapabilityMask(stone)
		);
		const auto& entries = ecs::testing::shippedEntries();
		ecs::setWorkPriority(world, entries.workRows, colonist, entries.findWorkRow("hauling"), ecs::kWorkForbidden);
		EXPECT_EQ(onlyRow(), "Waiting (nobody allowed) / needs 3 Stone; needs 10 Wood: no known source");

		const auto offer = [&](uint32_t offeredItem) {
			ecs::EvaluatedOption option;
			option.chainGoalId = root;
			option.chainItem = offeredItem;
			option.status = ecs::OptionStatus::Available;
			ecs::DecisionTrace trace;
			trace.options = {option};
			world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));
		};
		offer(stone);
		EXPECT_EQ(onlyRow(), "Unassigned / known to Mara; needs 10 Wood: no known source");
		EXPECT_EQ(getKnownTasks(world, claims, colonist, world::test::origin()).size(), 1U);
		offer(clay);
		EXPECT_EQ(onlyRow(), "Unassigned / known to Mara; needs 3 Stone: nobody allowed; needs 10 Wood: no known source");

		// At work on the Stone, he is offered nothing.
		world.removeComponent<ecs::DecisionTrace>(colonist);
		ecs::Task& task = *world.getComponent<ecs::Task>(colonist);
		ASSERT_TRUE(ecs::testing::holdChain(task, entries, "haul_from_pile"));
		task.chain.entryKind = ecs::ChainEntryKind::Work;
		task.chain.goal = {.goalId = root, .rootGoalId = root, .item = stone};
		EXPECT_EQ(onlyRow(), "Working / Mara; needs 10 Wood: no known source");
		task.chain.goal = {.rootGoalId = root, .item = stone, .carried = true};
		EXPECT_EQ(onlyRow(), "Working / Mara; needs 10 Wood: no known source") << "carrying it in";
	}

	// A category's minimum is one wait under its own name, whatever is known of it, and goods the goal lists for the category
	// alone are not named.
	TEST_F(GlobalTaskAdapterCutTest, AContainerShortOfACategoryWaitsOnTheCategoryAsOne) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition definition;
		definition.defName = "Test_TaskStone";
		definition.label = "Stone";
		definition.category = assets::ItemCategory::RawMaterial;
		definition.itemProperties = assets::ItemProperties{};
		definition.capabilities.carryable = assets::CarryableCapability{};
		registry.registerTestDefinition(std::move(definition));
		const uint32_t		stone = registry.getDefNameId("Test_TaskStone");
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		auto& config = world.addComponent<ecs::StorageConfiguration>(container);
		config.takeCategory(assets::ItemCategory::RawMaterial);
		config.setRule({.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 8});
		ecs::GoalTask stocking;
		stocking.type = ecs::GoalType::Haul;
		stocking.owner = ecs::GoalOwner::StorageGoalSystem;
		stocking.destinationEntity = container;
		stocking.destinationPosition = world::test::origin();
		stocking.acceptedDefNameIds = {stone};
		stocking.acceptedCategories = {assets::ItemCategory::RawMaterial};
		const uint64_t root = ecs::GoalTaskRegistry::Get().createGoal(std::move(stocking));
		const auto	   onlyRow = [&] {
			const auto rows = panel();
			return rows.size() == 1 ? rows[0].description + " / " + rows[0].status + " / " + rows[0].statusDetail : std::format("{} rows", rows.size());
		};
		EXPECT_EQ(onlyRow(), "Haul Raw Materials / Waiting (no known source) / needs 8 Raw Materials");

		for (const uint32_t item : {wood, stone}) {
			world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
				ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), item, registry.getCapabilityMask(item)
			);
		}
		const auto& entries = ecs::testing::shippedEntries();
		ecs::setWorkPriority(world, entries.workRows, colonist, entries.findWorkRow("hauling"), ecs::kWorkForbidden);
		EXPECT_EQ(onlyRow(), "Haul Raw Materials / Waiting (nobody allowed) / needs 8 Raw Materials");

		addItem(*world.getComponent<ecs::Inventory>(container), "Test_TaskWood", 3);
		ASSERT_TRUE(world.getComponent<ecs::Task>(colonist)->claims.push(ecs::Claim::inFlight(root, stone, 2)));
		EXPECT_EQ(onlyRow(), "Haul Raw Materials / Waiting (nobody allowed) / needs 3 Raw Materials");
		world.getComponent<ecs::Task>(colonist)->claims.clear();

		// Offered either of them, somebody will bring what it is short of.
		ecs::EvaluatedOption option;
		option.chainGoalId = root;
		option.chainItem = wood;
		option.status = ecs::OptionStatus::Available;
		ecs::DecisionTrace trace;
		trace.options = {option};
		world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));
		EXPECT_EQ(onlyRow(), "Haul Raw Materials / Unassigned / known to Mara");
	}

	// Offered to somebody or worked on, a category's cut still says how much is needed. A cut for another of its items, which
	// nobody is offered, is no row meanwhile.
	TEST_F(GlobalTaskAdapterCutTest, ACategorysCutKeepsWhatItNeedsWhileSomebodyIsOnIt) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition stone = *registry.getDefinition("Test_TaskWood");
		stone.defName = "Test_TaskStone";
		stone.label = "Stone";
		registry.registerTestDefinition(std::move(stone));
		assets::AssetDefinition rock;
		rock.defName = "Test_TaskRock";
		rock.capabilities.harvestable = assets::HarvestableCapability{};
		rock.capabilities.harvestable->yieldDefName = "Test_TaskStone";
		registry.registerTestDefinition(std::move(rock));
		const uint32_t rockId = registry.getDefNameId("Test_TaskRock");
		world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
			ecs::test::pointFromLanding(glm::vec2{9.0F, 5.0F}), rockId, registry.getCapabilityMask(rockId)
		);
		giveAxe();
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		auto& config = world.addComponent<ecs::StorageConfiguration>(container);
		config.takeCategory(assets::ItemCategory::RawMaterial);
		config.setRule({.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 10});
		auto&		   goals = ecs::GoalTaskRegistry::Get();
		const uint64_t root = rootWithCut(ecs::GoalOwner::StorageGoalSystem, ecs::GoalType::Haul, container);
		const uint64_t cut = goals.getChildGoals(root).front()->id;
		ecs::GoalTask  other = *goals.getGoal(cut);
		other.acceptedDefNameIds = {registry.getDefNameId("Test_TaskStone")};
		other.yieldDefNameId = registry.getDefNameId("Test_TaskStone");
		goals.createGoal(std::move(other));
		const auto told = [&] {
			std::map<std::string, std::string> details;
			for (const GlobalTaskDisplayData& row : panel()) {
				details[row.description] = row.statusDetail;
			}
			return details;
		};
		using Told = std::map<std::string, std::string>;
		EXPECT_EQ(told(), (Told{{"Cut for Stone", "needs 10"}, {"Cut for Wood", "needs 10"}}));

		ecs::EvaluatedOption offered;
		offered.chainGoalId = cut;
		offered.chainItem = wood;
		offered.status = ecs::OptionStatus::Available;
		ecs::DecisionTrace trace;
		trace.options = {offered};
		world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));
		EXPECT_EQ(told(), (Told{{"Cut for Wood", "needs 10; known to Mara"}}));

		world.removeComponent<ecs::DecisionTrace>(colonist);
		ecs::Task& task = *world.getComponent<ecs::Task>(colonist);
		ASSERT_TRUE(ecs::testing::holdChain(task, ecs::testing::shippedEntries(), "cut_and_carry_in"));
		task.chain.entryKind = ecs::ChainEntryKind::Work;
		task.chain.goal = {.goalId = cut, .rootGoalId = root, .item = wood};
		ASSERT_TRUE(task.claims.push(ecs::Claim::inFlight(root, wood, 4)));
		EXPECT_EQ(told(), (Told{{"Cut for Wood", "Mara; needs 6, 4 on the way"}}));
	}

	// With no axe, the cut asks for what the Wood lying about doesn't make up, and for nothing once it does.
	TEST_F(GlobalTaskAdapterCutTest, AStockingCutNeedsWhatTheKnownWoodDoesNotMakeUp) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		auto&	   config = world.addComponent<ecs::StorageConfiguration>(container);
		const auto keepWood = [&](uint32_t minimum) {
			config.setRule({.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = minimum});
		};
		keepWood(10);
		const uint64_t root = rootWithCut(ecs::GoalOwner::StorageGoalSystem, ecs::GoalType::Haul, container);
		// Remembered, and not looked at since: one unit.
		world.getComponent<ecs::Memory>(colonist)->rememberWorldEntity(
			ecs::test::pointFromLanding(glm::vec2{8.0F, 0.0F}), wood, assets::AssetRegistry::Get().getCapabilityMask(wood)
		);
		const auto rows = panel();
		ASSERT_EQ(rows.size(), 2U);
		EXPECT_EQ(rows[0].description, "Cut for Wood");
		EXPECT_EQ(rows[0].statusDetail, "Axe; needs 9");
		EXPECT_EQ(rows[1].statusDetail, "needs 10");
		keepWood(1);
		EXPECT_TRUE(cutRows().empty());

		keepWood(10);
		ecs::EvaluatedOption offered;
		offered.chainGoalId = ecs::GoalTaskRegistry::Get().getChildGoals(root).front()->id;
		offered.chainItem = wood;
		offered.status = ecs::OptionStatus::Available;
		ecs::DecisionTrace trace;
		trace.options = {offered};
		world.addComponent<ecs::DecisionTrace>(colonist, std::move(trace));
		EXPECT_EQ(panel().front().statusDetail, "Axe; needs 9; known to Mara") << "offered it, she is told the same";
		keepWood(1);
		EXPECT_TRUE(cutRows().empty()) << "offered or not, nobody could cut it";
		giveAxe();
		EXPECT_EQ(cutRows().size(), 1U) << "she could now, and was offered it";
	}

	// A short storage container with nowhere to stand says so in its own row; nothing is offered toward it, so its cut is no
	// row, axe or no axe.
	TEST_F(GlobalTaskAdapterCutTest, AShortContainerWithNowhereToStandIsListedWithoutItsCut) {
		const ecs::EntityID container = world.createEntity();
		world.addComponent<ecs::Inventory>(container, ecs::Inventory::createForStorage());
		world.addComponent<ecs::StorageConfiguration>(container).setRule(
			{.defName = "Test_TaskWood", .category = assets::ItemCategory::RawMaterial, .minAmount = 10}
		);
		auto&		   goals = ecs::GoalTaskRegistry::Get();
		const uint64_t root = rootWithCut(ecs::GoalOwner::StorageGoalSystem, ecs::GoalType::Haul, container);
		const uint64_t cut = goals.getChildGoals(root).front()->id;
		for (const uint64_t goal : {root, cut}) {
			goals.updateGoal(goal, [](ecs::GoalTask& blocked) { blocked.status = ecs::GoalStatus::NowhereToStand; });
		}
		const auto expectOnlyItsOwnRow = [&] {
			const auto rows = panel();
			ASSERT_EQ(rows.size(), 1U);
			EXPECT_EQ(rows[0].description, "Haul Wood");
			EXPECT_EQ(rows[0].status, "Blocked: nowhere to stand");
			EXPECT_EQ(rows[0].statusDetail, "needs 10");
			EXPECT_TRUE(rows[0].isBlocked);
		};
		expectOnlyItsOwnRow();
		giveAxe();
		expectOnlyItsOwnRow();
		addItem(*world.getComponent<ecs::Inventory>(container), "Test_TaskWood", 10);
		EXPECT_TRUE(panel().empty()) << "it is short of nothing";
	}

	// A construction site's cut is open while a colonist knows a tree, whether or not anyone can cut it.
	TEST_F(GlobalTaskAdapterCutTest, AConstructionSitesCutNobodyHoldsTheToolForReadsBlocked) {
		const ecs::EntityID		site = world.createEntity();
		ecs::StructureBlueprint blueprint;
		blueprint.required = {{"Test_TaskWood", 8}};
		world.addComponent<ecs::StructureBlueprint>(site, blueprint);
		const uint64_t root = rootWithCut(ecs::GoalOwner::ConstructionGoalSystem, ecs::GoalType::Build, site);

		auto rows = panel();
		ASSERT_EQ(rows.size(), 2U) << "the cut and the build";
		EXPECT_EQ(rows[0].description, "Cut for Wood (for building)");
		EXPECT_EQ(rows[0].status, "Blocked: needs a tool");
		EXPECT_EQ(rows[0].statusDetail, "Axe; needs 8");
		EXPECT_EQ(rows[1].status, "Needs materials");

		// A tree on the site itself holds the build, whatever has been delivered.
		auto&				   marks = world.registerSystem<ecs::MarkSystem>().registry();
		const ecs::RegionThing tree{
			.kind = {.index = 0}, .defNameId = assets::AssetRegistry::Get().getDefNameId("Test_TaskTree"), .position = world::test::origin()
		};
		const world::PointRing around{
			ecs::test::fromLanding(-1.0F, -1.0F), ecs::test::fromLanding(1.0F, -1.0F), ecs::test::fromLanding(1.0F, 1.0F), ecs::test::fromLanding(-1.0F, 1.0F)
		};
		marks.keepRegion({.owner = site, .rootGoalId = root, .footprint = ecs::FootprintBounds{around}}, std::span(&tree, 1), 0.0);
		marks.setWait(ecs::placeKey(tree.position, tree.defNameId), ecs::MarkWait::NeedsTool);
		rows = panel();
		ASSERT_EQ(rows.size(), 2U);
		EXPECT_EQ(rows[1].status, "Blocked: needs a tool");
		EXPECT_TRUE(rows[1].statusDetail.starts_with("Axe")) << rows[1].statusDetail;
		// With the only axe known somebody else's, the cut and the site say whose it is in place of the tool's name.
		const ecs::EntityID ana = world.createEntity();
		world.addComponent<ecs::Colonist>(ana, ecs::Colonist{.name = "Ana"});
		ecs::Inventory& hers = world.addComponent<ecs::Inventory>(ana, ecs::Inventory::createForColonist());
		ecs::joinColony(world, ana);
		ASSERT_EQ(addItem(world, hers, "Test_TaskAxe", 1), 1U);
		std::vector<ecs::EntityID> axes;
		ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) { axes.push_back(stack.uniqueItem); });
		ASSERT_EQ(axes.size(), 1U);
		ecs::setOwner(world, axes.front(), ana);
		rows = panel();
		ASSERT_EQ(rows.size(), 2U);
		EXPECT_EQ(rows[0].statusDetail, "the only Axe is Ana's; needs 8");
		EXPECT_TRUE(rows[1].statusDetail.starts_with("the only Axe is Ana's")) << rows[1].statusDetail;

		marks.setWait(ecs::placeKey(tree.position, tree.defNameId), ecs::MarkWait::None);
		EXPECT_EQ(panel()[1].status, "Needs materials");

		giveAxe();
		rows = panel();
		ASSERT_EQ(rows.size(), 2U);
		EXPECT_NE(rows[0].status, "Blocked: needs a tool");
		EXPECT_FALSE(rows[0].isBlocked);
	}

	TEST_F(GlobalTaskAdapterCutTest, ASitesCutNobodyHoldsTheToolForIsListedOnlyWhenItsHaulCannotServe) {
		const ecs::EntityID		site = world.createEntity();
		ecs::StructureBlueprint blueprint;
		blueprint.required = {{"Test_TaskWood", 8}};
		world.addComponent<ecs::StructureBlueprint>(site, blueprint);
		expectTheCutListedOnlyWhenTheHaulCannotServe(rootWithCut(ecs::GoalOwner::ConstructionGoalSystem, ecs::GoalType::Build, site), 8);
	}

	TEST_F(GlobalTaskAdapterCutTest, ACraftsCutNobodyHoldsTheToolForIsListedOnlyWhenItsHaulCannotServe) {
		assets::RecipeDef recipe;
		recipe.defName = "Test_TaskRecipe";
		recipe.inputs = {{.defName = "Test_TaskWood", .count = 3}};
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const ecs::EntityID station = world.createEntity();
		world.addComponent<ecs::Inventory>(station, ecs::Inventory::createForStorage());
		world.addComponent<ecs::WorkQueue>(station).addJob("Test_TaskRecipe", 1);
		expectTheCutListedOnlyWhenTheHaulCannotServe(rootWithCut(ecs::GoalOwner::CraftingGoalSystem, ecs::GoalType::Craft, station), 3);
		assets::RecipeRegistry::Get().clear();
	}

	// A craft that takes any one cloth waits on one Haul for all of them, which reads as the recipe's input does.
	TEST_F(GlobalTaskAdapterCutTest, ACraftShortOfEnoughOfOneClothSaysSo) {
		std::vector<uint32_t> cloths;
		for (const char* name : {"Test_TaskReed", "Test_TaskWool"}) {
			assets::AssetDefinition cloth;
			cloth.defName = name;
			cloth.label = name;
			cloth.placement.groups = {"cloth"};
			cloth.capabilities.carryable = assets::CarryableCapability{1};
			cloth.itemProperties = assets::ItemProperties{};
			cloth.itemProperties->stackSize = 40;
			cloth.itemProperties->color.emplace();
			assets::AssetRegistry::Get().registerTestDefinition(std::move(cloth));
			cloths.push_back(assets::AssetRegistry::Get().getDefNameId(name));
		}
		assets::RecipeDef recipe;
		recipe.defName = "Test_TaskShirt";
		recipe.inputs = {{.count = 3, .group = "cloth"}};
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const ecs::EntityID station = world.createEntity();
		world.addComponent<ecs::Inventory>(station, ecs::Inventory::createForStorage());
		world.addComponent<ecs::WorkQueue>(station).addJob("Test_TaskShirt", 1);
		auto&		  goals = ecs::GoalTaskRegistry::Get();
		ecs::GoalTask craft;
		craft.type = ecs::GoalType::Craft;
		craft.owner = ecs::GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = world::test::origin();
		craft.status = ecs::GoalStatus::Blocked;
		const uint64_t root = goals.createGoal(std::move(craft));
		ecs::GoalTask  haul;
		haul.type = ecs::GoalType::Haul;
		haul.owner = ecs::GoalOwner::CraftingGoalSystem;
		haul.parentGoalId = root;
		haul.destinationEntity = station;
		haul.destinationPosition = world::test::origin();
		haul.acceptedDefNameIds = cloths;
		haul.status = ecs::GoalStatus::NoSource;
		goals.createGoal(std::move(haul));
		auto& task = *world.getComponent<ecs::Task>(colonist);
		task.chain.depth = 1;
		task.chain.entryKind = ecs::ChainEntryKind::Work;
		task.chain.goal = {.goalId = goals.getChildGoals(root).front()->id, .rootGoalId = root, .item = cloths[0], .quantity = 1};

		const auto haulRow = [&] {
			const auto rows = getKnownTasks(world, claims, colonist, world::test::origin());
			const auto found = std::ranges::find(rows, "Haul Any Cloth (for crafting)", &GlobalTaskDisplayData::description);
			return found != rows.end() ? found->status : std::string{};
		};
		EXPECT_EQ(haulRow(), "Waiting (no known source)");
		addItem(*world.getComponent<ecs::Inventory>(colonist), "Test_TaskReed", 2);
		EXPECT_EQ(haulRow(), "Waiting (not enough of one cloth)");
		assets::RecipeRegistry::Get().clear();
	}

	// The site's row and its Haul's both name the colonist carrying its Wood in, whose own tab lists both.
	TEST_F(GlobalTaskAdapterCutTest, ASitesRowsNameWhoeverCarriesItsGoodsIn) {
		const ecs::EntityID		site = world.createEntity();
		ecs::StructureBlueprint blueprint;
		blueprint.required = {{"Test_TaskWood", 8}};
		world.addComponent<ecs::StructureBlueprint>(site, blueprint);
		const uint64_t root = rootWithCut(ecs::GoalOwner::ConstructionGoalSystem, ecs::GoalType::Build, site);
		ecs::Task&	   task = *world.getComponent<ecs::Task>(colonist);
		task.chain.depth = 1;
		task.chain.entryKind = ecs::ChainEntryKind::Work;
		task.chain.goal = {.goalId = addHaul(root), .rootGoalId = root, .item = wood, .quantity = 8};
		task.chain.goodsTaken = true;
		ASSERT_TRUE(task.claims.push(ecs::Claim::inFlight(root, wood, 8)));

		const auto rows = getKnownTasks(world, claims, colonist, world::test::origin());
		ASSERT_EQ(rows.size(), 2U);
		EXPECT_EQ(rows[0].description, "Haul Wood (for building)");
		EXPECT_EQ(rows[0].status, "Working");
		EXPECT_EQ(rows[0].statusDetail, "Mara; 8 on the way");
		EXPECT_EQ(rows[1].status, "Needs materials");
		EXPECT_EQ(rows[1].statusDetail, "Mara");
		EXPECT_TRUE(cutRows().empty()) << "all it needs is on its way";
	}

	namespace {
		GlobalTaskDisplayData row(uint64_t id, uint8_t priority, float distance) {
			GlobalTaskDisplayData data;
			data.id = id;
			data.taskTypePriority = priority;
			data.distanceValue = distance;
			return data;
		}

		std::vector<uint64_t> idsAfterSorting(std::vector<GlobalTaskDisplayData> rows) {
			sortTasksForDisplay(rows);
			std::vector<uint64_t> ids;
			for (const auto& data : rows) {
				ids.push_back(data.id);
			}
			return ids;
		}
	} // namespace

	TEST(SortTasksForDisplayTest, TypePriorityComesBeforeDistance) {
		const auto ids = idsAfterSorting({row(1, 2, 1.0F), row(2, 1, 50.0F)});
		EXPECT_EQ(ids, (std::vector<uint64_t>{2, 1}));
	}

	TEST(SortTasksForDisplayTest, RowsReadingTheSameWholeMetresTieOnId) {
		// Both read "11 m" though 0.8 m apart: the lower id goes first even at the larger distance.
		EXPECT_EQ(idsAfterSorting({row(2, 1, 10.6F), row(1, 1, 11.4F)}), (std::vector<uint64_t>{1, 2}));
	}

	TEST(SortTasksForDisplayTest, RowsReadingDifferentWholeMetresOrderByDistanceEvenWhenCloseTogether) {
		// 11.4 m reads "11 m" and 11.6 m reads "12 m", 0.2 m apart: distance beats id.
		EXPECT_EQ(idsAfterSorting({row(1, 1, 11.6F), row(2, 1, 11.4F)}), (std::vector<uint64_t>{2, 1}));
	}

	TEST(SortTasksForDisplayTest, AChainOfCloseDistancesSortsTheSameFromEveryInputOrder) {
		// Ids run against distance. 11.4 m and 10.7 m tie on id (both "11 m"), then 11.5 m ("12 m").
		const std::array<GlobalTaskDisplayData, 3> chain = {row(1, 1, 11.5F), row(2, 1, 11.4F), row(3, 1, 10.7F)};
		std::array<std::size_t, 3>				   order{0, 1, 2};
		const std::vector<uint64_t>				   expected{2, 3, 1};
		do {
			std::vector<GlobalTaskDisplayData> rows;
			for (const std::size_t index : order) {
				rows.push_back(chain[index]);
			}
			EXPECT_EQ(idsAfterSorting(rows), expected);
		} while (std::next_permutation(order.begin(), order.end()));
	}

} // namespace world_sim::adapters
