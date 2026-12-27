// One scene of the whole game plays the same at every test place. Two colonists run the shipped behaviors through every sim system at once. One stands by a station that wants berries, sees a berry
// tree he does not know of past a boulder, remembers it, claims the harvest the station wants, walks round the
// boulder, and harvests it. The other carries Wood to a door site in a built wall he knows, and builds it from a
// blueprint to complete.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainWiring.test.h"
#include "ConstructionSystem.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "PhysicsSystem.h"
#include "PlacedNothing.test.h"
#include "PlayerVisibilitySystem.h"
#include "ShippedPriorityConfig.test.h"
#include "TimeSystem.h"
#include "VisionSystem.h"
#include "WallCollisionSystem.h"

#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../PlaceRounding.test.h"
#include "../GoalTaskRegistry.h"
#include "../ShippedConfig.test.h"
#include "../TestPlanetClock.test.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Colonist.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/WorkQueue.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeDef.test.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>

#include <vision/globe/SeenArea.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		// Chosen for its idle walks: most seeds walk the harvester past the boulder, where the few degrees north turns near a
		// pole decide which half second he first sees the tree in.
		constexpr std::uint64_t kSessionSeed = 4;
		constexpr float			kTick = 0.1F;
		constexpr int			kTicks = 1500;
		constexpr const char*	kTreeDefName = "Test_GameSceneBerryTree";
		constexpr const char*	kBoulderDefName = "Test_GameSceneBoulder";
		constexpr const char*	kRecipeDefName = "Recipe_GameSceneBerries";

		// The scene, in metres from the boulder, whose box lies square to north where it stands: near a pole north a few metres
		// off is another way.
		constexpr glm::vec2 kHarvesterAt{-6.0F, 0.0F};
		constexpr glm::vec2 kBoulder{0.0F, 0.0F};
		constexpr float		kBoulderHalfExtent = 1.0F;
		constexpr glm::vec2 kTree{6.0F, 0.0F};
		constexpr glm::vec2 kBuilderAt{5.0F, -20.0F};
		constexpr glm::vec2 kWallNorth{11.0F, -24.0F};
		constexpr glm::vec2 kWallSouth{11.0F, -16.0F};
		constexpr glm::vec2 kDoorAt{11.0F, -20.0F};

		struct Known {
			std::uint32_t defNameId;
			glm::dvec2	  meters;
		};

		struct Played {
			int								 harvestedAt = -1; // the tick
			int								 builtAt = -1;
			bool							 treeSeen = false;
			double							 closestToBoulder = 1.0e9;
			std::vector<std::vector<Known>>	 remembered; // per colonist
			std::vector<bool>				 seen;		 // over the ground about, a spot every two metres
		};

		EntityID addColonist(World& world, world::WorldPoint at, const char* name) {
			const EntityID colonist = world.createEntity();
			setPosition(world, colonist, at);
			world.addComponent<Colonist>(colonist, Colonist{name});
			world.addComponent<AgentRadius>(colonist, AgentRadius{});
			world.addComponent<Velocity>(colonist, Velocity{{0.0F, 0.0F}});
			world.addComponent<MovementTarget>(colonist, MovementTarget{at, 2.0F, false});
			NeedsComponent needs = testing::shippedNeeds();
			for (const char* need : {"hunger", "thirst", "energy", "bladder", "digestion"}) {
				needs.get(need).value = 100.0F;
			}
			world.addComponent<NeedsComponent>(colonist, std::move(needs));
			world.addComponent<Memory>(colonist, Memory{});
			world.getComponent<Memory>(colonist)->owner = colonist;
			world.addComponent<Inventory>(colonist, Inventory::createForColonist());
			world.addComponent<Task>(colonist, Task{});
			world.addComponent<DecisionTrace>(colonist, DecisionTrace{});
			world.addComponent<SourceReachMemo>(colonist, SourceReachMemo{});
			world.addComponent<Appearance>(colonist, Appearance{"Human"});
			world.addComponent<Action>(colonist, Action{});
			joinColony(world, colonist);
			return colonist;
		}

		Played playScene(const world::test::TestPlace& place) {
			GoalTaskRegistry::Get().clear();
			const world::test::TestPoints at{world::test::pointAt(place)};
			const auto					  point = [&](glm::vec2 meters) { return at(meters.x, meters.y); };
			const world::WorldPoint		  origin = at.origin;
			assets::AssetRegistry&		  registry = assets::AssetRegistry::Get();

			// The boulder and the tree, filed in their chunks; every other chunk round the scene placed empty.
			assets::PlacementExecutor				   executor(registry);
			{
				std::vector<assets::AsyncChunkPlacementResult> results;
				for (const auto& [defName, where] : {std::pair{kBoulderDefName, kBoulder}, std::pair{kTreeDefName, kTree}}) {
					const world::WorldPoint		 placed = point(where);
					const world::ChunkCoordinate coord = placed.chunk();
					auto found = std::ranges::find_if(results, [&](const assets::AsyncChunkPlacementResult& result) { return result.coord == coord; });
					if (found == results.end()) {
						results.push_back(assets::AsyncChunkPlacementResult{.coord = coord});
						found = std::prev(results.end());
					}
					found->spatialIndex.insert({.defName = defName, .offset = assets::ChunkOffset::of(placed)});
				}
				for (assets::AsyncChunkPlacementResult& result : results) {
					executor.storeChunkResult(std::move(result));
				}
			}
			placeNothingElsewhere(executor, world::test::chunksAround(origin.chunk(), 3));
			world::globe::test_support::MadeUpGround ground(world::WorldGrid::active().planet());
			ground.stand(origin.place(), 150.0);
			placeEveryChunk(ground.keeper());

			// A built wall north to south, its door not built yet.
			construction::ConstructionWorld			construction;
			const world::Frame						wallFrame = world::Frame::at(origin);
			const construction::SegmentCommitResult wall =
				construction.commitSegment(wallFrame, wallFrame.millimeters(point(kWallNorth)), wallFrame.millimeters(point(kWallSouth)), "Wood", "Standard", construction::kInvalidFoundation, construction.version());
			EXPECT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			const construction::OpeningId door = construction.addOpening(wall.createdSegments.front(), 0.5F, "Door", "Wood", "Regular");
			EXPECT_NE(door, construction::kInvalidOpening);

			World world(kSessionSeed);
			world.registerSystem<TimeSystem>(testPlanetClock());
			auto& decisions = world.registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
			auto& nav = world.registerSystem<NavigationSystem>();
			auto& vision = world.registerSystem<VisionSystem>();
			auto& visibility = world.registerSystem<PlayerVisibilitySystem>();
			auto& actions = world.registerSystem<ActionSystem>(testing::shippedActions());
			world.registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
			nav.setGround(&ground.keeper());
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&construction);
			decisions.setNavigationSystem(&nav);
			vision.setUpdateInterval(1);
			vision.setPlacementData(&executor);
			vision.setGround(&ground.keeper());
			vision.setConstructionWorld(&construction);
			visibility.setConstructionWorld(&construction);
			std::vector<EntityID> pendingRemoval;
			actions.setTakeSourceCallback([&](const std::string& defName, world::WorldPoint where, ActionSystem::SourceTake take, float seconds) {
				return takeWorldSource(executor, world, pendingRemoval, defName, where, take, seconds);
			});
			decisions.setSourceRegrowthCallback([&](std::uint32_t defNameId, world::WorldPoint where, double now) {
				return worldSourceRegrowingUntil(executor, defNameId, where, now);
			});
			testing::WiredChains chains = testing::WiredChains::of(
				testing::shippedEntries(), testing::shippedActions(), &testing::shippedThoughtTypes(), testing::shippedVocabulary()
			);
			EXPECT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
			testing::wireChains(world, testing::shippedEntries(), chains);

			// The station that wants berries, and the cut of a berry tree it raises.
			const EntityID station = world.createEntity();
			setPosition(world, station, point(kHarvesterAt));
			world.addComponent<WorkQueue>(station).addJob(kRecipeDefName, 1);
			world.addComponent<Inventory>(station, Inventory::createForStorage());
			GoalTask craft;
			craft.type = GoalType::Craft;
			craft.owner = GoalOwner::CraftingGoalSystem;
			craft.destinationEntity = station;
			craft.destinationPosition = point(kHarvesterAt);
			craft.status = GoalStatus::Blocked;
			GoalTask cut;
			cut.type = GoalType::Harvest;
			cut.owner = GoalOwner::CraftingGoalSystem;
			cut.destinationEntity = station;
			cut.destinationPosition = point(kHarvesterAt);
			cut.yieldDefNameId = registry.getDefNameId("Berry");
			cut.status = GoalStatus::Available;
			cut.parentGoalId = GoalTaskRegistry::Get().createGoal(std::move(craft));
			GoalTaskRegistry::Get().createGoal(std::move(cut));

			// The door's site, waiting on its Wood.
			const EntityID site = world.createEntity();
			setPosition(world, site, point(kDoorAt));
			world.addComponent<Structure>(site, Structure{StructureKind::Opening, static_cast<std::uint64_t>(door)});
			StructureBlueprint blueprint;
			blueprint.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
			blueprint.required = {{"Wood", 3}};
			blueprint.workTotal = 20.0F;
			world.addComponent<StructureBlueprint>(site, std::move(blueprint));

			const EntityID harvester = addColonist(world, point(kHarvesterAt), "Harvester");
			const EntityID builder = addColonist(world, point(kBuilderAt), "Builder");
			addItem(*world.getComponent<Inventory>(builder), "Wood", 3);
			Skills skills;
			skills.setLevel("Construction", 5.0F);
			world.addComponent<Skills>(builder, std::move(skills));
			for (const construction::SegmentId id : wall.createdSegments) {
				world.getComponent<Memory>(builder)->rememberSegment(static_cast<std::uint64_t>(id));
			}
			nav.finishPendingBuilds();

			Played					 played;
			const std::uint32_t		 treeId = registry.getDefNameId(kTreeDefName);
			const auto&				 time = world.getSystem<TimeSystem>();
			const glm::dvec2		 boulder = world::offsetExact(origin, point(kBoulder));
			for (int tick = 0; tick < kTicks; ++tick) {
				world.update(kTick);
				if (const auto* building = world.getComponent<StructureBlueprint>(site); building != nullptr && building->phase == StructureBlueprint::BuildPhase::Complete && played.builtAt < 0) {
					played.builtAt = tick;
				}
				const glm::dvec2 harvesterAt = world::offsetExact(origin, world.getComponent<Location>(harvester)->point);
				played.closestToBoulder = std::min(played.closestToBoulder, glm::length(harvesterAt - boulder));
				if (played.harvestedAt < 0 && worldSourceRegrowingUntil(executor, treeId, point(kTree), time.simulationSeconds()).has_value()) {
					played.harvestedAt = tick;
				}
				if (played.harvestedAt >= 0 && played.builtAt >= 0) {
					break;
				}
			}

			for (const EntityID colonist : {harvester, builder}) {
				const Memory&	   memory = *world.getComponent<Memory>(colonist);
				std::vector<Known> known;
				for (const auto& [key, thing] : memory.knownWorldEntities) {
					known.push_back({thing.defNameId, world::offsetExact(origin, thing.position)});
					played.treeSeen = played.treeSeen || (colonist == harvester && thing.defNameId == treeId);
				}
				for (const auto& [entity, sighting] : memory.knownDynamicEntities) {
					known.push_back({sighting.defNameId, world::offsetExact(origin, sighting.lastKnownPosition)});
				}
				std::ranges::sort(known, {}, [](const Known& each) { return std::pair(each.defNameId, std::pair(std::round(each.meters.x), std::round(each.meters.y))); });
				played.remembered.push_back(std::move(known));
			}

			// The seen record, once everything pending is committed.
			for (int frame = 0; frame < 5000 && (visibility.seenArea().shapesPending() > 0 || visibility.seenArea().sweepsWaiting() > 0); ++frame) {
				world.update(kTick);
			}
			for (double y = -60.0; y <= 60.0; y += 2.0) {
				for (double x = -60.0; x <= 60.0; x += 2.0) {
					played.seen.push_back(visibility.isSeen(at(x, y)));
				}
			}
			GoalTaskRegistry::Get().clear();
			return played;
		}

		class GameAtEveryPlace : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();

				assets::AssetDefinition berry;
				berry.defName = "Berry";
				berry.label = "Berry";
				berry.itemProperties = assets::ItemProperties{};
				berry.itemProperties->stackSize = 20;
				berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				registry.registerTestDefinition(std::move(berry));

				assets::AssetDefinition tree;
				tree.defName = kTreeDefName;
				tree.label = "Berry Tree";
				tree.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.3F, 0.3F}});
				tree.capabilities.harvestable = assets::HarvestableCapability{};
				tree.capabilities.harvestable->yieldDefName = "Berry";
				tree.capabilities.harvestable->amountMin = 2;
				tree.capabilities.harvestable->amountMax = 2;
				tree.capabilities.harvestable->durability = 10.0F;
				tree.capabilities.harvestable->destructive = false;
				tree.capabilities.harvestable->regrowthTime = 600.0F;
				registry.registerTestDefinition(std::move(tree));

				assets::AssetDefinition boulder;
				boulder.defName = kBoulderDefName;
				boulder.label = "Boulder";
				boulder.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {kBoulderHalfExtent, kBoulderHalfExtent}});
				registry.registerTestDefinition(std::move(boulder));

				assets::AssetDefinition wood;
				wood.defName = "Wood";
				wood.label = "Wood";
				wood.handsRequired = 1;
				wood.category = assets::ItemCategory::RawMaterial;
				wood.capabilities.carryable = assets::CarryableCapability{1};
				wood.itemProperties = assets::ItemProperties{};
				wood.itemProperties->stackSize = 40;
				wood.itemProperties->massKg = 1.0F;
				registry.registerTestDefinition(std::move(wood));

				assets::RecipeDef recipe;
				recipe.defName = kRecipeDefName;
				recipe.label = recipe.defName;
				recipe.inputs.push_back({"Berry", 3});
				recipe.workAmount = assets::kTestRecipeWorkAmount;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
			}
			void TearDown() override {
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
				assets::RecipeRegistry::Get().clear();
				assets::ConstructionRegistry::Get().clear();
			}
		};

	} // namespace

	TEST_F(GameAtEveryPlace, TheSameSceneIsPlayedTheSame) {
		const Played base = playScene(world::test::kTestPlaces.front());
		for (const world::test::TestPlace& place : world::test::kTestPlaces) {
			SCOPED_TRACE(place.name);
			// A hundred metres from a pole the harvester's north, which his idle walk's heading is drawn from, is 3 degrees off
			// the boulder's: he sets out for the tree from a third of a metre away.
			const bool northTurns = std::abs(place.latitude) > 89.9;
			const int  ticksOff = northTurns ? 2 : 1;
			const int  spotsOff = northTurns ? 8 : 4;
			const Played there = &place == &world::test::kTestPlaces.front() ? base : playScene(place);
			EXPECT_TRUE(there.treeSeen) << "the harvester never saw the tree";
			EXPECT_GE(there.harvestedAt, 0) << "the tree was never harvested";
			EXPECT_GE(there.builtAt, 0) << "the door was never built";
			// No nearer than his radius from the boulder's side: the nearest his centre comes to the boulder's.
			EXPECT_GE(there.closestToBoulder, kBoulderHalfExtent + AgentRadius{}.radiusMeters) << "the harvester walked into the boulder";

			EXPECT_NEAR(there.harvestedAt, base.harvestedAt, ticksOff);
			EXPECT_NEAR(there.builtAt, base.builtAt, ticksOff);
			ASSERT_EQ(there.remembered.size(), base.remembered.size());
			for (std::size_t colonist = 0; colonist < base.remembered.size(); ++colonist) {
				ASSERT_EQ(there.remembered[colonist].size(), base.remembered[colonist].size()) << "colonist " << colonist;
				for (std::size_t index = 0; index < base.remembered[colonist].size(); ++index) {
					EXPECT_EQ(there.remembered[colonist][index].defNameId, base.remembered[colonist][index].defNameId);
					EXPECT_LE(glm::distance(there.remembered[colonist][index].meters, base.remembered[colonist][index].meters), test::kPlaceRoundingMeters);
				}
			}
			std::ptrdiff_t otherwise = 0;
			for (std::size_t spot = 0; spot < base.seen.size(); ++spot) {
				otherwise += there.seen[spot] != base.seen[spot] ? 1 : 0;
			}
			EXPECT_GT(std::ranges::count(base.seen, true), 500) << "nothing was seen";
			EXPECT_LE(otherwise, spotsOff) << "spots seen here and not at the landing, or there and not here";
		}
	}

} // namespace ecs
