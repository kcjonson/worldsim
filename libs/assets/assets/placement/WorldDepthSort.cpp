#include "WorldDepthSort.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/InstanceTransform.h"
#include "assets/placement/RenderContext.h"

#include <cedar/vector/Types.h>
#include <world/chunk/ChunkMemory.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <utility>

namespace assets {

	MeshYExtent meshYExtent(const cedar::TessellatedMesh* mesh) {
		MeshYExtent ext;
		if (mesh == nullptr || mesh->vertices.empty()) {
			return ext;
		}
		ext.minY = ext.maxY = mesh->vertices[0].y;
		for (const auto& v : mesh->vertices) {
			ext.minY = std::min(ext.minY, v.y);
			ext.maxY = std::max(ext.maxY, v.y);
		}
		return ext;
	}

	float anchorLocalY(const AssetDefinition* def, uint8_t ageClass, MeshYExtent mesh, float rotation) {
		if (def == nullptr) {
			return mesh.maxY;
		}
		const CollisionShape& footprint = def->collisionFor(ageClass);
		// Turned about the pivot, before scale and position (computeAnchorY applies those).
		const InstanceTransform turned({0.0F, 0.0F}, rotation, 1.0F);
		const auto				turnedY = [&](glm::vec2 p) { return turned.toWorld(p).y; };
		switch (footprint.type) {
			case CollisionShapeType::Rect:
				return turnedY(footprint.offsetMeters) + std::abs(footprint.halfExtentsMeters.x * turned.axisX().y) +
					   std::abs(footprint.halfExtentsMeters.y * turned.axisY().y);
			case CollisionShapeType::Polygon:
				if (!footprint.pointsMeters.empty()) {
					glm::vec2 west = turned.toWorld(footprint.pointsMeters.front());
					glm::vec2 east = west;
					for (const glm::vec2& point : footprint.pointsMeters) {
						const glm::vec2 at = turned.toWorld(point);
						if (at.x < west.x || (at.x == west.x && at.y > west.y)) {
							west = at;
						}
						if (at.x > east.x || (at.x == east.x && at.y > east.y)) {
							east = at;
						}
					}
					return std::max(west.y, east.y);
				}
				return mesh.maxY;
			case CollisionShapeType::None:
				return mesh.maxY;
		}
		return mesh.maxY;
	}

	Upright uprightOf(const EntitySprite& sprite) {
		const bool animated = sprite.partTransforms != nullptr && !sprite.partTransforms->empty();
		return {
			.anchorY = sprite.anchorY,
			.position = sprite.position,
			.rotation = sprite.rotation,
			.scale = sprite.scale,
			.colorTint = sprite.colorTint,
			.templateId = sprite.templateId,
			.isAnimated = animated,
			.itemLayout = sprite.itemLayout,
			.strip = sprite.strip,
			.layoutGeneration = sprite.layoutGeneration,
			.partTransforms = animated ? sprite.partTransforms : nullptr,
			.figureMesh = sprite.figureMesh,
			.figureSlice = sprite.figureSlice,
		};
	}

	Upright staticUprightOf(const PlacedEntity& entity, const world::ViewTurn& axes) {
		const glm::vec2 position = axes.toView(glm::vec2(entity.offset.meters()));
		return {
			.anchorY = position.y + entity.anchorRise,
			.position = position,
			.rotation = entity.rotation,
			.scale = entity.scale,
			.colorTint = entity.colorTint,
			.templateId = entity.templateId,
		};
	}

	size_t WorldDepthGather::chunkBytes(world::ChunkCoordinate chunk) const {
		const auto kept = chunks.find(chunk);
		return kept == chunks.end() ? 0 : world::hashNodeBytes<decltype(chunks)>() + world::vectorBytes(kept->second.statics) + world::vectorBytes(kept->second.standing);
	}

	const WorldDepthGather::ChunkStatics& WorldDepthGather::staticsOf(
		world::ChunkCoordinate coord, const SpatialIndex& index, double turn
	) {
		// A chunk turned by less since it was laid out is nearly in order, and a frame sorts what it shows. More than a
		// chunk turns in a pan where anything may be built, so one is laid out once.
		constexpr double kKeptRadians = 2.0 * std::numbers::pi / 180.0;
		ChunkStatics& chunk = chunks[coord];
		if (chunk.index != &index || chunk.tallVersion != index.tallVersion()) {
			chunk.index = &index;
			chunk.tallVersion = index.tallVersion();
			chunk.statics.clear();
			chunk.standing.clear();
			const world::ViewTurn axes(turn);
			for (const PlacedEntity* entity : index.all()) {
				if (entity->isTallOccluder) {
					chunk.standing.push_back({
						.ground = glm::vec2(entity->offset.meters()),
						.anchorRise = entity->anchorRise,
						.order = static_cast<uint32_t>(chunk.statics.size()),
					});
					chunk.statics.push_back(staticUprightOf(*entity, axes));
				}
			}
			layOut(chunk, turn);
		} else if (chunk.turn != turn && (turn == 0.0 || std::abs(world::turnPast(chunk.turn, turn)) > kKeptRadians)) {
			layOut(chunk, turn);
		}
		return chunk;
	}

	void WorldDepthGather::layOut(ChunkStatics& chunk, double turn) {
		chunk.turn = turn;
		const world::ViewTurn axes(turn);
		sortOrder.resize(chunk.statics.size());
		for (uint32_t index = 0; index < sortOrder.size(); ++index) {
			sortOrder[index] = index;
			Upright& upright = chunk.statics[index];
			upright.position = axes.toView(chunk.standing[index].ground);
			upright.anchorY = upright.position.y + chunk.standing[index].anchorRise;
		}
		// Equal anchors keep the index's query order, whatever turn the statics were sorted at before.
		std::ranges::sort(sortOrder, [&chunk](uint32_t first, uint32_t second) {
			const float firstAnchor = chunk.statics[first].anchorY;
			const float secondAnchor = chunk.statics[second].anchorY;
			return firstAnchor != secondAnchor ? firstAnchor < secondAnchor : chunk.standing[first].order < chunk.standing[second].order;
		});
		std::vector<Upright>				statics;
		std::vector<ChunkStatics::Standing> standing;
		statics.reserve(sortOrder.size());
		standing.reserve(sortOrder.size());
		for (const uint32_t index : sortOrder) {
			statics.push_back(chunk.statics[index]);
			standing.push_back(chunk.standing[index]);
		}
		chunk.statics = std::move(statics);
		chunk.standing = std::move(standing);
		chunk.min = chunk.max = chunk.statics.empty() ? glm::vec2{0.0F, 0.0F} : chunk.statics.front().position;
		chunk.anchorReach = 0.0F;
		for (const Upright& s : chunk.statics) {
			chunk.min = glm::min(chunk.min, s.position);
			chunk.max = glm::max(chunk.max, s.position);
			chunk.anchorReach = std::max(chunk.anchorReach, std::abs(s.anchorY - s.position.y));
		}
	}

	namespace {
		VisibleBounds moved(const VisibleBounds& box, glm::vec2 by) {
			return {box.minX + by.x, box.maxX + by.x, box.minY + by.y, box.maxY + by.y};
		}
	} // namespace

	void WorldDepthGather::gather(const RenderContext& ctx, std::span<const WallStretch> wallStretches, std::vector<DepthSortItem>& out) {
		out.clear();
		// Padded by the farthest any template draws from its origin: statics and dynamic entities
		// are culled by origin against this rect.
		const float			reachMargin = entityCullMarginMeters(AssetRegistry::Get().maxReachMeters());
		const VisibleBounds frameView = ctx.frame.visible(reachMargin);

		// Visible statics: each chunk's sorted list, culled by origin, so each chunk's stretch
		// of out is already in order. Only tall occluders join the sorted stream (short flora is
		// baked, groundcover renders instanced). Chunks go in the view's order, row by row, so ties
		// between chunks draw the same way frame to frame.
		segmentEnds.clear();
		walked = 0;
		const auto byAnchor = [](const DepthSortItem& a, const DepthSortItem& b) { return a.anchorY < b.anchorY; };
		for (const world::ChunkCoordinate& coord : ctx.viewChunks) {
			++walked;
			const auto* index = ctx.executor.getChunkIndex(coord);
			if (index == nullptr) {
				continue;
			}
			const double		turn = ctx.frame.ground().of(coord);
			const ChunkStatics& chunk = staticsOf(coord, *index, turn);
			// How far a static may be from where it was laid out, and what the way into the frame and back rounds, which would
			// drop the outermost of a chunk.
			constexpr float kRoundingMeters = 0.01F;
			const float		moves = kRoundingMeters + glm::length(glm::max(glm::abs(chunk.min), glm::abs(chunk.max))) * static_cast<float>(std::abs(world::turnPast(chunk.turn, turn)));
			// Each chunk's statics are measured from its middle along the frame's axes: culled there, and keyed in the frame.
			const glm::vec2		staticOrigin = ctx.frame.origin(coord);
			const VisibleBounds view = moved(frameView, -staticOrigin);
			const glm::vec2		low = chunk.min - moves;
			const glm::vec2		high = chunk.max + moves;
			if (chunk.statics.empty() || high.x < view.minX || low.x > view.maxX || high.y < view.minY || low.y > view.maxY) {
				continue;
			}
			// An upright draws within the reach of its origin, so it can show when its origin is within
			// the reach of what the bound holds.
			const std::optional<VisibleBounds> shown = ctx.drawBound.within(
				moved({std::max(view.minX, low.x), std::min(view.maxX, high.x), std::max(view.minY, low.y), std::min(view.maxY, high.y)},
					  staticOrigin),
				reachMargin
			);
			if (!shown.has_value()) {
				continue;
			}
			const VisibleBounds vis = moved(*shown, -staticOrigin);
			// A static in view has its anchorY within anchorReach of the view's rows, and the list
			// is sorted by anchorY, so only that stretch of it is culled. The meter of slack covers
			// rounding in anchorReach.
			const float reach = chunk.anchorReach + moves + 1.0F;
			const auto	first = std::lower_bound(chunk.statics.begin(), chunk.statics.end(), vis.minY - reach, [](const Upright& s, float y) {
				 return s.anchorY < y;
			 });
			const auto	last = std::upper_bound(first, chunk.statics.end(), vis.maxY + reach, [](float y, const Upright& s) {
				 return y < s.anchorY;
			 });
			const auto shows = [&vis](glm::vec2 position) {
				return position.x >= vis.minX && position.x <= vis.maxX && position.y >= vis.minY && position.y <= vis.maxY;
			};
			const auto segment = static_cast<std::ptrdiff_t>(out.size());
			if (chunk.turn == turn) {
				for (auto s = first; s != last; ++s) {
					if (shows(s->position)) {
						out.push_back({s->anchorY + staticOrigin.y, &*s, s->position + staticOrigin});
					}
				}
			} else {
				// Placed and keyed as staticUprightOf does at the chunk's turn, and sorted.
				const world::ViewTurn axes(turn);
				for (auto s = first; s != last; ++s) {
					const ChunkStatics::Standing& standing = chunk.standing[static_cast<size_t>(s - chunk.statics.begin())];
					const glm::vec2				  position = axes.toView(standing.ground);
					if (!shows(position)) {
						continue;
					}
					out.push_back({position.y + standing.anchorRise + staticOrigin.y, &*s, position + staticOrigin});
				}
				std::stable_sort(out.begin() + segment, out.end(), byAnchor);
			}
			segmentEnds.push_back(out.size());
		}

		// Merges the sorted stretches from the `from`th on, pairwise until one is left. inplace_merge keeps
		// the earlier stretch first among equal keys, which is what one stable sort would do.
		const auto mergeFrom = [&](size_t from) {
			while (segmentEnds.size() > from + 1) {
				size_t kept = from;
				size_t begin = from == 0 ? 0 : segmentEnds[from - 1];
				for (size_t i = from; i < segmentEnds.size(); i += 2) {
					if (i + 1 == segmentEnds.size()) {
						segmentEnds[kept++] = segmentEnds[i];
						break;
					}
					const auto first = out.begin() + static_cast<std::ptrdiff_t>(begin);
					const auto middle = out.begin() + static_cast<std::ptrdiff_t>(segmentEnds[i]);
					const auto last = out.begin() + static_cast<std::ptrdiff_t>(segmentEnds[i + 1]);
					std::inplace_merge(first, middle, last, byAnchor);
					segmentEnds[kept++] = segmentEnds[i + 1];
					begin = segmentEnds[i + 1];
				}
				segmentEnds.resize(kept);
			}
		};

		// Wall strips: each graph's stretch is sorted already, after every chunk's statics and before the
		// dynamic entities. The stretches are merged among themselves first, so the walls are one stretch of
		// the stream however many graphs are in view.
		stripUprights = 0;
		const size_t wallSegment = segmentEnds.size();
		for (const WallStretch& stretch : wallStretches) {
			if (stretch.uprights.empty()) {
				continue;
			}
			for (const Upright& strip : stretch.uprights) {
				out.push_back({strip.anchorY + stretch.origin.y + stretch.turnedDown, &strip, strip.position + stretch.origin});
			}
			stripUprights += static_cast<uint32_t>(stretch.uprights.size());
			segmentEnds.push_back(out.size());
		}
		mergeFrom(wallSegment);

		// Dynamic ECS entities: anchorY already produced by DynamicEntityRenderSystem. Sorted
		// on their own and merged after every chunk, so they keep their place behind statics
		// of equal anchorY.
		const size_t staticCount = out.size();
		dynamics.clear();
		const std::optional<VisibleBounds> shown = ctx.drawBound.within(frameView, reachMargin);
		if (ctx.dynamicEntities != nullptr && shown.has_value()) {
			const VisibleBounds vis = moved(*shown, -ctx.dynamicOrigin);
			for (const EntitySprite& sprite : *ctx.dynamicEntities) {
				if (sprite.position.x < vis.minX || sprite.position.x > vis.maxX || sprite.position.y < vis.minY ||
					sprite.position.y > vis.maxY) {
					continue;
				}
				dynamics.push_back(uprightOf(sprite));
				stripUprights += sprite.itemLayout != nullptr ? 1U : 0U;
			}
		}
		for (const Upright& dynamic : dynamics) {
			out.push_back({dynamic.anchorY + ctx.dynamicOrigin.y, &dynamic, dynamic.position + ctx.dynamicOrigin});
		}
		const auto dynamicBegin = out.begin() + static_cast<std::ptrdiff_t>(staticCount);
		std::stable_sort(dynamicBegin, out.end(), byAnchor);
		segmentEnds.push_back(out.size());
		mergeFrom(0);
	}

} // namespace assets
