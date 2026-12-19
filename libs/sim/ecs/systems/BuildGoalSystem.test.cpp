#include "BuildGoalSystem.h"
#include "StorageGoalSystem.h"

#include "../GoalTaskRegistry.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Packaged.h"
#include "../components/StorageConfiguration.h"
#include "../components/Transform.h"

#include <gtest/gtest.h>

#include <ecs/EntityPosition.h>
#include <memory>
#include <optional>
#include <vector>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;

namespace ecs {

	// Both systems that put a goal on a storage container run together on real configured storage containers, so each
	// one's handling of the other's goal is what the tests see.
	class StorageContainerGoalOwnershipTest : public ::testing::Test {
	  protected:
		static constexpr int kFramesUntilBothPolled = 200;
		static constexpr int kStableFrames = 600;

		void SetUp() override {
			GoalTaskRegistry::Get().clear();
			world = std::make_unique<World>();
			world->registerSystem<StorageGoalSystem>();
			world->registerSystem<BuildGoalSystem>();
		}

		void TearDown() override {
			GoalTaskRegistry::Get().clear();
			world.reset();
		}

		EntityID installedStorageContainer(StorageConfiguration config) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, fromLanding(2.0F, 2.0F));
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			world->addComponent<StorageConfiguration>(container, std::move(config));
			return container;
		}

		// A crafted storage container in its crate (PlacementSystem::spawnCrate): its default rules, packaged, with no target
		// until the player places it, which gives it one.
		EntityID craftedStorageContainer(std::optional<glm::vec2> target) {
			const EntityID container = installedStorageContainer(StorageConfiguration::createDefault(assets::StorageCapability{}));
			world->addComponent<Packaged>(container, Packaged{test::pointFromLanding(target), false});
			return container;
		}

		// What handleMoveFurniture does to an installed storage container that already has its storage umbrella.
		EntityID movedStorageContainer(std::optional<glm::vec2> target) {
			const EntityID container = installedStorageContainer(StorageConfiguration::createDefault(assets::StorageCapability{}));
			runFrames(kFramesUntilBothPolled);
			const GoalTask* umbrella = GoalTaskRegistry::Get().getGoalByDestination(container);
			EXPECT_NE(umbrella, nullptr) << "an installed storage container with rules has its storage umbrella before the move";
			world->addComponent<Packaged>(container, Packaged{test::pointFromLanding(target), false});
			return container;
		}

		void runFrames(int count) {
			for (int frame = 0; frame < count; ++frame) {
				world->update(0.016F);
			}
		}

		static std::vector<const GoalTask*> goalsOn(EntityID container) {
			std::vector<const GoalTask*> found;
			for (GoalOwner owner : {GoalOwner::StorageGoalSystem,
									GoalOwner::CraftingGoalSystem,
									GoalOwner::BuildGoalSystem,
									GoalOwner::ConstructionGoalSystem}) {
				for (const GoalTask* goal : GoalTaskRegistry::Get().getGoalsByOwner(owner)) {
					if (goal->destinationEntity == container) {
						found.push_back(goal);
					}
				}
			}
			return found;
		}

		// Runs until the storage container's only goal is BuildGoalSystem's placement goal, and returns its id (0 if it never was).
		uint64_t placementGoalOnceUp(EntityID container) {
			for (int frame = 0; frame < kFramesUntilBothPolled; ++frame) {
				world->update(0.016F);
				const auto goals = goalsOn(container);
				if (goals.size() == 1 && goals.front()->type == GoalType::PlacePackaged) {
					return goals.front()->id;
				}
			}
			return 0;
		}

		// Over kStableFrames the storage container keeps exactly the one placement goal, under the same id, with nothing written into it.
		void expectPlacementGoalHolds(EntityID container, uint64_t goalId) {
			for (int frame = 0; frame < kStableFrames; ++frame) {
				world->update(0.016F);
				const auto goals = goalsOn(container);
				ASSERT_EQ(goals.size(), 1U) << "frame " << frame;
				const GoalTask& goal = *goals.front();
				ASSERT_EQ(goal.id, goalId) << "frame " << frame;
				ASSERT_EQ(goal.type, GoalType::PlacePackaged);
				ASSERT_EQ(goal.owner, GoalOwner::BuildGoalSystem);
				ASSERT_TRUE(goal.acceptedDefNameIds.empty()) << "frame " << frame;
				ASSERT_TRUE(goal.acceptedCategories.empty()) << "frame " << frame;
			}
		}

		std::unique_ptr<World> world;
	};

	TEST_F(StorageContainerGoalOwnershipTest, APackagedStorageContainerAwaitingItsSpotHasNoGoal) {
		const EntityID crafted = craftedStorageContainer(std::nullopt);
		const EntityID moved = movedStorageContainer(std::nullopt);

		runFrames(kFramesUntilBothPolled);

		EXPECT_TRUE(goalsOn(crafted).empty());
		EXPECT_TRUE(goalsOn(moved).empty()) << "the storage umbrella is retired while the storage container is packaged";
	}

	TEST_F(StorageContainerGoalOwnershipTest, APackagedStorageContainerWithASpotHoldsOnlyItsPlacementGoal) {
		const EntityID crafted = craftedStorageContainer(glm::vec2{6.0F, 2.0F});
		const EntityID moved = movedStorageContainer(glm::vec2{6.0F, 4.0F});

		const uint64_t craftedGoal = placementGoalOnceUp(crafted);
		const uint64_t movedGoal = placementGoalOnceUp(moved);
		ASSERT_NE(craftedGoal, 0U);
		ASSERT_NE(movedGoal, 0U) << "the placement goal follows the storage umbrella's retirement";

		expectPlacementGoalHolds(crafted, craftedGoal);
		expectPlacementGoalHolds(moved, movedGoal);
	}

	TEST_F(StorageContainerGoalOwnershipTest, AStorageContainerWithNoRulesKeepsItsPlacementGoal) {
		const EntityID container = installedStorageContainer(StorageConfiguration::createEmpty());
		world->addComponent<Packaged>(container, Packaged{fromLanding(6.0F, 2.0F), false});

		const uint64_t goal = placementGoalOnceUp(container);
		ASSERT_NE(goal, 0U);

		expectPlacementGoalHolds(container, goal);
	}

	TEST_F(StorageContainerGoalOwnershipTest, APlacedStorageContainerTradesItsPlacementGoalForAStorageUmbrella) {
		const EntityID container = craftedStorageContainer(glm::vec2{6.0F, 2.0F});
		ASSERT_NE(placementGoalOnceUp(container), 0U);

		world->removeComponent<Packaged>(container);
		runFrames(kFramesUntilBothPolled);

		const auto goals = goalsOn(container);
		ASSERT_EQ(goals.size(), 1U);
		EXPECT_EQ(goals.front()->type, GoalType::Haul);
		EXPECT_EQ(goals.front()->owner, GoalOwner::StorageGoalSystem);
		EXPECT_FALSE(goals.front()->parentGoalId.has_value());
	}

} // namespace ecs
