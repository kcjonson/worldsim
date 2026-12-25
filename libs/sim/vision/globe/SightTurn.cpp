#include "SightTurn.h"

#include <polygon/Polygon.h>
#include <visibility/ForestDepth.h>
#include <visibility/ForestShape.h>
#include <visibility/SightPolygon.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vision::globe {

	using geometry::Vec2i64;

	SightTurn::SightTurn(const geometry::globe::Frame& from, const geometry::globe::Frame& to) {
		// Two places as good as opposite have no one way between them, and neither turn is wrong.
		constexpr double kOpposite = 1e-10;
		const double	 together = 1.0 + glm::dot(from.up(), to.up());
		if (together < kOpposite) {
			return;
		}
		// The first frame's east, tipped over with the ground.
		const double tipped = glm::dot(from.east(), to.up()) / together;
		cosine = glm::dot(from.east(), to.east()) - tipped * glm::dot(from.up(), to.east());
		sine = glm::dot(from.east(), to.south()) - tipped * glm::dot(from.up(), to.south());
	}

	geometry::Ring SightTurn::ring(const geometry::Ring& outline) const {
		// Under a millimetre at the longest sight.
		if (constexpr double kNothing = 1e-5; cosine > 0.0 && std::abs(sine) < kNothing) {
			return outline;
		}
		std::vector<Vec2i64> corners;
		corners.reserve(outline.size());
		for (const Vec2i64& corner : outline) {
			const auto x = static_cast<double>(corner.x);
			const auto y = static_cast<double>(corner.y);
			corners.push_back({geometry::roundHalfUp(cosine * x - sine * y), geometry::roundHalfUp(sine * x + cosine * y)});
		}
		return geometry::convexHull(std::move(corners)); // rounding can put a dent in it
	}

	bool SightTurn::keepsSides() const {
		constexpr double kSlight = 1e-4;
		return cosine > 0.0 && std::abs(sine) < kSlight;
	}

	SightRanges SightTurn::sides(const SightRanges& ranges) const {
		if (keepsSides()) {
			return ranges;
		}
		// The way the second frame's first side faces, in the first frame. The other sides lie the same way round from it.
		constexpr double kScale = 65'536.0;
		const auto&		 facing = geometry::kSightSideNormals[0];
		const double	 x = static_cast<double>(facing[0]) / static_cast<double>(geometry::kSightSideNormalScale);
		const double	 y = static_cast<double>(facing[1]) / static_cast<double>(geometry::kSightSideNormalScale);
		const Vec2i64 way{geometry::roundHalfUp((cosine * x + sine * y) * kScale), geometry::roundHalfUp((cosine * y - sine * x) * kScale)};
		const std::size_t near = geometry::sightDirectionAtOrBefore(way);
		const Vec2i64	  normal{geometry::kSightSideNormals[near][0], geometry::kSightSideNormals[near][1]};
		const std::size_t beside = near + (geometry::cross(normal, way).sign() < 0 ? geometry::kSightSides - 1 : 1);
		SightRanges		  out{};
		for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
			const std::int64_t lesser =
				std::min(ranges[(near + side) % geometry::kSightSides], ranges[(beside + side) % geometry::kSightSides]);
			out[side] = std::max(geometry::kForestShapeLeastRangeMm, lesser * geometry::kSightCosHalfSide / geometry::kSightDirectionScale);
		}
		return out;
	}

} // namespace vision::globe
