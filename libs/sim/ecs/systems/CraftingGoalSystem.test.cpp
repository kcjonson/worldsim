// Minimal test to observe the infinite goal regeneration bug
//
// Bug: Goals are being removed unexpectedly, causing infinite regeneration.
// This test creates a crafting station with a job, runs the system multiple
// times, and checks if goal count stays stable.

#include "BuildGoalSystem.h"
#include "ColonyHarvest.h"
#include "CraftingGoalSystem.h"
#include "GoalSystemHelpers.h"
#include "StorageGoalSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Packaged.h"
#include "../components/StorageConfiguration.h"
#include "../components/StructureBlueprint.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeDef.h>
#include <assets/RecipeRegistry.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

// The updates from one pass over the stations to the next.
constexpr std::uint32_t kPass = CraftingGoalSystem::updateFrameInterval;

class CraftingGoalSystemTest : public ::testing::Test {
  protected:
	void SetUp() override {
		// Clear registries before each test
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();

		// Register a test recipe
		assets::RecipeDef testRecipe;
		testRecipe.defName = "TestRecipe";
		testRecipe.label = "Test Recipe";
		testRecipe.stationDefName = ""; // No station required
		testRecipe.workAmount = 100.0F;
		assets::RecipeRegistry::Get().registerTestRecipe(testRecipe);

		// Create world and register system
		world = std::make_unique<World>();
		world->registerSystem<CraftingGoalSystem>();
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		world.reset();
	}

	/// Create a crafting station with a job queued
	EntityID createCraftingStation(glm::vec2 pos, const std::string& recipe, uint32_t quantity = 1) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + pos);
		auto& queue = world->addComponent<WorkQueue>(entity);
		if (!recipe.empty()) {
			queue.addJob(recipe, quantity);
		}
		return entity;
	}

	void runUpdates(std::uint32_t count) {
		for (std::uint32_t i = 0; i < count; ++i) {
			world->update(0.016F);
		}
	}

	std::unique_ptr<World> world;
};

// =============================================================================
// Bug Reproduction Test
// =============================================================================

TEST_F(CraftingGoalSystemTest, GoalCountStaysStable_BugRepro) {
	// Setup: Create a crafting station with a queued job
	auto station = createCraftingStation({10.0F, 20.0F}, "TestRecipe", 1);

	// Run enough updates to trigger multiple system cycles
	runUpdates(10 * kPass);

	auto& registry = GoalTaskRegistry::Get();

	// Capture goal count after initial creation
	size_t craftGoals = registry.goalCount(GoalType::Craft);
	size_t totalGoals = registry.goalCount();

	// Log for debugging
	printf("[BugRepro] After 10 passes: Craft goals=%zu, Total goals=%zu\n",
	       craftGoals, totalGoals);

	// Run more updates
	runUpdates(10 * kPass);

	size_t craftGoalsAfter = registry.goalCount(GoalType::Craft);
	size_t totalGoalsAfter = registry.goalCount();

	printf("[BugRepro] After 20 passes: Craft goals=%zu, Total goals=%zu\n",
	       craftGoalsAfter, totalGoalsAfter);

	// KEY ASSERTION: Goal count should be stable
	EXPECT_EQ(craftGoalsAfter, craftGoals) << "Craft goal count changed - possible regeneration bug";
	EXPECT_GE(craftGoalsAfter, 1U) << "Should have at least 1 craft goal";
}

TEST_F(CraftingGoalSystemTest, GoalPersistsAcrossUpdates) {
	auto station = createCraftingStation({0.0F, 0.0F}, "TestRecipe", 1);

	// First cycle - goal should be created
	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	const auto* goal1 = registry.getGoalByDestination(station);

	ASSERT_NE(goal1, nullptr) << "Goal should be created for station with job";
	uint64_t originalId = goal1->id;

	printf("[Persist] Goal created with ID %llu\n", static_cast<unsigned long long>(originalId));

	// Run more cycles
	runUpdates(2 * kPass);

	const auto* goal2 = registry.getGoalByDestination(station);
	ASSERT_NE(goal2, nullptr) << "Goal should persist across updates";

	printf("[Persist] After more updates, goal ID is %llu\n",
	       static_cast<unsigned long long>(goal2->id));

	// Same goal ID means it persisted, different ID means it was recreated
	EXPECT_EQ(goal2->id, originalId) << "Goal was recreated (different ID) - this is the bug!";
}

// The station a craft ended at is looked at again at the next update. Every other waits for the poll, which comes on the
// frame it would have.
TEST_F(CraftingGoalSystemTest, ACraftsEndRefreshesItsOwnStationAlone) {
	auto&		   registry = GoalTaskRegistry::Get();
	const EntityID crafted = createCraftingStation({0.0F, 0.0F}, "TestRecipe", 2);
	const EntityID other = createCraftingStation({5.0F, 0.0F}, "TestRecipe", 1);
	runUpdates(kPass / 2);
	ASSERT_EQ(registry.goalCount(), 0U);
	auto& system = world->getSystem<CraftingGoalSystem>();
	system.craftEnded(crafted);
	runUpdates(1);
	EXPECT_NE(registry.getGoalByDestination(crafted), nullptr);

	world->getComponent<WorkQueue>(crafted)->jobs.clear();
	system.craftEnded(crafted);
	runUpdates(1);
	EXPECT_EQ(registry.getGoalByDestination(crafted), nullptr) << "that was the last of its orders";
	runUpdates(kPass - kPass / 2 - 3);
	EXPECT_EQ(registry.getGoalByDestination(other), nullptr);
	runUpdates(1);
	EXPECT_NE(registry.getGoalByDestination(other), nullptr) << "the update of the pass";
}

TEST_F(CraftingGoalSystemTest, NoGoalWhenNoJob) {
	auto station = createCraftingStation({0.0F, 0.0F}, "", 0);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	const auto* goal = registry.getGoalByDestination(station);

	EXPECT_EQ(goal, nullptr) << "Should not create goal for station with no job";
	EXPECT_EQ(registry.goalCount(GoalType::Craft), 0U);
}

TEST_F(CraftingGoalSystemTest, GoalRemovedWhenJobCompleted) {
	auto station = createCraftingStation({0.0F, 0.0F}, "TestRecipe", 1);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	ASSERT_NE(registry.getGoalByDestination(station), nullptr);

	// Simulate job completion by removing it from queue
	auto* queue = world->getComponent<WorkQueue>(station);
	ASSERT_NE(queue, nullptr);
	queue->jobs.clear();

	// Run update - goal should be removed
	runUpdates(kPass);

	const auto* goal = registry.getGoalByDestination(station);
	EXPECT_EQ(goal, nullptr) << "Goal should be removed when job is complete";
}

TEST_F(CraftingGoalSystemTest, AStationInItsCrateHasNoCraftGoalAndKeepsItsOrder) {
	auto station = createCraftingStation({0.0F, 0.0F}, "TestRecipe", 1);
	runUpdates(kPass);
	auto& registry = GoalTaskRegistry::Get();
	ASSERT_NE(registry.getGoalByDestination(station), nullptr);

	world->addComponent<Packaged>(station, Packaged{});
	runUpdates(kPass);
	EXPECT_EQ(registry.getGoalByDestination(station), nullptr) << "a crated station is no craft goal's destination";
	EXPECT_EQ(registry.goalCount(), 0U);
	EXPECT_EQ(world->getComponent<WorkQueue>(station)->jobs.size(), 1U) << "its order waits in the crate";

	world->removeComponent<Packaged>(station);
	runUpdates(kPass);
	EXPECT_NE(registry.getGoalByDestination(station), nullptr) << "installed again, it is worked again";
}

// The construction system's goal to take a station apart has the station's slot: it is neither worked as a craft's nor
// taken away.
TEST_F(CraftingGoalSystemTest, AStationOrderedApartKeepsItsDeconstructGoalAndItsOrder) {
	const EntityID station = createCraftingStation({0.0F, 0.0F}, "TestRecipe", 1);
	runUpdates(kPass);
	auto& registry = GoalTaskRegistry::Get();
	ASSERT_NE(registry.getGoalByDestination(station), nullptr);
	world->getComponent<WorkQueue>(station)->jobs.front().workDone = 40.0F;

	registry.removeGoalWithChildren(registry.getGoalByDestination(station)->id);
	world->addComponent<StructureBlueprint>(station, StructureBlueprint{}).demolishing = true;
	GoalTask deconstruct;
	deconstruct.type = GoalType::Deconstruct;
	deconstruct.owner = GoalOwner::ConstructionGoalSystem;
	deconstruct.destinationEntity = station;
	deconstruct.destinationPosition = kLanding;
	const std::uint64_t id = registry.createGoal(std::move(deconstruct));
	world->getSystem<CraftingGoalSystem>().craftEnded(station);
	runUpdates(3 * kPass);
	const GoalTask* kept = registry.getGoalByDestination(station);
	ASSERT_NE(kept, nullptr);
	EXPECT_EQ(kept->id, id);
	EXPECT_EQ(kept->type, GoalType::Deconstruct);
	EXPECT_EQ(kept->owner, GoalOwner::ConstructionGoalSystem);
	EXPECT_EQ(registry.goalCount(), 1U);

	registry.removeGoalWithChildren(id);
	world->removeComponent<StructureBlueprint>(station);
	runUpdates(kPass);
	ASSERT_NE(registry.getGoalByDestination(station), nullptr) << "the order taken back, it is worked again";
	EXPECT_EQ(registry.getGoalByDestination(station)->type, GoalType::Craft);
	EXPECT_EQ(world->getComponent<WorkQueue>(station)->jobs.front().workDone, 40.0F) << "from where it was left";
}

// =============================================================================
// Multi-System Interaction Tests
// =============================================================================

class MultiSystemGoalTest : public ::testing::Test {
  protected:
	void SetUp() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();

		// Register "Stick" asset so recipes with Stick inputs work
		assets::AssetDefinition stickDef;
		stickDef.defName = "Stick";
		stickDef.label = "Stick";
		stickDef.category = assets::ItemCategory::RawMaterial;
		stickDef.itemProperties = assets::ItemProperties{};
		stickDef.itemProperties->stackSize = 10;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(stickDef));

		// Register test recipe
		assets::RecipeDef testRecipe;
		testRecipe.defName = "TestRecipe";
		testRecipe.label = "Test Recipe";
		testRecipe.stationDefName = "";
		testRecipe.workAmount = 100.0F;
		assets::RecipeRegistry::Get().registerTestRecipe(testRecipe);

		// Create world with BOTH systems
		world = std::make_unique<World>();
		world->registerSystem<StorageGoalSystem>();  // Priority 55
		world->registerSystem<CraftingGoalSystem>(); // Priority 56
	}

	void TearDown() override {
		GoalTaskRegistry::Get().clear();
		assets::RecipeRegistry::Get().clear();
		assets::AssetRegistry::Get().clearDefinitions();
		world.reset();
	}

	EntityID createCraftingStation(glm::vec2 pos, const std::string& recipe) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + pos);
		auto& queue = world->addComponent<WorkQueue>(entity);
		if (!recipe.empty()) {
			queue.addJob(recipe, 1);
		}
		return entity;
	}

	EntityID createStorage(glm::vec2 pos) {
		auto entity = world->createEntity();
		ecs::setPosition(*world, entity, kLanding + pos);
		world->addComponent<Inventory>(entity);
		auto& config = world->addComponent<StorageConfiguration>(entity);
		// Accept all raw materials
		config.takeCategory(assets::ItemCategory::RawMaterial);
		return entity;
	}

	void runUpdates(std::uint32_t count) {
		for (std::uint32_t i = 0; i < count; ++i) {
			world->update(0.016F);
		}
	}

	std::unique_ptr<World> world;
};

// THIS TEST CATCHES THE INFINITE REGENERATION BUG!
//
// Root cause: StorageGoalSystem iterates ALL Haul goals and builds a set of
// destination entities. When it doesn't find a matching Storage entity in its
// component view, it calls removeGoalByDestination() - but this removes the
// CRAFT goal (which is in destinationToGoal index) instead of the Haul goal.
// CraftingGoalSystem then recreates the goal hierarchy, creating orphaned
// Haul goals each cycle.
//
// Fix: StorageGoalSystem.cpp line 30-32 should skip child Haul goals:
//   if (!goal->parentGoalId.has_value()) {
//       storagesWithGoals.insert(goal->destinationEntity);
//   }
TEST_F(MultiSystemGoalTest, RecipeWithInputsCreatesChildGoals) {
	// Register a recipe WITH inputs - this triggers child goal creation
	assets::RecipeDef recipeWithInputs;
	recipeWithInputs.defName = "RecipeWithInputs";
	recipeWithInputs.label = "Recipe With Inputs";
	recipeWithInputs.stationDefName = "";
	recipeWithInputs.workAmount = 100.0F;
	recipeWithInputs.inputs.push_back(assets::RecipeInput{
	    .defName = "Stick",
	    .count = 2});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeWithInputs);

	// Create station with the recipe that has inputs
	auto station = createCraftingStation({0.0F, 0.0F}, "RecipeWithInputs");

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();

	size_t craftGoals = registry.goalCount(GoalType::Craft);
	size_t harvestGoals = registry.goalCount(GoalType::Harvest);
	size_t haulGoals = registry.goalCount(GoalType::Haul);

	printf("[InputsTest] After a pass: Craft=%zu, Harvest=%zu, Haul=%zu\n",
	       craftGoals, harvestGoals, haulGoals);

	// Should have craft goal
	EXPECT_EQ(craftGoals, 1U) << "Should have 1 craft goal";

	// Should have haul goal (for the input)
	EXPECT_GE(haulGoals, 1U) << "Should have haul goal for input";

	// Run more updates - goal counts should be stable
	runUpdates(10 * kPass);

	size_t craftGoalsAfter = registry.goalCount(GoalType::Craft);
	size_t haulGoalsAfter = registry.goalCount(GoalType::Haul);

	printf("[InputsTest] After 11 passes: Craft=%zu, Haul=%zu\n",
	       craftGoalsAfter, haulGoalsAfter);

	EXPECT_EQ(craftGoalsAfter, craftGoals) << "Craft goal count changed - regeneration bug!";
	EXPECT_EQ(haulGoalsAfter, haulGoals) << "Haul goal count changed - regeneration bug!";
}

// Installed just before the stations' poll, the station still has its placement goal when the poll looks at it.
TEST_F(MultiSystemGoalTest, AStationInstalledAsItsPollComesGetsACraftGoalOfItsOwn) {
	world->registerSystem<BuildGoalSystem>();
	assets::RecipeDef recipeWithInputs;
	recipeWithInputs.defName = "RecipeWithInputs";
	recipeWithInputs.label = "Recipe With Inputs";
	recipeWithInputs.workAmount = 100.0F;
	recipeWithInputs.inputs.push_back(assets::RecipeInput{.defName = "Stick", .count = 2});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeWithInputs);
	const EntityID station = createCraftingStation({0.0F, 0.0F}, "RecipeWithInputs");
	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	world->addComponent<Packaged>(station, Packaged{.targetPosition = fromLanding(6.0F, 0.0F)});
	runUpdates(2 * kPass - 1);
	ASSERT_NE(registry.getGoalByDestination(station), nullptr);
	ASSERT_EQ(registry.getGoalByDestination(station)->type, GoalType::PlacePackaged);

	world->removeComponent<Packaged>(station);
	runUpdates(1 + kPass);
	const GoalTask* craft = registry.getGoalByDestination(station);
	ASSERT_NE(craft, nullptr);
	EXPECT_EQ(craft->type, GoalType::Craft);
	EXPECT_EQ(craft->owner, GoalOwner::CraftingGoalSystem);
	EXPECT_EQ(registry.goalCount(GoalType::PlacePackaged), 0U);
	const uint64_t craftId = craft->id;
	const size_t   goals = registry.goalCount();
	EXPECT_EQ(registry.getChildGoals(craftId).size(), goals - 1) << "no goal is left over from the placement";

	runUpdates(3 * kPass);
	ASSERT_NE(registry.getGoalByDestination(station), nullptr);
	EXPECT_EQ(registry.getGoalByDestination(station)->id, craftId);
	EXPECT_EQ(registry.goalCount(), goals);
}

// Materials already sitting in the station's store count as delivered: the craft goal is born
// Available with no child Haul/Harvest, because nothing more needs provisioning. Mirrors a build
// site whose delivered[] manifest is already satisfied.
TEST_F(MultiSystemGoalTest, PrestagedStoreMaterialsCreateNoChildGoalsAndUnblockCraft) {
	assets::RecipeDef recipeWithInputs;
	recipeWithInputs.defName = "RecipeWithInputs";
	recipeWithInputs.label = "Recipe With Inputs";
	recipeWithInputs.stationDefName = "";
	recipeWithInputs.workAmount = 100.0F;
	recipeWithInputs.inputs.push_back(assets::RecipeInput{.defName = "Stick", .count = 2});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeWithInputs);

	// A station whose store ALREADY holds the full recipe input (2 Sticks).
	auto  station = createCraftingStation({0.0F, 0.0F}, "RecipeWithInputs");
	auto& store = world->addComponent<Inventory>(station, Inventory::createForStorage());
	addItem(store, "Stick", 2);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	EXPECT_EQ(registry.goalCount(GoalType::Craft), 1U) << "one craft goal for the station";
	EXPECT_EQ(registry.goalCount(GoalType::Haul), 0U) << "no haul: the store already holds the input";
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U) << "no harvest either";

	const auto* craft = registry.getGoalByDestination(station);
	ASSERT_NE(craft, nullptr);
	EXPECT_EQ(registry.remainingNeed(*world, craft->id, assets::AssetRegistry::Get().getDefNameId("Stick"), NeedBasis::Stock), 0U)
		<< "store contents count as landed";
	EXPECT_EQ(craft->status, GoalStatus::Available) << "all inputs present -> craft is workable immediately";
}

// Regression: a multi-unit craft must not stall at 1/N. The Craft root's remaining need is read
// from the live store toward the NEXT unit; finishing a unit drains the store, so the need returns
// and provisioning reopens for the next unit. A monotonic counter here once hung the job at 1/N. Here we drive all 3 units by mirroring exactly what
// CraftActions does on unit completion (drain the recipe inputs from the store, bump job.completed)
// and confirm the goal system re-provisions between units and the job runs to 3/3.
TEST_F(MultiSystemGoalTest, MultiUnitCraftReprovisionsBetweenUnitsAndCompletesAllN) {
	assets::RecipeDef recipe;
	recipe.defName = "MultiUnitRecipe";
	recipe.label = "Multi Unit Recipe";
	recipe.stationDefName = "";
	recipe.workAmount = 100.0F;
	recipe.inputs.push_back(assets::RecipeInput{.defName = "Stick", .count = 2});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	// Station with a 3-unit job. createCraftingStation hardcodes quantity=1, so queue the job here.
	auto  station = world->createEntity();
	ecs::setPosition(*world, station, fromLanding(0.0F, 0.0F));
	auto& queue = world->addComponent<WorkQueue>(station);
	queue.addJob("MultiUnitRecipe", 3);
	auto& store = world->addComponent<Inventory>(station, Inventory::createForStorage());

	auto& registry = GoalTaskRegistry::Get();

	// Mirror one unit of crafting: consume the recipe inputs from the store and bump completed,
	// exactly as ActionSystem::applyCraft does on a finished craft.
	auto craftOneUnit = [&]() {
		for (const auto& input : recipe.inputs) {
			removeItem(store, input.defName, input.count);
		}
		auto* job = queue.getNextJob();
		ASSERT_NE(job, nullptr);
		job->completed++;
		queue.cleanupCompleted();
	};

	uint32_t unitsCrafted = 0;
	for (int unit = 0; unit < 3; ++unit) {
		// Stage materials for this unit (a colonist hauling them in -> store holds 2 Sticks).
		addItem(store, "Stick", 2);
		runUpdates(kPass);

		const auto* craft = registry.getGoalByDestination(station);
		ASSERT_NE(craft, nullptr) << "Craft goal must persist across all units (unit " << unit << ")";
		EXPECT_EQ(registry.remainingNeed(*world, craft->id, assets::AssetRegistry::Get().getDefNameId("Stick"), NeedBasis::Stock), 0U)
		    << "fully staged for this unit (unit " << unit << ")";
		EXPECT_EQ(craft->status, GoalStatus::Available)
		    << "fully staged -> craft is workable for this unit (unit " << unit << ")";

		// This unit crafts: store drains, job advances.
		craftOneUnit();
		++unitsCrafted;

		// Goal system sees the drained store: the need returns, the craft re-blocks, and a Haul
		// reopens provisioning for the next unit -- unless
		// this was the last unit, in which case the job is gone and the whole hierarchy is reaped.
		runUpdates(kPass);
		if (unit < 2) {
			const auto* next = registry.getGoalByDestination(station);
			ASSERT_NE(next, nullptr) << "Craft goal still present for remaining units";
			EXPECT_EQ(registry.remainingNeed(*world, next->id, assets::AssetRegistry::Get().getDefNameId("Stick"), NeedBasis::Stock), 2U)
			    << "store drained by the finished unit -> the next unit needs both again";
			EXPECT_EQ(next->status, GoalStatus::Blocked)
			    << "craft re-blocked, waiting on the next unit's materials";
			EXPECT_GE(registry.goalCount(GoalType::Haul), 1U)
			    << "provisioning rebuilt: a Haul exists to gather the next unit's materials";
		}
	}

	EXPECT_EQ(unitsCrafted, 3U) << "all three units crafted, no stall at 1/3";
	EXPECT_EQ(queue.getNextJob(), nullptr) << "the 3-unit job is fully complete";
	EXPECT_EQ(registry.goalCount(GoalType::Craft), 0U) << "no pending work -> craft hierarchy reaped";
}

// A harvestable input (something a tree yields) creates only a Harvest goal. The cut itself carries
// the material to the station, so no haul shows in the task list for it.
TEST_F(MultiSystemGoalTest, HarvestableInputCreatesHarvestNotHaul) {
	auto& assetReg = assets::AssetRegistry::Get();

	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	assetReg.registerTestDefinition(std::move(woodDef));

	// A harvestable that yields Wood makes Wood harvestable.
	assets::AssetDefinition treeDef;
	treeDef.defName = "TestTree";
	treeDef.label = "Test Tree";
	treeDef.capabilities.harvestable = assets::HarvestableCapability{};
	treeDef.capabilities.harvestable->yieldDefName = "Wood";
	assetReg.registerTestDefinition(std::move(treeDef));

	assets::RecipeDef woodRecipe;
	woodRecipe.defName = "WoodRecipe";
	woodRecipe.label = "Wood Recipe";
	woodRecipe.stationDefName = "";
	woodRecipe.workAmount = 100.0F;
	woodRecipe.inputs.push_back(assets::RecipeInput{.defName = "Wood", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(woodRecipe);

	// Resolution is memory-driven: a colonist must KNOW a harvestable source for the input to
	// resolve to a Harvest (otherwise it waits as NoSource). Give one a remembered TestTree.
	auto  colonist = world->createEntity();
	joinColony(*world, colonist);
	auto& mem = world->addComponent<Memory>(colonist);
	uint32_t treeId = assetReg.getDefNameId("TestTree");
	mem.rememberWorldEntity(fromLanding(2.0F, 2.0F), treeId, assetReg.getCapabilityMask(treeId));

	auto  station = createCraftingStation({0.0F, 0.0F}, "WoodRecipe");
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);

	EXPECT_EQ(registry.goalCount(GoalType::Craft), 1U) << "one craft goal for the station";
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 1U) << "harvestable input gets a Harvest goal";
	EXPECT_EQ(registry.goalCount(GoalType::Haul), 0U)
	    << "no fetch Haul: the cut carries itself in";
}

// Regression: leftover material sitting in ANOTHER station's store must NOT count as stock. An
// earlier pack scan viewed every Inventory, so a stack stranded in a second crafting station made
// the input resolve to a fetch Haul that can never source it (a craft's haul takes from a loose
// pile or a storage container), stranding the craft. It must still resolve to a Harvest of the
// known source.
TEST_F(MultiSystemGoalTest, LeftoverInOtherStationStoreDoesNotBlockHarvest) {
	auto& assetReg = assets::AssetRegistry::Get();

	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	assetReg.registerTestDefinition(std::move(woodDef));

	assets::AssetDefinition treeDef;
	treeDef.defName = "TestTree";
	treeDef.label = "Test Tree";
	treeDef.capabilities.harvestable = assets::HarvestableCapability{};
	treeDef.capabilities.harvestable->yieldDefName = "Wood";
	assetReg.registerTestDefinition(std::move(treeDef));

	assets::RecipeDef woodRecipe;
	woodRecipe.defName = "WoodRecipe";
	woodRecipe.label = "Wood Recipe";
	woodRecipe.stationDefName = "";
	woodRecipe.workAmount = 100.0F;
	woodRecipe.inputs.push_back(assets::RecipeInput{.defName = "Wood", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(woodRecipe);

	// A colonist who KNOWS a TestTree (so the input CAN resolve to a Harvest).
	auto	 colonist = world->createEntity();
	joinColony(*world, colonist);
	auto&	 mem = world->addComponent<Memory>(colonist);
	uint32_t treeId = assetReg.getDefNameId("TestTree");
	mem.rememberWorldEntity(fromLanding(2.0F, 2.0F), treeId, assetReg.getCapabilityMask(treeId));

	// A SECOND, unrelated crafting station holding leftover Wood in its store. This is the trap:
	// it is an Inventory-bearing entity, but it is not a colonist, so its store is not deliverable.
	auto  otherStation = createCraftingStation({50.0F, 50.0F}, ""); // no job
	auto& otherStore = world->addComponent<Inventory>(otherStation, Inventory::createForStorage());
	addItem(otherStore, "Wood", 5);

	// The station that actually needs Wood.
	createCraftingStation({0.0F, 0.0F}, "WoodRecipe");
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);

	EXPECT_EQ(registry.goalCount(GoalType::Craft), 1U) << "one craft goal for the working station";
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 1U)
	    << "input resolves to Harvest despite leftover Wood in another station's store";
	EXPECT_EQ(registry.goalCount(GoalType::Haul), 0U)
	    << "no fetch Haul: the other station's store is not carried/deliverable stock";
}

// With no colonist aware of any source, a craft input resolves to a NoSource Haul ("none found"),
// not a speculative workable goal.
TEST_F(MultiSystemGoalTest, UnknownSourceInputBecomesNoSource) {
	auto& assetReg = assets::AssetRegistry::Get();

	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	assetReg.registerTestDefinition(std::move(woodDef));

	assets::AssetDefinition treeDef;
	treeDef.defName = "TestTree";
	treeDef.label = "Test Tree";
	treeDef.capabilities.harvestable = assets::HarvestableCapability{};
	treeDef.capabilities.harvestable->yieldDefName = "Wood";
	assetReg.registerTestDefinition(std::move(treeDef));

	assets::RecipeDef woodRecipe;
	woodRecipe.defName = "WoodRecipe";
	woodRecipe.label = "Wood Recipe";
	woodRecipe.stationDefName = "";
	woodRecipe.workAmount = 100.0F;
	woodRecipe.inputs.push_back(assets::RecipeInput{.defName = "Wood", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(woodRecipe);

	auto  station = createCraftingStation({0.0F, 0.0F}, "WoodRecipe");
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);

	// Nobody knows a tree or stock, so the input waits as one NoSource Haul.
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U) << "no harvestable known -> no Harvest goal";
	ASSERT_EQ(registry.goalCount(GoalType::Haul), 1U) << "the input is one Haul need";
	const auto* craft = registry.getGoalByDestination(station);
	ASSERT_NE(craft, nullptr);
	const GoalTask* need = nullptr;
	for (const auto* child : registry.getChildGoals(craft->id)) {
		if (child->type == GoalType::Haul) {
			need = child;
			break;
		}
	}
	ASSERT_NE(need, nullptr);
	EXPECT_EQ(need->status, GoalStatus::NoSource) << "waiting: none found";
}

// A NoSource need flips to a Harvest the moment a colonist discovers a harvestable source.
TEST_F(MultiSystemGoalTest, NoSourceReresolvesToHarvestWhenSourceDiscovered) {
	auto& assetReg = assets::AssetRegistry::Get();

	assets::AssetDefinition woodDef;
	woodDef.defName = "Wood";
	woodDef.label = "Wood";
	woodDef.category = assets::ItemCategory::RawMaterial;
	woodDef.itemProperties = assets::ItemProperties{};
	woodDef.itemProperties->stackSize = 40;
	assetReg.registerTestDefinition(std::move(woodDef));

	assets::AssetDefinition treeDef;
	treeDef.defName = "TestTree";
	treeDef.label = "Test Tree";
	treeDef.capabilities.harvestable = assets::HarvestableCapability{};
	treeDef.capabilities.harvestable->yieldDefName = "Wood";
	assetReg.registerTestDefinition(std::move(treeDef));

	assets::RecipeDef woodRecipe;
	woodRecipe.defName = "WoodRecipe";
	woodRecipe.label = "Wood Recipe";
	woodRecipe.stationDefName = "";
	woodRecipe.workAmount = 100.0F;
	woodRecipe.inputs.push_back(assets::RecipeInput{.defName = "Wood", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(woodRecipe);

	auto  station = createCraftingStation({0.0F, 0.0F}, "WoodRecipe");
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);
	ASSERT_EQ(registry.goalCount(GoalType::Haul), 1U) << "starts as a NoSource Haul need";
	ASSERT_EQ(registry.goalCount(GoalType::Harvest), 0U);

	// A colonist discovers a tree.
	auto  colonist = world->createEntity();
	joinColony(*world, colonist);
	auto& mem = world->addComponent<Memory>(colonist);
	uint32_t treeId = assetReg.getDefNameId("TestTree");
	mem.rememberWorldEntity(fromLanding(2.0F, 2.0F), treeId, assetReg.getCapabilityMask(treeId));

	runUpdates(kPass); // re-resolution pass

	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 1U) << "NoSource need re-resolved to a Harvest";
	EXPECT_EQ(registry.goalCount(GoalType::Haul), 0U) << "the NoSource Haul was swapped out";
}

TEST_F(MultiSystemGoalTest, BothSystemsRunWithoutInterference) {
	// Create both a crafting station and a storage
	auto station = createCraftingStation({0.0F, 0.0F}, "TestRecipe");
	auto storage = createStorage({10.0F, 0.0F});

	// Run enough updates for both systems to cycle multiple times
	runUpdates(10 * kPass);

	auto& registry = GoalTaskRegistry::Get();

	// Check Craft goals (from CraftingGoalSystem)
	size_t craftGoals = registry.goalCount(GoalType::Craft);

	// Check Haul goals (from StorageGoalSystem)
	size_t haulGoals = registry.goalCount(GoalType::Haul);

	printf("[MultiSystem] After 10 passes: Craft=%zu, Haul=%zu, Total=%zu\n",
	       craftGoals, haulGoals, registry.goalCount());

	// Run more updates
	runUpdates(10 * kPass);

	size_t craftGoalsAfter = registry.goalCount(GoalType::Craft);
	size_t haulGoalsAfter = registry.goalCount(GoalType::Haul);

	printf("[MultiSystem] After 20 passes: Craft=%zu, Haul=%zu, Total=%zu\n",
	       craftGoalsAfter, haulGoalsAfter, registry.goalCount());

	// Goal counts should be stable
	EXPECT_EQ(craftGoalsAfter, craftGoals) << "Craft goal count changed!";
	EXPECT_GE(craftGoalsAfter, 1U) << "Should have craft goal";
}

// Recipe swap: when a station's next job changes to a different recipe, the old recipe's
// child Harvest/Haul goals are torn down and rebuilt to match the new recipe's inputs.
TEST_F(MultiSystemGoalTest, RecipeSwapRebuildsChildHierarchy) {
	auto& assetReg = assets::AssetRegistry::Get();

	// A second material so recipe B's inputs differ from recipe A's.
	assets::AssetDefinition fiberDef;
	fiberDef.defName = "PlantFiber";
	fiberDef.label = "Plant Fiber";
	fiberDef.category = assets::ItemCategory::RawMaterial;
	fiberDef.itemProperties = assets::ItemProperties{};
	fiberDef.itemProperties->stackSize = 10;
	assetReg.registerTestDefinition(std::move(fiberDef));

	assets::RecipeDef recipeA;
	recipeA.defName = "RecipeA";
	recipeA.label = "Recipe A";
	recipeA.stationDefName = "";
	recipeA.workAmount = 100.0F;
	recipeA.inputs.push_back(assets::RecipeInput{.defName = "Stick", .count = 2});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeA);

	assets::RecipeDef recipeB;
	recipeB.defName = "RecipeB";
	recipeB.label = "Recipe B";
	recipeB.stationDefName = "";
	recipeB.workAmount = 100.0F;
	recipeB.inputs.push_back(assets::RecipeInput{.defName = "PlantFiber", .count = 3});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeB);

	uint32_t stickId = assetReg.getDefNameId("Stick");
	uint32_t fiberId = assetReg.getDefNameId("PlantFiber");

	auto  station = createCraftingStation({0.0F, 0.0F}, "RecipeA");
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);

	const auto* craftA = registry.getGoalByDestination(station);
	ASSERT_NE(craftA, nullptr);
	uint64_t craftIdA = craftA->id;

	// Children should accept Stick (recipe A's input).
	{
		auto children = registry.getChildGoals(craftIdA);
		ASSERT_FALSE(children.empty());
		for (const auto* child : children) {
			ASSERT_FALSE(child->acceptedDefNameIds.empty());
			EXPECT_EQ(child->acceptedDefNameIds[0], stickId) << "Recipe A children should accept Stick";
		}
	}

	// Swap the queued job to recipe B (simulates job A finishing, job B becoming next).
	auto* queue = world->getComponent<WorkQueue>(station);
	ASSERT_NE(queue, nullptr);
	queue->jobs.clear();
	queue->addJob("RecipeB", 1);

	runUpdates(kPass);

	const auto* craftB = registry.getGoalByDestination(station);
	ASSERT_NE(craftB, nullptr);

	// Children must now match recipe B (accept PlantFiber, not Stick).
	auto childrenB = registry.getChildGoals(craftB->id);
	ASSERT_FALSE(childrenB.empty());
	for (const auto* child : childrenB) {
		ASSERT_FALSE(child->acceptedDefNameIds.empty());
		EXPECT_EQ(child->acceptedDefNameIds[0], fiberId) << "After swap, children should accept PlantFiber";
		EXPECT_NE(child->acceptedDefNameIds[0], stickId) << "Stale Stick children must be gone";
	}

	// The need is recipe B's (3 PlantFiber), and the craft is Blocked again.
	EXPECT_EQ(registry.remainingNeed(*world, craftB->id, fiberId, NeedBasis::Stock), 3U);
	EXPECT_EQ(craftB->status, GoalStatus::Blocked);
}

TEST_F(MultiSystemGoalTest, GoalOwnershipIsSetCorrectly) {
	// Create crafting station with recipe that has inputs (creates child goals)
	assets::RecipeDef recipeWithInputs;
	recipeWithInputs.defName = "OwnershipTestRecipe";
	recipeWithInputs.label = "Ownership Test Recipe";
	recipeWithInputs.stationDefName = "";
	recipeWithInputs.workAmount = 100.0F;
	recipeWithInputs.inputs.push_back(assets::RecipeInput{
	    .defName = "Stick",
	    .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipeWithInputs);

	auto station = createCraftingStation({0.0F, 0.0F}, "OwnershipTestRecipe");
	auto storage = createStorage({10.0F, 0.0F});

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();

	// Verify CraftingGoalSystem goals have correct owner
	size_t craftingOwnedGoals = registry.goalCount(GoalOwner::CraftingGoalSystem);
	EXPECT_GE(craftingOwnedGoals, 2U) << "CraftingGoalSystem should own Craft + child Haul goals";

	// Verify StorageGoalSystem goals have correct owner
	size_t storageOwnedGoals = registry.goalCount(GoalOwner::StorageGoalSystem);
	EXPECT_GE(storageOwnedGoals, 1U) << "StorageGoalSystem should own storage Haul goal";

	// Verify ownership separation - getGoalsByOwner returns only owned goals
	auto craftingGoals = registry.getGoalsByOwner(GoalOwner::CraftingGoalSystem);
	auto storageGoals = registry.getGoalsByOwner(GoalOwner::StorageGoalSystem);

	for (const auto* goal : craftingGoals) {
		EXPECT_EQ(goal->owner, GoalOwner::CraftingGoalSystem);
	}

	for (const auto* goal : storageGoals) {
		EXPECT_EQ(goal->owner, GoalOwner::StorageGoalSystem);
	}

	printf("[Ownership] CraftingGoalSystem owns %zu goals, StorageGoalSystem owns %zu goals\n",
	       craftingOwnedGoals, storageOwnedGoals);
}

// =============================================================================
// Storage stocking: an unfilled minAmount drives chopping (Task B)
// =============================================================================

namespace {
	// Register Wood + a TestTree that yields Wood. Returns the Wood defNameId.
	uint32_t registerWoodAndTree() {
		auto& assetReg = assets::AssetRegistry::Get();

		assets::AssetDefinition woodDef;
		woodDef.defName = "Wood";
		woodDef.label = "Wood";
		woodDef.category = assets::ItemCategory::RawMaterial;
		woodDef.capabilities.carryable = assets::CarryableCapability{6};
		woodDef.itemProperties = assets::ItemProperties{};
		woodDef.itemProperties->stackSize = 40;
		woodDef.itemProperties->massKg = 1.0F;
		assetReg.registerTestDefinition(std::move(woodDef));

		assets::AssetDefinition treeDef;
		treeDef.defName = "TestTree";
		treeDef.label = "Test Tree";
		treeDef.capabilities.harvestable = assets::HarvestableCapability{};
		treeDef.capabilities.harvestable->yieldDefName = "Wood";
		assetReg.registerTestDefinition(std::move(treeDef));

		return assetReg.getDefNameId("Wood");
	}

	// A colonist who remembers a TestTree at the given spot (so a Wood source is "known").
	void giveColonistKnownTree(World& world, glm::vec2 treePos) {
		auto&	 assetReg = assets::AssetRegistry::Get();
		auto	 colonist = world.createEntity();
		joinColony(world, colonist);
		auto&	 mem = world.addComponent<Memory>(colonist);
		uint32_t treeId = assetReg.getDefNameId("TestTree");
		mem.rememberWorldEntity(kLanding + treePos, treeId, assetReg.getCapabilityMask(treeId));
	}

	// A storage with a SPECIFIC-item rule: keep at least `minAmount` of `defName`.
	EntityID createStorageWithMin(World& world, glm::vec2 pos, const std::string& defName,
								  assets::ItemCategory category, uint32_t minAmount) {
		auto entity = world.createEntity();
		ecs::setPosition(world, entity, kLanding + pos);
		world.addComponent<Inventory>(entity, Inventory::createForStorage());
		auto& config = world.addComponent<StorageConfiguration>(entity);
		config.setRule(StorageRule{
		    .defName = defName,
		    .category = category,
		    .priority = StoragePriority::Medium,
		    .minAmount = minAmount,
		    .maxAmount = 0});
		return entity;
	}
} // namespace

// A specific-item rule whose minAmount exceeds the storage container's current count emits a stocking Harvest
// (yield = that item) when a colonist knows a harvestable source. Net chain start: shortfall -> chop.
TEST_F(MultiSystemGoalTest, SpecificItemMinAmountDrivesHarvestWhenSourceKnown) {
	registerWoodAndTree();
	giveColonistKnownTree(*world, {5.0F, 5.0F});
	auto storage = createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);

	runUpdates(kPass);

	auto&		registry = GoalTaskRegistry::Get();
	const auto* umbrella = registry.getGoalByDestination(storage);
	ASSERT_NE(umbrella, nullptr);
	EXPECT_EQ(umbrella->type, GoalType::Haul) << "storage umbrella is its Haul goal";

	// Exactly one stocking Harvest child for Wood, owned by StorageGoalSystem. It only marks that
	// cutting is open; the umbrella's remaining need toward the minimum says how much.
	auto children = registry.getChildGoals(umbrella->id);
	int	 harvestChildren = 0;
	for (const auto* c : children) {
		if (c->type == GoalType::Harvest) {
			harvestChildren++;
			EXPECT_EQ(c->owner, GoalOwner::StorageGoalSystem);
			EXPECT_EQ(c->yieldDefNameId, assets::AssetRegistry::Get().getDefNameId("Wood"));
		}
	}
	EXPECT_EQ(harvestChildren, 1) << "one stocking Harvest for the Wood shortfall";
	EXPECT_EQ(registry.remainingNeed(*world, umbrella->id, assets::AssetRegistry::Get().getDefNameId("Wood"), NeedBasis::Harvest), 10U);
}

// No harvestable source known -> no stocking Harvest. The storage container just waits for items to be hauled in
// (it still has its normal slot-based Haul umbrella), exactly as before.
TEST_F(MultiSystemGoalTest, MinAmountDoesNotDriveHarvestWithoutKnownSource) {
	registerWoodAndTree();
	// No colonist memory of any tree.
	auto storage = createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U)
	    << "no known Wood source -> no stocking harvest";
	EXPECT_GE(registry.goalCount(GoalOwner::StorageGoalSystem), 1U) << "umbrella Haul still exists";
}

// A category's minimum is cut for with whatever of it can be cut, a goal for each: one that waits on a tool only while
// nothing else can be, or while it is short of a minimum of its own.
TEST_F(MultiSystemGoalTest, ACategorysMinimumDrivesACutForEachYield) {
	registerWoodAndTree();
	auto& assetReg = assets::AssetRegistry::Get();
	for (const auto& [yield, source, tool] :
		 {std::array{"Reed", "ReedBed", ""}, std::array{"Resin", "Pine", "Axe"}, std::array{"Bread", "BreadTree", ""}}) {
		assets::AssetDefinition item;
		item.defName = item.label = yield;
		item.category = std::string_view(yield) == "Bread" ? assets::ItemCategory::Food : assets::ItemCategory::RawMaterial;
		item.capabilities.carryable = assets::CarryableCapability{6};
		item.itemProperties = assets::ItemProperties{};
		item.itemProperties->stackSize = 40;
		assetReg.registerTestDefinition(std::move(item));
		assets::AssetDefinition plant;
		plant.defName = plant.label = source;
		plant.capabilities.harvestable = assets::HarvestableCapability{};
		plant.capabilities.harvestable->yieldDefName = yield;
		plant.capabilities.harvestable->requiredToolType = tool;
		assetReg.registerTestDefinition(std::move(plant));
	}
	const auto colonist = world->createEntity();
	joinColony(*world, colonist);
	world->addComponent<Memory>(colonist);
	world->addComponent<Inventory>(colonist, Inventory::createForColonist());
	const auto knows = [&](std::initializer_list<const char*> sources) {
		auto& memory = *world->getComponent<Memory>(colonist);
		memory.clear();
		float across = 0.0F;
		for (const char* source : sources) {
			const uint32_t id = assetReg.getDefNameId(source);
			memory.rememberWorldEntity(fromLanding(5.0F, across += 2.0F), id, assetReg.getCapabilityMask(id));
		}
	};

	auto  storage = world->createEntity();
	ecs::setPosition(*world, storage, fromLanding(0.0F, 0.0F));
	world->addComponent<Inventory>(storage, Inventory::createForStorage());
	auto& config = world->addComponent<StorageConfiguration>(storage);
	config.takeCategory(assets::ItemCategory::RawMaterial);
	config.setRule(StorageRule{
	    .defName = "*",
	    .category = assets::ItemCategory::RawMaterial,
	    .priority = StoragePriority::Medium,
	    .minAmount = 10,
	    .maxAmount = 0});

	const auto cuts = [&] {
		runUpdates(kPass);
		std::set<std::string> yields;
		std::size_t			  goals = 0;
		for (const GoalTask* goal : GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest)) {
			yields.insert(assetReg.getDefName(goal->yieldDefNameId));
			++goals;
		}
		EXPECT_EQ(goals, yields.size()) << "one goal for each";
		return yields;
	};
	using Yields = std::set<std::string>;
	EXPECT_EQ(cuts(), Yields{});
	knows({"TestTree", "ReedBed", "Pine", "BreadTree"});
	EXPECT_EQ(cuts(), (Yields{"Reed", "Wood"})) << "not the one that waits on an axe, nor another category's";
	knows({"Pine"});
	EXPECT_EQ(cuts(), Yields{"Resin"}) << "nothing else can be cut";
	knows({"TestTree", "Pine"});
	EXPECT_EQ(cuts(), Yields{"Wood"});

	auto& rules = *world->getComponent<StorageConfiguration>(storage);
	rules.setRule(StorageRule{.defName = "Resin", .category = assets::ItemCategory::RawMaterial, .minAmount = 2});
	EXPECT_EQ(cuts(), (Yields{"Resin", "Wood"})) << "short of its own minimum";
	rules.refuseItem("Resin", assets::ItemCategory::RawMaterial);
	rules.refuseItem("Wood", assets::ItemCategory::RawMaterial);
	EXPECT_EQ(cuts(), Yields{});
	rules.takeItem("Wood", assets::ItemCategory::RawMaterial);
	EXPECT_EQ(cuts(), Yields{"Wood"});

	addItem(*world->getComponent<Inventory>(storage), "Reed", 10);
	EXPECT_EQ(cuts(), Yields{}) << "ten of anything meet it";
}

// What a category is short of is asked of storage by name: each kind of it another shared storage container holds, and none
// once the total is met.
TEST_F(MultiSystemGoalTest, ACategoryShortOfItsMinimumAsksForWhatOtherStorageHolds) {
	registerWoodAndTree();
	const auto	   wood = assets::AssetRegistry::Get().getDefNameId("Wood");
	const EntityID giver = createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 0);
	addItem(*world->getComponent<Inventory>(giver), "Wood", 12);
	const EntityID taker = createStorageWithMin(*world, {8.0F, 0.0F}, "Stick", assets::ItemCategory::RawMaterial, 0);
	auto&		   rules = *world->getComponent<StorageConfiguration>(taker);
	rules.takeCategory(assets::ItemCategory::RawMaterial);
	const auto asked = [&] {
		runUpdates(kPass);
		return std::ranges::count(GoalTaskRegistry::Get().getGoalByDestination(taker)->acceptedDefNameIds, wood);
	};
	EXPECT_EQ(asked(), 0) << "no minimum";
	rules.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .minAmount = 5});
	EXPECT_EQ(asked(), 1);
	addItem(*world->getComponent<Inventory>(taker), "Wood", 5);
	EXPECT_EQ(asked(), 0) << "at its minimum";
}

TEST_F(MultiSystemGoalTest, AContainerOrderedApartAsksForNothingUntilItIsTakenBack) {
	const EntityID container = createStorage({0.0F, 0.0F});
	auto&		   registry = GoalTaskRegistry::Get();
	runUpdates(StorageGoalSystem::updateFrameInterval);
	ASSERT_NE(registry.getGoalByDestination(container), nullptr);
	world->addComponent<StructureBlueprint>(container, StructureBlueprint{}).demolishing = true;
	runUpdates(StorageGoalSystem::updateFrameInterval);
	EXPECT_EQ(registry.goalCount(), 0U);

	GoalTask deconstruct;
	deconstruct.type = GoalType::Deconstruct;
	deconstruct.owner = GoalOwner::ConstructionGoalSystem;
	deconstruct.destinationEntity = container;
	deconstruct.destinationPosition = kLanding;
	const uint64_t deconstructId = registry.createGoal(std::move(deconstruct));
	runUpdates(StorageGoalSystem::updateFrameInterval);
	ASSERT_NE(registry.getGoal(deconstructId), nullptr) << "another system's goal";
	EXPECT_EQ(registry.getGoal(deconstructId)->type, GoalType::Deconstruct);
	EXPECT_EQ(registry.goalCount(), 1U);

	registry.removeGoal(deconstructId);
	world->removeComponent<StructureBlueprint>(container);
	runUpdates(StorageGoalSystem::updateFrameInterval);
	EXPECT_NE(registry.getGoalByDestination(container), nullptr);
}

// Once the storage container already holds at least minAmount, no stocking Harvest is emitted.
TEST_F(MultiSystemGoalTest, MetMinimumEmitsNoHarvest) {
	registerWoodAndTree();
	giveColonistKnownTree(*world, {5.0F, 5.0F});
	auto storage = createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);
	// Pre-stock the storage container to its minimum.
	addItem(*world->getComponent<Inventory>(storage), "Wood", 10);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U) << "minimum already met -> no chopping";
}

// Retire (a): an existing stocking Harvest is REMOVED once the storage container reaches minAmount by other means
// (e.g. material hauled in), and is not re-emitted. Without retirement the stale Harvest would
// persist and the AI would keep re-selecting it -- a job that never reaches a terminal state.
TEST_F(MultiSystemGoalTest, StockingHarvestRetiresWhenStorageContainerReachesMinimum) {
	registerWoodAndTree();
	giveColonistKnownTree(*world, {5.0F, 5.0F});
	auto storage = createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	ASSERT_EQ(registry.goalCount(GoalType::Harvest), 1U) << "shortfall drives a stocking Harvest";

	// The storage container fills to its minimum by other means (a hauled-in delivery, simulated directly).
	addItem(*world->getComponent<Inventory>(storage), "Wood", 10);

	runUpdates(kPass); // reconcile pass sees the met minimum

	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U)
	    << "stocking Harvest retired once the storage container holds >= minAmount";

	// Stays retired across further ticks (no re-emit).
	runUpdates(2 * kPass);
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U) << "retired Harvest is not re-emitted";
}

// Retire (b): an existing stocking Harvest is REMOVED when no colony-known harvestable source for
// its yield remains (the source vanished / was forgotten), and is not re-emitted.
// A storage container that fills up keeps its umbrella: goods on their way toward it keep counting, and its id is the
// same once room returns.
TEST_F(MultiSystemGoalTest, AFullStorageContainerKeepsItsUmbrella) {
	auto& registry = GoalTaskRegistry::Get();
	auto  container = world->createEntity();
	ecs::setPosition(*world, container, fromLanding(0.0F, 0.0F));
	auto store = Inventory::createForStorage();
	store.maxCapacity = 1;
	world->addComponent<Inventory>(container, std::move(store));
	StorageConfiguration config;
	config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::RawMaterial});
	world->addComponent<StorageConfiguration>(container, std::move(config));

	runUpdates(kPass);
	const GoalTask* umbrella = registry.getGoalByDestination(container);
	ASSERT_NE(umbrella, nullptr);
	const uint64_t umbrellaId = umbrella->id;

	auto& inventory = *world->getComponent<Inventory>(container);
	addItem(inventory, "Stick", inventory.addableCount("Stick"));
	ASSERT_EQ(inventory.addableCount("Stick"), 0U);
	runUpdates(kPass);
	ASSERT_NE(registry.getGoalByDestination(container), nullptr) << "full, it keeps its umbrella";
	EXPECT_EQ(registry.getGoalByDestination(container)->id, umbrellaId);
	EXPECT_EQ(registry.remainingNeed(*world, umbrellaId, assets::AssetRegistry::Get().getDefNameId("Stick"), NeedBasis::Stock), 0U)
		<< "and wants nothing";

	removeItem(inventory, "Stick", 5);
	runUpdates(kPass);
	ASSERT_NE(registry.getGoalByDestination(container), nullptr);
	EXPECT_EQ(registry.getGoalByDestination(container)->id, umbrellaId) << "the same root once room returns";
}

TEST_F(MultiSystemGoalTest, StockingHarvestRetiresWhenSourceVanishes) {
	registerWoodAndTree();

	// Inline the colonist so we can vanish its knowledge of the tree later.
	auto&	 assetReg = assets::AssetRegistry::Get();
	auto	 colonist = world->createEntity();
	joinColony(*world, colonist);
	auto&	 mem = world->addComponent<Memory>(colonist);
	uint32_t treeId = assetReg.getDefNameId("TestTree");
	mem.rememberWorldEntity(fromLanding(5.0F, 5.0F), treeId, assetReg.getCapabilityMask(treeId));

	createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);

	runUpdates(kPass);

	auto& registry = GoalTaskRegistry::Get();
	ASSERT_EQ(registry.goalCount(GoalType::Harvest), 1U) << "a known source drives a stocking Harvest";

	// The only colony source for Wood disappears (tree felled / forgotten).
	world->getComponent<Memory>(colonist)->clear();

	runUpdates(kPass); // reconcile pass sees the vanished source

	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U)
	    << "stocking Harvest retired when its source is no longer known";

	runUpdates(2 * kPass);
	EXPECT_EQ(registry.goalCount(GoalType::Harvest), 0U) << "retired Harvest is not re-emitted";
}

// A cut nobody could have the tool for stays open and Available, so a colonist who could is offered it at his next
// decision; what it waits on is the colony's harvest's to say.
TEST_F(MultiSystemGoalTest, ACutNobodyCouldHaveTheToolForStaysOpen) {
	registerWoodAndTree();
	auto&					assetReg = assets::AssetRegistry::Get();
	assets::AssetDefinition axeTree;
	axeTree.defName = "TestAxeTree";
	axeTree.capabilities.harvestable = assets::HarvestableCapability{};
	axeTree.capabilities.harvestable->yieldDefName = "Wood";
	axeTree.capabilities.harvestable->requiredToolType = "Axe";
	assetReg.registerTestDefinition(std::move(axeTree));
	assets::AssetDefinition axe;
	axe.defName = "TestAxe";
	axe.toolType = "Axe";
	axe.category = assets::ItemCategory::Tool;
	axe.itemProperties = assets::ItemProperties{};
	assetReg.registerTestDefinition(std::move(axe));
	assets::RecipeDef woodRecipe;
	woodRecipe.defName = "WoodRecipe";
	woodRecipe.workAmount = 100.0F;
	woodRecipe.inputs.push_back(assets::RecipeInput{.defName = "Wood", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(woodRecipe);

	const auto member = [&] {
		const auto human = world->createEntity();
		joinColony(*world, human);
		world->addComponent<Memory>(human);
		world->addComponent<Inventory>(human, Inventory::createForColonist());
		return human;
	};
	const auto	   knowsTree = member();
	const auto	   holdsAxe = member();
	const uint32_t treeId = assetReg.getDefNameId("TestAxeTree");
	world->getComponent<Memory>(knowsTree)->rememberWorldEntity(fromLanding(5.0F, 5.0F), treeId, assetReg.getCapabilityMask(treeId));

	createStorageWithMin(*world, {0.0F, 0.0F}, "Wood", assets::ItemCategory::RawMaterial, 10);
	createCraftingStation({9.0F, 0.0F}, "WoodRecipe");
	const auto expectBothCutsWaitOn = [&](const std::string& tool, const char* why) {
		runUpdates(kPass);
		EXPECT_EQ(collectColonyHarvest(*world, assetReg).missingToolFor(assetReg.getDefNameId("Wood")), tool) << why;
		const auto cuts = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Harvest);
		EXPECT_EQ(cuts.size(), 2U) << "the storage container's and the station's: " << why;
		for (const GoalTask* cut : cuts) {
			EXPECT_EQ(cut->status, GoalStatus::Available) << why;
		}
	};
	addItem(*world, *world->getComponent<Inventory>(holdsAxe), "TestAxe", 1);
	expectBothCutsWaitOn("Axe", "the axe is the other's, who knows no tree");

	addItem(*world, *world->getComponent<Inventory>(knowsTree), "TestAxe", 1);
	expectBothCutsWaitOn("", "the one who knows the tree has his own");

	spend(*world, world->getComponent<Inventory>(knowsTree)->removeItem("TestAxe", 1));
	expectBothCutsWaitOn("Axe", "he has it no more");
}

// =============================================================================
// Goal Hierarchy & Lifecycle Tests (registry semantics)
// =============================================================================

class GoalHierarchyTest : public ::testing::Test {
  protected:
	void SetUp() override { GoalTaskRegistry::Get().clear(); }
	void TearDown() override { GoalTaskRegistry::Get().clear(); }

	/// Build a Craft goal with a child Harvest and a child Haul that depends on the Harvest.
	/// Returns the three goal IDs.
	struct Hierarchy {
		uint64_t craftId;
		uint64_t harvestId;
		uint64_t haulId;
	};

	Hierarchy buildCraftHierarchy(EntityID station) {
		auto& registry = GoalTaskRegistry::Get();

		GoalTask craft;
		craft.destinationPosition = world::test::origin();
		craft.type = GoalType::Craft;
		craft.owner = GoalOwner::CraftingGoalSystem;
		craft.destinationEntity = station;
		craft.destinationPosition = kLanding;
		craft.status = GoalStatus::Blocked;
		uint64_t craftId = registry.createGoal(std::move(craft));

		GoalTask harvest;
		harvest.destinationPosition = world::test::origin();
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::CraftingGoalSystem;
		harvest.destinationEntity = station;
		harvest.destinationPosition = kLanding;
		harvest.parentGoalId = craftId;
		harvest.status = GoalStatus::Available;
		uint64_t harvestId = registry.createGoal(std::move(harvest));

		GoalTask haul;
		haul.destinationPosition = world::test::origin();
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::CraftingGoalSystem;
		haul.destinationEntity = station;
		haul.destinationPosition = kLanding;
		haul.parentGoalId = craftId;
		haul.status = GoalStatus::Available;
		uint64_t haulId = registry.createGoal(std::move(haul));

		return {craftId, harvestId, haulId};
	}
};

// (a) Cancel cascade: removing a Craft goal removes all child Haul/Harvest goals
TEST_F(GoalHierarchyTest, RemoveGoalWithChildrenCascades) {
	auto& registry = GoalTaskRegistry::Get();
	auto  h = buildCraftHierarchy(static_cast<EntityID>(42));

	ASSERT_EQ(registry.goalCount(), 3U);
	ASSERT_EQ(registry.getChildGoals(h.craftId).size(), 2U);

	registry.removeGoalWithChildren(h.craftId);

	EXPECT_EQ(registry.goalCount(), 0U) << "Craft + both children should be gone";
	EXPECT_EQ(registry.getGoal(h.craftId), nullptr);
	EXPECT_EQ(registry.getGoal(h.harvestId), nullptr);
	EXPECT_EQ(registry.getGoal(h.haulId), nullptr);
}

// (a') The WorkQueue-job-removed path in CraftingGoalSystem reaps children too
TEST_F(CraftingGoalSystemTest, JobRemovedReapsChildGoals) {
	// Recipe with an input creates a Craft + child Haul hierarchy
	assets::RecipeDef recipe;
	recipe.defName = "ReapRecipe";
	recipe.label = "Reap Recipe";
	recipe.stationDefName = "";
	recipe.workAmount = 100.0F;
	assets::AssetRegistry::Get().clearDefinitions();
	assets::AssetDefinition stickDef;
	stickDef.defName = "Stick";
	stickDef.label = "Stick";
	stickDef.category = assets::ItemCategory::RawMaterial;
	stickDef.itemProperties = assets::ItemProperties{};
	stickDef.itemProperties->stackSize = 10;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(stickDef));
	recipe.inputs.push_back(assets::RecipeInput{.defName = "Stick", .count = 1});
	assets::RecipeRegistry::Get().registerTestRecipe(recipe);

	auto  station = createCraftingStation({0.0F, 0.0F}, "ReapRecipe", 1);
	auto& registry = GoalTaskRegistry::Get();

	runUpdates(kPass);
	ASSERT_GE(registry.goalCount(), 2U) << "Craft + child Haul should exist";

	// Remove the job; the system should reap the whole hierarchy
	auto* queue = world->getComponent<WorkQueue>(station);
	ASSERT_NE(queue, nullptr);
	queue->jobs.clear();

	runUpdates(kPass);

	EXPECT_EQ(registry.goalCount(), 0U) << "All goals reaped when job removed";

	assets::AssetRegistry::Get().clearDefinitions();
}

} // namespace ecs::test
