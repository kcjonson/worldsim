// The player's marks, end to end (colony-orders.md): MarkRegistry keeps a mark and its Marked goal, the shipped marked
// work cuts the thing, the cut completes the mark, a removed thing drops it, and a mark taken off stops the work.
// Movement is skipped: a colonist arrives the moment he takes a task.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "MarkSystem.h"
#include "ShippedPriorityConfig.test.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../MarkRegistry.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Task.h"

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/TestPlanetClock.test.h>

#include <assets/AssetRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kTree = "Flora_MarkTestTree";
		constexpr uint32_t	  kTestRngSeed = 42;

		class MarkedWorkTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();

				assets::AssetDefinition wood;
				wood.defName = "Wood";
				wood.label = "Wood";
				wood.handsRequired = 2;
				wood.category = assets::ItemCategory::RawMaterial;
				wood.itemProperties = assets::ItemProperties{};
				wood.itemProperties->stackSize = 40;
				wood.itemProperties->massKg = 2.5F;
				registry.registerTestDefinition(std::move(wood));

				assets::AssetDefinition tree;
				tree.defName = kTree;
				tree.label = "Mark Test Tree";
				assets::HarvestableCapability cap;
				cap.orderKind = "chop";
				cap.yieldDefName = "Wood";
				cap.amountMin = 6;
				cap.amountMax = 6;
				cap.durability = 10.0F;
				cap.destructive = true;
				tree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(tree));

				world = std::make_unique<World>();
				world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), kTestRngSeed);
				world->registerSystem<TimeSystem>(testPlanetClock());
				marks = &world->registerSystem<MarkSystem>();
				marks->setPlacementData(&executor);
				auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions(), kTestRngSeed);
				action.setTakeSourceCallback(
					[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
						cuts.push_back(at);
						return takeWorldSource(executor, *world, pendingRemoval, defName, at, take, seconds);
					}
				);
				action.setDropResourceCallback([](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) {});

				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(),
					ecs::testing::shippedActions(),
					&ecs::testing::shippedThoughtTypes(),
					ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
			}

			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// Plant trees in the placement index, as world generation would; every one in the chunk of the first.
			void plantTrees(const std::vector<glm::vec2>& at) {
				const world::ChunkCoordinate coord = world::heldChunkOf(kLanding + at.front());
				assets::SpatialIndex		 index;
				for (const glm::vec2& position : at) {
					assets::PlacedEntity tree;
					tree.defName = kTree;
					tree.point = kLanding + position;
					index.insert(tree);
				}
				assets::AsyncChunkPlacementResult result;
				result.coord = coord;
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
				processed.insert(coord);
			}

			EntityID createColonist(glm::vec2 position, const std::vector<glm::vec2>& knownTrees) {
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, kLanding + position);
				world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
				world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
				world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
				world->addComponent<Inventory>(entity, Inventory::createForColonist());
				world->addComponent<Task>(entity, Task{});
				world->addComponent<Action>(entity, Action{});
				world->addComponent<DecisionTrace>(entity, DecisionTrace{});
				world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
				joinColony(*world, entity);
				Memory		   memory;
				auto&		   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(kTree);
				for (const glm::vec2& tree : knownTrees) {
					memory.rememberWorldEntity(kLanding + tree, id, registry.getCapabilityMask(id));
				}
				world->addComponent<Memory>(entity, std::move(memory));
				return entity;
			}

			const Mark& markTree(glm::vec2 at) {
				const auto chop = ecs::testing::shippedEntries().findMark("chop");
				return marks->registry().mark(chop, assets::AssetRegistry::Get().getDefNameId(kTree), kLanding + at, 0.0);
			}

			[[nodiscard]] PlaceKey keyOf(glm::vec2 at) const {
				return placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(kTree));
			}

			bool treeStands(glm::vec2 at) const {
				const auto* index = executor.getChunkIndex(world::heldChunkOf(kLanding + at));
				return index != nullptr && index->hasNearby(kLanding + at, 0.1F, kTree);
			}

			bool chopping(EntityID colonist) const {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "cut_marked");
			}

			/// Run frames, arriving each colonist at its task target at once (unless `held`, who stays on the way), until
			/// `done` holds.
			template <typename Done>
			bool runUntil(Done done, int maxFrames = 3000, EntityID held = kInvalidEntity) {
				for (int frame = 0; frame < maxFrames; ++frame) {
					world->update(0.016F);
					for (const EntityID taken : pendingRemoval) {
						world->destroyEntity(taken);
					}
					pendingRemoval.clear();
					for (auto [entity, task, location] : world->view<Task, Location>()) {
						if (task.state == TaskState::Moving && entity != held) {
							ecs::setPosition(*world, entity, task.targetPosition);
							task.state = TaskState::Arrived;
						}
					}
					if (done()) {
						return true;
					}
				}
				return false;
			}

			std::unique_ptr<World>					   world;
			MarkSystem*								   marks = nullptr;
			assets::PlacementExecutor				   executor{assets::AssetRegistry::Get()};
			std::unordered_set<world::ChunkCoordinate> processed;
			std::vector<EntityID>					   pendingRemoval;
			std::vector<world::WorldPoint>			   cuts;
			ecs::testing::WiredChains				   chains;
		};

	} // namespace

	// A mark is its Marked goal: placing one makes the goal, marking the thing again replaces both, and taking the mark
	// off, or clearing every mark, removes the goal with it.
	TEST_F(MarkedWorkTest, AMarkIsItsGoalFromPlacedToTakenOff) {
		const glm::vec2 tree{4.0F, 0.0F};
		const Mark&		placed = markTree(tree);
		const uint64_t	firstGoal = placed.goalId;
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(firstGoal);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->type, GoalType::Marked);
		EXPECT_EQ(goal->owner, GoalOwner::MarkRegistry);
		ASSERT_TRUE(goal->marked.has_value());
		EXPECT_EQ(goal->marked->key, keyOf(tree));
		EXPECT_EQ(placed.owner, MarkOwner::Player);
		EXPECT_TRUE(marks->registry().marked(keyOf(tree)));

		const uint64_t againGoal = markTree(tree).goalId;
		EXPECT_NE(againGoal, firstGoal);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(firstGoal), nullptr);
		EXPECT_EQ(marks->registry().size(), 1U);

		EXPECT_TRUE(marks->registry().unmark(keyOf(tree)));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(againGoal), nullptr);
		EXPECT_FALSE(marks->registry().unmark(keyOf(tree)));

		markTree(tree);
		markTree({8.0F, 0.0F});
		marks->registry().clear();
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
		EXPECT_TRUE(marks->registry().empty());
	}

	// A marked tree a colonist knows is chopped, and the cut completes its mark; one no colonist knows waits unseen.
	TEST_F(MarkedWorkTest, AMarkedTreeIsChoppedAndTheCutCompletesItsMark) {
		const glm::vec2 known{6.0F, 0.0F};
		const glm::vec2 unknown{12.0F, 0.0F};
		plantTrees({known, unknown});
		createColonist({0.0F, 0.0F}, {known});
		markTree(known);
		markTree(unknown);

		ASSERT_TRUE(runUntil([&] { return !treeStands(known); }));
		EXPECT_TRUE(runUntil([&] { return !marks->registry().marked(keyOf(known)); }, 10));
		EXPECT_TRUE(treeStands(unknown));
		ASSERT_TRUE(marks->registry().marked(keyOf(unknown)));
		EXPECT_EQ(marks->registry().find(keyOf(unknown))->wait, MarkWait::Unseen);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(marks->registry().find(keyOf(unknown))->goalId)->status, GoalStatus::NoSource);
	}

	// A marked thing removed from the world by anything else takes its mark with it.
	TEST_F(MarkedWorkTest, AMarkGoesWithItsThing) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		markTree(tree);
		world->update(0.016F);
		ASSERT_TRUE(marks->registry().marked(keyOf(tree)));

		executor.removeEntity(world::heldChunkOf(kLanding + tree), kLanding + tree, kTree);
		world->update(0.016F);
		EXPECT_FALSE(marks->registry().marked(keyOf(tree)));
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
	}

	// A cut for a goal that wants wood takes the marked tree over a nearer unmarked one: no option of his decision is
	// on the near tree, the cut for the stocking goal included.
	TEST_F(MarkedWorkTest, AMarkedTreeBeatsANearerUnmarkedOneForACutThatWantsItsYield) {
		const glm::vec2 near{3.0F, 0.0F};
		const glm::vec2 far{100.0F, 0.0F};
		plantTrees({near, far});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {near, far});

		const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(-4.0F, 0.0F));
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.addRule(
			StorageRule{
				.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium, .minAmount = 10
			}
		);
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask haul;
		haul.type = GoalType::Haul;
		haul.owner = GoalOwner::StorageGoalSystem;
		haul.destinationEntity = container;
		haul.destinationPosition = fromLanding(-4.0F, 0.0F);
		haul.acceptedDefNameIds = {woodId};
		haul.status = GoalStatus::Available;
		const uint64_t umbrella = GoalTaskRegistry::Get().createGoal(std::move(haul));
		GoalTask	   harvest;
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::StorageGoalSystem;
		harvest.destinationEntity = container;
		harvest.destinationPosition = fromLanding(-4.0F, 0.0F);
		harvest.acceptedDefNameIds = {woodId};
		harvest.yieldDefNameId = woodId;
		harvest.parentGoalId = umbrella;
		harvest.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(harvest));

		// Unmarked, the stocking cut takes the near tree.
		// How many options of his last decision that he could take are on the tree at `at`.
		const auto onTree = [&](glm::vec2 at) {
			int count = 0;
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				count += (option.status == OptionStatus::Available || option.status == OptionStatus::Selected) &&
						 option.targetPosition.has_value() && glm::length(world::offset(*option.targetPosition, kLanding + at)) < 0.5F;
			}
			return count;
		};
		ASSERT_TRUE(runUntil([&] { return onTree(near) > 0; }, 60, colonist)) << "precondition: the stocking cut offers the near tree";

		*world->getComponent<Task>(colonist) = Task{};
		world->getComponent<DecisionTrace>(colonist)->options.clear();
		markTree(far);
		ASSERT_TRUE(runUntil([&] { return onTree(far) > 0; }, 10, colonist));
		EXPECT_EQ(onTree(far), 2) << "the marked work and the stocking cut";
		EXPECT_EQ(onTree(near), 0) << "a cut wanting wood took the near unmarked tree over the marked one";
	}

	// Taking a mark off stops its work at once, a cut under way included, and the tree stands.
	TEST_F(MarkedWorkTest, TakingAMarkOffStopsItsWork) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 0.0F}, {tree});
		markTree(tree);
		ASSERT_TRUE(runUntil([&] { return chopping(colonist); }, 60, colonist));
		marks->registry().unmark(keyOf(tree));
		EXPECT_TRUE(runUntil([&] { return !chopping(colonist); }, 60, colonist)) << "kept walking to a tree no longer marked";
		EXPECT_TRUE(treeStands(tree));

		markTree(tree);
		ASSERT_TRUE(runUntil([&] { return chopping(colonist) && world->getComponent<Action>(colonist)->isActive(); }))
			<< "precondition: he starts the cut";
		marks->registry().unmark(keyOf(tree));
		EXPECT_TRUE(runUntil([&] { return !chopping(colonist); }, 10)) << "kept cutting a tree no longer marked";
		EXPECT_TRUE(treeStands(tree));
	}

} // namespace ecs::test
