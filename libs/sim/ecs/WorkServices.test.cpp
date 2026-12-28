#include "WorkServices.h"

#include "GoalTaskRegistry.h"
#include "components/Inventory.h"
#include "components/Task.h"
#include "systems/ChainClaims.h"

#include "assets/AssetRegistry.h"

#include "ItemCounts.test.h"

#include <gtest/gtest.h>
#include <ecs/LandingPoints.test.h>
#include <world/coordinates/WorldPointTestSupport.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

using namespace ecs;

namespace {

	class WorkServicesTest : public ::testing::Test {
	  protected:
		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			auto& registry = assets::AssetRegistry::Get();
			registry.registerTestDefinition(item("Wood", assets::ItemCategory::RawMaterial));
			registry.registerTestDefinition(item("Axe", assets::ItemCategory::Tool));
			woodId = registry.getDefNameId("Wood");
			axeId = registry.getDefNameId("Axe");
			GoalTask root;
			root.destinationPosition = kLanding;
			root.type = GoalType::Haul;
			root.status = GoalStatus::Available;
			rootId = GoalTaskRegistry::Get().createGoal(std::move(root));
		}

		void TearDown() override {
			GoalTaskRegistry::Get().clear();
			assets::AssetRegistry::Get().clearDefinitions();
		}

		static assets::AssetDefinition item(const char* name, assets::ItemCategory category) {
			assets::AssetDefinition definition;
			definition.defName = name;
			definition.label = name;
			definition.category = category;
			definition.itemProperties = assets::ItemProperties{};
			definition.itemProperties->stackSize = 40;
			return definition;
		}

		/// A task carrying `quantity` of `item` toward the root, as a delivery leg's claims name it.
		[[nodiscard]] Task carrying(uint32_t item, uint32_t quantity) const {
			Task task;
			EXPECT_TRUE(task.claims.push(Claim::inbound(kDestination, item, quantity)));
			EXPECT_TRUE(task.claims.push(Claim::inFlight(rootId, item, quantity)));
			return task;
		}

		static constexpr uint64_t kDestination = 77;
		uint32_t				  woodId = 0;
		uint32_t				  axeId = 0;
		uint64_t				  rootId = 0;
	};

} // namespace

// What a root still wants of him nets out his own cargo: nothing left to want, partly carried, and all of it carried.
TEST(WorkServicesAmountsTest, NetOfOwnCargo) {
	EXPECT_EQ(netOfOwnCargo(0, 3), 0U) << "zero remaining";
	EXPECT_EQ(netOfOwnCargo(10, 4), 6U) << "partly on the way";
	EXPECT_EQ(netOfOwnCargo(4, 4), 0U) << "his cargo covers it";
	EXPECT_EQ(netOfOwnCargo(4, 9), 0U) << "more carried than wanted";
}

// The for_goal amount is the smallest of its bounds; an unbounded term never caps it.
TEST(WorkServicesAmountsTest, ForGoalAmountIsTheSmallestBound) {
	EXPECT_EQ(forGoalAmount({.need = 7}), 7U);
	EXPECT_EQ(forGoalAmount({.need = 0, .source = 5, .carry = 5}), 0U) << "nothing wanted";
	EXPECT_EQ(forGoalAmount({.need = 7, .source = 3, .carry = 10}), 3U) << "a source with less than wanted";
	EXPECT_EQ(forGoalAmount({.need = 7, .source = 9, .carry = 0}), 0U) << "a full pack";
	EXPECT_EQ(forGoalAmount({.need = 7, .source = 9, .destination = 2, .carry = 10}), 2U) << "a storage container with little room";
}

// A carry-in delivers his cargo up to what the root wants, and toward a storage container up to its room, which is asked
// only while some is wanted.
TEST(WorkServicesAmountsTest, CarriedAmountAsksTheRoomOnlyWhileWanted) {
	int		   asked = 0;
	const auto room = [&](uint32_t units) {
		return [&asked, units] {
			++asked;
			return units;
		};
	};
	EXPECT_EQ(carriedAmount(5, 3, false, room(1)), 3U) << "capped by the root's want";
	EXPECT_EQ(asked, 0) << "a root that is no storage container has no room asked";
	EXPECT_EQ(carriedAmount(5, 8, true, room(2)), 2U) << "capped by the storage container's room";
	EXPECT_EQ(asked, 1);
	EXPECT_EQ(carriedAmount(2, 8, true, room(9)), 2U) << "capped by his cargo";
	EXPECT_EQ(asked, 2);
	EXPECT_EQ(carriedAmount(5, 0, true, room(2)), 0U) << "nothing wanted";
	EXPECT_EQ(asked, 2) << "the room was asked with nothing wanted";
}

// The legs rank: the chosen carry-in, the source that tops his trip up, anything else, and last a source another beats. A
// cut and a pile rank alike: what they cost tells them apart.
TEST(WorkServicesAmountsTest, GatheringRankOrdersTheLegs) {
	EXPECT_GT(gatheringRank(GatheringLeg::CarryIn, {.deliveryChosen = true}), gatheringRank(GatheringLeg::Pile, {.topsUp = true}));
	EXPECT_EQ(gatheringRank(GatheringLeg::CarryIn, {}), 0) << "a carry-in not yet chosen";
	EXPECT_GT(gatheringRank(GatheringLeg::CarryIn, {.addsNoMore = true}), 0) << "before the work it makes way for";
	EXPECT_GT(gatheringRank(GatheringLeg::CarryIn, {.deliveryChosen = true}), gatheringRank(GatheringLeg::CarryIn, {.addsNoMore = true}));
	for (const GatheringLeg source : {GatheringLeg::Cut, GatheringLeg::Pile}) {
		EXPECT_GT(gatheringRank(source, {.topsUp = true}), 0);
		EXPECT_EQ(gatheringRank(source, {}), 0) << "the cheapest source of a fresh trip";
		EXPECT_LT(gatheringRank(source, {.dearer = true}), 0);
	}
}

// A destination at the source is not tested again; one elsewhere is, and an unconnected one fails.
TEST(WorkServicesAmountsTest, DestinationReachTest) {
	int		   asked = 0;
	const auto unconnected = [&](world::WorldPoint) {
		++asked;
		return false;
	};
	EXPECT_TRUE(destinationReachable(fromLanding(4.0F, 0.0F), fromLanding(4.0F, 0.0F), unconnected));
	EXPECT_EQ(asked, 0) << "a destination at the source was tested";
	EXPECT_FALSE(destinationReachable(fromLanding(4.0F, 0.0F), fromLanding(4.3F, 0.0F), unconnected)) << "one a step from the source is tested";
	EXPECT_FALSE(destinationReachable(fromLanding(3000.0F, 0.0F), fromLanding(10.0F, 0.0F), unconnected));
	EXPECT_FALSE(destinationReachable(fromLanding(3000.0F, 0.0F), std::nullopt, unconnected)) << "an option with no first target";
	EXPECT_EQ(asked, 3);
	EXPECT_TRUE(destinationReachable(fromLanding(3000.0F, 0.0F), fromLanding(10.0F, 0.0F), [](world::WorldPoint) { return true; }));
}

// All he holds of an ordinary item is cargo toward any root; of a tool, only what his task's claims carry toward that root.
TEST_F(WorkServicesTest, CarriedTowardCountsHisOwnToolsOnlyAsClaimed) {
	World	  world;
	Inventory inventory;
	const auto& registry = assets::AssetRegistry::Get();
	EXPECT_EQ(carriedToward(world, Task{}, inventory, registry, rootId, woodId), 0U) << "nothing held";
	addItem(inventory, "Wood", 5);
	addItem(inventory, "Axe", 3);
	EXPECT_EQ(carriedToward(world, Task{}, inventory, registry, rootId, woodId), 5U);
	EXPECT_EQ(carriedToward(world, Task{}, inventory, registry, rootId, axeId), 0U) << "his own tools are his equipment";
	EXPECT_EQ(carriedToward(world, carrying(axeId, 2), inventory, registry, rootId, axeId), 2U);
	EXPECT_EQ(carriedToward(world, carrying(axeId, 2), inventory, registry, rootId + 1, axeId), 0U) << "carried toward another root";
}

// He gathers for a root while his work chain carries goods toward it, until he chooses to walk them in, to its own root,
// item, and destination.
TEST_F(WorkServicesTest, AChainChoosesItsDeliveryAsAHaulDoes) {
	Task task = carrying(woodId, 4);
	task.chain.depth = 1;
	task.chain.goal = {.rootGoalId = rootId, .item = woodId};
	task.chain.destination.identity = EntityKey{static_cast<EntityID>(kDestination)};
	EXPECT_FALSE(gathersFor(task, rootId, axeId)) << "another item";
	EXPECT_FALSE(gathersFor(Task{}, rootId, woodId)) << "carrying nothing toward it";
	EXPECT_TRUE(gathersFor(task, rootId, woodId));
	EXPECT_FALSE(deliveringTo(task, rootId, woodId)) << "not chosen yet";
	task.deliveryChosen = true;
	EXPECT_TRUE(deliveringTo(task, rootId, woodId));
	EXPECT_FALSE(deliveringTo(task, rootId, axeId)) << "another item";
	EXPECT_FALSE(deliveringTo(task, rootId + 1, woodId)) << "another root";
	EXPECT_FALSE(gathersFor(task, rootId, woodId));
	EXPECT_EQ(deliveryDestination(task), kDestination);
	EXPECT_EQ(deliveryDestination(Task{}), 0U) << "a task that delivers nothing";
}

// A chain's cargo is handed on under its instance, and its record is taken on only for the same root, item, and
// destination.
TEST_F(WorkServicesTest, AChainsCargoIsTakenOnOnlyForItsRootItemAndDestination) {
	Task chain = carrying(woodId, 4);
	chain.chain.depth = 1;
	chain.instanceId = 6;
	const std::optional<SuspendedWork> chained = handOverCargo(chain, rootId, woodId);
	ASSERT_TRUE(chained.has_value());
	EXPECT_EQ(chained->instanceId, 6U);

	Task holding;
	holding.load = {*chained};
	const ChainGoal goal{.rootGoalId = rootId, .item = woodId};
	EXPECT_EQ(recordToAdopt(holding, goal, static_cast<EntityID>(kDestination)), &holding.load[0]);
	EXPECT_EQ(recordToAdopt(holding, goal, static_cast<EntityID>(kDestination + 1)), nullptr) << "another destination";
	EXPECT_EQ(recordToAdopt(holding, {.rootGoalId = rootId, .item = axeId}, static_cast<EntityID>(kDestination)), nullptr) << "another item";
}
