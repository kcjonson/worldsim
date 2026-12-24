#include "StandingFlora.h"

#include <cedar/vector/Types.h>

#include <glm/packing.hpp>
#include <glm/vec2.hpp>

#include <cassert>
#include <cstddef>
#include <span>

namespace worldview {

	namespace {
		// The bake asks for a plant's template once, where it lays the plant's vertices down, so the plants it asked for
		// are the ones in its arrays, in order.
		struct Plant {
			glm::vec2 spot{0.0F, 0.0F};
			size_t	  vertices = 0;
		};

		assets::TemplateLookup noting(const assets::TemplateLookup& templates, std::vector<Plant>& plants) {
			return [&templates, &plants](const assets::PlacedEntity& entity) {
				const cedar::TessellatedMesh* const mesh = templates(entity);
				if (mesh != nullptr) {
					plants.push_back({.spot = glm::vec2(entity.offset.meters()), .vertices = mesh->vertices.size()});
				}
				return mesh;
			};
		}

		StandingOffsets offsetsOf(const std::vector<assets::BakedVertex>& vertices, std::span<const Plant> plants) {
			StandingOffsets offsets;
			offsets.reserve(vertices.size());
			for (const Plant& plant : plants) {
				const size_t end = offsets.size() + plant.vertices;
				assert(end <= vertices.size() && "the bake laid down another plant's vertices");
				for (size_t index = offsets.size(); index < end; ++index) {
					const cedar::Vec2 position = vertices[index].position;
					offsets.push_back(glm::packHalf2x16(glm::vec2(position.x, position.y) - plant.spot));
				}
			}
			assert(offsets.size() == vertices.size() && "every baked vertex is one of its plants'");
			return offsets;
		}
	} // namespace

	ChunkFlora bakeChunkFlora(const std::vector<const assets::PlacedEntity*>& entities, const assets::TemplateLookup& templates) {
		std::vector<Plant> plants;
		ChunkFlora		   flora{.mesh = assets::bakeChunkEntities(entities, noting(templates, plants)), .offsets = {}};
		std::span<const Plant> left(plants);
		for (size_t subIndex = 0; subIndex < flora.offsets.size(); ++subIndex) {
			const assets::BakedMeshCPU& mesh = flora.mesh.subChunks[subIndex].floraMesh;
			flora.offsets[subIndex] = offsetsOf(mesh.vertices, left.first(mesh.entityCount));
			left = left.subspan(mesh.entityCount);
		}
		return flora;
	}

	SubChunkFlora bakeSubChunkFlora(const assets::SpatialIndex& index, int subIndex, const assets::TemplateLookup& templates) {
		std::vector<Plant> plants;
		SubChunkFlora	   flora{.mesh = assets::bakeSubChunkEntities(index, subIndex, noting(templates, plants)), .offsets = {}};
		flora.offsets = offsetsOf(flora.mesh.floraMesh.vertices, plants);
		return flora;
	}

} // namespace worldview
