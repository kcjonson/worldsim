#include "MeshSlope.h"

#include <cassert>
#include <cmath>

namespace world::globe {

	SlopeBlock::SlopeBlock(const Args& args)
		: row(args.row),
		  first(args.first),
		  count(static_cast<std::int64_t>(args.turns.size())),
		  runCount(args.window.run(args.row).count),
		  isPole(args.mesh.rows().isPole(args.row)) {
		assert(count > 0 && count <= kBlockPoints);
		const RowLattice& rows = args.mesh.rows();
		if (isPole) {
			ringRow = row > 0 ? row - 1 : row + 1;
			ringCount = args.window.run(ringRow).count;
			apart = static_cast<float>(std::abs(rows.northMeters(row) - rows.northMeters(ringRow)));
			south.row = row > 0 ? ringRow : row;
			north.row = row > 0 ? row : ringRow;
			return;
		}
		const bool		   isWhole = args.window.run(row).isWholeRow();
		const std::int64_t last = first + count - 1;
		westOfFirst = first > 0 ? first - 1 : (isWhole ? runCount - 1 : first);
		eastOfLast = last + 1 < runCount ? last + 1 : (isWhole ? 0 : last);
		south.find(args.window, std::max(row - 1, args.window.firstRow()), args.turns);
		north.find(args.window, std::min(row + 1, args.window.lastRow()), args.turns);
		apart = static_cast<float>(rows.northMeters(north.row) - rows.northMeters(south.row));
	}

	void SlopeBlock::Beside::find(const MeshWindow& window, std::int64_t inRow, std::span<const double> turns) {
		row = inRow;
		const MeshWindow::Run& run = window.run(row);
		const auto			   points = static_cast<double>(run.points);
		const auto			   cell = static_cast<std::int64_t>(turns.front() * points);
		const auto			   from = static_cast<double>(cell);
		double				   least = 0.0;
		double				   most = 0.0;
		for (std::size_t i = 0; i < turns.size(); ++i) {
			const double past = turns[i] * points - (from + static_cast<double>(i));
			least = std::min(least, past);
			most = std::max(most, past);
			share[i] = static_cast<float>(past);
		}
		west = run.within(cell);
		isStraight = least >= 0.0 && most < 1.0 && west + static_cast<std::int64_t>(turns.size()) < run.count;
		if (isStraight) {
			return;
		}
		for (std::size_t i = 0; i < turns.size(); ++i) {
			const double	   place = turns[i] * points;
			const auto		   own = static_cast<std::int64_t>(place);
			const std::int64_t westward = run.within(own);
			const std::int64_t eastward = westward + 1 == run.points ? 0 : westward + 1;
			const bool		   hasBoth = westward < run.count && eastward < run.count;
			share[i] = static_cast<float>(place - static_cast<double>(own));
			wests[i] = hasBoth ? static_cast<std::int32_t>(westward) : -1;
			easts[i] = hasBoth ? static_cast<std::int32_t>(eastward) : -1;
		}
	}

	void SlopeBlock::Beside::read(const float* values, const float* otherwise, std::span<float> out) const {
		if (isStraight) {
			const float* const from = values + west;
			for (std::size_t i = 0; i < out.size(); ++i) {
				out[i] = from[i] + share[i] * (from[i + 1] - from[i]);
			}
			return;
		}
		for (std::size_t i = 0; i < out.size(); ++i) {
			out[i] = wests[i] < 0 ? otherwise[i] : values[wests[i]] + share[i] * (values[easts[i]] - values[wests[i]]);
		}
	}

	void SlopeBlock::read(const float* southValues, const float* values, const float* northValues, std::span<float> out) const {
		if (isPole) {
			const float* const ring = row > 0 ? southValues : northValues;
			float			   steepest = 0.0F;
			for (std::int64_t i = 0; i < ringCount; ++i) {
				steepest = std::max(steepest, std::abs(ring[i] - values[0]) / apart);
			}
			out[0] = steepest;
			return;
		}
		const float* const				own = values + first;
		std::array<float, kBlockPoints> below;
		std::array<float, kBlockPoints> above;
		south.read(southValues, own, std::span(below).first(out.size()));
		north.read(northValues, own, std::span(above).first(out.size()));

		std::array<float, kBlockPoints + 2> along;
		along[0] = values[westOfFirst];
		std::copy_n(own, count, along.begin() + 1);
		along[out.size() + 1] = values[eastOfLast];
		for (std::size_t i = 0; i < out.size(); ++i) {
			const float alongRow = 0.5F * (along[i + 2] - along[i]);
			const float acrossRows = (above[i] - below[i]) / apart;
			out[i] = std::sqrt(alongRow * alongRow + acrossRows * acrossRows);
		}
	}

} // namespace world::globe
