#include "MeshSlope.h"

#include <algorithm>
#include <cmath>

namespace world::globe {

	namespace {

		// Another row's value beside a point: between the two points there that are nearest it.
		class BesideRow {
		  public:
			BesideRow(const MeshWindow& window, std::int64_t row, const std::vector<float>& numbers)
				: run(window.run(row)),
				  values(numbers) {}

			// False when the window doesn't have them.
			bool at(double turn, float& out) {
				const double place = turn * static_cast<double>(run.points);
				const auto	 cell = static_cast<std::int64_t>(place);
				if (cell != lastCell) {
					west = cell == lastCell + 1 && lastCell >= 0 ? (west + 1 == run.points ? 0 : west + 1) : run.within(cell);
					lastCell = cell;
				}
				const std::int64_t east = west + 1 == run.points ? 0 : west + 1;
				if (west >= run.count || east >= run.count) {
					return false;
				}
				const float first = values[run.offset + static_cast<std::size_t>(west)];
				const float second = values[run.offset + static_cast<std::size_t>(east)];
				out = first + static_cast<float>(place - static_cast<double>(cell)) * (second - first);
				return true;
			}

		  private:
			const MeshWindow::Run&	  run;
			const std::vector<float>& values;
			std::int64_t			  lastCell = -1;
			std::int64_t			  west = 0;
		};

	} // namespace

	std::vector<float> slopesOf(const GroundMesh& mesh, const MeshWindow& window, const std::vector<float>& values) {
		const RowLattice&  rows = mesh.rows();
		std::vector<float> out(values.size(), 0.0F);
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const MeshWindow::Run& run = window.run(row);
			if (rows.isPole(row)) {
				const std::int64_t	   ring = row > 0 ? row - 1 : row + 1;
				const MeshWindow::Run& round = window.run(ring);
				const auto			   away = static_cast<float>(std::abs(rows.northMeters(row) - rows.northMeters(ring)));
				float				   steepest = 0.0F;
				for (std::int64_t i = 0; i < round.count; ++i) {
					steepest = std::max(steepest, std::abs(values[round.offset + static_cast<std::size_t>(i)] - values[run.offset]) / away);
				}
				out[run.offset] = steepest;
				continue;
			}
			const std::int64_t southRow = std::max(row - 1, window.firstRow());
			const std::int64_t northRow = std::min(row + 1, window.lastRow());
			const auto		   apart = static_cast<float>(rows.northMeters(northRow) - rows.northMeters(southRow));
			BesideRow		   south(window, southRow, values);
			BesideRow		   north(window, northRow, values);
			std::int64_t	   index = ((run.first % run.points) + run.points) % run.points;
			const double	   lapPerPoint = 1.0 / static_cast<double>(run.points);
			for (std::int64_t i = 0; i < run.count; ++i, ++index) {
				if (index == run.points) {
					index = 0;
				}
				const std::size_t  number = run.offset + static_cast<std::size_t>(i);
				const std::int64_t west = i > 0 ? i - 1 : (run.isWholeRow() ? run.count - 1 : i);
				const std::int64_t east = i + 1 < run.count ? i + 1 : (run.isWholeRow() ? 0 : i);
				const float		   alongRow =
					0.5F * (values[run.offset + static_cast<std::size_t>(east)] - values[run.offset + static_cast<std::size_t>(west)]);
				const double turn = static_cast<double>(index) * lapPerPoint;
				float		 below = values[number];
				float		 above = values[number];
				south.at(turn, below);
				north.at(turn, above);
				const float acrossRows = (above - below) / apart;
				out[number] = std::sqrt(alongRow * alongRow + acrossRows * acrossRows);
			}
		}
		return out;
	}

} // namespace world::globe
