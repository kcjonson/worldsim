// The translation gate for the whole game (docs/technical/world-coordinates.md section 10, section 13 steps 16 and
// 17): one scenario on flat synthetic ground, with no generated placement, run at an interior place on the Earth-sized
// main sheet and again just over 10,000 km east, astride the seam meridian, astride the half-width line, against the
// highest and lowest rows, and astride the small wrapping sheet's seam and half-width line, gives bit-identical observables measured
// from its own origin. Two colonists run
// the shipped behaviors through every sim system at once. One stands by a station that wants berries, sees a berry
// tree he does not know of past a boulder, remembers it, claims the harvest the station wants, walks round the
// boulder, and harvests it. The other carries Wood to a door site in a built wall he knows, and builds it from a
// blueprint to complete. Traced each tick: every colonist's place, task, chain step, target, and action, every
// goal's status, and the site's phase and work; at the end, what each remembers and the seen record.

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

#include <nav/NavCoords.h>
#include <vision/SeenArea.h>
#include <vision/SightPoints.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/SyntheticWorldSampler.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

namespace ecs {
	namespace {

		using geometry::Vec2i64;

		constexpr std::uint32_t kSeed = 42;
		constexpr float			kTick = 0.1F;
		constexpr int			kTicks = 1500;
		constexpr const char*	kTreeDefName = "Test_GameGateBerryTree";
		constexpr const char*	kBoulderDefName = "Test_GameGateBoulder";
		constexpr const char*	kRecipeDefName = "Recipe_GameGateBerries";

		// The scenario, in metres from its origin, a chunk's north-west corner. The harvest lies across the chunk's west
		// edge, the build across its north edge.
		constexpr glm::vec2 kHarvesterAt{-9.0F, 6.0F};
		constexpr glm::vec2 kBoulder{-3.0F, 6.0F};
		constexpr float		kBoulderHalfExtent = 1.0F;
		constexpr glm::vec2 kTree{3.0F, 6.0F};
		constexpr glm::vec2 kBuilderAt{2.0F, -14.0F};
		constexpr glm::vec2 kWallNorth{8.0F, -18.0F};
		constexpr glm::vec2 kWallSouth{8.0F, -10.0F};
		constexpr glm::vec2 kDoorAt{8.0F, -14.0F};

		// Every observable, each as bits measured from the scenario's origin.
		struct Trace {
			std::vector<std::uint64_t> ticks;	   // per tick: colonists, goals, the site
			std::vector<std::uint64_t> remembered; // per colonist, sorted (def, offset), then sightings
			std::vector<std::int64_t>  record;	   // the seen record's triangles
			bool					   harvested = false;
			bool					   treeSeen = false;
			bool					   built = false;
			double					   closestToBoulder = 1.0e9;
		};

		void pushOffset(std::vector<std::uint64_t>& out, world::WorldPoint origin, world::WorldPoint point) {
			const glm::dvec2 offset = world::offsetExact(origin, point);
			out.push_back(std::bit_cast<std::uint64_t>(offset.x));
			out.push_back(std::bit_cast<std::uint64_t>(offset.y));
		}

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

		// What a probe reads once the scenario has run: the world's nav and seen record, and where the scenario is.
		struct Ended {
			const NavigationSystem&		  nav;
			const vision::SeenArea&		  seen;
			const world::test::TestPoints at;
		};
		using Probe = std::function<void(const Ended&)>;

		Trace runScenario(world::ChunkCoordinate originChunk, const Probe& probe = {}) {
			GoalTaskRegistry::Get().clear();
			const world::test::TestPoints at{world::test::origin(originChunk)};
			const auto					  point = [&](glm::vec2 meters) { return at(meters.x, meters.y); };
			const world::WorldPoint		  origin = at(0.0, 0.0);
			const Vec2i64				  originMm = vision::millimetersOf(origin);
			assets::AssetRegistry&		  registry = assets::AssetRegistry::Get();

			// The boulder and the tree, filed in their chunks; every other chunk round the scenario placed empty.
			assets::PlacementExecutor				   executor(registry);
			{
				std::vector<assets::AsyncChunkPlacementResult> results;
				for (const auto& [defName, where] : {std::pair{kBoulderDefName, kBoulder}, std::pair{kTreeDefName, kTree}}) {
					const world::WorldPoint		 placed = point(where);
					const world::ChunkCoordinate coord = placed.chunk();
					auto found = std::ranges::find_if(results, [&](const assets::AsyncChunkPlacementResult& result) { return result.coord == coord; });
					if (found == results.end()) {
						results.push_back(assets::AsyncChunkPlacementResult{.coord = coord, .grid = world::WorldGrid::active()});
						found = std::prev(results.end());
					}
					found->spatialIndex.insert({.defName = defName, .offset = assets::ChunkOffset::of(placed)});
				}
				for (assets::AsyncChunkPlacementResult& result : results) {
					executor.storeChunkResult(std::move(result));
				}
			}
			placeNothingElsewhere(
				executor, {world::Sheet::Main, originChunk.column() - 3, originChunk.row() - 3},
				{world::Sheet::Main, originChunk.column() + 3, originChunk.row() + 3}
			);
			world::ChunkManager chunks(std::make_unique<world::SyntheticWorldSampler>(7, world::SyntheticMap{}));
			chunks.setLoadRadius(2);
			chunks.setUnloadRadius(3);
			chunks.update(origin);
			chunks.finishPendingGeneration();
			placeEveryChunk(chunks);

			// A built wall north to south, its door not built yet.
			construction::ConstructionWorld			construction;
			const construction::SegmentCommitResult wall =
				construction.commitSegment(point(kWallNorth), point(kWallSouth), "Wood", "Standard", construction::kInvalidFoundation, construction.version());
			EXPECT_TRUE(wall.ok());
			for (const construction::SegmentId id : wall.createdSegments) {
				construction.setSegmentState(id, construction::FoundationState::Built);
			}
			const construction::OpeningId door = construction.addOpening(wall.createdSegments.front(), 0.5F, "Door", "Wood", "Regular");
			EXPECT_NE(door, construction::kInvalidOpening);

			World world;
			world.registerSystem<TimeSystem>(testPlanetClock());
			auto& decisions = world.registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get(), kSeed);
			auto& nav = world.registerSystem<NavigationSystem>();
			auto& vision = world.registerSystem<VisionSystem>();
			auto& visibility = world.registerSystem<PlayerVisibilitySystem>();
			auto& actions = world.registerSystem<ActionSystem>(testing::shippedActions(), kSeed);
			world.registerSystem<ConstructionSystem>().setConstructionWorld(&construction);
			world.registerSystem<MovementSystem>();
			world.registerSystem<PhysicsSystem>();
			world.registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
			nav.setChunkManager(&chunks);
			nav.setPlacementData(&executor);
			nav.setConstructionWorld(&construction);
			decisions.setNavigationSystem(&nav);
			vision.setUpdateInterval(1);
			vision.setPlacementData(&executor);
			vision.setChunkManager(&chunks);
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

			Trace					 trace;
			const std::uint32_t		 treeId = registry.getDefNameId(kTreeDefName);
			const auto&				 time = world.getSystem<TimeSystem>();
			const glm::dvec2		 boulder = world::offsetExact(origin, point(kBoulder));
			for (int tick = 0; tick < kTicks; ++tick) {
				world.update(kTick);
				for (const EntityID colonist : {harvester, builder}) {
					pushOffset(trace.ticks, origin, world.getComponent<Location>(colonist)->point);
					const Task& task = *world.getComponent<Task>(colonist);
					trace.ticks.push_back(task.isActive() ? 1U : 0U);
					trace.ticks.push_back(task.chain.depth);
					for (std::uint8_t depth = 0; depth < task.chain.depth; ++depth) {
						trace.ticks.push_back(task.chain.frames[depth].chain.index);
						trace.ticks.push_back(task.chain.frames[depth].step);
					}
					if (task.isActive()) {
						pushOffset(trace.ticks, origin, task.targetPosition);
					}
					const Action& action = *world.getComponent<Action>(colonist);
					trace.ticks.push_back(action.isActive() && action.values != nullptr ? std::hash<std::string>{}(action.values->id) : 0U);
				}
				for (const GoalType type : {GoalType::Craft, GoalType::Harvest, GoalType::Haul, GoalType::Build}) {
					GoalTaskRegistry::Get().forEachGoalOfType(type, [&](const GoalTask& goal) {
						trace.ticks.push_back(static_cast<std::uint64_t>(goal.type));
						trace.ticks.push_back(static_cast<std::uint64_t>(goal.status));
					});
				}
				if (const auto* building = world.getComponent<StructureBlueprint>(site); building != nullptr) {
					trace.ticks.push_back(static_cast<std::uint64_t>(building->phase));
					trace.ticks.push_back(std::bit_cast<std::uint32_t>(building->workDone));
					trace.built = trace.built || building->phase == StructureBlueprint::BuildPhase::Complete;
				}
				const glm::dvec2 harvesterAt = world::offsetExact(origin, world.getComponent<Location>(harvester)->point);
				trace.closestToBoulder = std::min(trace.closestToBoulder, glm::length(harvesterAt - boulder));
				trace.harvested = trace.harvested || worldSourceRegrowingUntil(executor, treeId, point(kTree), time.simulationSeconds()).has_value();
				if (trace.harvested && trace.built) {
					break;
				}
			}

			// What each remembers. Keys name places absolutely, so places are read by what they hold, in sorted order.
			for (const EntityID colonist : {harvester, builder}) {
				const Memory&															 memory = *world.getComponent<Memory>(colonist);
				std::vector<std::tuple<std::uint32_t, std::uint64_t, std::uint64_t>> places;
				for (const auto& [key, known] : memory.knownWorldEntities) {
					const glm::dvec2 offset = world::offsetExact(origin, known.position);
					places.emplace_back(known.defNameId, std::bit_cast<std::uint64_t>(offset.x), std::bit_cast<std::uint64_t>(offset.y));
					trace.treeSeen = trace.treeSeen || (colonist == harvester && known.defNameId == treeId);
				}
				std::ranges::sort(places);
				trace.remembered.push_back(places.size());
				for (const auto& [definition, x, y] : places) {
					trace.remembered.insert(trace.remembered.end(), {definition, x, y});
				}
				std::vector<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t>> sightings;
				for (const auto& [entity, sighting] : memory.knownDynamicEntities) {
					const glm::dvec2 offset = world::offsetExact(origin, sighting.lastKnownPosition);
					sightings.emplace_back(sighting.defNameId, std::bit_cast<std::uint64_t>(offset.x), std::bit_cast<std::uint64_t>(offset.y));
				}
				std::ranges::sort(sightings);
				for (const auto& [definition, x, y] : sightings) {
					trace.remembered.insert(trace.remembered.end(), {definition, x, y});
				}
			}

			// The seen record, once everything pending is committed.
			for (int frame = 0; frame < 5000 && (visibility.seenArea().shapesPending() > 0 || visibility.seenArea().sweepsWaiting() > 0); ++frame) {
				world.update(kTick);
			}
			std::vector<vision::SeenArea::Triangle> triangles;
			visibility.seenArea().appendTriangles(triangles);
			for (const vision::SeenArea::Triangle& triangle : triangles) {
				for (const Vec2i64& corner : triangle.corners) {
					const Vec2i64 relative = vision::nearestCopy(corner, originMm) - originMm;
					trace.record.push_back(relative.x);
					trace.record.push_back(relative.y);
				}
			}
			if (probe) {
				probe(Ended{.nav = nav, .seen = visibility.seenArea(), .at = at});
			}
			GoalTaskRegistry::Get().clear();
			return trace;
		}

		class GameTranslationGateTest : public ::testing::Test {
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
				recipe.inputs.push_back({"Berry", 0, 3});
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

		// The scenario where nothing on the sheet ends or wraps near it: the trace every shifted run is held to.
		constexpr world::ChunkCoordinate kInterior{world::Sheet::Main, 7000, 100};

		// The scenario did what it is here for: the harvester learned of the tree by sight, went round the boulder, and
		// harvested it; the builder built the door from its blueprint; the record holds ground.
		void expectPlayed(const Trace& trace) {
			EXPECT_TRUE(trace.treeSeen) << "the harvester never saw the tree";
			EXPECT_TRUE(trace.harvested) << "the tree was never harvested";
			// No nearer than his radius from the boulder's side: the nearest his centre comes to the boulder's.
			EXPECT_GE(trace.closestToBoulder, kBoulderHalfExtent + AgentRadius{}.radiusMeters) << "the harvester walked into the boulder";
			EXPECT_TRUE(trace.built) << "the door was never built";
			EXPECT_GT(trace.record.size(), 300U) << "nothing committed to the record";
		}

		void expectSame(const Trace& shifted, const Trace& base) {
			EXPECT_EQ(shifted.ticks.size(), base.ticks.size());
			const auto firstDifference = std::ranges::mismatch(shifted.ticks, base.ticks);
			EXPECT_EQ(firstDifference.in1, shifted.ticks.end())
				<< "the tick trace first differs at entry " << (firstDifference.in1 - shifted.ticks.begin()) << " of " << base.ticks.size();
			EXPECT_EQ(shifted.remembered, base.remembered);
			EXPECT_EQ(shifted.record, base.record);
		}

		// The scenario shifted by whole chunks to `origin` plays as it does at the interior place.
		void expectSameAsInterior(const char* where, world::ChunkCoordinate origin, const Probe& probe = {}) {
			Trace base;
			{
				SCOPED_TRACE("Earth-sized main sheet, the interior place");
				base = runScenario(kInterior);
				expectPlayed(base);
			}
			SCOPED_TRACE(where);
			expectSame(runScenario(origin, probe), base);
		}

	} // namespace

	// The scenario lies across its origin chunk's west edge (the harvest) and its north edge (the build).
	TEST_F(GameTranslationGateTest, TenThousandKilometresOutPlaysTheSame) {
		expectSameAsInterior("Earth-sized main sheet, just over 10,000 km east of the sheet's zero", {world::Sheet::Main, 19532, 0});
	}

	// Astride the seam meridian, where the sheet's millimetres wrap from the width back to 0. Read there afterwards, a
	// place within half a millimetre west of the seam is the seam's own column: nav and the seen record answer for it
	// as they do at the seam.
	TEST_F(GameTranslationGateTest, AstrideTheSeamMeridianPlaysTheSame) {
		std::size_t seamReads = 0;
		const Probe millimetersAtTheSeam = [&](const Ended& ended) {
			for (double south = -20.0; south <= 10.0; south += 0.25) {
				const world::WorldPoint atSeam = ended.at(0.0, south);
				for (const double west : {0.0000004, 0.0004, 0.0005}) {
					const world::WorldPoint justWest = ended.at(-west, south);
					SCOPED_TRACE(::testing::Message() << west * 1000.0 << " mm west of the seam, " << south << " m south");
					EXPECT_EQ(justWest.chunk().column(), world::WorldGrid::active().columnsAround() - 1) << "the place is west of the seam";
					// Nav and sight are handed the seam's own millimetre. Every read below lifts what it compares to
					// its own reference (section 6), so they would answer alike for the copy a period east too.
					EXPECT_EQ(nav::sheetMillimeters(justWest), nav::sheetMillimeters(atSeam));
					EXPECT_EQ(vision::millimetersOf(justWest), vision::millimetersOf(atSeam));
					EXPECT_EQ(ended.nav.inSimArea(justWest), ended.nav.inSimArea(atSeam));
					EXPECT_EQ(ended.nav.isOnMesh(justWest), ended.nav.isOnMesh(atSeam));
					EXPECT_EQ(ended.nav.isValidPosition(justWest), ended.nav.isValidPosition(atSeam));
					EXPECT_EQ(ended.nav.componentAt(justWest), ended.nav.componentAt(atSeam));
					const std::optional<world::WorldPoint> pathableWest = ended.nav.nearestPathablePoint(justWest);
					const std::optional<world::WorldPoint> pathableAtSeam = ended.nav.nearestPathablePoint(atSeam);
					EXPECT_EQ(pathableWest.has_value(), pathableAtSeam.has_value());
					if (pathableWest.has_value() && pathableAtSeam.has_value()) {
						EXPECT_LE(world::distanceMeters(*pathableWest, *pathableAtSeam), 0.001);
					}
					EXPECT_EQ(ended.seen.isSeen(vision::millimetersOf(justWest)), ended.seen.isSeen(vision::millimetersOf(atSeam)));
					EXPECT_EQ(ended.seen.inRecord(vision::millimetersOf(justWest)), ended.seen.inRecord(vision::millimetersOf(atSeam)));
					++seamReads;
				}
			}
			EXPECT_TRUE(ended.nav.isOnMesh(ended.at(0.0, 6.0))) << "the seam's ground is meshed";
			EXPECT_TRUE(ended.seen.isSeen(vision::millimetersOf(ended.at(0.0, 6.0)))) << "the seam's ground is seen";
		};
		expectSameAsInterior("Earth-sized main sheet, astride the seam meridian", {world::Sheet::Main, 0, 0}, millimetersAtTheSeam);
		EXPECT_GT(seamReads, 300U);
	}

	// Astride the half-width line, where sheet millimetres taken the short way round from the sheet's zero jumped by
	// the period before step 17.
	TEST_F(GameTranslationGateTest, AstrideTheHalfWidthLinePlaysTheSame) {
		expectSameAsInterior(
			"Earth-sized main sheet, astride the half-width line",
			{world::Sheet::Main, world::test::earthSheet().columnsAround() / 2, 0}
		);
	}

	// Against the highest row, its outer edge the join line, where the chunks the scenario loads round it stop: the
	// harvest in that row, the build in the row north of it.
	TEST_F(GameTranslationGateTest, AgainstTheHighestRowPlaysTheSame) {
		expectSameAsInterior(
			"Earth-sized main sheet, against the highest row",
			{world::Sheet::Main, 7000, world::test::earthSheet().rowsEachWay() - 1}
		);
	}

	// Against the lowest row, the sheet's other join line: the build in that row, the harvest in the row south of it.
	TEST_F(GameTranslationGateTest, AgainstTheLowestRowPlaysTheSame) {
		expectSameAsInterior(
			"Earth-sized main sheet, against the lowest row",
			{world::Sheet::Main, 7000, -world::test::earthSheet().rowsEachWay() + 1}
		);
	}

	// On the small wrapping sheet, where a frame reaches just under a quarter of the width.
	TEST_F(GameTranslationGateTest, OnTheSmallWrappingSheetPlaysTheSame) {
		Trace base;
		{
			SCOPED_TRACE("Earth-sized main sheet, the interior place");
			base = runScenario(kInterior);
		}
		const world::WorldGrid::Scope smallSheet{world::test::smallWrappingSheet()};
		{
			SCOPED_TRACE("small wrapping sheet, astride the seam meridian");
			expectSame(runScenario({world::Sheet::Main, 0, 1}), base);
		}
		{
			SCOPED_TRACE("small wrapping sheet, astride the half-width line");
			expectSame(runScenario({world::Sheet::Main, world::test::kSmallSheetColumns / 2, 1}), base);
		}
	}

} // namespace ecs
