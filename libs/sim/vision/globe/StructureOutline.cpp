#include "StructureOutline.h"

#include <assets/ConstructionRegistry.h>
#include <globe/StructureJoin.h>
#include <offset/WallOffset.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ranges>
#include <span>
#include <utility>

namespace vision::globe {

	using geometry::Vec2i64;

	namespace {

		// How far past the face an opening's stretch of it lies. Its own ends, the outline's corners, and the corners of what an
		// eye sees are each rounded, by up to 0.71 mm toward the wall.
		constexpr std::int64_t kOutsideMillimeters = 3;

		// How far a leaf runs into the wall at each end before it is fitted to the wall's own corners, and within what of one a
		// corner of it is. Openings are kept far further from each other and from a wall's ends (openingMarginMeters).
		constexpr std::int64_t kIntoJambMillimeters = 5;
		constexpr std::int64_t kFitMillimeters = kIntoJambMillimeters + 3;

		// The gap's stretch along a wall, `out` to the left of its middle, or to the right of it below zero.
		StructureOutline::Opening::Face stretchOf(const geometry::WallSegment& wall, const geometry::WallGap& gap, std::int64_t out) {
			const Vec2i64 way = wall.b - wall.a;
			const double  length = std::sqrt(geometry::dot(way, way).toDouble());
			const double  alongX = static_cast<double>(way.x) / length;
			const double  alongY = static_cast<double>(way.y) / length;
			const auto	  leftward = static_cast<double>(out);
			const auto	  at = [&](std::int64_t along) {
				   const double distance = std::clamp(static_cast<double>(along), 0.0, length);
				   return wall.a + Vec2i64{
									   geometry::roundHalfUp(alongX * distance - alongY * leftward),
									   geometry::roundHalfUp(alongY * distance + alongX * leftward)
								   };
			};
			return {at(gap.fromMm), at(gap.toMm)};
		}

		// As thick as the wall, so that its faces run on from the wall's.
		geometry::Ring leafOf(const geometry::WallSegment& wall, const geometry::WallGap& gap) {
			const geometry::WallGap				  fitted{.fromMm = gap.fromMm - kIntoJambMillimeters, .toMm = gap.toMm + kIntoJambMillimeters};
			const StructureOutline::Opening::Face left = stretchOf(wall, fitted, wall.halfThicknessMm);
			const StructureOutline::Opening::Face right = stretchOf(wall, fitted, -wall.halfThicknessMm);
			return {right.start, right.end, left.end, left.start};
		}

		// Moves each corner of a leaf to its wall's corner there, so that nothing slips between them however an eye's frame rounds
		// them, and the ends the two share are inside the solid.
		void fitLeaf(geometry::Ring& leaf, construction::SegmentId wall, const std::vector<std::vector<StructureOutline::Edge>>& graphs) {
			for (Vec2i64& corner : leaf) {
				geometry::Int128 nearest = geometry::Int128::product(kFitMillimeters, kFitMillimeters);
				Vec2i64			 fitted = corner;
				for (const StructureOutline::Edge& edge : graphs | std::views::join) {
					const Vec2i64		   off = edge.from - corner;
					const geometry::Int128 squared = geometry::dot(off, off);
					if (edge.wall == wall && squared < nearest) {
						nearest = squared;
						fitted = edge.from;
					}
				}
				corner = fitted;
			}
		}

		void addSolids(WallGraphOutline& graph, std::vector<geometry::Ring> more) {
			for (geometry::Ring& ring : more) {
				if (ring.empty()) {
					continue;
				}
				for (const Vec2i64& corner : ring) {
					graph.low = {std::min(graph.low.x, corner.x), std::min(graph.low.y, corner.y)};
					graph.high = {std::max(graph.high.x, corner.x), std::max(graph.high.y, corner.y)};
				}
				graph.solids.push_back(std::move(ring));
			}
		}

		// Whether a piece could be wanted between them.
		bool areNear(const WallGraphOutline& first, const WallGraphOutline& second) {
			constexpr std::int64_t kGap = geometry::globe::kJoinGapMillimeters;
			return first.low.x <= second.high.x + kGap && second.low.x <= first.high.x + kGap && first.low.y <= second.high.y + kGap &&
				   second.low.y <= first.high.y + kGap;
		}

		WallGraphOutline outlineOf(
			const std::vector<geometry::WallSegment>&		   walls,
			const std::vector<std::vector<geometry::WallGap>>& sightGaps,
			const std::vector<construction::SegmentId>&		   ids,
			const OpeningGapsByWall&						   allOpenings
		) {
			constexpr std::int64_t		   kFar = std::numeric_limits<std::int64_t>::max();
			WallGraphOutline			   graph{.edges = {}, .solids = {}, .low = {kFar, kFar}, .high = {-kFar, -kFar}};
			geometry::WallBands			   bands = construction::wallBandsClearOfOpenings(walls, ids, allOpenings);
			geometry::WallPiecesAndOutline drawn = geometry::wallPiecesAndOutline(walls, sightGaps, bands);
			for (const geometry::OutlineEdge& edge : drawn.outline) {
				graph.edges.push_back({edge.from, edge.to, ids[edge.index]});
			}
			for (std::vector<geometry::Ring>& pieces : drawn.pieces) {
				addSolids(graph, std::move(pieces));
			}
			addSolids(graph, std::move(bands.junctions));
			return graph;
		}

	} // namespace

	StructureOutline structureOutline(
		const geometry::globe::Planet&		   planet,
		const geometry::globe::Frame&		   frame,
		const construction::ConstructionWorld& world,
		std::span<const BuiltWall>			   builtWalls,
		const OpeningGapsByWall&			   builtOpenings,
		const OpeningGapsByWall&			   allOpenings,
		WallGraphOutlines&					   known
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
				const std::int64_t			  outside = half + kOutsideMillimeters;
				outline.openings.push_back(
					{.id = found->second.openings[index],
					 .left = stretchOf(wall, gap, outside),
					 .right = stretchOf(wall, gap, -outside),
					 .leaf = type.pathable && !type.transparentToSight ? leafOf(wall, gap) : geometry::Ring{},
					 .wall = built.id}
				);
				if (type.transparentToSight || type.pathable) {
					gaps.push_back(gap);
				}
			}
		}
		WallGraphOutlines					 before = std::exchange(known, {});
		std::vector<const WallGraphOutline*> graphs;
		for (const std::vector<std::size_t>& graph : geometry::connectedWallGraphs(walls)) {
			std::vector<geometry::WallSegment>			members;
			std::vector<std::vector<geometry::WallGap>> memberGaps;
			std::vector<construction::SegmentId>		memberIds;
			std::vector<std::int64_t>					madeFrom;
			const auto									tell = [&madeFrom](const std::vector<geometry::WallGap>& gaps) {
				 madeFrom.push_back(static_cast<std::int64_t>(gaps.size()));
				 for (const geometry::WallGap& gap : gaps) {
					 madeFrom.insert(madeFrom.end(), {gap.fromMm, gap.toMm});
				 }
			};
			for (const std::size_t index : graph) {
				const geometry::WallSegment& wall = walls[index];
				members.push_back(wall);
				memberGaps.push_back(sightGaps[index]);
				memberIds.push_back(ids[index]);
				madeFrom.insert(
					madeFrom.end(), {static_cast<std::int64_t>(ids[index]), wall.a.x, wall.a.y, wall.b.x, wall.b.y, wall.halfThicknessMm}
				);
				tell(sightGaps[index]);
				const auto found = allOpenings.find(ids[index]);
				tell(found == allOpenings.end() ? std::vector<geometry::WallGap>{} : found->second.gaps);
			}
			auto node = before.extract(madeFrom);
			if (node.empty()) {
				graphs.push_back(&known.emplace(std::move(madeFrom), outlineOf(members, memberGaps, memberIds, allOpenings)).first->second);
			} else {
				graphs.push_back(&known.insert(std::move(node)).position->second);
			}
			if (!graphs.back()->edges.empty()) {
				outline.graphs.push_back(graphs.back()->edges);
			}
		}
		for (StructureOutline::Opening& opening : outline.openings) {
			fitLeaf(opening.leaf, opening.wall, outline.graphs);
		}
		for (std::size_t first = 0; first < graphs.size(); ++first) {
			for (std::size_t second = first + 1; second < graphs.size(); ++second) {
				if (!areNear(*graphs[first], *graphs[second])) {
					continue;
				}
				for (const geometry::globe::JoinPiece& piece : geometry::globe::joinPieces(
						 planet, {.frame = frame, .rings = graphs[first]->solids}, {.frame = frame, .rings = graphs[second]->solids}
					 )) {
					geometry::Ring& join = outline.joins.emplace_back();
					for (const geometry::globe::Place& corner : piece.corners) {
						join.push_back(frame.toMillimeters(corner));
					}
				}
			}
		}
		return outline;
	}

} // namespace vision::globe
