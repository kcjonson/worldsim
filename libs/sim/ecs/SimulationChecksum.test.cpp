#include "SimulationChecksum.h"

#include "ActionEntries.h"
#include "EntityPosition.h"
#include "GoalTaskRegistry.h"
#include "LandingPoints.test.h"
#include "ShippedConfig.test.h"
#include "TestPlanetClock.test.h"
#include "World.h"
#include "components/Inventory.h"
#include "components/Memory.h"
#include "components/Movement.h"
#include "components/NavPath.h"
#include "components/Needs.h"
#include "components/Task.h"
#include "components/WorkQueue.h"
#include "systems/ActionSystem.h"
#include "systems/TimeSystem.h"

#include <construction/ConstructionPoints.test.h>
#include <construction/ConstructionWorld.h>

#include <gtest/gtest.h>

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {
	namespace {

		using test::pointFromLanding;

		constexpr std::array<glm::vec2, 3> kPlaces{{{1.0F, 2.0F}, {-30.0F, 4.0F}, {250.0F, -90.0F}}};

		class SimulationChecksumTest : public ::testing::Test {
		  protected:
			void SetUp() override { GoalTaskRegistry::Get().clear(); }
			void TearDown() override { GoalTaskRegistry::Get().clear(); }

			/// Three movers and a floor, their components added in the order `filled` names them.
			void build(World& world, const std::array<std::size_t, 3>& filled) {
				world.registerSystem<TimeSystem>(testPlanetClock());
				world.registerSystem<ActionSystem>(actions, 7U);
				std::array<EntityID, 3> movers{};
				for (EntityID& mover : movers) {
					mover = world.createEntity();
				}
				for (const std::size_t index : filled) {
					const EntityID mover = movers[index];
					setPosition(world, mover, pointFromLanding(kPlaces[index]));
					world.addComponent<MovementTarget>(mover, MovementTarget{pointFromLanding({5.0F, 5.0F}), 2.0F, true});
					world.addComponent<NeedsComponent>(mover, testing::shippedNeeds());
					world.addComponent<Inventory>(mover, Inventory::createForColonist());
					world.addComponent<Task>(mover, Task{});
					Memory& memory = world.addComponent<Memory>(mover, Memory{.owner = mover});
					for (const std::size_t place : filled) {
						memory.rememberWorldEntity(pointFromLanding(kPlaces[place]), 3, 1);
						memory.rememberSegment(place + 1);
					}
				}
			}

			ActionEntries actions;
		};

		TEST_F(SimulationChecksumTest, StorageOrderIsNothingToIt) {
			World one;
			World other;
			build(one, {0, 1, 2});
			build(other, {2, 0, 1});
			EXPECT_TRUE(checksumOf(one, nullptr).partsUnlike(checksumOf(other, nullptr)).empty());
		}

		TEST_F(SimulationChecksumTest, EachChangeShowsInItsOwnPart) {
			World world;
			build(world, {0, 1, 2});
			construction::ConstructionWorld construction;
			EntityID						mover = kInvalidEntity;
			world.visitEach<Task>([&mover](EntityID entity, const Task& /*task*/) {
				mover = entity;
				return false;
			});
			const std::vector<std::pair<ChecksumPart, std::function<void()>>> changes = {
				{ChecksumPart::Clock, [&] { world.getSystem<TimeSystem>().setSpeed(GameSpeed::VeryFast); }},
				{ChecksumPart::Routes, [&] { world.getComponent<MovementTarget>(mover)->active = false; }},
				{ChecksumPart::Positions, [&] { setPosition(world, mover, pointFromLanding({1.001F, 2.0F})); }},
				{ChecksumPart::Memories, [&] { world.getComponent<Memory>(mover)->rememberWorldEntity(pointFromLanding({9.0F, 9.0F}), 3, 1); }},
				{ChecksumPart::Needs, [&] { world.getComponent<NeedsComponent>(mover)->get("hunger").value -= 0.001F; }},
				{ChecksumPart::Tasks, [&] { world.getComponent<Task>(mover)->state = TaskState::Arrived; }},
				{ChecksumPart::Inventories, [&] { world.getComponent<Inventory>(mover)->leftHand = ItemStack{.defName = "Berry", .quantity = 1}; }},
				{ChecksumPart::Goals, [&] { world.addComponent<WorkQueue>(mover, WorkQueue{}).addJob("Recipe_Test", 1, 0); }},
				{ChecksumPart::Construction,
				 [&] {
					 ASSERT_TRUE(construction.commitFoundation(construction::test::landingFrame(), {{0, 0}, {4000, 0}, {4000, 4000}, {0, 4000}}, "Wood")
									 .ok());
				 }},
			};
			SimulationChecksum before = checksumOf(world, &construction);
			for (const auto& [part, change] : changes) {
				change();
				const SimulationChecksum after = checksumOf(world, &construction);
				EXPECT_EQ(after.partsUnlike(before), std::vector{part}) << checksumPartName(part);
				before = after;
			}
		}

		TEST_F(SimulationChecksumTest, AGeneratorsSeedShows) {
			World one;
			World other;
			one.registerSystem<ActionSystem>(actions, 7U);
			other.registerSystem<ActionSystem>(actions, 8U);
			EXPECT_EQ(checksumOf(one, nullptr).partsUnlike(checksumOf(other, nullptr)), std::vector{ChecksumPart::Random});
		}

	} // namespace
} // namespace ecs
