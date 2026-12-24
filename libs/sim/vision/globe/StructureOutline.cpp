#include "StructureOutline.h"

#include <assets/ConstructionRegistry.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace vision::globe {

	using geometry::Vec2i64;

	namespace {

		// How far past the face an opening's stretch of it lies. Its own ends, the outline's corners, and the corners of what an
		// eye sees are each rounded, by up to 0.71 mm toward the wall.
		constexpr std::int64_t kOutsideMillimeters = 3;

		// The gap's stretch on one face of a wall: `side` is 1 for the left and -1 for the right.
		StructureOutline::Opening::Face faceOf(const geometry::WallSegment& wall, const geometry::WallGap& gap, double side) {
			const Vec2i64 way = wall.b - wall.a;
			const double  length = std::sqrt(geometry::dot(way, way).toDouble());
			const double  alongX = static_cast<double>(way.x) / length;
			const double  alongY = static_cast<double>(way.y) / length;
			const double  out = side * static_cast<double>(wall.halfThicknessMm + kOutsideMillimeters);
			const auto	  at = [&](std::int64_t along) {
				   const double distance = std::clamp(static_cast<double>(along), 0.0, length);
				   return wall.a +
						  Vec2i64{
							  geometry::roundHalfUp(alongX * distance - alongY * out), geometry::roundHalfUp(alongY * distance + alongX * out)
						  };
			};
			return {at(gap.fromMm), at(gap.toMm)};
		}

	} // namespace

	StructureOutline structureOutline(
		const construction::ConstructionWorld& world,
		std::span<const BuiltWall>			   builtWalls,
		const OpeningGapsByWall&			   builtOpenings,
		const OpeningGapsByWall&			   allOpenings
	) {
		StructureOutline							outline;
		std::vector<geometry::WallSegment>			walls;
		std::vector<std::vector<geometry::WallGap>> sightGaps;
		std::vector<construction::SegmentId>		ids;
		for (const BuiltWall& built : builtWalls) {
			const construction::WallSegment* segment = world.getSegment(built.id);
			const std::int64_t				 half = segment == nullptr ? 0 : construction::halfThicknessMm(*segment);
			if (half <= 0 || built.start == built.end) {
				continue;
			}
			const geometry::WallSegment& wall = walls.emplace_back(built.start, built.end, half);
			ids.push_back(built.id);
			std::vector<geometry::WallGap>& gaps = sightGaps.emplace_back();
			const auto						found = builtOpenings.find(built.id);
			if (found == builtOpenings.end()) {
				continue;
			}
			for (std::size_t index = 0; index < found->second.openings.size(); ++index) {
				const assets::OpeningTypeDef& type = *found->second.types[index];
				const geometry::WallGap&	  gap = found->second.gaps[index];
				outline.openings.push_back(
					{.id = found->second.openings[index],
					 .wall = built.id,
					 .type = type.name,
					 .isTransparent = type.transparentToSight,
					 .left = faceOf(wall, gap, 1.0),
					 .right = faceOf(wall, gap, -1.0)}
				);
				if (type.transparentToSight) {
					gaps.push_back(gap);
				}
			}
		}
		for (const std::vector<std::size_t>& graph : geometry::connectedWallGraphs(walls)) {
			std::vector<geometry::WallSegment>			members;
			std::vector<std::vector<geometry::WallGap>> memberGaps;
			std::vector<construction::SegmentId>		memberIds;
			for (const std::size_t index : graph) {
				members.push_back(walls[index]);
				memberGaps.push_back(sightGaps[index]);
				memberIds.push_back(ids[index]);
			}
			const geometry::WallBands			bands = construction::wallBandsClearOfOpenings(members, memberIds, allOpenings);
			std::vector<StructureOutline::Edge> edges;
			for (const geometry::OutlineEdge& edge : geometry::wallPiecesAndOutline(members, memberGaps, bands).outline) {
				edges.push_back({edge.from, edge.to, memberIds[edge.index]});
			}
			if (!edges.empty()) {
				outline.graphs.push_back(std::move(edges));
			}
		}
		return outline;
	}

} // namespace vision::globe
