#pragma once

// A grassland world crossed by a fordable creek 0.8 m wide along y = kCreekY, its chunks round the
// origin generated once and shared, and a nav mesh a mover at the origin has meshed out past it.

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlacedNothing.test.h>
#include <nav/NavCoords.h>
#include <nav/NavInputBuilder.h>
#include <nav/PatchableMesh.h>
#include <world/chunk/ChunkManager.h>
#include <world/chunk/IWorldSampler.h>

#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <ecs/TestPlanetClock.test.h>

namespace world_sim::testing {

	constexpr float kCreekY = 20.0F;
	constexpr float kCreekHalfWidthMeters = 0.4F;

	class CreekSampler : public world::IWorldSampler {
	  public:
		explicit CreekSampler(float newHalfWidth = kCreekHalfWidthMeters)
			: world::IWorldSampler(world::WorldGrid::active()),
			  halfWidth(newHalfWidth) {}

		[[nodiscard]] world::ChunkSampleResult sampleChunk(world::ChunkCoordinate) const override {
			world::ChunkSampleResult r = world::makeUniformChunkSampleResult(world::BiomeWeights::single(world::Biome::TemperateGrassland), 1.0F);
			r.riverSegments.push_back({.x0 = -4096.0,
									   .y0 = kCreekY,
									   .x1 = 4096.0,
									   .y1 = kCreekY,
									   .halfWidth0 = halfWidth,
									   .halfWidth1 = halfWidth,
									   .s0 = 0.0,
									   .s1 = 8192.0});
			return r;
		}
		[[nodiscard]] uint64_t getWorldSeed() const override { return 7; }

	  private:
		float halfWidth;
	};

	inline std::unique_ptr<world::ChunkManager> streamChunks(float halfWidth, int loadRadius) {
		auto manager = std::make_unique<world::ChunkManager>(std::make_unique<CreekSampler>(halfWidth));
		manager->setLoadRadius(loadRadius);
		manager->setUnloadRadius(4);
		manager->update(ecs::test::pointFromLanding(glm::vec2(0.0F, 0.0F)));
		manager->finishPendingGeneration();
		ecs::placeEveryChunk(*manager);
		return manager;
	}

	inline world::ChunkManager* creekChunks() {
		static const std::unique_ptr<world::ChunkManager> chunks = streamChunks(kCreekHalfWidthMeters, 2);
		return chunks.get();
	}

	// Registers a nav system in `world` over `chunks` and meshes it round a mover at the origin.
	inline ecs::NavigationSystem& meshWorldOver(ecs::World& world, ecs::EmptyPlacement& placement, world::ChunkManager* chunks) {
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		auto& navigation = world.registerSystem<ecs::NavigationSystem>();
		world.registerSystem<ecs::PlacedItemSystem>();
		navigation.setChunkManager(chunks);
		navigation.setPlacementData(&placement.executor);
		const ecs::EntityID mesher = world.createEntity();
		ecs::setPosition(world, mesher, ecs::test::pointFromLanding(glm::vec2{0.0F, 0.0F}));
		world.addComponent<ecs::AgentRadius>(mesher, ecs::AgentRadius{});
		ecs::Memory memory;
		memory.sightRadius = 100.0F;
		world.addComponent<ecs::Memory>(mesher, std::move(memory));
		world.update(0.016F);
		navigation.finishPendingBuilds();
		return navigation;
	}

	// Registers a nav system in `world` over the creek world and meshes it round a mover at the origin,
	// then checks the creek came through the terrain and nav pipeline as a ford, so a test that leans
	// on it fails when it has turned into plain ground or open water.
	inline ecs::NavigationSystem& meshCreekWorld(ecs::World& world, ecs::EmptyPlacement& placement) {
		ecs::NavigationSystem& navigation = meshWorldOver(world, placement, creekChunks());

		const world::WorldPoint				inCreek = ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY});
		const geometry::nav::PatchableMesh& mesh = navigation.navMesh();
		const std::int32_t					face = mesh.locate(nav::sheetMillimeters(inCreek));
		EXPECT_TRUE(navigation.isValidPosition(inCreek)) << "the creek fixture: a colonist wades the creek";
		EXPECT_FALSE(navigation.isAreaBuildableNow(std::vector<world::WorldPoint>{inCreek})) << "the creek fixture: nothing is built in the creek";
		EXPECT_FALSE(navigation.isPointBuildableOnceCleared(inCreek)) << "the creek fixture: no foundation goes in the creek";
		EXPECT_TRUE(face >= 0 && nav::faceInFord(mesh, face)) << "the creek fixture: the creek is a ford in the mesh, not open water";
		return navigation;
	}

} // namespace world_sim::testing
