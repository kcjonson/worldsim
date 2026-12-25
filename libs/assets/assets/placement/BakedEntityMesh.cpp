#include "BakedEntityMesh.h"

#include "InstanceTransform.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		/// Template Y extents (before entity scale), measured once per template over a bake
		class TemplateHeights {
		  public:
			float of(const cedar::TessellatedMesh* mesh) {
				auto it = m_heights.find(mesh);
				if (it != m_heights.end()) {
					return it->second;
				}
				float minY = 0.0F;
				float maxY = 0.0F;
				if (!mesh->vertices.empty()) {
					minY = maxY = mesh->vertices[0].y;
					for (const auto& v : mesh->vertices) {
						minY = std::min(minY, v.y);
						maxY = std::max(maxY, v.y);
					}
				}
				const float height = maxY - minY;
				m_heights.emplace(mesh, height);
				return height;
			}

		  private:
			std::unordered_map<const cedar::TessellatedMesh*, float> m_heights;
		};

		/// A sub-region with its culling bounds set and nothing baked into it yet
		BakedSubChunkCPUData emptySubChunk(int subIndex) {
			BakedSubChunkCPUData subChunk;
			const SubChunkSpan	 columns = subChunkSpan(subIndex % kSubChunkGridSize);
			const SubChunkSpan	 rows = subChunkSpan(subIndex / kSubChunkGridSize);
			subChunk.minX = columns.low;
			subChunk.minY = rows.low;
			subChunk.maxX = columns.high;
			subChunk.maxY = rows.high;
			return subChunk;
		}

		/// Transform one sub-region's entities into vertices measured from their chunk's middle.
		void bakeInto(
			BakedMeshCPU&									bucket,
			const std::vector<const assets::PlacedEntity*>& entities,
			const TemplateLookup&							getTemplate,
			TemplateHeights&								heights
		) {
			// Room for all of it at once: a sub-region's vertices take megabytes, and each time they outgrew their room every
			// worker waited on the heap.
			std::vector<std::pair<const assets::PlacedEntity*, const cedar::TessellatedMesh*>> baked;
			baked.reserve(entities.size());
			size_t vertexCount = 0;
			size_t indexCount = 0;
			for (const auto* entity : entities) {
				// Tall occluders draw live in the Y-sorted upright stream, not baked.
				if (entity->isTallOccluder) {
					continue;
				}
				if (const auto* templateMesh = getTemplate(*entity); templateMesh != nullptr) {
					baked.emplace_back(entity, templateMesh);
					vertexCount += templateMesh->vertices.size();
					indexCount += templateMesh->indices.size();
				}
			}
			bucket.vertices.reserve(bucket.vertices.size() + vertexCount);
			bucket.indices.reserve(bucket.indices.size() + indexCount);

			uint32_t vertexOffset = 0;
			for (const auto& [entity, templateMesh] : baked) {
				float entityScale = entity->scale;
				float worldHeight = heights.of(templateMesh) * entityScale;
				bucket.maxEntityHeight = std::max(bucket.maxEntityHeight, worldHeight);

				const InstanceTransform transform(glm::vec2(entity->offset.meters()), entity->rotation, entityScale);
				const bool				hasMeshColors = templateMesh->hasColors();

				for (size_t i = 0; i < templateMesh->vertices.size(); ++i) {
					const auto&		v = templateMesh->vertices[i];
					BakedVertex		vertex;
					const glm::vec2 world = transform.toWorld({v.x, v.y});
					vertex.position.x	  = world.x;
					vertex.position.y	  = world.y;

					if (hasMeshColors) {
						const auto& meshColor = templateMesh->colors[i];
						vertex.color = cedar::Color(
							meshColor.r * entity->colorTint.r,
							meshColor.g * entity->colorTint.g,
							meshColor.b * entity->colorTint.b,
							meshColor.a * entity->colorTint.a
						);
					} else {
						vertex.color = cedar::Color(entity->colorTint);
					}

					bucket.vertices.push_back(vertex);
				}

				for (const auto& idx : templateMesh->indices) {
					bucket.indices.push_back(vertexOffset + idx);
				}

				vertexOffset += static_cast<uint32_t>(templateMesh->vertices.size());
				bucket.entityCount++;
			}
		}

	} // namespace

	BakedChunkCPUData bakeChunkEntities(
		const std::vector<const assets::PlacedEntity*>& entities,
		const TemplateLookup& getTemplate
	) {
		BakedChunkCPUData data;

		// Sub-chunk bounds (set even for empty sub-chunks so culling data is valid)
		for (int subIndex = 0; subIndex < kSubChunkCount; ++subIndex) {
			data.subChunks[subIndex] = emptySubChunk(subIndex);
		}

		// Bin entities by sub-chunk
		std::array<std::vector<const assets::PlacedEntity*>, kSubChunkCount> bins;
		for (const auto* entity : entities) {
			bins[subChunkIndexOf(entity->offset.meters())].push_back(entity);
		}

		TemplateHeights heights;
		for (int subIndex = 0; subIndex < kSubChunkCount; ++subIndex) {
			auto& subChunk = data.subChunks[subIndex];
			bakeInto(subChunk.floraMesh, bins[subIndex], getTemplate, heights);
			data.totalEntityCount += subChunk.floraMesh.entityCount;
		}

		return data;
	}

	BakedSubChunkCPUData bakeSubChunkEntities(
		const assets::SpatialIndex& index,
		int subIndex,
		const TemplateLookup& getTemplate
	) {
		BakedSubChunkCPUData subChunk = emptySubChunk(subIndex);

		// The box query takes both edges; a static on a shared edge belongs to one sub-region only.
		auto entities = index.queryBox({subChunk.minX, subChunk.minY}, {subChunk.maxX - subChunk.minX, subChunk.maxY - subChunk.minY});
		std::erase_if(entities, [&](const assets::PlacedEntity* entity) { return subChunkIndexOf(entity->offset.meters()) != subIndex; });

		TemplateHeights heights;
		bakeInto(subChunk.floraMesh, entities, getTemplate, heights);
		return subChunk;
	}

} // namespace assets
