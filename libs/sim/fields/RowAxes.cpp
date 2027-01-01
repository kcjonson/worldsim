#include "RowAxes.h"

#include "FieldStore.h"

#include <math/DeterministicMath.h>

#include <glm/vec2.hpp>

#include <numbers>
#include <utility>

namespace fields {

	namespace {

		constexpr auto kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);

		struct Turn {
			double cosine = 1.0;
			double sine = 0.0;

			explicit Turn(std::int32_t millidegrees) {
				const double radians = static_cast<double>(millidegrees) / kMillidegreesPerDegree * std::numbers::pi / 180.0;
				cosine = foundation::det_math::cos(radians);
				sine = foundation::det_math::sin(radians);
			}

			[[nodiscard]] glm::dvec2 operator()(const glm::dvec2& way) const {
				return {way.x * cosine - way.y * sine, way.x * sine + way.y * cosine};
			}
		};

		glm::dvec2 asDoubles(const geometry::Vec2i64& point) {
			return {static_cast<double>(point.x), static_cast<double>(point.y)};
		}

		std::optional<geometry::Ring> movedRing(const RowAxes& from, const RowAxes& to, const geometry::Ring& ring) {
			const bool		 sameFrame = from.frame == to.frame;
			const Turn		 out(sameFrame ? from.rowMillidegrees - to.rowMillidegrees : from.rowMillidegrees);
			const Turn		 back(-to.rowMillidegrees);
			const glm::dvec2 start = back(asDoubles(from.origin - to.origin));
			geometry::Ring	 moved;
			moved.reserve(ring.size());
			for (const geometry::Vec2i64& corner : ring) {
				glm::dvec2 at = out(asDoubles(corner));
				if (sameFrame) {
					at += start;
				} else {
					const world::WorldPoint place = from.frame.point((asDoubles(from.origin) + at) / kMillimeters);
					if (!to.frame.reaches(place)) {
						return std::nullopt;
					}
					at = back(to.frame.metersExact(place) * kMillimeters - asDoubles(to.origin));
				}
				moved.push_back(geometry::offsetRounded({}, at.x, at.y));
			}
			return moved;
		}

	} // namespace

	RowAxes axesOf(const Field& field) {
		return {.frame = field.frame, .origin = field.ring.front(), .rowMillidegrees = field.rowMillidegrees};
	}

	std::optional<geometry::RegionPolygon> movedToRows(const RowAxes& from, const RowAxes& to, const geometry::RegionRings& ground) {
		if (from == to) {
			return ground.copy();
		}
		std::optional<geometry::Ring> ring = movedRing(from, to, ground.outer());
		if (!ring) {
			return std::nullopt;
		}
		geometry::RegionPolygon moved{std::move(*ring), {}};
		for (const geometry::Ring& hole : ground.holes()) {
			ring = movedRing(from, to, hole);
			if (!ring) {
				return std::nullopt;
			}
			moved.holes.push_back(std::move(*ring));
		}
		return moved;
	}

} // namespace fields
