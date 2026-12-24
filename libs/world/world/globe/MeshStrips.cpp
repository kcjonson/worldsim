#include "MeshStrips.h"

#include <core/IntegerDivision.h>

#include <algorithm>

namespace world::globe {

	using StripArgs = GroundMesh::StripArgs;

	namespace {

		// The other row's point that the mesh joins to a point just before the step from it: as many as have stepped already.
		std::int64_t northJoinedTo(std::int64_t south, std::int64_t i, std::int64_t north) {
			return north == 1 ? 0 : geometry::ceilDiv((2 * i + 1) * north - south, 2 * south);
		}
		std::int64_t southJoinedTo(std::int64_t south, std::int64_t j, std::int64_t north) {
			return south == 1 ? 0 : geometry::floorDiv((2 * j + 1) * south - north, 2 * north) + 1;
		}

		StripArgs stripOver(const MeshWindow& window, std::int64_t row) {
			const MeshWindow::Run& south = window.run(row);
			const MeshWindow::Run& north = window.run(row + 1);
			StripArgs			   out{.row = row, .southPoints = south.points, .northPoints = north.points};
			if (south.isWholeRow() && north.isWholeRow()) {
				out.southTo = south.points == 1 ? 0 : south.points;
				out.northFrom = south.points == 1 ? 0 : northJoinedTo(south.points, 0, north.points);
				out.northTo = out.northFrom + (north.points == 1 ? 0 : north.points);
				return out;
			}
			const std::int64_t southLast = south.first + south.count - 1;
			const std::int64_t northLast = north.first + north.count - 1;
			if (south.isWholeRow()) {
				out.northFrom = north.first;
				out.northTo = northLast;
				out.southFrom = southJoinedTo(south.points, north.first, north.points);
				out.southTo = southJoinedTo(south.points, northLast, north.points);
				return out;
			}
			out.southFrom = south.first;
			out.southTo = southLast;
			while (!north.isWholeRow() && northJoinedTo(south.points, out.southFrom, north.points) < north.first) {
				++out.southFrom;
			}
			while (!north.isWholeRow() && northJoinedTo(south.points, out.southTo, north.points) > northLast) {
				--out.southTo;
			}
			out.northFrom = northJoinedTo(south.points, out.southFrom, north.points);
			out.northTo = northJoinedTo(south.points, out.southTo, north.points);
			return out;
		}

		struct Steps {
			std::int64_t from = 0;
			std::int64_t to = 0;

			bool has(std::int64_t step, std::int64_t points) const {
				const std::int64_t past = (step - from) % points;
				return (past < 0 ? past + points : past) < to - from;
			}
		};

	} // namespace

	std::vector<StripArgs> stripsOf(const MeshWindow& window) {
		std::vector<StripArgs> out;
		out.reserve(static_cast<std::size_t>(window.lastRow() - window.firstRow()));
		for (std::int64_t row = window.firstRow(); row < window.lastRow(); ++row) {
			out.push_back(stripOver(window, row));
		}
		return out;
	}

	std::vector<std::pair<std::size_t, std::size_t>> outlineOf(const MeshWindow& window, const std::vector<StripArgs>& strips) {
		std::vector<std::pair<std::size_t, std::size_t>> out;
		const auto										 add = [&](const MeshPoint& from, const MeshPoint& to) {
			  out.emplace_back(window.number(from), window.number(to));
		};
		for (const StripArgs& strip : strips) {
			const bool isLap = strip.southTo - strip.southFrom == strip.southPoints || strip.northTo - strip.northFrom == strip.northPoints;
			if (!isLap) {
				add({strip.row + 1, strip.northFrom}, {strip.row, strip.southFrom});
				add({strip.row, strip.southTo}, {strip.row + 1, strip.northTo});
			}
		}
		for (std::int64_t row = window.firstRow(); row <= window.lastRow(); ++row) {
			const std::int64_t points = window.run(row).points;
			Steps			   above;
			Steps			   below;
			if (row < window.lastRow()) {
				const StripArgs& strip = strips[static_cast<std::size_t>(row - window.firstRow())];
				above = {.from = strip.southFrom, .to = strip.southTo};
			}
			if (row > window.firstRow()) {
				const StripArgs& strip = strips[static_cast<std::size_t>(row - window.firstRow() - 1)];
				below = {.from = strip.northFrom, .to = strip.northTo};
			}
			if (above.from == below.from && above.to == below.to) {
				continue;
			}
			for (std::int64_t step = above.from; step < above.to; ++step) {
				if (!below.has(step, points)) {
					add({row, step}, {row, step + 1});
				}
			}
			for (std::int64_t step = below.from; step < below.to; ++step) {
				if (!above.has(step, points)) {
					add({row, step + 1}, {row, step});
				}
			}
		}
		return out;
	}

} // namespace world::globe
