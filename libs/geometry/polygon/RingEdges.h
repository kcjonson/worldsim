#pragma once

#include "../core/BoxTree.h"
#include "../core/Vec2i64.h"
#include "../predicates/Predicates.h"
#include "Polygon.h"

namespace geometry {

	/// A ring asked about many times: each question reads only the edges near it, and is answered as the predicates over all
	/// of them would. Of a ring within 2^53 mm of zero, which a box holds exactly.
	class RingEdges {
	  public:
		explicit RingEdges(Ring corners);

		/// pointInPolygon of the ring.
		[[nodiscard]] PointInPolygon locate(const Vec2i64& point) const;
		/// Whether the closed segment shares a point with an edge.
		[[nodiscard]] bool touchedBy(const Vec2i64& start, const Vec2i64& end) const;

		[[nodiscard]] const Ring& corners() const { return ring; }

	  private:
		[[nodiscard]] const Vec2i64& endOf(std::size_t edge) const { return ring[edge + 1 == ring.size() ? 0 : edge + 1]; }

		Ring	ring;
		BoxTree edges;
		double	farRight = 0.0;
	};

} // namespace geometry
