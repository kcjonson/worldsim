#include "RingEdges.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace geometry {

	namespace {

		TreeBox boxRound(const Vec2i64& one, const Vec2i64& other) {
			return {
				static_cast<double>(std::min(one.x, other.x)),
				static_cast<double>(std::min(one.y, other.y)),
				static_cast<double>(std::max(one.x, other.x)),
				static_cast<double>(std::max(one.y, other.y)),
			};
		}

	} // namespace

	RingEdges::RingEdges(Ring corners)
		: ring(std::move(corners)) {
		std::vector<TreeBox> boxes;
		boxes.reserve(ring.size());
		for (std::size_t edge = 0; edge < ring.size(); ++edge) {
			boxes.push_back(boxRound(ring[edge], endOf(edge)));
			farRight = edge == 0 ? boxes.back().highX : std::max(farRight, boxes.back().highX);
		}
		edges = BoxTree(std::move(boxes));
	}

	PointInPolygon RingEdges::locate(const Vec2i64& point) const {
		if (ring.size() < 3) {
			return PointInPolygon::Outside;
		}
		const auto x = static_cast<double>(point.x);
		const auto y = static_cast<double>(point.y);
		if (x > farRight) {
			return PointInPolygon::Outside;
		}
		bool isInside = false;
		bool isOnEdge = false;
		// The edges a ray to the right meets: one wholly to the left neither holds the point nor counts.
		edges.each({x, y, farRight, y}, [&](std::size_t edge) {
			const Vec2i64&	  start = ring[edge];
			const Vec2i64&	  end = endOf(edge);
			const Orientation side = orientation(start, end, point);
			if (side == Orientation::Collinear) {
				isOnEdge = isOnEdge || (point.x >= std::min(start.x, end.x) && point.x <= std::max(start.x, end.x));
			} else if ((start.y > point.y) != (end.y > point.y) && (side == Orientation::CounterClockwise) == (end.y > start.y)) {
				isInside = !isInside;
			}
		});
		if (isOnEdge) {
			return PointInPolygon::OnBoundary;
		}
		return isInside ? PointInPolygon::Inside : PointInPolygon::Outside;
	}

	bool RingEdges::touchedBy(const Vec2i64& start, const Vec2i64& end) const {
		bool isTouched = false;
		edges.each(boxRound(start, end), [&](std::size_t edge) {
			isTouched = isTouched || intersectSegments(start, end, ring[edge], endOf(edge)).relation != SegmentRelation::Disjoint;
		});
		return isTouched;
	}

} // namespace geometry
