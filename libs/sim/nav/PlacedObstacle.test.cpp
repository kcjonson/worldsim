// A placed entity's collider stands on what is drawn for it, and is found by position.

#include "PlacedObstacle.h"

#include "NavInputBuilder.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <ecs/PlaceRounding.test.h>
#include <ecs/TestPlanet.test.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <glm/geometric.hpp>

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

	// One simple (SVG) def and one procedural (Lua) def, each with a rect collider whose outer
	// corner is a vertex of its drawing, and neither drawing about its own origin. The SVG's
	// drawing spans x 20..80, y 10..40 (pivot (50, 25)); its collider's corner (80, 40) is the
	// drawing's. The Lua drawing spans x 1..2, y 0..1 m about the generator's origin; its
	// collider's corner (2, 1) is the drawing's.
	struct ColliderDefs {
		test_support::TempFolder temporary{"placed-obstacle"};
		std::filesystem::path	 root = temporary.path();

		ColliderDefs() {
			std::filesystem::create_directories(root / "SvgBlock");
			std::filesystem::create_directories(root / "LuaBlock");
			std::ofstream(root / "SvgBlock" / "block.svg")
				<< "<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\" width=\"100\" height=\"100\">"
				   "<metadata><collision><shape type=\"aabb\" min=\"60,30\" max=\"80,40\"/></collision></metadata>"
				   "<path d=\"M20,10 L80,10 L80,40 L20,40 Z\" fill=\"#808080\"/></svg>";
			std::ofstream(root / "SvgBlock" / "SvgBlock.xml")
				<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>SvgBlock</defName><assetType>simple</assetType>"
				   "<svgPath>block.svg</svgPath><worldHeight>1.5</worldHeight></AssetDef></AssetDefinitions>";
			std::ofstream(root / "LuaBlock" / "block.lua") << "local p = Path()\n"
															   "p:addVertex(1, 0)\n"
															   "p:addVertex(2, 0)\n"
															   "p:addVertex(2, 1)\n"
															   "p:addVertex(1, 1)\n"
															   "p:setColor(0.5, 0.5, 0.5, 1.0)\n"
															   "p:close()\n"
															   "asset:addPath(p)\n"
															   "asset:setCollisionRect(0.25, 0.25, 1.75, 0.75)\n";
			std::ofstream(root / "LuaBlock" / "LuaBlock.xml")
				<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>LuaBlock</defName><assetType>procedural</assetType>"
				   "<generator><scriptPath>block.lua</scriptPath></generator></AssetDef></AssetDefinitions>";
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(root.string(), assets::AssetChecks::Game);
		}

		~ColliderDefs() { assets::AssetRegistry::Get().clearDefinitions(); }

		ColliderDefs(const ColliderDefs&)			 = delete;
		ColliderDefs& operator=(const ColliderDefs&) = delete;
	};

	// The template mesh's vertex with the largest x + y: the drawing's outer corner.
	glm::vec2 meshOuterCorner(const cedar::TessellatedMesh& mesh) {
		glm::vec2 best{0.0F, 0.0F};
		float	  bestSum = -std::numeric_limits<float>::max();
		for (const auto& v : mesh.vertices) {
			if (v.x + v.y > bestSum) {
				bestSum = v.x + v.y;
				best	= {v.x, v.y};
			}
		}
		return best;
	}

} // namespace

// The collider's outer corner, read back off the padded box nav and static collision use, lands
// where the instance transform puts the drawing's matching corner, for a simple and a procedural
// def alike, turned and scaled. The SVG drawing is not about its own origin and the Lua one is
// not about its pivot, so a frame mix between collider and mesh shows here.
TEST(PlacedObstacle, ColliderCornerLandsOnTheDrawnCorner) {
	const ColliderDefs	   defs;
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	for (const char* defName : {"SvgBlock", "LuaBlock"}) {
		SCOPED_TRACE(defName);
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		ASSERT_NE(def, nullptr);
		ASSERT_EQ(def->collisionFor(0).type, assets::CollisionShapeType::Rect);
		assets::PlacedEntity entity;
		entity.defName	  = defName;
		entity.templateId = registry.templateId(defName, {});
		const world::WorldPoint at = world::test::origin() + glm::vec2{40.0F, -12.0F};
		entity.rotation	  = 0.7F;
		entity.scale	  = 1.3F;
		const cedar::TessellatedMesh* mesh = registry.getTemplate(entity.templateId);
		ASSERT_NE(mesh, nullptr);

		// The ring's padded outer corner is the drawn corner moved out by the pad on both of the
		// pivot frame's axes, then put in the world.
		const world::PointRing outline = nav::placedObstacleRing(at, entity, def->collisionFor(0));
		ASSERT_EQ(outline.size(), 4U);
		const float		pad	   = static_cast<float>(nav::kPlacedObstaclePadMm) / 1000.0F;
		const glm::vec2 padded = assets::InstanceTransform({0.0F, 0.0F}, entity.rotation, entity.scale).toWorld(meshOuterCorner(*mesh) + glm::vec2{pad, pad});
		float			nearest = std::numeric_limits<float>::max();
		for (const world::WorldPoint& corner : outline) {
			nearest = std::min(nearest, glm::length(world::offset(at, corner) - padded));
		}
		EXPECT_LT(nearest, ecs::test::kPlaceRoundingMeters);
	}
}

namespace {

	// How far the farthest point of a placed entity's outline, the padded ring nav cuts, stands from
	// its point.
	float outlineReach(const assets::PlacedEntity& entity) {
		const world::WorldPoint at = world::test::origin();
		const world::PointRing	outline = nav::placedObstacleRing(at, entity, assets::AssetRegistry::Get().getDefinition(entity.defName)->collisionFor(0));
		EXPECT_FALSE(outline.empty());
		float reach = 0.0F;
		for (const world::WorldPoint& corner : outline) {
			reach = std::max(reach, glm::length(world::offset(at, corner)));
		}
		return reach;
	}

	assets::PlacedEntity placed(const char* defName, float rotation, float scale) {
		assets::PlacedEntity entity;
		entity.defName	= defName;
		entity.rotation = rotation;
		entity.scale	= scale;
		return entity;
	}

} // namespace

// The reach covers every padded collider: one scaled up past 1 and turned, and one whose def only
// places below scale 1 but stands at scale 1 when the player places it or dev spawn makes it.
TEST(PlacedObstacle, ReachCoversEveryPaddedCollider) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	registry.clearDefinitions();

	const assets::CollisionShape largeShape{.type = assets::CollisionShapeType::Rect, .offsetMeters = {2.0F, 0.0F}, .halfExtentsMeters = {0.5F, 0.25F}};
	assets::AssetDefinition		 large;
	large.defName		  = "Test_LargeCollider";
	large.placement.scale = {.min = 0.5F, .max = 3.0F};
	large.setCollision(0, largeShape);
	registry.registerTestDefinition(large);

	const assets::CollisionShape smallShape{.type = assets::CollisionShapeType::Rect, .offsetMeters = {2.4F, 0.0F}, .halfExtentsMeters = {0.3F, 0.3F}};
	assets::AssetDefinition		 small;
	small.defName		  = "Test_SmallRangeCollider";
	small.placement.scale = {.min = 0.4F, .max = 0.6F};
	small.setCollision(0, smallShape);
	registry.registerTestDefinition(small);

	const float reach = nav::placedObstacleReachMeters(registry);
	EXPECT_LE(outlineReach(placed("Test_LargeCollider", 0.7F, 3.0F)), reach + ecs::test::kPlaceRoundingMeters);
	EXPECT_LE(outlineReach(placed("Test_SmallRangeCollider", 2.0F, 1.0F)), reach + ecs::test::kPlaceRoundingMeters);
	registry.clearDefinitions();
}

// What blocks is found among grass on every side of a corner of chunks, whatever its age class, as a look at each thing's
// def finds it, and a def given another collider counts from then on.
TEST(PlacedObstacle, WhatBlocksIsFoundAmongGrassAcrossChunks) {
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();
	registry.clearDefinitions();
	assets::AssetDefinition grass;
	grass.defName = "Test_Grass";
	registry.registerTestDefinition(grass);
	const assets::CollisionShape trunk{.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}};
	assets::AssetDefinition		 tree;
	tree.defName	= "Test_Tree";
	tree.ageClasses = {{.name = "seedling"}, {.name = "sapling"}, {.name = "mature"}, {.name = "veteran"}};
	for (const std::uint8_t ageClass : {1, 2, 3}) {
		tree.setCollision(ageClass, trunk);
	}
	registry.registerTestDefinition(tree);

	const world::WorldPoint corner = world::WorldGrid::active().outline(world::test::origin().chunk()).front();
	std::map<world::ChunkCoordinate, assets::AsyncChunkPlacementResult> chunks;
	int																	count = 0;
	for (float x = -20.0F; x <= 20.0F; x += 0.5F) {
		for (float y = -20.0F; y <= 20.0F; y += 0.5F) {
			const world::WorldPoint point = corner + glm::vec2(x, y);
			const bool				isTree = ++count % 7 == 0;
			assets::PlacedEntity	entity{.defName = isTree ? "Test_Tree" : "Test_Grass", .offset = assets::ChunkOffset::of(point)};
			entity.traits.ageClass = static_cast<std::uint8_t>(isTree ? count / 7 % 4 : 0);
			chunks.try_emplace(point.chunk(), assets::AsyncChunkPlacementResult{.coord = point.chunk()}).first->second.add(entity);
		}
	}
	ASSERT_GE(chunks.size(), 3U);
	assets::PlacementExecutor placement(registry);
	for (auto& [chunk, result] : chunks) {
		placement.storeChunkResult(std::move(result));
	}

	const auto expectTheSame = [&] {
		std::size_t total = 0;
		for (float x = -12.0F; x <= 12.0F; x += 3.0F) {
			for (float y = -12.0F; y <= 12.0F; y += 3.0F) {
				for (const float meters : {0.5F, 3.0F, 7.3F}) {
					const world::WorldPoint					center = corner + glm::vec2(x, y);
					std::vector<const assets::PlacedEntity*> blocking;
					for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(center, meters)) {
						if (registry.getDefinition(hit.entity->defName)->collisionFor(hit.entity->traits.ageClass).blocks()) {
							blocking.push_back(hit.entity);
						}
					}
					std::vector<const assets::PlacedEntity*> found;
					for (const assets::PlacementExecutor::PlacedHit& hit : nav::placedObstaclesNear(placement, registry, center, meters)) {
						found.push_back(hit.entity);
					}
					EXPECT_EQ(found, blocking) << x << ", " << y << " within " << meters << " m";
					total += found.size();
				}
			}
		}
		return total;
	};
	const std::size_t before = expectTheSame();
	tree.setCollision(2, {});
	registry.registerTestDefinition(tree);
	const std::size_t after = expectTheSame();
	EXPECT_GT(after, 0U);
	EXPECT_LT(after, before);
	registry.clearDefinitions();
}

// The reach over the shipped colliding defs is BigRock's: its polygon's farthest point, the rim's
// (136, 70), (58, 9) SVG units from its pivot at 1/60 m a unit, at its 1.2 largest scale, plus the
// 50 mm pad's corner at that scale (the reach takes the pad whatever the shape).
// docs/technical/nav-mesh-variable-resolution.md quotes it.
TEST(PlacedObstacle, ShippedReach) {
	const std::filesystem::path repo = test_support::repoRoot();
	assets::AssetRegistry&		registry = assets::AssetRegistry::Get();
	registry.clearDefinitions();
	registry.setSharedScriptsPath(repo / "assets" / "shared" / "scripts");
	for (const char* xml :
		 {"misc/BigRock/BigRock.xml", "flora/OakTree/OakTree.xml", "flora/MapleTree/MapleTree.xml", "flora/PineTree/PineTree.xml", "flora/PalmTree/PalmTree.xml"}) {
		ASSERT_TRUE(registry.loadDefinitions((repo / "assets" / "world" / xml).string(), assets::AssetChecks::Game)) << xml;
	}
	const float bigRock = std::hypot(58.0F, 9.0F) * (1.5F / 90.0F) * 1.2F;
	const float pad		= std::sqrt(2.0F) * 0.05F * 1.2F;
	EXPECT_NEAR(nav::placedObstacleReachMeters(registry), bigRock + pad, 1e-3F);
	registry.clearDefinitions();
}
