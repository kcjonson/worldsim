// Foundation footprint clearing, end to end: ConstructionSystem emits the clear goal from the real
// footprint and placement index, AIDecisionSystem picks the work, ActionSystem harvests and removes
// the blocker from the index. Movement is skipped: a colonist arrives the moment it takes a task.

#include "AIDecisionSystem.h"
#include <construction/ConstructionPoints.test.h>
#include "ShippedPriorityConfig.test.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ConstructionSystem.h"
#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../ShippedConfig.test.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <predicates/Predicates.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {
		constexpr const char* kTree = "Flora_ClearTestTree";
		constexpr const char* kBush = "Flora_ClearTestBush";
		constexpr uint32_t	  kTestRngSeed = 42;
		constexpr const char* kGrass = "Groundcover_ClearTestGrass";
		constexpr const char* kRock = "Rock_ClearTestRock";

		/// An 8 m square with its north-east quarter notched out: the floor is x 0-8 by y 0-4 and x 0-4 by y 4-8.
		geometry::Ring lShapedRing() {
			return {{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}};
		}

		bool onRing(const geometry::Ring& ring, glm::vec2 p) {
			return geometry::pointInPolygon(geometry::quantize({p.x, p.y}), ring) != geometry::PointInPolygon::Outside;
		}

		void registerGrass() {
			assets::AssetDefinition grass;
			grass.defName = kGrass;
			grass.label = "Clear Test Grass";
			grass.role = assets::AssetRole::Groundcover;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(grass));
		}

		class FootprintClearingTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();

				// Wood as the game has it: a two-hand armful, 2.5 kg a unit, so 14 fill the arms.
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
				tree.label = "Clear Test Tree";
				assets::HarvestableCapability cap;
				cap.yieldDefName = "Wood";
				cap.amountMin = 20; // more than one armful, as an oak's 20-30
				cap.amountMax = 20;
				cap.durability = 10.0F;
				cap.destructive = true;
				tree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(tree));

				// A berry bush: one-hand yield, regrows rather than falling, and slower to strip than
				// the tree is to fell, so a tree clear finishes while a bush clear is still underway.
				// Edible like the real berry, so a colonist holding some counts as carrying food.
				assets::AssetDefinition berry;
				berry.defName = "Berry";
				berry.label = "Berry";
				berry.handsRequired = 1;
				berry.capabilities.carryable = assets::CarryableCapability{1};
				berry.itemProperties = assets::ItemProperties{};
				berry.itemProperties->stackSize = 200;
				berry.itemProperties->massKg = 0.15F;
				berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				registry.registerTestDefinition(std::move(berry));

				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.label = "Clear Test Bush";
				assets::HarvestableCapability bushCap;
				bushCap.yieldDefName = "Berry";
				bushCap.amountMin = 3;
				bushCap.amountMax = 3;
				bushCap.durability = 30.0F;
				bushCap.destructive = false;
				bushCap.regrowthTime = 60.0F;
				bush.capabilities.harvestable = bushCap;
				registry.registerTestDefinition(std::move(bush));

				world = std::make_unique<World>();
				world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), kTestRngSeed);
				world->registerSystem<TimeSystem>(testPlanetClock());
				auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions(), kTestRngSeed);
				action.setTakeSourceCallback(
					[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
						return takeWorldSource(executor, *world, pendingRemoval, defName, kLanding + glm::vec2{x, y}, take, seconds);
					}
				);
				action.setDropResourceCallback([this](const std::string& /*defName*/, world::WorldPoint /*at*/, uint32_t /*qty*/, world::WorldPoint) {
					++piles;
				});
				construction = &world->registerSystem<ConstructionSystem>();
				construction->setConstructionWorld(&topology);
				construction->setPlacementData(&executor, &processed);

				// An 8 m square foundation blueprint, CCW in integer mm.
				geometry::Ring					   ring{{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}};
				const construction::CommitResult foundation = topology.commitFoundation(construction::test::points(std::move(ring)), "wood");
				EXPECT_TRUE(foundation.ok());
				site = world->createEntity();
				ecs::setPosition(*world, site, fromLanding(4.0F, 4.0F));
				world->addComponent<Structure>(site, Structure{StructureKind::Foundation, foundation.id});
				StructureBlueprint bp;
				bp.phase = StructureBlueprint::BuildPhase::Clearing;
				bp.required = {{"Wood", 10}};
				bp.workTotal = 50.0F;
				world->addComponent<StructureBlueprint>(site, std::move(bp));

				// The site clear and the build are the shipped work entries'.
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
			}

			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
			}

			/// Plant trees (and berry bushes) in the placement index, as world generation would.
			void plantTrees(const std::vector<glm::vec2>& at, const std::vector<glm::vec2>& bushes = {}) {
				const world::ChunkCoordinate coord = world::heldChunkOf(kLanding + glm::vec2(at.front().x, at.front().y));
				assets::SpatialIndex		 index;
				for (const glm::vec2& pos : at) {
					assets::PlacedEntity tree;
					tree.defName = kTree;
					tree.offset = assets::ChunkOffset::of(kLanding + pos);
					index.insert(tree);
				}
				for (const glm::vec2& pos : bushes) {
					assets::PlacedEntity bush;
					bush.defName = kBush;
					bush.offset = assets::ChunkOffset::of(kLanding + pos);
					index.insert(bush);
				}
				assets::AsyncChunkPlacementResult result;
				result.coord = coord;
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
				processed.insert(coord);
			}

			/// Give the test tree a trunk (a 0.4 m square collider), and register a rock with the same collider that is
			/// not harvestable.
			void giveTreesTrunks() {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition trunked = *registry.getDefinition(kTree);
				trunked.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
				registry.registerTestDefinition(std::move(trunked));
				assets::AssetDefinition rock;
				rock.defName = kRock;
				rock.label = "Clear Test Rock";
				rock.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
				registry.registerTestDefinition(std::move(rock));
			}

			/// Place `things` in the chunk at the origin, and bare ground in the three chunks west and south of it,
			/// where a collider reaching a site at the origin could stand.
			void placeAroundTheOrigin(const std::vector<assets::PlacedEntity>& things) {
				assets::SpatialIndex index;
				for (const assets::PlacedEntity& thing : things) {
					index.insert(thing);
				}
				assets::AsyncChunkPlacementResult result;
				result.coord = world::heldChunkOf(fromLanding(1.0F, 1.0F));
				result.spatialIndex = std::move(index);
				executor.storeChunkResult(std::move(result));
				processed.insert(world::heldChunkOf(fromLanding(1.0F, 1.0F)));
				for (const glm::vec2 neighbour : {glm::vec2{-1.0F, -1.0F}, glm::vec2{-1.0F, 1.0F}, glm::vec2{1.0F, -1.0F}}) {
					placeBareChunk(neighbour);
				}
			}

			static assets::PlacedEntity placed(const char* defName, glm::vec2 position, float rotation = 0.0F) {
				assets::PlacedEntity thing;
				thing.defName = defName;
				thing.offset = assets::ChunkOffset::of(kLanding + position);
				thing.rotation = rotation;
				return thing;
			}

			/// Place the chunk under `at` with nothing growing in it, as world generation would for bare ground.
			void placeBareChunk(glm::vec2 at) {
				assets::AsyncChunkPlacementResult result;
				result.coord = world::heldChunkOf(kLanding + glm::vec2(at.x, at.y));
				result.grid = world::WorldGrid::active();
				processed.insert(result.coord);
				executor.storeChunkResult(std::move(result));
			}

			EntityID createColonist(glm::vec2 position, const std::vector<glm::vec2>& knownTrees) {
				auto entity = world->createEntity();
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
				Memory memory;
				for (const glm::vec2& pos : knownTrees) {
					remember(memory, pos);
				}
				world->addComponent<Memory>(entity, std::move(memory));
				return entity;
			}

			static void remember(Memory& memory, glm::vec2 pos, const char* defName = kTree) {
				auto&		   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(defName);
				memory.rememberWorldEntity(kLanding + pos, id, registry.getCapabilityMask(id));
			}

			bool treeStands(glm::vec2 pos, const char* defName = kTree) const {
				const world::ChunkCoordinate chunk = world::heldChunkOf(kLanding + glm::vec2(pos.x, pos.y));
				const auto*					 index = executor.getChunkIndex(chunk);
				return index != nullptr && index->hasNearby(assets::metersInChunk(world::WorldGrid::active(), chunk, kLanding + pos), 0.1F, defName);
			}

			/// Run frames, arriving each colonist at its task target at once (unless `held`, who stays
			/// on the way), until `done` holds. Taken spawned entities are destroyed after each update,
			/// as the game drains them.
			template <typename Done> bool runUntil(Done done, int maxFrames = 3000, EntityID held = kInvalidEntity) {
				for (int frame = 0; frame < maxFrames; ++frame) {
					world->update(0.016F);
					for (EntityID taken : pendingRemoval) {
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

			/// Give the site a footprint of another shape, CCW in integer mm, in place of the 8 m square.
			void reshapeSite(geometry::Ring ring) {
				auto& structure = *world->getComponent<Structure>(site);
				EXPECT_TRUE(topology.removeFoundation(structure.graphId));
				const construction::CommitResult foundation = topology.commitFoundation(construction::test::points(std::move(ring)), "wood");
				ASSERT_TRUE(foundation.ok());
				structure.graphId = foundation.id;
			}

			StructureBlueprint::BuildPhase phase() { return world->getComponent<StructureBlueprint>(site)->phase; }

			/// He runs the shipped site clear chain.
			bool clearing(EntityID colonist) {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "clear_site");
			}

			/// The rows of his last decision that stand for a clear, as the task list words them, sorted.
			std::vector<std::string> clearRows(EntityID colonist) {
				std::vector<std::string> rows;
				for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
					const GoalTask* goal = option.chainGoalId != 0 ? GoalTaskRegistry::Get().getGoal(option.chainGoalId) : nullptr;
					if (goal != nullptr && goal->type == GoalType::Clear) {
						rows.push_back(describeOption(*world, option));
					}
				}
				std::ranges::sort(rows);
				return rows;
			}

			/// The shipped chains, wired into the decision and the actions; kept past the world.
			ecs::testing::WiredChains			   chains;
			std::unique_ptr<World>				   world;
			ConstructionSystem*					   construction = nullptr;
			construction::ConstructionWorld		   topology;
			assets::PlacementExecutor			   executor{assets::AssetRegistry::Get()};
			std::unordered_set<world::ChunkCoordinate> processed;
			EntityID							   site = kInvalidEntity;
			std::vector<EntityID>				   pendingRemoval;
			int									   piles = 0;
		};
	} // namespace

	// Felling the first tree fills the colonist's arms (14 of its 20 Wood, the rest drops). The second
	// clear must still be offered and still fell the tree, or the site never leaves Clearing.
	TEST_F(FootprintClearingTest, ColonistWithFullArmsClearsTheWholeFootprint) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		auto colonist = createColonist({1.0F, 1.0F}, trees);

		ASSERT_TRUE(runUntil([&] { return !treeStands(trees[0]) || !treeStands(trees[1]); })) << "the first clear fells a tree";
		ASSERT_EQ(ecs::cargoUnitsThatFit(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get(), "Wood"), 0U)
			<< "precondition: the first fell filled his arms";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the second tree is felled with full arms and the site leaves Clearing";
		EXPECT_FALSE(treeStands(trees[0]));
		EXPECT_FALSE(treeStands(trees[1]));
		EXPECT_EQ(piles, 2) << "each fell drops what didn't fit as one pile";
	}

	// The whole site lifecycle, end to end: a tree in the footprint is cleared, two materials (Wood
	// from a tree outside, Berry from a bush) are cut and each cut carries itself to the site, and the
	// colonist then builds it.
	TEST_F(FootprintClearingTest, SiteIsClearedSuppliedWithTwoMaterialsAndBuilt) {
		auto& blueprint = *world->getComponent<StructureBlueprint>(site);
		blueprint.required = {{"Wood", 10}, {"Berry", 3}};
		const glm::vec2 blocker{2.0F, 2.0F};
		const glm::vec2 tree{12.0F, 12.0F};
		const glm::vec2 bush{12.0F, 2.0F};
		plantTrees({blocker, tree}, {bush});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {blocker, tree});
		remember(*world->getComponent<Memory>(colonist), bush, kBush);

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "the footprint is cleared";
		EXPECT_FALSE(treeStands(blocker));
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::Complete; }, 20000)) << "supplied and built";
		EXPECT_TRUE(blueprint.materialsComplete());
	}

	// A tree standing just outside the footprint with its trunk over the edge is on the site: it is cleared before the
	// site leaves Clearing, so nothing built on the foundation, a wall along that edge included, stands in it. The trunk
	// is its collider as the nav mesh cuts it, a 0.4 m square padded to 0.5 m, turned as the tree is. One whose padded
	// trunk, pad and all, stops 2 cm short of the edge is left, though a disc round its farthest corner would reach over it, and the
	// clear goal a colonist serves names exactly the trees the gate waits on.
	TEST_F(FootprintClearingTest, ATrunkOverTheEdgeIsClearedAndOneClearOfItIsLeft) {
		giveTreesTrunks();
		const glm::vec2 overTheEdge{8.1F, 4.0F};
		const glm::vec2 clearOfTheEdge{8.27F, 2.0F};
		const glm::vec2 turnedOverIt{8.3F, 6.0F}; // square on, 5 cm clear; turned 45 degrees, its corner is over
		const glm::vec2 padOverIt{8.23F, 7.2F};	  // the collider 3 cm clear, its pad 2 cm over
		placeAroundTheOrigin(
			{placed(kTree, overTheEdge), placed(kTree, clearOfTheEdge), placed(kTree, turnedOverIt, 0.785398F), placed(kTree, padOverIt)}
		);
		createColonist({9.0F, 3.0F}, {overTheEdge, clearOfTheEdge, turnedOverIt, padOverIt});

		ASSERT_TRUE(runUntil([] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty(); }));
		const GoalTask* clear = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).front();
		auto&			registry = assets::AssetRegistry::Get();
		const uint32_t	tree = registry.getDefNameId(kTree);
		EXPECT_TRUE(clear->clearFootprint->blockedBy(registry, tree, kLanding + overTheEdge));
		EXPECT_TRUE(clear->clearFootprint->blockedBy(registry, tree, kLanding + turnedOverIt));
		EXPECT_TRUE(clear->clearFootprint->blockedBy(registry, tree, kLanding + padOverIt)) << "the mesh holds the pad, so it is on the site";
		EXPECT_FALSE(clear->clearFootprint->blockedBy(registry, tree, kLanding + clearOfTheEdge))
			<< "the goal offers no tree the gate does not wait on";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the trunks over the edge are cleared";
		EXPECT_FALSE(treeStands(overTheEdge));
		EXPECT_FALSE(treeStands(turnedOverIt));
		EXPECT_FALSE(treeStands(padOverIt));
		EXPECT_TRUE(treeStands(clearOfTheEdge)) << "a trunk clear of the edge is not the site's";
	}

	// The same along an edge at 45 degrees, a diamond footprint: a trunk 0.2 m off the edge reaches over it (the padded
	// square's half-diagonal is 0.354 m), one 0.4 m off does not.
	TEST_F(FootprintClearingTest, ATrunkOverAnEdgeAtAnAngleIsClearedAndOneClearOfItIsLeft) {
		giveTreesTrunks();
		reshapeSite({{4000, 0}, {8000, 4000}, {4000, 8000}, {0, 4000}});
		const glm::vec2 onTheEdge{6.0F, 2.0F};
		const glm::vec2 outward{0.70710678F, -0.70710678F};
		const glm::vec2 overTheEdge = onTheEdge + outward * 0.2F;
		const glm::vec2 clearOfTheEdge = onTheEdge - glm::vec2{0.70710678F, 0.70710678F} + outward * 0.4F;
		placeAroundTheOrigin({placed(kTree, overTheEdge), placed(kTree, clearOfTheEdge)});
		createColonist({9.0F, 3.0F}, {overTheEdge, clearOfTheEdge});

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_FALSE(treeStands(overTheEdge));
		EXPECT_TRUE(treeStands(clearOfTheEdge));
	}

	// Something on the site that is not harvestable is no clear work and does not hold the site, but goes as building
	// starts when its body reaches over the edge; one clear of the edge stays.
	TEST_F(FootprintClearingTest, ARockOverTheEdgeGoesAsBuildingStartsAndOneClearOfItStays) {
		giveTreesTrunks();
		world->getComponent<StructureBlueprint>(site)->required.clear();
		const glm::vec2 overTheEdge{8.1F, 4.0F};
		const glm::vec2 clearOfTheEdge{8.27F, 2.0F};
		placeAroundTheOrigin({placed(kRock, overTheEdge), placed(kRock, clearOfTheEdge)});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }));
		EXPECT_FALSE(treeStands(overTheEdge, kRock));
		EXPECT_TRUE(treeStands(clearOfTheEdge, kRock));
	}

	// The clear goal names no single blocker: when one blocker goes some other way (a craft Harvest
	// fells it), the goal is served by the next one.
	TEST_F(FootprintClearingTest, ClearGoalOutlivesABlockerRemovedElsewhere) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		auto colonist = createColonist({1.0F, 1.0F}, {});

		ASSERT_TRUE(runUntil([] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty(); }))
			<< "precondition: the blocked site emits its clear goal";

		// The first tree goes some other way; the colonist only ever learns about the second.
		executor.removeEntity(world::heldChunkOf(kLanding + glm::vec2(trees[0].x, trees[0].y)), kLanding + trees[0], kTree);
		remember(*world->getComponent<Memory>(colonist), trees[1]);

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the remaining blocker serves the standing clear goal";
		EXPECT_FALSE(treeStands(trees[1]));
	}

	// The first blocker in the index is one the colonist has never seen. A blocker he does know, in the
	// same footprint, must not hide behind it: he clears that one (discovery gating still holds for the first).
	TEST_F(FootprintClearingTest, KnownBlockerIsClearedWhileAnUnknownOneStands) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		createColonist({1.0F, 1.0F}, {trees[1]});

		EXPECT_TRUE(runUntil([&] { return !treeStands(trees[1]); })) << "the known blocker is cleared";
		EXPECT_TRUE(treeStands(trees[0])) << "the unknown blocker is left for when someone sees it";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);
	}

	// A spawned tree's body is read turned and scaled as the nav mesh reads it: 0.45 m outside the edge, square on and
	// at scale 1 its padded trunk stops 0.2 m short, but turned 45 degrees at scale 1.5 its corner reaches over, so it
	// holds the site and the clear goal names it; the plain one beside it does not.
	TEST_F(FootprintClearingTest, ASpawnedTrunkTurnedAndScaledOverTheEdgeHoldsTheSite) {
		giveTreesTrunks();
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition grown = *registry.getDefinition(kTree);
		grown.placement.scale.max = 1.5F; // a tree may stand that large, so the search for what reaches a site looks that far
		registry.registerTestDefinition(std::move(grown));
		placeAroundTheOrigin({});
		const auto spawnTree = [&](glm::vec2 at, float radians, float scale) {
			const EntityID tree = world->createEntity();
			ecs::setPosition(*world, tree, kLanding + at);
			Appearance appearance{kTree};
			appearance.scale = scale;
			world->addComponent<Appearance>(tree, std::move(appearance));
			world->addComponent<Rotation>(tree, Rotation{radians});
		};
		const glm::vec2 turnedAndScaled{8.45F, 4.0F};
		const glm::vec2 plain{8.45F, 6.0F};
		spawnTree(turnedAndScaled, 0.785398F, 1.5F);
		spawnTree(plain, 0.0F, 1.0F);

		ASSERT_TRUE(runUntil([] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty(); }))
			<< "the turned, scaled trunk holds the site";
		const GoalTask* clear = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).front();
		const uint32_t	tree = registry.getDefNameId(kTree);
		EXPECT_TRUE(clear->clearFootprint->blockedBy(registry, tree, kLanding + turnedAndScaled));
		EXPECT_FALSE(clear->clearFootprint->blockedBy(registry, tree, kLanding + plain));
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);
	}

	// A runtime-spawned bush (an ECS entity, not in the placement index) is a blocker a colonist can
	// remember and clear: it holds the site in Clearing exactly as placed flora does until his clear
	// takes it, through the same take-source the game wires.
	TEST_F(FootprintClearingTest, SpawnedBlockerIsClearedLikePlacedFlora) {
		const glm::vec2 at{6.0F, 6.0F};
		placeBareChunk(at);
		const EntityID	bush = world->createEntity();
		ecs::setPosition(*world, bush, kLanding + at);
		world->addComponent<Appearance>(bush, Appearance{kBush});
		auto colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), at, kBush);
		world->getComponent<Inventory>(colonist)->addItem("Berry", 5); // fed: he takes the bush only to clear it

		ASSERT_TRUE(runUntil([] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty(); }))
			<< "the spawned bush blocks the footprint and the site offers its clear goal";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "his clear takes the spawned bush and the site moves on";
		EXPECT_FALSE(world->isAlive(bush));
	}

	// A material Harvest (not a clear) carries its own Wood to the site: no Haul goal exists at any
	// point, and the Wood lands on the manifest.
	TEST_F(FootprintClearingTest, MaterialHarvestCarriesItsYieldToTheSite) {
		const glm::vec2 tree{12.0F, 12.0F}; // outside the footprint: the site is clear from the start
		plantTrees({tree});
		createColonist({11.0F, 11.0F}, {tree});

		size_t mostHauls = 0;
		const bool built = runUntil([&] {
			mostHauls = std::max(mostHauls, GoalTaskRegistry::Get().getGoalsOfType(GoalType::Haul).size());
			return world->getComponent<StructureBlueprint>(site)->materialsComplete();
		});
		EXPECT_TRUE(built) << "the felled Wood reaches the site";
		EXPECT_EQ(mostHauls, 0U) << "the cut is its own deposit leg; no Haul goal is raised for it";
	}


	// Two colonists clear different blockers in one footprint. The tree falls while the other
	// colonist is still on his way to the bush; that must not end his clear (same task, same goal).
	// Reaching the bush only after the tree fell, the harvest he starts on that clear removes the bush
	// rather than leaving it to regrow, and the site leaves Clearing.
	TEST_F(FootprintClearingTest, FirstClearToFinishDoesNotResetAnother) {
		const glm::vec2 tree{2.0F, 2.0F};
		const glm::vec2 bush{6.0F, 6.0F};
		plantTrees({tree}, {bush});
		createColonist({1.0F, 1.0F}, {tree});
		auto stripper = createColonist({30.0F, 30.0F}, {});
		remember(*world->getComponent<Memory>(stripper), bush, kBush);
		world->getComponent<Inventory>(stripper)->addItem("Berry", 5); // fed: he strips the bush only to clear it

		ASSERT_TRUE(runUntil([&] { return !treeStands(tree); }, 3000, stripper)) << "precondition: the tree is felled first";
		auto* task = world->getComponent<Task>(stripper);
		const auto clearing = [&] { return ecs::testing::isRunning(ecs::testing::shippedEntries(), *task, "clear_site"); };
		ASSERT_TRUE(clearing()) << "precondition: he is on his way to the bush";
		const uint64_t goalId = task->chain.goal.goalId;

		bool kept = true;
		runUntil(
			[&] {
				kept = kept && clearing() && task->chain.goal.goalId == goalId;
				return false;
			},
			60,
			stripper
		);
		EXPECT_TRUE(kept) << "the tree falling must not reset his clear";

		ecs::setPosition(*world, stripper, task->targetPosition);
		task->state = TaskState::Arrived;
		bool harvested = false;
		bool sameClear = true;
		ASSERT_TRUE(runUntil([&] {
			const bool harvesting = ecs::testing::isPerforming(*world->getComponent<Action>(stripper), "clear");
			sameClear = sameClear && (harvested || harvesting || task->chain.goal.goalId == goalId);
			harvested = harvested || harvesting;
			return harvested && !harvesting;
		})) << "he harvests the bush";
		EXPECT_TRUE(sameClear) << "on the clear he set out on";
		EXPECT_FALSE(treeStands(bush, kBush)) << "that harvest removed the bush";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "both are cleared";
		EXPECT_FALSE(treeStands(tree));
	}

	// A footprint over a chunk whose flora isn't placed yet is not known to be clear: the site waits in
	// Clearing, and moves on once the chunk is placed and holds nothing.
	TEST_F(FootprintClearingTest, SiteOverAnUnplacedChunkWaitsInClearing) {
		EXPECT_FALSE(runUntil([&] { return phase() != StructureBlueprint::BuildPhase::Clearing; }, 300))
			<< "nothing placed under the footprint yet";
		placeBareChunk({4.0F, 4.0F});
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
	}

	// The same just west of the seam on a sheet that wraps: the footprint's chunk is held, and checked, as (-1, 0).
	TEST_F(FootprintClearingTest, SiteJustWestOfTheSeamClearsOnceItsChunkIsPlaced) {
		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		reshapeSite({{-12000, 4000}, {-4000, 4000}, {-4000, 12000}, {-12000, 12000}});
		placeBareChunk({-8.0F, 8.0F});
		ASSERT_EQ(world::heldChunkOf(fromLanding(-8.0F, 8.0F)), world::ChunkCoordinate(world::Sheet::Main, -1, 0));
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
	}

	// Past Clearing the footprint is not rescanned each pass, but it is checked once more as the materials
	// complete: a tree placed under it after the site left Clearing sends it back to Clearing instead of
	// into UnderConstruction.
	TEST_F(FootprintClearingTest, BlockerFoundEnteringConstructionReturnsTheSiteToClearing) {
		placeBareChunk({4.0F, 4.0F});
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));

		plantTrees({{3.0F, 3.0F}}); // the chunk's flora, placed late
		runUntil([] { return false; }, 120);
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials) << "no rescan while awaiting materials";

		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};
		bool built = false;
		runUntil(
			[&] {
				built = built || phase() == StructureBlueprint::BuildPhase::UnderConstruction;
				return phase() == StructureBlueprint::BuildPhase::Clearing;
			},
			300
		);
		EXPECT_FALSE(built) << "never entered UnderConstruction over the tree";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);
	}

	// What a clear can't carry drops just outside the footprint, not on the ground the site will stand on.
	TEST_F(FootprintClearingTest, AClearsSurplusDropsOutsideTheFootprint) {
		std::vector<glm::vec2> drops;
		world->getSystem<ActionSystem>().setDropResourceCallback([&](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y; drops.emplace_back(x, y); });
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}};
		plantTrees(trees);
		createColonist({1.0F, 1.0F}, trees);

		ASSERT_TRUE(runUntil([&] { return !treeStands(trees[0]); })) << "the tree is felled";
		ASSERT_EQ(drops.size(), 1U) << "six of the twenty wood do not fit the arms";
		const glm::vec2 at = drops.front();
		EXPECT_TRUE(at.x < 0.0F || at.x > 8.0F || at.y < 0.0F || at.y > 8.0F) << "dropped at (" << at.x << ", " << at.y << ")";
		EXPECT_LT(glm::distance(at, trees[0]), 3.0F) << "beside the footprint edge nearest the tree";
	}

	// A loose pile lying on the footprint neither holds the site back nor is built over: as the site
	// enters construction it is dropped again just outside.
	TEST_F(FootprintClearingTest, APileOnTheFootprintIsMovedOffWhenBuildingStarts) {
		struct Drop {
			glm::vec2 at;
			uint32_t  quantity;
			glm::vec2 fallback;
		};
		std::vector<Drop> drops;
		construction->setDropResourceCallback([&](const std::string&, world::WorldPoint at, uint32_t quantity, world::WorldPoint fallback) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
			drops.push_back({{x, y}, quantity, world::offset(kLanding, fallback)});
		});
		placeBareChunk({4.0F, 4.0F});
		const EntityID pile = world->createEntity();
		ecs::setPosition(*world, pile, fromLanding(5.0F, 4.0F));
		world->addComponent<Appearance>(pile, Appearance{"Berry", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId("Berry"), fromLanding(5.0F, 4.0F), 7);
		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }, 300)) << "the pile does not block the site";
		EXPECT_FALSE(world->isAlive(pile));
		ASSERT_EQ(drops.size(), 1U);
		EXPECT_EQ(drops.front().quantity, 7U);
		EXPECT_GT(drops.front().at.x, 8.0F) << "out past the nearest edge";
		EXPECT_EQ(drops.front().fallback, glm::vec2(5.0F, 4.0F)) << "with no ground past the edge, the search restarts from the old spot";
	}

	// A foundation is built on bare ground. Grass is not harvestable, so it never holds the site in
	// Clearing; as building starts it is gone from the footprint, a placed thing to carry is dropped
	// again just outside as a pile is, and what grows outside the footprint is left alone.
	TEST_F(FootprintClearingTest, TheFootprintIsBaredWhenBuildingStarts) {
		registerGrass();

		std::vector<glm::vec2> drops;
		construction->setDropResourceCallback([&](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
			EXPECT_EQ(defName, "Berry");
			EXPECT_EQ(quantity, 1U);
			drops.emplace_back(x, y);
		});

		const glm::vec2				 tuft{3.0F, 3.0F};
		const glm::vec2				 berry{5.0F, 4.0F};
		const glm::vec2				 outside{9.0F, 3.0F};
		const world::ChunkCoordinate coord = world::heldChunkOf(fromLanding(4.0F, 4.0F));
		assets::AsyncChunkPlacementResult chunk;
		chunk.coord = coord;
		chunk.spatialIndex.insert({.defName = kGrass, .offset = assets::ChunkOffset::of(kLanding + tuft)});
		chunk.spatialIndex.insert({.defName = "Berry", .offset = assets::ChunkOffset::of(kLanding + berry)});
		chunk.spatialIndex.insert({.defName = kGrass, .offset = assets::ChunkOffset::of(kLanding + outside)});
		executor.storeChunkResult(std::move(chunk));
		processed.insert(coord);
		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }, 300)) << "grass does not block the site";
		const assets::SpatialIndex* index = executor.getChunkIndex(coord);
		EXPECT_FALSE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + tuft), kGrass)) << "no grass is built over";
		EXPECT_FALSE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + berry), "Berry"));
		EXPECT_TRUE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + outside), kGrass)) << "grass beside the site still grows";
		ASSERT_EQ(drops.size(), 1U) << "the berry is dropped again, not lost";
		EXPECT_GT(drops.front().x, 8.0F) << "out past the nearest edge";
	}

	// A foundation the dev tools complete at once skips the clear and the start of building. Its ground
	// is bared all the same, the tree standing on it included.
	TEST_F(FootprintClearingTest, AFoundationCompletedAtOnceIsBaredToo) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});

		ASSERT_TRUE(construction->forceCompleteBlueprint(site));
		runUntil([] { return false; }, 60);
		EXPECT_FALSE(treeStands(tree));
	}

	// The footprint is the foundation's ring, not its bounding box. A tree in an L's notch neither holds
	// the site in Clearing nor is felled; the one on the floor is, and what that clear can't carry drops
	// just past the floor's nearest edge, which here opens onto the notch.
	TEST_F(FootprintClearingTest, AnLShapedSiteClearsItsFloorAndLeavesItsNotch) {
		reshapeSite(lShapedRing());
		std::vector<glm::vec2> drops;
		world->getSystem<ActionSystem>().setDropResourceCallback([&](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y; drops.emplace_back(x, y); });
		const glm::vec2 floor{3.0F, 6.5F};
		const glm::vec2 notch{6.0F, 6.0F};
		plantTrees({floor, notch});
		createColonist({1.0F, 1.0F}, {floor, notch});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "the notch's tree does not hold the site";
		EXPECT_FALSE(treeStands(floor));
		EXPECT_TRUE(treeStands(notch)) << "nothing is built in the notch, so its tree is left";
		ASSERT_EQ(drops.size(), 1U) << "six of the twenty wood do not fit the arms";
		EXPECT_FALSE(onRing(lShapedRing(), drops.front())) << "dropped at (" << drops.front().x << ", " << drops.front().y << ")";
		const glm::vec2 drop = drops.front();
		EXPECT_TRUE(drop.x > 4.0F && drop.x < 5.0F && drop.y > 4.0F && drop.y < 8.0F)
			<< "past the inner edge into the notch (x in 4-5, y in 4-8), not past the top or west edge, at (" << drop.x << ", " << drop.y << ")";
	}

	// Baring follows the ring too: grass, a placed stone to carry, and a loose pile on the floor go, the
	// same three in the notch stay, and what is carried off lands outside the ring.
	TEST_F(FootprintClearingTest, AnLShapedSiteIsBaredOnlyWhereItsFloorGoes) {
		registerGrass();
		reshapeSite(lShapedRing());
		std::vector<glm::vec2> drops;
		construction->setDropResourceCallback([&](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y; drops.emplace_back(x, y); });

		const glm::vec2				 floorTuft{2.0F, 6.0F};
		const glm::vec2				 notchTuft{6.0F, 6.0F};
		const glm::vec2				 floorStone{6.0F, 3.0F};
		const glm::vec2				 notchStone{7.0F, 5.0F};
		const world::ChunkCoordinate coord = world::heldChunkOf(fromLanding(4.0F, 4.0F));
		assets::AsyncChunkPlacementResult chunk;
		chunk.coord = coord;
		chunk.spatialIndex.insert({.defName = kGrass, .offset = assets::ChunkOffset::of(kLanding + floorTuft)});
		chunk.spatialIndex.insert({.defName = kGrass, .offset = assets::ChunkOffset::of(kLanding + notchTuft)});
		chunk.spatialIndex.insert({.defName = "Berry", .offset = assets::ChunkOffset::of(kLanding + floorStone)});
		chunk.spatialIndex.insert({.defName = "Berry", .offset = assets::ChunkOffset::of(kLanding + notchStone)});
		executor.storeChunkResult(std::move(chunk));
		processed.insert(coord);

		const auto pileAt = [&](glm::vec2 at) {
			const EntityID pile = world->createEntity();
			ecs::setPosition(*world, pile, kLanding + at);
			world->addComponent<Appearance>(pile, Appearance{"Berry", 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId("Berry"), kLanding + at, 4);
			return pile;
		};
		const EntityID floorPile = pileAt({2.0F, 2.0F});
		const EntityID notchPile = pileAt({6.0F, 7.0F});
		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }, 300));
		const assets::SpatialIndex* index = executor.getChunkIndex(coord);
		EXPECT_FALSE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + floorTuft), kGrass));
		EXPECT_TRUE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + notchTuft), kGrass)) << "grass in the notch still grows";
		EXPECT_FALSE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + floorStone), "Berry"));
		EXPECT_TRUE(index->contains(assets::metersInChunk(world::WorldGrid::active(), coord, kLanding + notchStone), "Berry")) << "a stone in the notch is not carried off";
		EXPECT_FALSE(world->isAlive(floorPile));
		EXPECT_TRUE(world->isAlive(notchPile)) << "a pile in the notch is not moved";
		ASSERT_EQ(drops.size(), 2U) << "the floor's stone and pile";
		for (const glm::vec2& drop : drops) {
			EXPECT_FALSE(onRing(lShapedRing(), drop)) << "dropped at (" << drop.x << ", " << drop.y << ")";
			EXPECT_LT(std::min(glm::distance(drop, floorStone), glm::distance(drop, glm::vec2{2.0F, 2.0F})), 2.7F)
				<< "set down beside the ring's nearest edge to the stone or pile it carried, not across the site, at (" << drop.x << ", " << drop.y << ")";
		}
	}

	// A packaged item lying on the floor is set down off the site as building starts, through the game's
	// set-down rule, as a pile is dropped off it. One in the notch stays, and so does one a colonist is
	// carrying, one on its way to be fetched, and one whose placement is on the footprint itself.
	TEST_F(FootprintClearingTest, APackagedItemOnTheFloorIsSetDownOffTheSiteWhenBuildingStarts) {
		reshapeSite(lShapedRing());
		placeBareChunk({4.0F, 4.0F});
		std::vector<glm::vec2> asked;
		construction->setPackagedSetDownCallback([&](world::WorldPoint at) {
			asked.push_back(world::offset(kLanding, at));
			return at;
		});
		const auto packagedAt = [&](glm::vec2 at, std::optional<glm::vec2> target, bool carried) {
			const EntityID item = world->createEntity();
			ecs::setPosition(*world, item, kLanding + at);
			world->addComponent<Appearance>(item, Appearance{"Crate_ClearTest"});
			world->addComponent<Packaged>(item, Packaged{test::pointFromLanding(target), carried});
			return item;
		};
		const glm::vec2 awayTarget{20.0F, 20.0F};
		const EntityID	waiting = packagedAt({2.0F, 6.0F}, std::nullopt, false);
		const EntityID	bound = packagedAt({2.0F, 3.0F}, awayTarget, false);
		const EntityID	inNotch = packagedAt({6.0F, 6.0F}, std::nullopt, false);
		const EntityID	carried = packagedAt({2.0F, 2.0F}, awayTarget, true);
		const EntityID	placedHere = packagedAt({6.0F, 2.0F}, glm::vec2{6.0F, 2.0F}, false);
		const EntityID	fetched = packagedAt({3.0F, 1.0F}, awayTarget, false);
		// A colonist on his way to fetch it, on the placing chain, who decides nothing else meanwhile (no decision trace).
		const EntityID fetcher = world->createEntity();
		ecs::setPosition(*world, fetcher, fromLanding(30.0F, 30.0F));
		world->addComponent<NeedsComponent>(fetcher, ecs::testing::shippedNeeds());
		world->addComponent<Memory>(fetcher, Memory{});
		world->addComponent<Inventory>(fetcher, Inventory::createForColonist());
		world->addComponent<Task>(fetcher, Task{});
		world->addComponent<Action>(fetcher, Action{});
		ChainTarget package;
		package.identity = EntityKey{fetched};
		package.position = fromLanding(3.0F, 1.0F);
		package.goal = package.position;
		ChainTarget spot;
		spot.identity = PointPlace{};
		spot.position = kLanding + awayTarget;
		spot.goal = kLanding + awayTarget;
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world, ecs::testing::shippedEntries(), fetcher, "place_packaged", 0,
				{.target = package, .destination = spot, .entryKind = ChainEntryKind::Work}
			),
			ChainRun::Running
		);
		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }, 300)) << "packaged items do not hold the site";
		const auto at = [&](EntityID item) { return world::offset(kLanding, world->getComponent<ecs::Location>(item)->point); };
		EXPECT_FALSE(onRing(lShapedRing(), at(waiting))) << "at (" << at(waiting).x << ", " << at(waiting).y << ")";
		EXPECT_FALSE(onRing(lShapedRing(), at(bound))) << "at (" << at(bound).x << ", " << at(bound).y << ")";
		EXPECT_EQ(world->getComponent<Packaged>(bound)->targetPosition, std::optional<world::WorldPoint>(kLanding + awayTarget)) << "its placement still stands";
		EXPECT_EQ(asked.size(), 2U) << "the set-down rule is asked once for each item moved";
		EXPECT_EQ(at(inNotch), glm::vec2(6.0F, 6.0F));
		EXPECT_EQ(at(carried), glm::vec2(2.0F, 2.0F));
		EXPECT_EQ(at(placedHere), glm::vec2(6.0F, 2.0F));
		EXPECT_EQ(at(fetched), glm::vec2(3.0F, 1.0F));
	}

	// A packaged storage container with goods in it, set down off the site as building starts, is listed where it now
	// lies in the storage container list.
	TEST_F(FootprintClearingTest, APackagedStorageContainerSetDownOffTheSiteIsListedWhereItNowLies) {
		reshapeSite(lShapedRing());
		placeBareChunk({4.0F, 4.0F});
		const glm::vec2 from{2.0F, 6.0F};
		const glm::vec2 to{12.0F, 12.0F};
		construction->setPackagedSetDownCallback([&](world::WorldPoint) { return kLanding + to; });
		assets::AssetDefinition containerDef;
		containerDef.defName = "StorageContainer_ClearTest";
		containerDef.label = containerDef.defName;
		containerDef.capabilities.storage = assets::StorageCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(containerDef));
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + from);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer_ClearTest"});
		Inventory goods = Inventory::createForStorage();
		goods.addItem("Berry", 3);
		world->addComponent<Inventory>(container, std::move(goods));
		world->addComponent<StorageConfiguration>(container, StorageConfiguration{});
		world->addComponent<Packaged>(container, Packaged{});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		const uint32_t containerId = assets::AssetRegistry::Get().getDefNameId("StorageContainer_ClearTest");
		const auto	   storageMask = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + from, containerId, storageMask);
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + to, containerId, storageMask);
		const auto listedAt = [&]() -> std::optional<glm::vec2> {
			uint64_t stamp = 0;
			for (const queries::KnownStorageContainer& known : world->getSystem<AIDecisionSystem>().storageContainers(stamp)) {
				if (known.storageContainer == container) {
					return world::offset(kLanding, known.position);
				}
			}
			return std::nullopt;
		};
		ASSERT_EQ(listedAt(), from);
		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }, 300));
		ASSERT_EQ(world::offset(kLanding, world->getComponent<ecs::Location>(container)->point), to);
		EXPECT_EQ(listedAt(), to);
	}

	// The blockers rank by the whole trip, to the tree and on to the site, so the one by the site's middle goes before one
	// nearer the colonist at its corner.
	TEST_F(FootprintClearingTest, TheBlockerNearestTheWholeTripIsClearedFirst) {
		const glm::vec2 corner{0.5F, 0.5F};
		const glm::vec2 middle{3.5F, 4.0F};
		plantTrees({corner, middle});
		createColonist({-6.0F, 1.0F}, {corner, middle});

		ASSERT_TRUE(runUntil([&] { return !treeStands(corner) || !treeStands(middle); }));
		EXPECT_FALSE(treeStands(middle)) << "the tree by the site's middle is cleared first";
		EXPECT_TRUE(treeStands(corner));
	}

	// The cut a clear makes needs the tool its tree names: without it the colonist is offered no clear of it, and no row
	// stands for the clear; with it he clears the tree.
	TEST_F(FootprintClearingTest, AClearNeedsTheToolItsTreeNames) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition axe;
		axe.defName = "Axe_ClearTest";
		axe.label = "Axe";
		axe.toolType = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.capabilities.carryable = assets::CarryableCapability{1};
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		registry.registerTestDefinition(std::move(axe));
		assets::AssetDefinition needsAnAxe = *registry.getDefinition(kTree);
		needsAnAxe.capabilities.harvestable->requiredToolType = "Axe";
		registry.registerTestDefinition(std::move(needsAnAxe));
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});

		runUntil([] { return false; }, 120);
		EXPECT_TRUE(treeStands(tree)) << "cut without an axe";
		const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
		EXPECT_TRUE(std::ranges::none_of(options, [](const EvaluatedOption& option) {
			return option.chainGoalId != 0 &&
				   GoalTaskRegistry::Get().getGoal(option.chainGoalId)->type == GoalType::Clear;
		})) << "a row stands for a clear he cannot make";

		world->getComponent<Inventory>(colonist)->addItem("Axe_ClearTest", 1);
		EXPECT_TRUE(runUntil([&] { return !treeStands(tree); })) << "the axe in his pack lets him clear it";
	}

	// The clear reads as the tree it cuts in the decision, the task, and the task list's action line, and the card as a
	// harvest's.
	TEST_F(FootprintClearingTest, AClearReadsAsTheTreeItCuts) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});

		ASSERT_TRUE(runUntil([&] { return world->getComponent<Action>(colonist)->isActive(); }));
		const Task& task = *world->getComponent<Task>(colonist);
		EXPECT_EQ(task.reason, "Clearing Clear Test Tree from build site");
		EXPECT_EQ(world->getComponent<Action>(colonist)->values->label, "Harvest");
		const std::string* card = world->getSystem<AIDecisionSystem>().workCardOf(task);
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Harvesting");
	}

	// A tree another colonist clears ahead of the one offered is shown as its own Reserved row, naming him.
	TEST_F(FootprintClearingTest, ABlockerAnotherClearsAheadOfTheOneOfferedIsShownReserved) {
		const glm::vec2 nearTree{2.0F, 2.0F};
		const glm::vec2 farTree{6.0F, 6.0F};
		plantTrees({nearTree, farTree});
		const EntityID first = createColonist({1.0F, 1.0F}, {nearTree});
		const EntityID second = createColonist({1.0F, 1.0F}, {nearTree, farTree});

		// Both decide in the update the site's clear goal is first offered, the first ahead of the second.
		ASSERT_TRUE(runUntil([&] { return clearing(first); }));
		EXPECT_EQ(
			clearRows(second),
			(std::vector<std::string>{"Clearing Clear Test Tree from build site", "Clearing Clear Test Tree from build site (reserved by another colonist)"})
		);
		EXPECT_TRUE(clearing(second));
		EXPECT_EQ(world::offset(kLanding, world->getComponent<Task>(second)->chain.source.position), farTree);
	}

	// Every blocker he knows held by others reads as the clear's one row, Reserved, naming the holder.
	TEST_F(FootprintClearingTest, EveryBlockerHeldByAnotherReadsAsTheClearReserved) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID first = createColonist({1.0F, 1.0F}, {tree});
		const EntityID second = createColonist({1.0F, 1.0F}, {tree});

		ASSERT_TRUE(runUntil([&] { return clearing(first); }, 3000, first));
		EXPECT_EQ(clearRows(second), (std::vector<std::string>{"Clearing Clear Test Tree from build site (reserved by another colonist)"}));
		EXPECT_FALSE(clearing(second));
	}

	// A clearer on his way to a tree the site's outline was cut back from lets the clear go at his next decision: nothing
	// is left to clear there. A tree he does not know holds what is left of the site in Clearing, so no other work of its
	// rung takes him from the walk.
	TEST_F(FootprintClearingTest, AClearerLetsGoATreeTheSiteNoLongerStandsOn) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree, {2.0F, 4.0F}});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		reshapeSite({{0, 0}, {4000, 0}, {4000, 8000}, {0, 8000}});
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a tree off the site";
		EXPECT_TRUE(treeStands(tree));
	}

	// A clearer on his way to a tree he comes to know is gone (cut by another, or seen gone) lets the clear go at once: a
	// walk to a thing he has forgotten ends, and nothing holds the clear.
	TEST_F(FootprintClearingTest, AClearerLetsGoATreeHeForgets) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree, {2.0F, 4.0F}});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + tree, assets::AssetRegistry::Get().getDefNameId(kTree));
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a tree he forgot";
	}

	// A site cancelled while he walks to its tree takes its clear goal with it, and he lets the clear go.
	TEST_F(FootprintClearingTest, AClearerLetsGoASiteCancelledOnHisWay) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		construction->cancelBlueprint(site);
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a cancelled site";
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty());
		EXPECT_TRUE(treeStands(tree));
	}

	// An order to demolish a site nothing was built on yet removes it (ConstructionSystem::decideDeconstruct, with no work
	// to undo), and with it the clear goal.
	TEST_F(FootprintClearingTest, AClearerLetsGoASiteOrderedDemolishedOnHisWay) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		world->getComponent<StructureBlueprint>(site)->demolishing = true;
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a site ordered demolished";
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty());
		EXPECT_TRUE(treeStands(tree));
	}

	// A colonist carrying an armful of Wood to a storage container that still wants it finishes the delivery before he
	// takes up a clear of a site whose trees yield Wood, whatever the clear's rung: dropping the armful to cut more of
	// the same is the loop the two-hand guard stops.
	TEST_F(FootprintClearingTest, AWoodArmfulOnItsWayToStorageIsDeliveredBeforeAClear) {
		const glm::vec2 tree{2.0F, 2.0F};
		const glm::vec2 containerAt{20.0F, 4.0F};
		plantTrees({tree});
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerAt);
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.addRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask stock;
		stock.type = GoalType::Haul;
		stock.owner = GoalOwner::StorageGoalSystem;
		stock.destinationEntity = container;
		stock.destinationPosition = kLanding + containerAt;
		stock.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("Wood")};
		stock.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(stock));
		const EntityID colonist = createColonist({10.0F, 4.0F}, {});
		ASSERT_GT(ecs::addArmful(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get(), "Wood", 10), 0U);
		const auto delivering = [&] {
			const Task& task = *world->getComponent<Task>(colonist);
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.carried;
		};
		ASSERT_TRUE(runUntil(delivering, 60, colonist)) << "precondition: he sets out with the armful";

		remember(*world->getComponent<Memory>(colonist), tree);
		ASSERT_TRUE(runUntil([] { return !GoalTaskRegistry::Get().getGoalsOfType(GoalType::Clear).empty(); }, 60, colonist));
		bool kept = true;
		runUntil(
			[&] {
				kept = kept && delivering() && world->getComponent<Inventory>(colonist)->isHolding("Wood");
				return false;
			},
			60, colonist
		);
		EXPECT_TRUE(kept) << "dropped the armful for the clear";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") > 0; })) << "delivered";
		EXPECT_TRUE(treeStands(tree)) << "cleared before the delivery";
		EXPECT_TRUE(runUntil([&] { return !treeStands(tree); })) << "the clear follows the delivery";
	}

	// A long diagonal strip's bounding box is many times its area: only what stands on the strip is cleared.
	TEST_F(FootprintClearingTest, ADiagonalStripClearsOnlyTheStrip) {
		reshapeSite({{0, 0}, {2000, 0}, {22000, 20000}, {20000, 20000}});
		const glm::vec2 onStrip{11.0F, 10.0F};
		const glm::vec2 offStrip{5.0F, 15.0F};
		plantTrees({onStrip, offStrip});
		createColonist({1.0F, 1.0F}, {onStrip, offStrip});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_FALSE(treeStands(onStrip));
		EXPECT_TRUE(treeStands(offStrip)) << "inside the strip's bounding box but off the strip";
	}

} // namespace ecs::test
