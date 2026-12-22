#include "GlobalTaskAdapter.h"

#include "ColonistAdapter.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <ecs/ClaimIndex.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/ShippedConfig.test.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/DecisionTrace.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Needs.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/ChainWiring.test.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <ecs/TestPlanetClock.test.h>

namespace world_sim::adapters {

	// The panel's and the Known work tab's rows for a structure being torn down.
	class GlobalTaskAdapterTest : public ::testing::Test {
	  protected:
		void SetUp() override { ecs::GoalTaskRegistry::Get().clear(); }
		void TearDown() override { ecs::GoalTaskRegistry::Get().clear(); }

		/// A structure with `workDone` of `workTotal` left to tear down, and its Deconstruct goal.
		ecs::EntityID structure(float workDone) {
			const ecs::EntityID entity = world.createEntity();
			ecs::StructureBlueprint blueprint;
			blueprint.demolishing = true;
			blueprint.workTotal = 100.0F;
			blueprint.workDone = workDone;
			world.addComponent<ecs::StructureBlueprint>(entity, blueprint);
			ecs::GoalTask goal;
			goal.type = ecs::GoalType::Deconstruct;
			goal.owner = ecs::GoalOwner::ConstructionGoalSystem;
			goal.destinationEntity = entity;
			ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));
			return entity;
		}

		/// A colonist tearing `target` down on the shipped deconstruct chain, started as its option starts it.
		ecs::EntityID tearingDown(ecs::EntityID target, const char* name) {
			if (world.tryGetSystem<ecs::ActionSystem>() == nullptr) {
				world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
				world.registerSystem<ecs::ActionSystem>(ecs::testing::shippedActions(), 7U);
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

		std::vector<GlobalTaskDisplayData> panel() { return getGlobalTasks(world, claims, world::WorldPoint{}); }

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

		const auto known = getKnownTasks(world, claims, worker, world::WorldPoint{});
		ASSERT_EQ(known.size(), 1U) << "the tab lists it for the colonist tearing it down";
		EXPECT_EQ(known[0].status, "Deconstructing");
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
		world.registerSystem<ecs::AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get(), 7U);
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

	// A mark's goal is no row of the panel or the Known work tab, offered or not: a decision offers only the marks that could
	// be its pick, so which marks it offered says nothing about the rest. A mark shows on the map and in the marks view.
	TEST_F(GlobalTaskAdapterTest, AMarksGoalIsListedNeitherOnThePanelNorTheKnownWorkTab) {
		ecs::GoalTask goal;
		goal.type = ecs::GoalType::Marked;
		goal.owner = ecs::GoalOwner::MarkRegistry;
		goal.marked = ecs::MarkedThing{
			.key = ecs::placeKey(ecs::test::pointFromLanding(glm::vec2{3.0F, 0.0F}), 1U), .kind = ecs::testing::shippedEntries().findMark("chop")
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
		EXPECT_TRUE(getKnownTasks(world, claims, colonist, world::WorldPoint{}).empty());
	}

	// No colonist was offered the cut, so the row is there only to say what it waits on; no colonist's own tab lists it.
	TEST_F(GlobalTaskAdapterTest, AStockingCutNobodyHoldsTheToolForReadsBlocked) {
		ecs::GoalTask goal;
		goal.type = ecs::GoalType::Harvest;
		goal.owner = ecs::GoalOwner::StorageGoalSystem;
		goal.missingTool = "Axe";
		ecs::GoalTaskRegistry::Get().createGoal(std::move(goal));

		const auto rows = panel();
		ASSERT_EQ(rows.size(), 1U);
		EXPECT_EQ(rows[0].status, "Blocked: needs a tool");
		EXPECT_EQ(rows[0].statusDetail, "Axe");
		EXPECT_TRUE(rows[0].isBlocked);
		EXPECT_FALSE(rows[0].isUnassigned);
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
		// Both read "10m" though 0.8 m apart: the lower id goes first even at the larger distance.
		EXPECT_EQ(idsAfterSorting({row(2, 1, 10.1F), row(1, 1, 10.9F)}), (std::vector<uint64_t>{1, 2}));
	}

	TEST(SortTasksForDisplayTest, RowsReadingDifferentWholeMetresOrderByDistanceEvenWhenCloseTogether) {
		// 10.9 m reads "10m" and 11.1 m reads "11m", 0.2 m apart: distance beats id.
		EXPECT_EQ(idsAfterSorting({row(1, 1, 11.1F), row(2, 1, 10.9F)}), (std::vector<uint64_t>{2, 1}));
	}

	TEST(SortTasksForDisplayTest, AChainOfCloseDistancesSortsTheSameFromEveryInputOrder) {
		// Ids run against distance. 10.9 m and 10.2 m tie on id (both "10m"), then 11.0 m ("11m").
		const std::array<GlobalTaskDisplayData, 3> chain = {row(1, 1, 11.0F), row(2, 1, 10.9F), row(3, 1, 10.2F)};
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
