#include "GroundMesh.h"

#include <globe/PlacePredicates.h>
#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace world::globe {

	using geometry::globe::Place;
	using geometry::globe::Side;
	using geometry::globe::sideOf;

	GroundMesh::GroundMesh(const geometry::globe::Planet& planet)
		: ground(planet),
		  lattice(planet, 1.0) {}

	GroundMesh::Row GroundMesh::row(std::int64_t number) const {
		Row out;
		if (lattice.isPole(number)) {
			out.height = number > 0 ? lattice.radiusMeters() : -lattice.radiusMeters();
			return out;
		}
		const double latitude = lattice.northMeters(number) / lattice.radiusMeters();
		out.count = lattice.pointsIn(number);
		out.ring = lattice.radiusMeters() * foundation::det_math::cos(latitude);
		out.height = lattice.radiusMeters() * foundation::det_math::sin(latitude);
		return out;
	}

	glm::dvec3 GroundMesh::Row::spot(std::int64_t index) const {
		const double longitude = 2.0 * std::numbers::pi * (static_cast<double>(wrapped(index)) / static_cast<double>(count));
		return {ring * foundation::det_math::cos(longitude), ring * foundation::det_math::sin(longitude), height};
	}

	Place GroundMesh::place(const MeshPoint& point) const {
		return placeToward(ground, row(point.row).spot(point.index));
	}

	// A row's line runs once round the pole, so the meridians through its points say which of its steps the place is across
	// from, and that step's side is the row's.
	bool GroundMesh::isNorthOf(std::int64_t number, const Place& at, const RoughSpot& rough) const {
		if (lattice.isPole(number)) {
			return number < 0;
		}
		// The line between two points of a row bends off it by 0.3 m at most, where three go round.
		constexpr double kBendMeters = 0.5;
		constexpr double kRoughShare = 1.0e-8; // of the radius, that a rough spot is off by at most
		const double	 over = rough.northMeters - lattice.northMeters(number);
		if (std::abs(over) > kBendMeters + kRoughShare * lattice.radiusMeters()) {
			return over > 0.0;
		}
		const Row	row = this->row(number);
		const Place pole(0, 0, ground.radiusMillimeters());
		const auto	pointAt = [&](std::int64_t index) {
			 return placeToward(ground, row.spot(index));
		};
		const auto isEastOf = [&](std::int64_t index) {
			return sideOf(pointAt(index), pole, at) != Side::Left;
		};
		auto index = static_cast<std::int64_t>(rough.turn * static_cast<double>(row.points()));
		if (!isEastOf(index)) {
			do {
				--index;
			} while (!isEastOf(index));
		} else {
			while (isEastOf(index + 1)) {
				++index;
			}
		}
		return sideOf(pointAt(index), pointAt(index + 1), at) != Side::Right;
	}

	std::int64_t GroundMesh::rowUnder(const Place& at) const {
		const Place northPole(0, 0, ground.radiusMillimeters());
		const Place southPole(0, 0, -ground.radiusMillimeters());
		if (at == northPole) {
			return lattice.northPole() - 1;
		}
		if (at == southPole) {
			return lattice.southPole();
		}
		const RoughSpot rough = roughSpot(lattice.radiusMeters(), glm::dvec3(directionOf(at)));
		std::int64_t	row = lattice.rowsRound(rough.northMeters).row;
		while (!isNorthOf(row, at, rough)) {
			--row;
		}
		while (row + 1 < lattice.northPole() && isNorthOf(row + 1, at, rough)) {
			++row;
		}
		return row;
	}

	RoughSpot roughSpot(double radiusMeters, const glm::dvec3& direction) {
		namespace det_math = foundation::det_math;
		const double fromAxis = std::sqrt(direction.x * direction.x + direction.y * direction.y);
		const double turn = det_math::atan2(direction.y, direction.x) / (2.0 * std::numbers::pi);
		return {
			.northMeters = radiusMeters * det_math::atan2(direction.z, fromAxis),
			.turn = std::clamp(turn < 0.0 ? turn + 1.0 : turn, 0.0, 1.0 - 1.0e-15),
		};
	}

} // namespace world::globe
