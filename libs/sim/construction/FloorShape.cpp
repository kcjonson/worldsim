#include "construction/FloorShape.h"

#include "construction/StructureFrame.h"

#include <assets/ConstructionRegistry.h>
#include <offset/WallPrism.h>
#include <polygon/ChainSplice.h>
#include <predicates/Predicates.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numbers>
#include <numeric>
#include <optional>
#include <utility>

namespace construction {

	namespace {

		// Two rectangles of one area differ by rounding alone under this fraction, and the earlier hull edge keeps it.
		constexpr double kSameAreaFraction = 1.0e-12;

		std::uint64_t hashPoint(std::uint64_t hash, const geometry::Vec2i64& point) {
			return foundation::hashCombine(foundation::hashCombine(hash, static_cast<std::uint64_t>(point.x)), static_cast<std::uint64_t>(point.y));
		}

		std::uint64_t hashRing(std::uint64_t hash, const geometry::Ring& ring) {
			hash = foundation::hashCombine(hash, ring.size());
			for (const geometry::Vec2i64& point : ring) {
				hash = hashPoint(hash, point);
			}
			return hash;
		}

		std::uint64_t hashRing(std::uint64_t hash, const world::PointRing& ring) {
			hash = foundation::hashCombine(hash, ring.size());
			for (const world::WorldPoint& point : ring) {
				hash = foundation::hashCombine(hash, std::hash<world::WorldPoint>{}(point));
			}
			return hash;
		}

		std::uint64_t hashRings(std::uint64_t hash, const auto& outer, const auto& holes) {
			hash = foundation::hashCombine(hashRing(hash, outer), holes.size());
			for (const auto& hole : holes) {
				hash = hashRing(hash, hole);
			}
			return hash;
		}

		geometry::Vec2i64 folded(const geometry::Vec2i64& direction) {
			return direction.x < 0 || (direction.x == 0 && direction.y < 0) ? -direction : direction;
		}

		double lengthOf(const geometry::Vec2i64& vector) {
			return std::hypot(static_cast<double>(vector.x), static_cast<double>(vector.y));
		}

		// Of two folded directions, whether `first` is the one the boards take: the nearer to east to west, and of
		// two equally near, the one running from south-west to north-east.
		bool preferred(const geometry::Vec2i64& first, const geometry::Vec2i64& second) {
			const geometry::Vec2i64 firstRise{first.x, std::llabs(first.y)};
			const geometry::Vec2i64 secondRise{second.x, std::llabs(second.y)};
			const int				nearer = geometry::cross(firstRise, secondRise).sign();
			if (nearer != 0) {
				return nearer > 0;
			}
			return first.y < 0 && second.y > 0;
		}

		struct Box {
			geometry::Vec2i64 low{std::numeric_limits<std::int64_t>::max(), std::numeric_limits<std::int64_t>::max()};
			geometry::Vec2i64 high{std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::min()};

			void take(const geometry::Ring& ring) {
				for (const geometry::Vec2i64& point : ring) {
					low = {std::min(low.x, point.x), std::min(low.y, point.y)};
					high = {std::max(high.x, point.x), std::max(high.y, point.y)};
				}
			}

			[[nodiscard]] bool within(const Box& other, std::int64_t reachMm) const {
				return low.x <= other.high.x + reachMm && other.low.x <= high.x + reachMm && low.y <= other.high.y + reachMm &&
					   other.low.y <= high.y + reachMm;
			}
		};

		// Whether two floors with disjoint interiors come within `reachMm` of each other: their outlines do not cross,
		// so the gap narrows to a corner of one, probed corner to edge both ways.
		bool floorsWithin(const geometry::RegionRings& first, const geometry::RegionRings& second, std::int64_t reachMm) {
			const auto cornerWithin = [reachMm](const geometry::RegionRings& corners, const geometry::RegionRings& edges) {
				return std::ranges::any_of(corners, [&](const geometry::Ring& ring) {
					return std::ranges::any_of(ring, [&](const geometry::Vec2i64& point) { return geometry::vertexTouchesRegion(point, edges, reachMm); });
				});
			};
			return cornerWithin(first, second) || cornerWithin(second, first);
		}

		// One stretch of a member's outline that lies along another member's.
		struct SeamSpan {
			geometry::Vec2i64 from;
			geometry::Vec2i64 to;
			std::size_t		  other = 0;
			std::size_t		  edge = 0;
		};

		bool oneLine(const SeamSpan& first, const SeamSpan& second) {
			return first.other == second.other && first.to == second.from &&
				   geometry::dot(first.to - first.from, second.to - second.from).sign() > 0 &&
				   geometry::withinDistanceOfSegment(first.to, first.from, second.to, kFoundationTouchToleranceMm);
		}

		// The stretches `ring` shares with each of `others` (a member's index and its rings), each stretch once and
		// whole: consecutive edges along one other member, on one line, are one seam.
		void appendSeams(
			const geometry::Ring& ring, const std::vector<std::pair<std::size_t, const geometry::RegionPolygon*>>& others,
			std::vector<std::array<geometry::Vec2i64, 2>>& seams
		) {
			const std::size_t	  count = ring.size();
			std::vector<SeamSpan> spans;
			for (std::size_t edge = 0; edge < count; ++edge) {
				const geometry::Vec2i64& from = ring[edge];
				const geometry::Vec2i64& to = ring[(edge + 1) % count];
				if (from == to) {
					continue;
				}
				// The middle is rounded to the millimetre, so it is allowed the millimetre the rounding can move it.
				const geometry::Vec2i64 middle{from.x + (to.x - from.x) / 2, from.y + (to.y - from.y) / 2};
				const auto liesAlong = [&](const geometry::Ring& other) {
					return geometry::vertexTouchesRing(from, other, kFoundationTouchToleranceMm) &&
						   geometry::vertexTouchesRing(to, other, kFoundationTouchToleranceMm) &&
						   geometry::vertexTouchesRing(middle, other, kFoundationTouchToleranceMm + 1);
				};
				for (const auto& [other, otherRegion] : others) {
					if (std::ranges::any_of(geometry::RegionRings(*otherRegion), liesAlong)) {
						spans.push_back({.from = from, .to = to, .other = other, .edge = edge});
						break;
					}
				}
			}
			std::vector<SeamSpan> joined;
			for (const SeamSpan& span : spans) {
				if (!joined.empty() && joined.back().edge + 1 == span.edge && oneLine(joined.back(), span)) {
					joined.back().to = span.to;
					joined.back().edge = span.edge;
				} else {
					joined.push_back(span);
				}
			}
			// A seam that runs through the ring's first corner.
			if (joined.size() > 1 && joined.back().edge + 1 == count && spans.front().edge == 0 && oneLine(joined.back(), joined.front())) {
				joined.front().from = joined.back().from;
				joined.pop_back();
			}
			for (const SeamSpan& span : joined) {
				seams.push_back({span.from, span.to});
			}
		}

	} // namespace

	FloorDirectionRule floorDirectionRule() {
		const assets::ConstraintConfig& constraints = assets::ConstructionRegistry::Get().constraints();
		return {.toleranceMm = constraints.floorDirectionToleranceMm, .minimumRunMm = constraints.floorDirectionMinimumRunMm};
	}

	MinimumAreaRectangle minimumAreaRectangle(const geometry::Ring& ring) {
		const geometry::Ring hull = geometry::convexHull(ring);
		MinimumAreaRectangle least;
		if (hull.size() < 3) {
			return least;
		}
		double leastArea = std::numeric_limits<double>::max();
		for (std::size_t index = 0; index < hull.size(); ++index) {
			const geometry::Vec2i64 edge = hull[(index + 1) % hull.size()] - hull[index];
			const double			length = lengthOf(edge);
			if (length <= 0.0) {
				continue;
			}
			const double alongX = static_cast<double>(edge.x) / length;
			const double alongY = static_cast<double>(edge.y) / length;
			double		 lowAlong = 0.0;
			double		 highAlong = 0.0;
			double		 lowAcross = 0.0;
			double		 highAcross = 0.0;
			for (const geometry::Vec2i64& point : hull) {
				const double offsetX = static_cast<double>(point.x - hull[index].x);
				const double offsetY = static_cast<double>(point.y - hull[index].y);
				const double along = offsetX * alongX + offsetY * alongY;
				const double across = offsetY * alongX - offsetX * alongY;
				lowAlong = std::min(lowAlong, along);
				highAlong = std::max(highAlong, along);
				lowAcross = std::min(lowAcross, across);
				highAcross = std::max(highAcross, across);
			}
			const double area = (highAlong - lowAlong) * (highAcross - lowAcross);
			if (area < leastArea * (1.0 - kSameAreaFraction)) {
				leastArea = area;
				least = {.direction = edge, .alongMm = highAlong - lowAlong, .acrossMm = highAcross - lowAcross};
			}
		}
		return least;
	}

	geometry::Vec2i64 floorDirectionOf(const geometry::Ring& ring, const FloorDirectionRule& rule) {
		const geometry::Vec2i64 eastToWest{1, 0};
		if (ring.size() < 3) {
			return eastToWest;
		}
		const geometry::Ring		   runs = geometry::joinCollinearEdges(ring);
		std::vector<geometry::Vec2i64> candidates;
		double						   longest = 0.0;
		for (std::size_t index = 0; index < runs.size(); ++index) {
			longest = std::max(longest, lengthOf(runs[(index + 1) % runs.size()] - runs[index]));
		}
		if (longest >= static_cast<double>(rule.minimumRunMm)) {
			for (std::size_t index = 0; index < runs.size(); ++index) {
				const geometry::Vec2i64 run = runs[(index + 1) % runs.size()] - runs[index];
				if (lengthOf(run) >= longest - static_cast<double>(rule.toleranceMm) && run != geometry::Vec2i64{}) {
					candidates.push_back(folded(run));
				}
			}
		} else {
			const MinimumAreaRectangle rectangle = minimumAreaRectangle(ring);
			if (std::abs(rectangle.alongMm - rectangle.acrossMm) <= static_cast<double>(rule.toleranceMm)) {
				return eastToWest;
			}
			const geometry::Vec2i64& side = rectangle.direction;
			candidates.push_back(folded(rectangle.alongMm > rectangle.acrossMm ? side : geometry::Vec2i64{-side.y, side.x}));
		}
		if (candidates.empty()) {
			return eastToWest;
		}
		geometry::Vec2i64 chosen = candidates.front();
		for (const geometry::Vec2i64& candidate : candidates) {
			if (preferred(candidate, chosen)) {
				chosen = candidate;
			}
		}
		return chosen;
	}

	geometry::Vec2i64 floorDirectionIn(const world::Frame& from, const world::Frame& to, const geometry::Vec2i64& direction) {
		constexpr double	 kReachMillimeters = 1'000'000.0;
		const double		 scale = kReachMillimeters / lengthOf(direction);
		const geometry::Ring run{
			{0, 0},
			{geometry::roundHalfUp(static_cast<double>(direction.x) * scale), geometry::roundHalfUp(static_cast<double>(direction.y) * scale)}
		};
		const std::optional<geometry::Ring> moved = movedToFrame(from, to, run);
		// Between frames that aren't turned from each other it stays as it was, exactly.
		return !moved || moved->back() - moved->front() == run.back() ? direction : folded(moved->back() - moved->front());
	}

	double floorBearingDegrees(const geometry::Vec2i64& direction) {
		const geometry::Vec2i64 along = folded(direction);
		const double			bearing = std::atan2(static_cast<double>(along.x), -static_cast<double>(along.y)) * 180.0 / std::numbers::pi;
		return bearing >= 180.0 ? bearing - 180.0 : bearing;
	}

	std::uint64_t builtFloorsHash(const ConstructionWorld& world) {
		std::uint64_t hash = foundation::kFnvOffset;
		for (const Foundation& record : world.foundations()) {
			if (record.state != FoundationState::Built) {
				continue;
			}
			hash = foundation::hashCombine(hash, record.id);
			hash = hashRings(hash, record.ring, record.holes);
			hash = foundation::hashCombine(hash, foundation::hashBytes(record.material.data(), record.material.size()));
			hash = hashPoint(hash, record.floorDirection);
		}
		return hash;
	}

	std::vector<FloorGroup> floorGroups(const ConstructionWorld& world, const StructureGroup& structure, std::int64_t faceReachMm) {
		const world::Frame&			   frame = structure.frame;
		std::vector<const Foundation*> built;
		std::vector<geometry::RegionPolygon> outlines;
		for (const Foundation& record : world.foundations()) {
			if (record.state != FoundationState::Built || !structure.holdsFoundation(record.id)) {
				continue;
			}
			if (std::optional<geometry::RegionPolygon> outline = inFrame(frame, world, record)) {
				built.push_back(&record);
				outlines.push_back(std::move(*outline));
			}
		}
		std::vector<std::size_t> order(built.size());
		std::iota(order.begin(), order.end(), std::size_t{0});
		std::sort(order.begin(), order.end(), [&built](std::size_t first, std::size_t second) { return built[first]->id < built[second]->id; });
		{
			std::vector<const Foundation*> sortedBuilt;
			std::vector<geometry::RegionPolygon> sortedOutlines;
			for (const std::size_t index : order) {
				sortedBuilt.push_back(built[index]);
				sortedOutlines.push_back(std::move(outlines[index]));
			}
			built = std::move(sortedBuilt);
			outlines = std::move(sortedOutlines);
		}
		const std::size_t count = built.size();
		std::vector<Box>  boxes(count);
		for (std::size_t index = 0; index < count; ++index) {
			boxes[index].take(outlines[index].outer);
		}

		// Which touch, and the groups that makes.
		std::vector<std::size_t> parent(count);
		std::iota(parent.begin(), parent.end(), std::size_t{0});
		const auto rootOf = [&parent](std::size_t index) {
			while (parent[index] != index) {
				parent[index] = parent[parent[index]];
				index = parent[index];
			}
			return index;
		};
		std::vector<std::vector<std::size_t>> touching(count);
		for (std::size_t first = 0; first < count; ++first) {
			for (std::size_t second = first + 1; second < count; ++second) {
				if (boxes[first].within(boxes[second], kFoundationTouchToleranceMm) &&
					geometry::regionsTouch(outlines[first], outlines[second], kFoundationTouchToleranceMm)) {
					touching[first].push_back(second);
					touching[second].push_back(first);
					const std::size_t firstRoot = rootOf(first);
					const std::size_t secondRoot = rootOf(second);
					// The least index stays the root, so groups come in the order of their least id.
					parent[std::max(firstRoot, secondRoot)] = std::min(firstRoot, secondRoot);
				}
			}
		}

		// Each foundation's rings with its touching members' corners on them.
		std::vector<geometry::RegionPolygon> regions = outlines;
		for (std::size_t index = 0; index < count; ++index) {
			const auto withCornersOf = [&](geometry::Ring& ring) {
				for (const std::size_t other : touching[index]) {
					for (const geometry::Ring& corners : geometry::RegionRings(outlines[other])) {
						ring = geometry::withPointsOnOutline(ring, corners);
					}
				}
			};
			withCornersOf(regions[index].outer);
			std::ranges::for_each(regions[index].holes, withCornersOf);
		}

		std::vector<FloorGroup>	 groups;
		std::vector<std::size_t> groupOf(count, 0);
		std::vector<Box>		 groupBoxes;
		for (std::size_t index = 0; index < count; ++index) {
			const std::size_t root = rootOf(index);
			if (root == index) {
				groupOf[index] = groups.size();
				groups.emplace_back();
				groupBoxes.emplace_back();
			} else {
				groupOf[index] = groupOf[root];
			}
			groups[groupOf[index]].members.push_back(
				{.id = built[index]->id,
				 .ring = regions[index].outer,
				 .holes = regions[index].holes,
				 .material = built[index]->material,
				 .floorDirection = built[index]->floorDirection}
			);
			groupBoxes[groupOf[index]].take(regions[index].outer);
		}

		for (std::size_t index = 0; index < count; ++index) {
			std::vector<std::pair<std::size_t, const geometry::RegionPolygon*>> later;
			for (const std::size_t other : touching[index]) {
				if (other > index) {
					later.emplace_back(other, &regions[other]);
				}
			}
			if (!later.empty()) {
				for (const geometry::Ring& ring : geometry::RegionRings(regions[index])) {
					appendSeams(ring, later, groups[groupOf[index]].seams);
				}
			}
		}

		for (std::size_t which = 0; which < groups.size(); ++which) {
			FloorGroup&								group = groups[which];
			std::vector<std::vector<geometry::Ring>> fills;
			fills.reserve(group.members.size());
			for (const FloorMember& member : group.members) {
				std::vector<geometry::Ring>& fill = fills.emplace_back(member.holes);
				fill.insert(fill.begin(), member.ring);
			}
			group.floor = geometry::unionOfFills(fills);
			group.origin = group.members.front().ring.front();
			for (const geometry::RegionPolygon& piece : group.floor) {
				for (const geometry::Vec2i64& point : piece.outer) {
					group.origin = std::min(group.origin, point);
				}
			}
			group.originPoint = frame.point(group.origin);
			for (std::size_t index = 0; index < count; ++index) {
				if (groupOf[index] == which || !groupBoxes[which].within(boxes[index], faceReachMm)) {
					continue;
				}
				const bool inReach = std::any_of(group.members.begin(), group.members.end(), [&](const FloorMember& member) {
					return floorsWithin({member.ring, member.holes}, outlines[index], faceReachMm);
				});
				if (inReach) {
					group.neighbours.push_back(outlines[index]);
				}
			}

			std::uint64_t shapeHash = foundation::kFnvOffset;
			shapeHash = foundation::hashCombine(shapeHash, group.members.size());
			for (const FloorMember& member : group.members) {
				shapeHash = foundation::hashCombine(shapeHash, member.id);
				shapeHash = hashRings(shapeHash, member.ring, member.holes);
				shapeHash = foundation::hashCombine(shapeHash, foundation::hashBytes(member.material.data(), member.material.size()));
				shapeHash = hashPoint(shapeHash, member.floorDirection);
			}
			shapeHash = foundation::hashCombine(shapeHash, group.neighbours.size());
			for (const geometry::RegionPolygon& neighbour : group.neighbours) {
				shapeHash = hashRings(shapeHash, neighbour.outer, neighbour.holes);
			}
			group.shapeHash = shapeHash;
		}
		return groups;
	}

} // namespace construction
