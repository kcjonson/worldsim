#pragma once

#include "RowLattice.h"

#include <core/IntegerDivision.h>
#include <globe/Place.h>

#include <glm/vec3.hpp>

#include <compare>
#include <cstdint>

// The ground's one mesh (docs/technical/world-coordinates.md section 2.1). Its points are worked out when asked for.
//
// Row k is k metres north of the equator. Between two rows the points are joined by walking both east from longitude 0
// and stepping along whichever row's next step has its middle further west. So for any meridian, the point nearest it in
// one row and the point nearest it in the next are joined, which is what lets a chunk's side follow a meridian along
// the mesh's own edges.

namespace world::globe {

	struct MeshPoint {
		std::int64_t row = 0;
		std::int64_t index = 0; // east from longitude 0, and it may run past a lap either way

		auto operator<=>(const MeshPoint&) const = default;
	};

	// `part` wholes of a lap east of longitude 0. At most a billion or so of each.
	struct Meridian {
		std::int64_t part = 0;
		std::int64_t whole = 1;

		// Of a row of `points`, halves east. A lap further along the meridian is a lap further in the row.
		std::int64_t nearestPoint(std::int64_t points) const {
			return points == 1 ? 0 : geometry::floorDiv(2 * part * points + whole, 2 * whole);
		}
	};

	// From the equator along the ground, and the share of a lap east of longitude 0, in [0, 1). Good to a few centimetres:
	// for guesses that an exact test settles, and for choosing what to look at.
	struct RoughSpot {
		double northMeters = 0.0;
		double turn = 0.0;
	};
	RoughSpot roughSpot(double radiusMeters, const glm::dvec3& direction);

	class GroundMesh {
	  public:
		explicit GroundMesh(const geometry::globe::Planet& planet);

		const geometry::globe::Planet& planet() const { return ground; }
		const RowLattice&			   rows() const { return lattice; }

		// Works out a row's points without doing the row's own sums again for each.
		class Row {
		  public:
			std::int64_t points() const { return count; }
			std::int64_t wrapped(std::int64_t index) const {
				const std::int64_t inside = index % count;
				return inside < 0 ? inside + count : inside;
			}
			// Metres from the planet's centre, the same to the last bit on every machine.
			glm::dvec3 spot(std::int64_t index) const;

		  private:
			friend class GroundMesh;
			std::int64_t count = 1;
			double		 ring = 0.0;
			double		 height = 0.0;
		};
		Row row(std::int64_t number) const;

		geometry::globe::Place place(const MeshPoint& point) const;

		// The row such that `place` is north of it, or on it, and not north of the next. Exact.
		std::int64_t rowUnder(const geometry::globe::Place& place) const;

		// Whether a place is north of a row, or on it. `rough` is the place's roughSpot, which is enough but for the metre or
		// two either side of the row. Exact, but not for a pole.
		bool isNorthOf(std::int64_t row, const geometry::globe::Place& place, const RoughSpot& rough) const;

		// Whether going east along `row` the step from index i of `south` points comes before the one from index j of
		// `north`, the row above.
		static bool southStepsFirst(std::int64_t south, std::int64_t i, std::int64_t north, std::int64_t j) {
			return north == 1 || (south != 1 && (2 * i + 1) * north <= (2 * j + 1) * south);
		}

		// The triangles between two rows from one mesh edge that joins them to another further east, in order, each
		// counter-clockwise seen from above: visit(a, b, c, southern), where `southern` says two of its points are in the
		// southern row (a and b), and otherwise two in the northern one (b and c).
		struct StripArgs {
			std::int64_t row = 0; // the southern
			std::int64_t southPoints = 0;
			std::int64_t northPoints = 0;
			std::int64_t southFrom = 0;
			std::int64_t southTo = 0;
			std::int64_t northFrom = 0;
			std::int64_t northTo = 0;
		};
		template <typename Visit>
		static void eachTriangle(const StripArgs& strip, const Visit& visit) {
			std::int64_t i = strip.southFrom;
			std::int64_t j = strip.northFrom;
			while (i < strip.southTo || j < strip.northTo) {
				const bool southern =
					j >= strip.northTo || (i < strip.southTo && southStepsFirst(strip.southPoints, i, strip.northPoints, j));
				if (southern) {
					visit(MeshPoint{strip.row, i}, MeshPoint{strip.row, i + 1}, MeshPoint{strip.row + 1, j}, true);
					++i;
				} else {
					visit(MeshPoint{strip.row, i}, MeshPoint{strip.row + 1, j + 1}, MeshPoint{strip.row + 1, j}, false);
					++j;
				}
			}
		}

	  private:
		geometry::globe::Planet ground;
		RowLattice				lattice;
	};

} // namespace world::globe
