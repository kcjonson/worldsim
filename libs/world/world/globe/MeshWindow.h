#pragma once

#include "GroundMesh.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace world::globe {

	// A run of points in each of some neighbouring rows of the mesh, numbered row by row from the south and west to east.
	class MeshWindow {
	  public:
		struct Run {
			std::int64_t first = 0; // may be past a lap either way
			std::int64_t count = 0;
			std::int64_t points = 0; // in the whole row
			std::size_t	 offset = 0; // the number of the run's first point

			bool isWholeRow() const { return count == points; }
			// Where in the run a point is, from any of its names. Not below `count` when it isn't there.
			std::int64_t within(std::int64_t index) const {
				const std::int64_t inside = (index - first) % points;
				return inside < 0 ? inside + points : inside;
			}
		};

		MeshWindow(std::int64_t firstRow, std::vector<Run> runs);

		std::int64_t firstRow() const { return southRow; }
		std::int64_t lastRow() const { return southRow + static_cast<std::int64_t>(runs.size()) - 1; }
		const Run&	 run(std::int64_t row) const { return runs[static_cast<std::size_t>(row - southRow)]; }
		std::size_t	 size() const { return total; }

		bool		has(const MeshPoint& point) const;
		std::size_t number(const MeshPoint& point) const; // of a point it has

		// visit(index, turn, number) for the points of a row from west to east: the index inside the row, and its share of a
		// lap from longitude 0.
		template <typename Visit>
		void eachIn(std::int64_t row, const Visit& visit) const {
			const Run&	 inRow = run(row);
			const double lapPerPoint = 1.0 / static_cast<double>(inRow.points);
			std::int64_t index = inRow.within(0) == 0 ? 0 : inRow.points - inRow.within(0);
			for (std::int64_t i = 0; i < inRow.count; ++i, ++index) {
				index = index == inRow.points ? 0 : index;
				visit(index, static_cast<double>(index) * lapPerPoint, inRow.offset + static_cast<std::size_t>(i));
			}
		}

	  private:
		std::int64_t	 southRow;
		std::vector<Run> runs; // their offsets are filled in here
		std::size_t		 total = 0;
	};

} // namespace world::globe
