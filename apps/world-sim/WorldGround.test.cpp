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
#include <ecs/components/Memory.h>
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

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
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
