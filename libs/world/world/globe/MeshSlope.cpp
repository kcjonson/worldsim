#include "MeshSlope.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace world::globe {

	namespace {

		// Another row beside a point: the two points there that are nearest it.
		class BesideRow {
		  public:
			BesideRow(const MeshWindow& window, std::int64_t row)
				: run(window.run(row)) {}

			struct Pair {
				std::size_t west = 0;
				std::size_t east = 0;
				float		share = 0.0F; // of the way from one to the other

				float of(const std::vector<float>& values) const { return values[west] + share * (values[east] - values[west]); }
			};
			// None when the window doesn't have them.
			std::optional<Pair> at(double turn) {
				const double place = turn * static_cast<double>(run.points);
				const auto	 cell = static_cast<std::int64_t>(place);
				if (cell != lastCell) {
					west = cell == lastCell + 1 && lastCell >= 0 ? (west + 1 == run.points ? 0 : west + 1) : run.within(cell);
					lastCell = cell;
				}
				const std::int64_t east = west + 1 == run.points ? 0 : west + 1;
				if (west >= run.count || east >= run.count) {
					return std::nullopt;
				}
				return Pair{
					.west = run.offset + static_cast<std::size_t>(west),
					.east = run.offset + static_cast<std::size_t>(east),
					.share = static_cast<float>(place - static_cast<double>(cell)),
				};
			}

		  private:
			const MeshWindow::Run& run;
			std::int64_t		   lastCell = -1;
			std::int64_t		   west = 0;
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
			BesideRow		   south(window, southRow);
			BesideRow		   north(window, northRow);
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
				const auto	 pairSouth = south.at(turn);
				const auto	 pairNorth = north.at(turn);
				const float	 below = pairSouth ? pairSouth->of(values) : values[number];
				const float	 above = pairNorth ? pairNorth->of(values) : values[number];
				const float	 acrossRows = (above - below) / apart;
				out[number] = std::sqrt(alongRow * alongRow + acrossRows * acrossRows);
			}
		}
		return out;
	}

	void addSlopePoints(const GroundMesh& mesh, const MeshWindow& window, std::vector<std::uint8_t>& isWanted) {
		if (std::ranges::find(isWanted, std::uint8_t{0}) == isWanted.end()) {
			return;
		}
		const std::vector<std::uint8_t> asked = isWanted;
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const MeshWindow::Run& run = window.run(row);
			if (mesh.rows().isPole(row)) {
				const MeshWindow::Run& round = window.run(row > 0 ? row - 1 : row + 1);
				if (asked[run.offset] != 0) {
					std::fill_n(isWanted.begin() + static_cast<std::ptrdiff_t>(round.offset), round.count, std::uint8_t{1});
				}
				continue;
			}
			BesideRow south(window, std::max(row - 1, window.firstRow()));
			BesideRow north(window, std::min(row + 1, window.lastRow()));
			window.eachIn(row, [&](std::int64_t, double turn, std::size_t number) {
				if (asked[number] == 0) {
					return;
				}
				const std::size_t last = run.offset + static_cast<std::size_t>(run.count) - 1;
				isWanted[number > run.offset ? number - 1 : (run.isWholeRow() ? last : number)] = 1;
				isWanted[number < last ? number + 1 : (run.isWholeRow() ? run.offset : number)] = 1;
				for (BesideRow* beside : {&south, &north}) {
					if (const auto pair = beside->at(turn)) {
						isWanted[pair->west] = 1;
						isWanted[pair->east] = 1;
					}
				}
			});
		}
	}

} // namespace world::globe
