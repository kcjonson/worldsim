#include "world/rendering/StandingFlora.h"

#include <cedar/vector/Types.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <gtest/gtest.h>

#include <glm/packing.hpp>
#include <glm/vec2.hpp>

#include <vector>

namespace worldview {
	namespace {

		assets::PlacedEntity plantAt(glm::dvec2 inChunk, float rotation, float scale, uint32_t templateId) {
			assets::PlacedEntity plant;
			plant.defName = "Bush";
			plant.offset = assets::ChunkOffset::of(world::test::origin() + inChunk);
			plant.rotation = rotation;
			plant.scale = scale;
			plant.templateId = templateId;
			return plant;
		}

		cedar::TessellatedMesh fan(size_t vertices, float reach) {
			cedar::TessellatedMesh mesh;
			for (size_t vertex = 0; vertex < vertices; ++vertex) {
				mesh.vertices.emplace_back(reach * static_cast<float>(vertex), -reach);
			}
			for (uint16_t corner = 2; corner < vertices; ++corner) {
				mesh.indices.insert(mesh.indices.end(), {0, static_cast<uint16_t>(corner - 1), corner});
			}
			return mesh;
		}

	} // namespace

	// Each vertex less its offset is the spot of one of the plants, in every sub-region: what turns with the ground is
	// where the plant stands.
	TEST(StandingFloraTest, AVertexLessItsOffsetIsItsPlantsSpot) {
		const std::vector<cedar::TessellatedMesh> meshes{fan(3, 0.25F), fan(5, 0.4F)};
		const std::vector<assets::PlacedEntity>	  plants{
			  plantAt({10.5, 20.25}, 0.0F, 1.0F, 0), plantAt({300.0, 20.0}, 0.7F, 1.5F, 1), plantAt({11.0, 21.0}, 0.2F, 0.5F, 1),
			  plantAt({400.0, 500.0}, 0.0F, 1.0F, 7), plantAt({410.0, 501.0}, 0.0F, 2.0F, 0)
		  };
		const auto templates = [&](const assets::PlacedEntity& plant) -> const cedar::TessellatedMesh* {
			return plant.templateId < meshes.size() ? &meshes[plant.templateId] : nullptr; // the fourth has no template
		};
		std::vector<const assets::PlacedEntity*> placed;
		size_t									 expected = 0;
		for (const assets::PlacedEntity& plant : plants) {
			placed.push_back(&plant);
			expected += templates(plant) != nullptr ? templates(plant)->vertices.size() : 0;
		}

		const ChunkFlora flora = bakeChunkFlora(placed, templates);
		size_t			 vertices = 0;
		for (size_t subIndex = 0; subIndex < flora.offsets.size(); ++subIndex) {
			const std::vector<assets::BakedVertex>& baked = flora.mesh.subChunks[subIndex].floraMesh.vertices;
			ASSERT_EQ(flora.offsets[subIndex].size(), baked.size());
			vertices += baked.size();
			for (size_t vertex = 0; vertex < baked.size(); ++vertex) {
				const glm::vec2 spot = glm::vec2(baked[vertex].position.x, baked[vertex].position.y) - glm::unpackHalf2x16(flora.offsets[subIndex][vertex]);
				float			nearest = 1.0F;
				for (const assets::PlacedEntity& plant : plants) {
					nearest = std::min(nearest, glm::length(glm::vec2(plant.offset.meters()) - spot));
				}
				EXPECT_LT(nearest, 0.001F);
			}
		}
		EXPECT_EQ(vertices, expected);
	}

	// A bake takes its room once: arrays that outgrow it again and again keep every worker waiting for the heap.
	TEST(StandingFloraTest, ABakeTakesItsRoomOnce) {
		const std::vector<cedar::TessellatedMesh> meshes{fan(7, 0.25F), fan(5, 0.4F)};
		std::vector<assets::PlacedEntity>		  plants;
		for (int plant = 0; plant < 101; ++plant) {
			plants.push_back(plantAt({10.0 + 0.1 * plant, 20.0}, 0.0F, 1.0F, static_cast<uint32_t>(plant % 2)));
		}
		std::vector<const assets::PlacedEntity*> placed;
		for (const assets::PlacedEntity& plant : plants) {
			placed.push_back(&plant);
		}
		const ChunkFlora flora = bakeChunkFlora(placed, [&](const assets::PlacedEntity& plant) { return &meshes[plant.templateId]; });
		size_t			 vertices = 0;
		for (const auto& subChunk : flora.mesh.subChunks) {
			vertices += subChunk.floraMesh.vertices.size();
			EXPECT_EQ(subChunk.floraMesh.vertices.capacity(), subChunk.floraMesh.vertices.size());
			EXPECT_EQ(subChunk.floraMesh.indices.capacity(), subChunk.floraMesh.indices.size());
		}
		EXPECT_EQ(vertices, 51U * 7U + 50U * 5U);
	}

} // namespace worldview
