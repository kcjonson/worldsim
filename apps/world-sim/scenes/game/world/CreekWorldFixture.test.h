#pragma once

// Grassland crossed by a fordable creek 0.8 m wide along y = kCreekY, made once round the landing and shared, and a nav mesh
// a mover at the landing has meshed out past it.

#include <ecs/EntityPosition.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Transform.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/OpenLand.test.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/PlacedNothing.test.h>
#include <globe/PatchableMesh.h>
#include <nav/NavInputBuilder.h>
#include <world/globe/MadeUpGround.h>

#include <nav/globe/NavOutlines.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <ecs/TestPlanetClock.test.h>

namespace world_sim::testing {

	constexpr float kCreekY = 20.0F;
	constexpr float kCreekHalfWidthMeters = 0.4F;
	constexpr double kLandMeters = 400.0; // past all that the mover at the landing meshes

	// Water of one width between two spots, metres from the landing.
	struct StraightWater {
		glm::vec2 from{0.0F};
		glm::vec2 to{0.0F};
		float	  halfWidth = kCreekHalfWidthMeters;
		bool	  isFord = true; // or too deep to wade
	};

	inline std::unique_ptr<ecs::testing::LaidGround> layStraightWater(const StraightWater& water) {
		auto							ground = std::make_unique<ecs::testing::LaidGround>(worldgen::Biome::TemperateGrassland, kLandMeters);
		const glm::dvec2				along(water.to - water.from);
		const glm::dvec2				right = glm::dvec2(-along.y, along.x) / glm::length(along);
		const glm::dvec2				middle = glm::dvec2(water.from + water.to) * 0.5;
		const world::globe::test_support::LakeArgs outline{
			.shore = (ecs::test::kLanding + (middle + right * static_cast<double>(water.halfWidth))).place(),
			.heading = std::atan2(along.y, along.x),
			.shoreMeters = glm::length(along),
			.acrossMeters = 2.0 * static_cast<double>(water.halfWidth),
		};
		if (water.isFord) {
			ground->made.addFord(outline);
		} else {
			ground->made.addLake(outline);
		}
		ground->made.keeper().finish();
		ecs::placeEveryChunk(ground->made.keeper());
		return ground;
	}

	inline std::unique_ptr<ecs::testing::LaidGround> layCreek(float halfWidth, bool isFord) {
		constexpr float kReach = 900.0F;
		return layStraightWater({.from = {-kReach, kCreekY}, .to = {kReach, kCreekY}, .halfWidth = halfWidth, .isFord = isFord});
	}

	inline world::globe::GroundKeeper* creekGround() {
		static const std::unique_ptr<ecs::testing::LaidGround> ground = layCreek(kCreekHalfWidthMeters, true);
		return &ground->made.keeper();
	}

	// Registers a nav system in `world` over `ground` and meshes it round a mover at the origin.
	inline ecs::NavigationSystem& meshWorldOver(ecs::World& world, ecs::EmptyPlacement& placement, world::globe::GroundKeeper* ground) {
		world.registerSystem<ecs::TimeSystem>(ecs::testPlanetClock());
		auto& navigation = world.registerSystem<ecs::NavigationSystem>();
		world.registerSystem<ecs::PlacedItemSystem>();
		navigation.setGround(ground);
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
		ecs::NavigationSystem& navigation = meshWorldOver(world, placement, creekGround());

		const world::WorldPoint				inCreek = ecs::test::pointFromLanding(glm::vec2{10.0F, kCreekY});
		const geometry::globe::PatchableMesh& mesh = navigation.navMesh();
		const std::int32_t					face = mesh.locate(inCreek.place());
		EXPECT_TRUE(navigation.isValidPosition(inCreek)) << "the creek fixture: a colonist wades the creek";
		EXPECT_FALSE(navigation.isAreaBuildableNow(std::vector<world::WorldPoint>{inCreek})) << "the creek fixture: nothing is built in the creek";
		EXPECT_FALSE(navigation.isPointBuildableOnceCleared(inCreek)) << "the creek fixture: no foundation goes in the creek";
		EXPECT_TRUE(face >= 0 && nav::globe::isInFord(mesh, face)) << "the creek fixture: the creek is a ford in the mesh, not open water";
		return navigation;
	}

} // namespace world_sim::testing
