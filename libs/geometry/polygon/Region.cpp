#include "Region.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace geometry {

	PointInPolygon pointInRegion(const Vec2i64& point, const RegionRings& region) {
		const PointInPolygon inOuter = pointInPolygon(point, region.outer());
		if (inOuter != PointInPolygon::Inside) {
			return inOuter;
		}
		for (const Ring& hole : region.holes()) {
			switch (pointInPolygon(point, hole)) {
				case PointInPolygon::Inside:
					return PointInPolygon::Outside;
				case PointInPolygon::OnBoundary:
					return PointInPolygon::OnBoundary;
				case PointInPolygon::Outside:
					break;
			}
		}
		return PointInPolygon::Inside;
	}

	double regionAreaSquareMeters(const RegionRings& region) {
		double area = 0.0;
		for (const Ring& ring : region) {
			area += signedAreaSquareMeters(ring);
		}
		return area;
	}

	Vec2d interiorPoint(const RegionRings& region) {
		// Area centroid's y, from the shoelace terms.
		double area2 = 0.0;
		double cy = 0.0;
		double minY = std::numeric_limits<double>::max();
		double maxY = std::numeric_limits<double>::lowest();
		for (const Ring& ring : region) {
			for (std::size_t i = 0; i < ring.size(); ++i) {
				const Vec2i64& a = ring[i];
				const Vec2i64& b = ring[(i + 1) % ring.size()];
				const double   cross = static_cast<double>(a.x) * static_cast<double>(b.y) - static_cast<double>(b.x) * static_cast<double>(a.y);
				area2 += cross;
				cy += (static_cast<double>(a.y) + static_cast<double>(b.y)) * cross;
				minY = std::min(minY, static_cast<double>(a.y));
				maxY = std::max(maxY, static_cast<double>(a.y));
			}
		}
		cy /= 3.0 * area2;

		// Vertices sit on whole millimeters, so a half-millimeter line misses them all
		// and every crossing is a clean edge crossing.
		const double		y = std::clamp(std::floor(cy) + 0.5, minY + 0.5, maxY - 0.5);
		std::vector<double> crossings;
		for (const Ring& ring : region) {
			for (std::size_t i = 0; i < ring.size(); ++i) {
				const Vec2i64& a = ring[i];
				const Vec2i64& b = ring[(i + 1) % ring.size()];
				const double   ay = static_cast<double>(a.y);
				const double   by = static_cast<double>(b.y);
				if ((ay < y) != (by < y)) {
					const double t = (y - ay) / (by - ay);
					crossings.push_back(static_cast<double>(a.x) + t * static_cast<double>(b.x - a.x));
				}
			}
		}
		std::sort(crossings.begin(), crossings.end());

		// Crossings alternate entering and leaving; take the widest inside span.
		std::size_t best = 0;
		for (std::size_t i = 2; i + 1 < crossings.size(); i += 2) {
			if (crossings[i + 1] - crossings[i] > crossings[best + 1] - crossings[best]) {
				best = i;
			}
		}
		return {(crossings[best] + crossings[best + 1]) * 0.5, y};
	}

	bool vertexTouchesRegion(const Vec2i64& point, const RegionRings& region, std::int64_t toleranceMm) {
		return std::any_of(region.begin(), region.end(), [&](const Ring& ring) { return vertexTouchesRing(point, ring, toleranceMm); });
	}

	bool regionsTouch(const RegionRings& first, const RegionRings& second, std::int64_t toleranceMm) {
		return std::any_of(first.begin(), first.end(), [&](const Ring& ring) {
			return std::any_of(second.begin(), second.end(), [&](const Ring& other) { return ringsTouch(ring, other, toleranceMm); });
		});
	}

} // namespace geometry
