// The one local<->world affine every C++ consumer places an asset instance with, and that the
// baked statics really emit it.

#include "assets/placement/InstanceTransform.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/BakedEntityMesh.h"

#include <world/chunk/ChunkCoordinate.h>

#include <gtest/gtest.h>
#include <test-support/TempFolder.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

using assets::InstanceTransform;

namespace {

	void expectVecNear(glm::vec2 got, glm::vec2 want, float eps = 1e-4F) {
		EXPECT_NEAR(got.x, want.x, eps);
		EXPECT_NEAR(got.y, want.y, eps);
	}

	// A temporary folder holding one simple def whose drawing is off its own origin.
	struct TempSimpleDef {
		test_support::TempFolder temporary{"instance-transform"};
		std::filesystem::path	 root = temporary.path();

		TempSimpleDef() {
			std::filesystem::create_directories(root / "Block");
			std::ofstream(root / "Block" / "block.svg")
				<< "<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 100 100\" width=\"100\" height=\"100\">"
				   "<path d=\"M20,10 L80,10 L70,40 L30,40 Z\" fill=\"#808080\"/></svg>";
			std::ofstream(root / "Block" / "Block.xml")
				<< "<?xml version=\"1.0\"?><AssetDefinitions><AssetDef><defName>Block</defName><assetType>simple</assetType>"
				   "<svgPath>block.svg</svgPath><worldHeight>1.5</worldHeight></AssetDef></AssetDefinitions>";
			assets::AssetRegistry::Get().clearDefinitions();
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(root.string(), assets::AssetChecks::Game);
		}

		~TempSimpleDef() { assets::AssetRegistry::Get().clearDefinitions(); }

		TempSimpleDef(const TempSimpleDef&)			   = delete;
		TempSimpleDef& operator=(const TempSimpleDef&) = delete;
	};

} // namespace

// world = R(rotation) * (local * scale) + position, worked by hand.
TEST(InstanceTransform, TurnsScalesThenMoves) {
	const InstanceTransform transform({12.0F, -7.0F}, 3.14159265F / 2.0F, 2.0F);
	expectVecNear(transform.toWorld({1.0F, 0.0F}), {12.0F, -5.0F});
	expectVecNear(transform.toWorld({0.0F, 1.0F}), {10.0F, -7.0F});
	expectVecNear(transform.axisX(), {0.0F, 1.0F});
	expectVecNear(transform.axisY(), {-1.0F, 0.0F});
	const glm::dvec2 precise = transform.toWorldPrecise({1.0, 0.0});
	EXPECT_NEAR(precise.x, 12.0, 1e-6);
	EXPECT_NEAR(precise.y, -5.0, 1e-6);
}

TEST(InstanceTransform, RoundTrip) {
	const InstanceTransform transform({12.0F, -7.0F}, 0.6F, 1.3F);
	for (glm::vec2 local : {glm::vec2{0, 0}, glm::vec2{2, -1}, glm::vec2{-3, 4}}) {
		expectVecNear(transform.toLocal(transform.toWorld(local)), local);
	}
}

TEST(InstanceTransform, ZeroScaleToLocalDoesNotDivideByZero) {
	const InstanceTransform transform({1.0F, 2.0F}, 0.0F, 0.0F);
	const glm::vec2			local = transform.toLocal({3.0F, 4.0F});
	EXPECT_EQ(local.x, 0.0F);
	EXPECT_EQ(local.y, 0.0F);
}

// The baked statics place every vertex of a real template exactly where InstanceTransform does,
// turned and scaled, measured from the corner of the static's chunk, so the bake, the colliders,
// and the hit-test can't drift apart, and the same static bakes the same in any chunk.
TEST(InstanceTransform, BakedStaticsEmitIt) {
	const TempSimpleDef	   defs;
	assets::AssetRegistry& registry = assets::AssetRegistry::Get();

	assets::PlacedEntity entity;
	entity.defName	  = "Block";
	entity.templateId = registry.templateId("Block", {});
	entity.position	  = {10.0F, 12.0F};
	entity.rotation	  = 0.7F;
	entity.scale	  = 1.3F;
	const cedar::TessellatedMesh* mesh = registry.getTemplate(entity.templateId);
	ASSERT_NE(mesh, nullptr);
	ASSERT_FALSE(mesh->vertices.empty());

	const InstanceTransform transform(entity.position, entity.rotation, entity.scale);
	const glm::vec2			inChunk = entity.position;
	// Placed positions are play-frame floats until the index hands out points (world-coordinates.md 13, step 16), so
	// the shifts stay where a float holds a quarter metre exactly.
	for (const glm::ivec2 shift : {glm::ivec2{0, 0}, glm::ivec2{3, -2}, glm::ivec2{-40, 25}}) {
		const world::ChunkCoordinate coord{shift.x, shift.y};
		entity.position = inChunk + glm::vec2(world::sheetMeters({coord}));
		const assets::BakedChunkCPUData baked = assets::bakeChunkEntities({&entity}, coord, [&](const assets::PlacedEntity&) { return mesh; });
		const assets::BakedMeshCPU*		bucket = nullptr;
		for (const auto& sub : baked.subChunks) {
			if (!sub.floraMesh.vertices.empty()) {
				bucket = &sub.floraMesh;
			}
		}
		ASSERT_NE(bucket, nullptr);
		ASSERT_EQ(bucket->vertices.size(), mesh->vertices.size());
		for (size_t i = 0; i < mesh->vertices.size(); ++i) {
			const glm::vec2 want = transform.toWorld({mesh->vertices[i].x, mesh->vertices[i].y});
			EXPECT_EQ(bucket->vertices[i].position.x, want.x) << "vertex " << i << " in chunk " << shift.x << "," << shift.y;
			EXPECT_EQ(bucket->vertices[i].position.y, want.y) << "vertex " << i << " in chunk " << shift.x << "," << shift.y;
		}
	}
}
