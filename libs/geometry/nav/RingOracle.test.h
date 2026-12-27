#pragma once

#include "NavMesh.h"

#include "../core/Vec2i64.h"
#include "../polygon/Polygon.h"
#include "../predicates/Predicates.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace geometry::nav {

	// The documented classification, read straight off the input rings: inside any
	// solid blocked ring is blocked; otherwise an odd number of hole-capable rings
	// containing the point makes it water. Bounding boxes keep the dump sweeps cheap
	// in the unoptimized test build.
	class RingOracle {
	  public:
		explicit RingOracle(const std::vector<NavInputPolygon>& polygons) {
			for (const NavInputPolygon& poly : polygons) {
				if (poly.ring.size() < 3) {
					continue;
				}
				Ring r{&poly, poly.ring.front(), poly.ring.front()};
				for (const Vec2i64& v : poly.ring) {
					r.lo = {std::min(r.lo.x, v.x), std::min(r.lo.y, v.y)};
					r.hi = {std::max(r.hi.x, v.x), std::max(r.hi.y, v.y)};
				}
				rings.push_back(r);
			}
		}

		bool insideBorder(const Vec2i64& p) const {
			for (const Ring& r : rings) {
				if (!r.poly->blocked && inBox(r, p, 0) && pointInPolygon(p, r.poly->ring) == PointInPolygon::Inside) {
					return true;
				}
			}
			return false;
		}

		bool blocked(const Vec2i64& p) const {
			int waterDepth = 0;
			for (const Ring& r : rings) {
				if (!r.poly->blocked || !inBox(r, p, 0) || pointInPolygon(p, r.poly->ring) != PointInPolygon::Inside) {
					continue;
				}
				if (!r.poly->holeCapable) {
					return true;
				}
				++waterDepth;
			}
			return waterDepth % 2 == 1;
		}

		// Within `mm` of any ring edge, where the arrangement may have snapped a crossing
		// off its input edges (by at most half a millimetre).
		bool nearEdge(const Vec2i64& p, std::int64_t mm) const {
			for (const Ring& r : rings) {
				if (!inBox(r, p, mm)) {
					continue;
				}
				const std::vector<Vec2i64>& ring = r.poly->ring;
				for (std::size_t i = 0; i < ring.size(); ++i) {
					if (withinDistanceOfSegment(p, ring[i], ring[(i + 1) % ring.size()], mm)) {
						return true;
					}
				}
			}
			return false;
		}

	  private:
		struct Ring {
			const NavInputPolygon* poly = nullptr;
			Vec2i64				   lo;
			Vec2i64				   hi;
		};

		static bool inBox(const Ring& r, const Vec2i64& p, std::int64_t pad) {
			return p.x >= r.lo.x - pad && p.x <= r.hi.x + pad && p.y >= r.lo.y - pad && p.y <= r.hi.y + pad;
		}

		std::vector<Ring> rings;
	};

} // namespace geometry::nav
