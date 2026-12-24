#include "CoarseLattice.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace world::globe {

	namespace {

		MeshWindow pointsRound(const RowLattice& lattice, const GroundMesh& mesh, const MeshWindow& around) {
			struct Reach {
				double west = std::numeric_limits<double>::max();
				double east = std::numeric_limits<double>::lowest();
				bool   whole = false;
			};
			const std::int64_t south = lattice.rowsRound(mesh.rows().northMeters(around.firstRow())).row;
			const std::int64_t north = lattice.rowsRound(mesh.rows().northMeters(around.lastRow())).row + 1;
			std::vector<Reach> reaches(static_cast<std::size_t>(north - south + 1));
			for (std::int64_t row = around.firstRow(); row <= around.lastRow(); ++row) {
				const MeshWindow::Run& run = around.run(row);
				const auto			   points = static_cast<double>(run.points);
				const auto			   under = static_cast<std::size_t>(lattice.rowsRound(mesh.rows().northMeters(row)).row - south);
				for (const std::size_t number : {under, under + 1}) {
					Reach& reach = reaches[number];
					reach.west = std::min(reach.west, static_cast<double>(run.first) / points);
					reach.east = std::max(reach.east, static_cast<double>(run.first + run.count - 1) / points);
					reach.whole = reach.whole || run.isWholeRow();
				}
			}
			std::vector<MeshWindow::Run> runs;
			runs.reserve(reaches.size());
			for (std::int64_t row = south; row <= north; ++row) {
				const Reach&	   reach = reaches[static_cast<std::size_t>(row - south)];
				const std::int64_t points = lattice.pointsIn(row);
				if (reach.whole) {
					runs.push_back({.first = 0, .count = points, .points = points});
					continue;
				}
				const auto		   west = static_cast<std::int64_t>(std::floor(reach.west * static_cast<double>(points))) - 1;
				const auto		   east = static_cast<std::int64_t>(std::floor(reach.east * static_cast<double>(points))) + 2;
				const std::int64_t first = ((west % points) + points) % points;
				runs.push_back({.first = first, .count = std::min(east - west + 1, points), .points = points});
			}
			return {south, std::move(runs)};
		}

	} // namespace

	CoarseLattice::CoarseLattice(const GroundMesh& mesh, const MeshWindow& around, double spacingMeters)
		: lattice(mesh.planet(), spacingMeters),
		  points(pointsRound(lattice, mesh, around)) {}

	CoarseLattice::Reader CoarseLattice::reader(double northMeters) const {
		const RowLattice::Between between = lattice.rowsRound(northMeters);
		Reader					  out;
		out.runs = {&points.run(between.row), &points.run(between.row + 1)};
		out.share = static_cast<float>(between.share);
		return out;
	}

	CoarseLattice::Blend CoarseLattice::Reader::at(double turn) {
		Blend out;
		for (std::size_t side = 0; side < 2; ++side) {
			const MeshWindow::Run& run = *runs[side];
			const double		   at = turn * static_cast<double>(run.points);
			const auto			   cell = static_cast<std::int64_t>(at);
			if (cell != cells[side]) {
				cells[side] = cell;
				numbers[2 * side] = run.offset + static_cast<std::size_t>(run.within(cell));
				numbers[2 * side + 1] = run.offset + static_cast<std::size_t>(run.within(cell + 1));
			}
			const auto	east = static_cast<float>(at - static_cast<double>(cell));
			const float row = side == 0 ? 1.0F - share : share;
			out.weight[2 * side] = row * (1.0F - east);
			out.weight[2 * side + 1] = row * east;
		}
		out.number = numbers;
		return out;
	}

} // namespace world::globe
