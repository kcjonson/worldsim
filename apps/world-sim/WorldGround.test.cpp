// The landing's ground: what the loading scene waits for, and what the crew then knows and stands on, as the two scenes
// go about it.

#include "WorldGround.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/EntityPosition.h>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <world/Biome.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/ChunksNear.h>
#include <world/globe/GroundTestWorld.h>
#include <world/rendering/VisibilityCoverRenderer.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/WorldData.h>

#include <vision/SightBody.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace world_sim {
	namespace {

		using world::globe::GroundScope;

		std::shared_ptr<const worldgen::GeneratedWorld> grassland() {
			using worldgen::WorldField;
			auto made = world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateGrassland);
			made->validFields |= static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
								 static_cast<std::uint32_t>(WorldField::Precipitation);
			return made;
		}

		// Bushes some 8 m apart that a colonist remembers and walks round.
		assets::AssetDefinition bush() {
			assets::AssetDefinition definition;
			definition.defName = "Groundcover_TestBush";
			definition.role = assets::AssetRole::Groundcover;
			definition.capabilities.harvestable = assets::HarvestableCapability{};
			assets::BiomePlacement placement;
			placement.biomeName = world::biomeToString(world::Biome::TemperateGrassland);
			placement.spawnChance = 0.05F;
			placement.distribution = assets::Distribution::Spaced;
			placement.spacing.minDistance = 8.0F;
			definition.placement.biomes.push_back(placement);
			return definition;
		}

		constexpr const char* kTree = "Flora_TestTree";
		constexpr const char* kTallBox = "TestSightBox";

		// Trees some 5 m apart, each with a trunk to walk round.
		assets::AssetDefinition tree() {
			assets::AssetDefinition definition = bush();
			definition.defName = kTree;
			definition.role = assets::AssetRole::WorldObject;
			definition.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
			definition.placement.biomes.front().spawnChance = 0.3F;
			definition.placement.biomes.front().spacing.minDistance = 5.0F;
			return definition;
		}

		// 60 m from where three chunks meet, toward the middle of one: all a small window shows is that one's.
		world::WorldPoint dropByACorner() {
			const world::globe::GroundChunks& chunks = world::WorldGrid::active().chunks();
			const world::WorldPoint			  middle = world::test::origin();
			for (const world::globe::MeshPoint& point : chunks.border(middle.chunk())) {
				const geometry::globe::Place place = chunks.mesh().place(point);
				if (chunks.chunkAt(place) != middle.chunk() || world::globe::chunksNear(chunks, std::span(&place, 1), 0.0).size() < 3) {
					continue;
				}
				const world::WorldPoint corner(place);
				return corner + world::offsetExact(corner, middle) * (60.0 / static_cast<double>(world::distanceMeters(corner, middle)));
			}
			return middle;
		}

		class LandingGroundTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				registry.clear();
				registry.registerTestDefinition(bush());
				placement = std::make_unique<assets::PlacementExecutor>(registry);
				placement->initialize();
				camera.setCenter(drop);
				camera.setZoom(1.0F);
			}
			void TearDown() override { assets::AssetRegistry::Get().clear(); }

		void standATree() {
			assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			registry.registerTestDefinition(tree());
			placement = std::make_unique<assets::PlacementExecutor>(registry);
			placement->initialize();
		}

			WorldGround::View view() const { return {.camera = camera, .viewport = {320, 240}}; }

			const world::WorldPoint					   drop = dropByACorner();
			world::WorldCamera						   camera;
			worldview::GroundTileBank				   tiles{worldview::GroundTileBank::Args{}};
			std::unique_ptr<assets::PlacementExecutor> placement;
		};

	} // namespace

	TEST_F(LandingGroundTest, TheCrewLandsKnowingAllRoundTheDrop) {
		WorldGround ground(
			grassland(), world::grove::CanopyCover{}, tiles, {.drop = drop.place(), .meters = ecs::NavigationSystem::landingGroundMeters()}
		);
		const world::globe::GroundKeeper& keeper = ground.keeper();
		assets::AsyncChunkProcessor		  placing(ground.placingWith(*placement));

		// Held, and waited for, from the start.
		const std::vector dropAlone{drop.place()};
		const auto		  landingChunks = keeper.loader().near(dropAlone, ecs::NavigationSystem::landingGroundMeters());
		ASSERT_GE(landingChunks.size(), 3U);
		for (const world::globe::ChunkNear& chunk : landingChunks) {
			ASSERT_TRUE(keeper.loader().isHeldBy(chunk.name, world::HoldKind::Landing));
		}
		ASSERT_EQ(ground.readiness().wanted, landingChunks.size());

		// As the loading scene waits.
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
		do {
			ASSERT_LT(std::chrono::steady_clock::now(), deadline);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			ground.update(view());
			placing.update();
		} while (!ground.readiness().isAll());
		ASSERT_EQ(ground.inView().size(), 1U);
		EXPECT_EQ(ground.readiness().wanted, 2 * ground.inView().size() + landingChunks.size());
		for (const world::globe::ChunkNear& chunk : landingChunks) {
			EXPECT_TRUE(keeper.isPlaced(chunk.name, GroundScope::Simulation)) << world::chunkText(chunk.name);
		}

		// As the game scene lands them, before anything has ticked.
		ecs::World crewWorld;
		crewWorld.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		auto&	   vision = crewWorld.registerSystem<ecs::VisionSystem>();
		vision.setPlacementData(placement.get());
		vision.setGround(&ground.keeper());
		auto& navigation = crewWorld.registerSystem<ecs::NavigationSystem>();
		navigation.setGround(&ground.keeper());
		navigation.setPlacementData(placement.get());
		const ecs::NavigationSystem::GroupSpawn landing = navigation.groupSpawnPoints(drop, 1, 0.0F, 0.0F, 0.3F);
		EXPECT_TRUE(navigation.hasMesh()) << "they stand on meshed ground";
		const ecs::EntityID colonist = crewWorld.createEntity();
		ecs::setPosition(crewWorld, colonist, landing.points.front());
		crewWorld.addComponent<ecs::AgentRadius>(colonist, ecs::AgentRadius{});
		crewWorld.addComponent<ecs::Memory>(colonist, ecs::Memory{.owner = colonist});
		vision.rememberArea(colonist, drop, ecs::NavigationSystem::kLandingSightMeters);

		const auto&		  memory = *crewWorld.getComponent<ecs::Memory>(colonist);
		const std::uint32_t kind = assets::AssetRegistry::Get().getDefNameId("Groundcover_TestBush");
		std::size_t		  beyond = 0; // the chunk of the drop
		const auto		  bushes = placement->placedNear(drop, ecs::NavigationSystem::kLandingSightMeters - 0.01F);
		for (const assets::PlacementExecutor::PlacedHit& hit : bushes) {
			EXPECT_TRUE(memory.knowsWorldEntity(hit.point, kind));
			beyond += hit.chunk != drop.chunk() ? 1 : 0;
		}
		EXPECT_GT(beyond, 0U);

		// The landing's hold goes once they have their own, and the ground they stand on never leaves the simulation.
		const auto changes = ground.keeper().subscribe(GroundScope::Simulation);
		(void)changes->take();
		crewWorld.update(0.016F);
		ground.letGoOfLanding();
		ground.update(view());
		for (const world::globe::GroundChange& change : changes->take()) {
			EXPECT_FALSE(change.name == drop.chunk()) << static_cast<int>(change.kind);
		}
		for (const world::ChunkCoordinate chunk : keeper.names(GroundScope::Simulation)) {
			EXPECT_FALSE(keeper.loader().isHeldBy(chunk, world::HoldKind::Landing));
		}
	}

	// What the loading scene placed on the landing's ground stands as the game starts, so sight has the trees the crew landed
	// among from the first tick.
	TEST_F(LandingGroundTest, TheCrewSeesByTheTreesTheyLandAmong) {
		standATree();
		WorldGround ground(
			grassland(), world::grove::CanopyCover{}, tiles, {.drop = drop.place(), .meters = ecs::NavigationSystem::landingGroundMeters()}
		);
		auto	   placing = std::make_unique<assets::AsyncChunkProcessor>(ground.placingWith(*placement));
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
		do {
			ASSERT_LT(std::chrono::steady_clock::now(), deadline);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
			ground.update(view());
			placing->update();
		} while (!ground.readiness().isAll());
		placing.reset();

		ecs::World crewWorld;
		crewWorld.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		auto& vision = crewWorld.registerSystem<ecs::VisionSystem>();
		vision.setUpdateInterval(1);
		vision.setPlacementData(placement.get());
		vision.setGround(&ground.keeper());
		auto& navigation = crewWorld.registerSystem<ecs::NavigationSystem>();
		navigation.setGround(&ground.keeper());
		navigation.setPlacementData(placement.get());
		const ecs::NavigationSystem::GroupSpawn	 landing = navigation.groupSpawnPoints(drop, 2, 1.5F, 0.8F, 0.3F);
		std::vector<ecs::EntityID> crew;
		for (const world::WorldPoint point : landing.points) {
			const ecs::EntityID member = crew.emplace_back(crewWorld.createEntity());
			ecs::setPosition(crewWorld, member, point);
			crewWorld.addComponent<ecs::AgentRadius>(member, ecs::AgentRadius{});
			crewWorld.addComponent<ecs::Memory>(member, ecs::Memory{.owner = member});
		}

		placing = std::make_unique<assets::AsyncChunkProcessor>(ground.placingWith(*placement));
		const auto tick = [&] {
			ground.update(view());
			placing->update();
			crewWorld.update(0.016F);
			ground.letGoOfLanding();
		};
		tick();
		ASSERT_NE(placement->getChunkIndex(drop.chunk()), nullptr) << "the game's processor took it away to place it again";
		EXPECT_FALSE(placing->isProcessing(drop.chunk()));
		const auto settle = [&] {
			for (int quiet = 0; quiet < 5;) {
				ASSERT_LT(std::chrono::steady_clock::now(), deadline);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				tick();
				quiet = ground.keeper().loader().unmadeCount() > 0 || placing->hasPending() || navigation.isBuilding() ? 0 : quiet + 1;
			}
		};

		// Each tree that stands near him is a soft body to him, once, and nothing else of its kind is.
		const auto expectTrees = [&](ecs::EntityID member) {
			const auto bodies = vision.sightBodies(member);
			ASSERT_TRUE(bodies.has_value());
			std::vector<world::WorldPoint> seen;
			for (const vision::SightBody& body : bodies->all()) {
				if (body.defName == kTree) {
					EXPECT_EQ(body.kind, vision::BodyKind::Soft);
					seen.push_back(bodies->eye->point(glm::dvec2(body.centre.x, body.centre.y) * 0.001));
				}
			}
			const float reach = static_cast<float>(bodies->reachMm) * 0.001F;
			std::size_t standing = 0;
			for (const assets::PlacementExecutor::PlacedHit& hit : placement->placedNear(bodies->eye->origin(), reach + 1.0F)) {
				if (hit.entity->defName != kTree) {
					continue;
				}
				const auto times = std::ranges::count_if(seen, [&](const world::WorldPoint& at) { return world::distanceMeters(at, hit.point) < 0.05F; });
				EXPECT_LE(times, 1);
				standing += static_cast<std::size_t>(times);
				if (world::distanceMeters(bodies->eye->origin(), hit.point) < reach - 1.0F) {
					EXPECT_EQ(times, 1);
				}
			}
			EXPECT_EQ(standing, seen.size()) << "none where no tree is";
			EXPECT_FALSE(seen.empty());
			EXPECT_LT(std::ranges::min(*vision.sightShape(member)->ranges), 30'000);
		};
		const auto bodiesOf = [&](ecs::EntityID member, const char* kind) {
			return std::ranges::count(vision.sightBodies(member)->all(), kind, &vision::SightBody::defName);
		};
		ASSERT_NO_FATAL_FAILURE(settle());
		for (const ecs::EntityID member : crew) {
			expectTrees(member);
		}

		// One is felled, and tall furniture stands and goes.
		const ecs::EntityID			  one = crew.front();
		const world::WorldPoint		  stands = crewWorld.getComponent<ecs::Location>(one)->point;
		const auto					  near = placement->placedNear(stands, 20.0F);
		const auto					  felled = std::ranges::find_if(near, [](const auto& hit) { return hit.entity->defName == kTree; });
		ASSERT_NE(felled, near.end());
		const auto					  before = bodiesOf(one, kTree);
		ASSERT_TRUE(placement->removeEntity(felled->chunk, felled->point, kTree));
		assets::AssetDefinition tallBox;
		tallBox.defName = kTallBox;
		tallBox.assetType = assets::AssetType::Simple;
		tallBox.worldHeight = 2.0F;
		tallBox.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.6F, 0.6F}});
		assets::AssetRegistry::Get().registerTestDefinition(tallBox);
		const ecs::EntityID box = crewWorld.createEntity();
		ecs::setPosition(crewWorld, box, stands + glm::vec2(4.0F, 0.0F));
		crewWorld.addComponent<ecs::Rotation>(box, ecs::Rotation{0.0F});
		crewWorld.addComponent<ecs::Appearance>(box, ecs::Appearance{kTallBox});
		ASSERT_NO_FATAL_FAILURE(settle());
		EXPECT_EQ(bodiesOf(one, kTree), before - 1);
		expectTrees(one);
		for (const ecs::EntityID member : crew) {
			EXPECT_EQ(bodiesOf(member, kTallBox), 1);
		}
		crewWorld.destroyEntity(box);
		ASSERT_NO_FATAL_FAILURE(settle());
		EXPECT_EQ(bodiesOf(one, kTallBox), 0);

		// By the corner where three chunks meet, then so far off that all this ground is let go, and back.
		const world::WorldPoint corner = drop + world::offsetExact(world::test::origin(), drop) *
												   (60.0 / static_cast<double>(world::distanceMeters(world::test::origin(), drop)));
		for (const world::WorldPoint& at : {corner, corner + glm::vec2(4000.0F, 0.0F), corner, stands}) {
			for (const ecs::EntityID member : crew) {
				ecs::setPosition(crewWorld, member, at);
			}
			camera.setCenter(at);
			ASSERT_NO_FATAL_FAILURE(settle());
			expectTrees(one);
			expectTrees(crew.back());
			EXPECT_EQ(placement->getChunkIndex(drop.chunk()) == nullptr, world::distanceMeters(at, drop) > 1000.0F);
		}
		EXPECT_EQ(bodiesOf(one, kTree), before - 1) << "the felled one stays felled";
	}

	// The camera makes ground by what the player has seen, as the game scene has it look.
	TEST_F(LandingGroundTest, APanOverUnseenGroundMakesNothingAndSeenGroundLoads) {
		WorldGround ground(grassland(), world::grove::CanopyCover{}, tiles, {.drop = drop.place(), .meters = 1.0});
		const world::globe::GroundKeeper& keeper = ground.keeper();
		assets::AsyncChunkProcessor		  placing(ground.placingWith(*placement));
		ASSERT_TRUE(keeper.loader().isHeldBy(drop.chunk(), world::HoldKind::Landing));
		ecs::World						  crewWorld;
		auto&							  visibility = crewWorld.registerSystem<ecs::PlayerVisibilitySystem>();
		visibility.revealLanding(drop, ecs::NavigationSystem::kLandingSightMeters);

		const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
		const auto look = [&](glm::dvec2 metersPerSecond = glm::dvec2(0.0)) {
			ground.update(
				{.camera = camera,
				 .viewport = {320, 240},
				 .metersPerSecond = metersPerSecond,
				 .canShow = worldview::groundThatCanShow(crewWorld, world::kBasePixelsPerMeter)}
			);
			placing.update();
		};
		// Readiness leaves out the chunks held round the view, which are placed too.
		const auto settle = [&] {
			do {
				ASSERT_LT(std::chrono::steady_clock::now(), deadline);
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				look();
			} while (keeper.loader().unmadeCount() > 0 || placing.hasPending() || !ground.readiness().isAll());
		};
		settle();
		ASSERT_FALSE(ground.inView().empty());

		// 6 km off, a frame at a time, and nothing made on the way or there.
		const std::int64_t madeAtHome = keeper.loader().totalMade();
		const auto		   changes = ground.keeper().subscribe(GroundScope::All);
		(void)changes->take();
		for (int step = 1; step <= 120; ++step) {
			camera.setCenter(drop + glm::vec2(50.0F * static_cast<float>(step), 0.0F));
			look({800.0, 0.0});
		}
		settle();
		EXPECT_EQ(keeper.loader().totalMade(), madeAtHome);
		EXPECT_TRUE(ground.inView().empty());
		EXPECT_TRUE(std::ranges::none_of(changes->take(), [](const world::globe::GroundChange& change) {
			return change.kind == world::globe::GroundChangeKind::Ready || change.kind == world::globe::GroundChangeKind::Placed;
		})) << "herds go down where things are placed";

		// Somebody sees some of the ground at the edge of the view: the camera stands still and its chunk comes.
		const world::WorldPoint edge = world::WorldPoint(camera.center()) + glm::vec2(15.0F, 0.0F);
		visibility.revealLanding(edge, 5.0F);
		look();
		ASSERT_TRUE(keeper.loader().isHeldBy(edge.chunk(), world::HoldKind::View)) << "in that very look";
		settle();
		EXPECT_TRUE(std::ranges::find(ground.inView(), edge.chunk()) != ground.inView().end());
		EXPECT_TRUE(keeper.isPlaced(edge.chunk(), GroundScope::View));

		// With reveal on everything near the view comes at once.
		camera.setCenter(drop + glm::vec2(0.0F, 6000.0F));
		look();
		EXPECT_FALSE(keeper.loader().isHeldBy(camera.center().chunk(), world::HoldKind::View));
		visibility.setRevealed(true);
		look();
		EXPECT_TRUE(keeper.loader().isHeldBy(camera.center().chunk(), world::HoldKind::View));
	}

} // namespace world_sim
