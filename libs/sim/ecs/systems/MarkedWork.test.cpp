// The player's marks, end to end (colony-orders.md): MarkRegistry keeps a mark and its Marked goal, the shipped marked
// work cuts the thing, the cut completes the mark, its yield goes where it is wanted or is set down, a removed thing
// drops it, a mark waits for what it lacks, and a mark taken off stops the work. Movement is skipped: a colonist arrives
// the moment he takes a task.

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
#include <assets/PriorityConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kTree = "Flora_MarkTestTree";
		constexpr const char* kAxeTree = "Flora_MarkTestAxeTree";
		constexpr const char* kBush = "Flora_MarkTestBush";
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

				assets::AssetDefinition axeTree;
				axeTree.defName = kAxeTree;
				axeTree.label = "Mark Test Axe Tree";
				cap.requiredToolType = "Axe";
				axeTree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(axeTree));

				assets::AssetDefinition axe;
				axe.defName = "TestAxe";
				axe.label = "Test Axe";
				axe.category = assets::ItemCategory::Tool;
				axe.itemProperties = assets::ItemProperties{};
				axe.itemProperties->stackSize = 1;
				axe.itemProperties->massKg = 1.0F;
				axe.toolType = "Axe";
				registry.registerTestDefinition(std::move(axe));

				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.label = "Mark Test Bush";
				assets::HarvestableCapability berries;
				berries.orderKind = "harvest";
				berries.yieldDefName = "Wood";
				berries.destructive = false;
				berries.regrowthTime = 600.0F;
				bush.capabilities.harvestable = berries;
				registry.registerTestDefinition(std::move(bush));

				world = std::make_unique<World>();
				world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), kTestRngSeed);
				world->registerSystem<TimeSystem>(testPlanetClock());
				marks = &world->registerSystem<MarkSystem>();
				marks->setPlacementData(&executor, &ecs::testing::shippedEntries());
				auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions(), kTestRngSeed);
				action.setTakeSourceCallback(
					[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
						cuts.push_back(at);
						return takeWorldSource(executor, *world, pendingRemoval, defName, at, take, seconds);
					}
				);
				action.setDropResourceCallback([](const std::string&, world::WorldPoint, uint32_t, world::WorldPoint) {});
				world->getSystem<AIDecisionSystem>().setDropResourceCallback(
					[this](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
						if (defName == "Wood") {
							woodSetDown += quantity;
						}
					}
				);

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

			/// Plant things of `def` in the placement index, as world generation would; every one in the chunk of the first.
			void plantTrees(const std::vector<glm::vec2>& at, const char* def = kTree) {
				const world::ChunkCoordinate coord = world::heldChunkOf(kLanding + at.front());
				assets::SpatialIndex		 index;
				for (const glm::vec2& position : at) {
					assets::PlacedEntity tree;
					tree.defName = def;
					tree.point = kLanding + position;
					index.insert(tree);
				}
				assets::AsyncChunkPlacementResult result;
				result.coord = coord;
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
				processed.insert(coord);
			}

			EntityID createColonist(glm::vec2 position, const std::vector<glm::vec2>& knownTrees, const char* def = kTree) {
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
				const uint32_t id = registry.getDefNameId(def);
				for (const glm::vec2& tree : knownTrees) {
					memory.rememberWorldEntity(kLanding + tree, id, registry.getCapabilityMask(id));
				}
				world->addComponent<Memory>(entity, std::move(memory));
				return entity;
			}

			const Mark& markTree(glm::vec2 at, const char* kind = "chop", const char* def = kTree) {
				const auto found = ecs::testing::shippedEntries().findMark(kind);
				return marks->registry().mark(found, assets::AssetRegistry::Get().getDefNameId(def), kLanding + at, 0.0);
			}

			[[nodiscard]] PlaceKey keyOf(glm::vec2 at, const char* def = kTree) const {
				return placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(def));
			}

			[[nodiscard]] const Mark& markOn(glm::vec2 at, const char* def = kTree) const {
				const Mark* found = marks->registry().find(keyOf(at, def));
				EXPECT_NE(found, nullptr);
				return *found;
			}

			[[nodiscard]] GoalStatus goalStatusOf(const Mark& mark) const { return GoalTaskRegistry::Get().getGoal(mark.goalId)->status; }

			/// A storage container at (-4, 0) asking for wood, with its stocking goals, as the storage goal system makes them.
			EntityID wantWood() {
				const uint32_t woodId = assets::AssetRegistry::Get().getDefNameId("Wood");
				const EntityID container = world->createEntity();
				ecs::setPosition(*world, container, fromLanding(-4.0F, 0.0F));
				world->addComponent<Inventory>(container, Inventory::createForStorage());
				StorageConfiguration config;
				config.addRule(
					StorageRule{
						.defName = "Wood",
						.category = assets::ItemCategory::RawMaterial,
						.priority = StoragePriority::Medium,
						.minAmount = 10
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
				return container;
			}

			[[nodiscard]] uint32_t woodHeld(EntityID entity) const { return world->getComponent<Inventory>(entity)->getQuantity("Wood"); }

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
					for (auto [entity, task] : world->view<Task>()) {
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
			uint32_t								   woodSetDown = 0;
			ecs::testing::WiredChains				   chains;
		};

	} // namespace

	// A mark is its Marked goal: placing one makes the goal, marking the thing again with its kind changes nothing, with
	// another kind replaces both, and taking the mark off, or clearing every mark, removes the goal with it.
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

		const uint64_t version = marks->registry().version();
		EXPECT_EQ(markTree(tree).goalId, firstGoal) << "the same kind again";
		EXPECT_EQ(marks->registry().version(), version);

		const uint64_t againGoal = markTree(tree, "mine").goalId;
		EXPECT_NE(againGoal, firstGoal);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(firstGoal), nullptr);
		EXPECT_EQ(marks->registry().size(), 1U);
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 1U);

		EXPECT_TRUE(marks->registry().unmark(keyOf(tree)));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoal(againGoal), nullptr);
		EXPECT_FALSE(marks->registry().unmark(keyOf(tree)));

		// Each mark has its own goal, and keeps it through the mark system's update.
		const uint64_t oneGoal = markTree(tree).goalId;
		const uint64_t otherGoal = markTree({8.0F, 0.0F}).goalId;
		EXPECT_NE(oneGoal, otherGoal);
		world->update(0.016F);
		EXPECT_EQ(marks->registry().size(), 2U);
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 2U);
		marks->registry().clear();
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
		EXPECT_TRUE(marks->registry().empty());
		EXPECT_EQ(marks->registry().markedOf(assets::AssetRegistry::Get().getDefNameId(kTree)), 0U);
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
		const glm::vec2 nearTree{3.0F, 0.0F};
		const glm::vec2 farTree{100.0F, 0.0F};
		plantTrees({nearTree, farTree});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {nearTree, farTree});
		wantWood();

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
		ASSERT_TRUE(runUntil([&] { return onTree(nearTree) > 0; }, 60, colonist)) << "precondition: the stocking cut offers the near tree";

		*world->getComponent<Task>(colonist) = Task{};
		world->getComponent<DecisionTrace>(colonist)->options.clear();
		const uint64_t markGoal = markTree(farTree).goalId;
		ASSERT_TRUE(runUntil([&] { return onTree(farTree) > 0; }, 10, colonist));
		EXPECT_EQ(onTree(farTree), 2) << "the marked work and the stocking cut";
		EXPECT_EQ(onTree(nearTree), 0) << "a cut wanting wood took the near unmarked tree over the marked one";

		// The mark bonus reaches the marked work's option through the decision, and no other option.
		int markedOptions = 0;
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
			if (option.chainGoalId == markGoal) {
				++markedOptions;
				EXPECT_EQ(option.markBonus, assets::PriorityConfig::Get().getMarkBonus());
				EXPECT_FLOAT_EQ(option.score, option.computeScore());
			} else {
				EXPECT_EQ(option.markBonus, 0);
			}
		}
		EXPECT_EQ(markedOptions, 1);
		EXPECT_EQ(assets::PriorityConfig::Get().getMarkBonus(), 60);
	}

	// A marked cut's yield goes on as any carried goods do: with nothing wanting it, the armful is set down where he
	// stands as he idles; with a storage container asking for it, he carries it in.
	TEST_F(MarkedWorkTest, AMarkedCutsYieldIsSetDownUnwantedAndCarriedInWanted) {
		const glm::vec2 tree{6.0F, 0.0F};
		const glm::vec2 wanted{10.0F, 0.0F};
		plantTrees({tree, wanted});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree, wanted});
		markTree(tree);
		ASSERT_TRUE(runUntil([&] { return !treeStands(tree); }));
		EXPECT_TRUE(runUntil([&] { return woodHeld(colonist) == 0; }, 120)) << "kept an armful nothing wants";
		EXPECT_EQ(woodSetDown, 6U);
		EXPECT_FALSE(chopping(colonist));
		EXPECT_FALSE(world->getComponent<Inventory>(colonist)->leftHand.has_value()) << "his hands are free for what comes next";

		const EntityID container = wantWood();
		markTree(wanted);
		ASSERT_TRUE(runUntil([&] { return !treeStands(wanted); }));
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") > 0; }, 600))
			<< "the cut wood was not carried in";
		EXPECT_EQ(woodSetDown, 6U) << "the wanted armful was set down";
	}

	// A cut for another goal that lands on a marked tree completes its mark: the work the mark asked for is done.
	TEST_F(MarkedWorkTest, AStockingCutOnAMarkedTreeCompletesItsMark) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree});
		wantWood();
		const Mark& mark = markTree(tree);
		// The test sets the marked goal Blocked to hold the marked job back (its wait reads ready, so the mark system leaves
		// the status alone): only the stocking cut is offered on the tree.
		GoalTaskRegistry::Get().updateGoal(mark.goalId, [](GoalTask& goal) { goal.status = GoalStatus::Blocked; });
		bool stockingCut = false;
		ASSERT_TRUE(runUntil([&] {
			stockingCut = stockingCut ||
						  ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "cut_and_carry_in");
			return !treeStands(tree);
		}));
		EXPECT_TRUE(stockingCut);
		EXPECT_FALSE(marks->registry().marked(keyOf(tree)));
	}

	// A mark no colonist can take waits for what it lacks: the tool its cut names, which an axe in a pack ends, and the
	// regrowth of a plant harvested before.
	TEST_F(MarkedWorkTest, AMarkWaitsForTheToolItsCutNamesAndForRegrowth) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree}, kAxeTree);
		const EntityID colonist = createColonist({0.0F, 0.0F}, {tree}, kAxeTree);
		markTree(tree, "chop", kAxeTree);
		world->update(0.016F);
		EXPECT_EQ(markOn(tree, kAxeTree).wait, MarkWait::NeedsTool);
		EXPECT_EQ(goalStatusOf(markOn(tree, kAxeTree)), GoalStatus::Blocked);

		world->getComponent<Inventory>(colonist)->addItem("TestAxe", 1);
		ASSERT_TRUE(runUntil([&] { return markOn(tree, kAxeTree).wait == MarkWait::None; }, 31, colonist));
		EXPECT_EQ(goalStatusOf(markOn(tree, kAxeTree)), GoalStatus::Available);
	}

	TEST_F(MarkedWorkTest, AMarkOnARegrowingPlantWaitsToRipen) {
		const glm::vec2 bush{6.0F, 0.0F};
		plantTrees({bush}, kBush);
		createColonist({0.0F, 0.0F}, {bush}, kBush);
		const uint32_t bushId = assets::AssetRegistry::Get().getDefNameId(kBush);
		executor.startRegrowth(kLanding + bush, bushId, simulationSeconds(*world), 600.0);
		markTree(bush, "harvest", kBush);
		world->update(0.016F);
		EXPECT_EQ(markOn(bush, kBush).wait, MarkWait::NotRipe);
		EXPECT_EQ(goalStatusOf(markOn(bush, kBush)), GoalStatus::Blocked);
	}

	// A chunk that unloads says nothing of what stands in it: the mark on a thing there stays, its goal with it, and is
	// still there once the chunk is placed again.
	TEST_F(MarkedWorkTest, AMarkSurvivesItsChunkUnloading) {
		const glm::vec2 tree{6.0F, 0.0F};
		plantTrees({tree});
		const uint64_t goal = markTree(tree).goalId;
		world->update(0.016F);
		executor.unloadChunk(world::heldChunkOf(kLanding + tree));
		for (int frame = 0; frame < 40; ++frame) {
			world->update(0.016F);
		}
		ASSERT_TRUE(marks->registry().marked(keyOf(tree)));
		EXPECT_NE(GoalTaskRegistry::Get().getGoal(goal), nullptr);
		plantTrees({tree});
		world->update(0.016F);
		EXPECT_TRUE(marks->registry().marked(keyOf(tree)));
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

		const uint64_t goal = markTree(tree).goalId;
		ASSERT_TRUE(runUntil([&] { return chopping(colonist) && world->getComponent<Action>(colonist)->isActive(); }))
			<< "precondition: he starts the cut";
		EXPECT_EQ(markTree(tree).goalId, goal);
		for (int frame = 0; frame < 5; ++frame) {
			world->update(0.016F);
		}
		EXPECT_TRUE(chopping(colonist) && world->getComponent<Action>(colonist)->isActive()) << "marking it again stopped the cut";
		marks->registry().unmark(keyOf(tree));
		EXPECT_TRUE(runUntil([&] { return !chopping(colonist); }, 10)) << "kept cutting a tree no longer marked";
		EXPECT_TRUE(treeStands(tree));
	}

	// A tree drawing its own chop mark (an SVG mark-chop group), planted at (4, 0).
	constexpr const char* kSignTree = "Flora_MarkTestSignTree";

	void registerSignTree(const std::filesystem::path& folder) {
		std::ofstream(folder / "sign.svg") << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
											  "<rect width=\"10\" height=\"10\" fill=\"#3a6b2a\"/>"
											  "<g id=\"mark-chop\"><rect x=\"3\" y=\"3\" width=\"4\" height=\"2\"/></g></svg>";
		assets::AssetDefinition signTree;
		signTree.defName = kSignTree;
		signTree.label = "Mark Test Sign Tree";
		signTree.assetType = assets::AssetType::Simple;
		signTree.svgPaths = {(folder / "sign.svg").string()};
		signTree.worldHeight = 1.0F;
		signTree.marks = {"chop"};
		assets::HarvestableCapability cap;
		cap.orderKind = "chop";
		cap.yieldDefName = "Wood";
		signTree.capabilities.harvestable = cap;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(signTree));
	}

	// A mark on a thing whose art draws it: MarkSystem::drawMarks takes the registry's change to the placement index, which
	// draws the thing with its marked template, and taking the mark off draws it unmarked again.
	TEST_F(MarkedWorkTest, AMarkIsDrawnWithTheThingsOwnArt) {
		const test_support::TempFolder temporary("marked-work-sign");
		registerSignTree(temporary.path());
		plantTrees({{4.0F, 0.0F}}, kSignTree);
		const assets::SpatialIndex* index = executor.getChunkIndex(world::heldChunkOf(kLanding + glm::vec2{4.0F, 0.0F}));
		ASSERT_NE(index, nullptr);
		const auto	   drawn = [&] { return index->find(kLanding + glm::vec2{4.0F, 0.0F}, kSignTree)->templateId; };
		auto&		   registry = assets::AssetRegistry::Get();
		const uint32_t unmarked = registry.templateId(kSignTree, {});
		const uint32_t marked = registry.templateId(kSignTree, {}, "chop");
		ASSERT_NE(unmarked, marked);

		markTree({4.0F, 0.0F}, "chop", kSignTree);
		EXPECT_NE(drawn(), marked) << "drawn when the system takes the change, not when the registry makes it";
		marks->drawMarks();
		EXPECT_EQ(drawn(), marked);

		ASSERT_TRUE(marks->registry().unmark(keyOf({4.0F, 0.0F}, kSignTree)));
		marks->drawMarks();
		EXPECT_EQ(drawn(), unmarked);
	}

	// Unwired (no placement index yet), drawMarks leaves the changes queued, and draws them once it is wired.
	TEST_F(MarkedWorkTest, AMarkMadeBeforeThePlacementIsWiredIsDrawnOnceItIs) {
		const test_support::TempFolder temporary("marked-work-unwired");
		registerSignTree(temporary.path());
		plantTrees({{4.0F, 0.0F}}, kSignTree);
		const assets::SpatialIndex* index = executor.getChunkIndex(world::heldChunkOf(kLanding + glm::vec2{4.0F, 0.0F}));
		ASSERT_NE(index, nullptr);
		const uint32_t marked = assets::AssetRegistry::Get().templateId(kSignTree, {}, "chop");

		marks->setPlacementData(nullptr, nullptr);
		markTree({4.0F, 0.0F}, "chop", kSignTree);
		marks->drawMarks();
		EXPECT_NE(index->find(kLanding + glm::vec2{4.0F, 0.0F}, kSignTree)->templateId, marked);

		marks->setPlacementData(&executor, &ecs::testing::shippedEntries());
		marks->drawMarks();
		EXPECT_EQ(index->find(kLanding + glm::vec2{4.0F, 0.0F}, kSignTree)->templateId, marked) << "the change waited";
	}

} // namespace ecs::test
