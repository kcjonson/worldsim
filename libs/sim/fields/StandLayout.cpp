#include "StandLayout.h"

#include "CropGrowth.h"
#include "WorkedGround.h"

#include <assets/AssetDefinition.h>
#include <core/IntegerDivision.h>
#include <random/SplitMix64.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <compare>
#include <cstddef>
#include <utility>

namespace fields {

	using geometry::RegionPolygon;
	using geometry::Ring;
	using geometry::Vec2i64;

	namespace {

		constexpr float		   kMostOffSize = 0.05F;
		constexpr std::int64_t kOffsetsInAStand = 10; // it stands at most a tenth of its width off, each way
		constexpr int		   kBitsEach = 12;
		constexpr std::int64_t kSteps = std::int64_t{1} << kBitsEach;

		// Where an outline crosses the middle of a row.
		struct Crossing {
			std::int32_t row = 0;
			std::int64_t along = 0; // the first whole millimetre past it

			auto operator<=>(const Crossing&) const = default;
		};

		// The first row or slot whose middle is at `from` or past it.
		std::int32_t firstWithMiddleFrom(std::int64_t from, std::int64_t standMm) {
			return static_cast<std::int32_t>(geometry::ceilDiv(from - standMm / 2, standMm));
		}

		// Rounded up, and read from the edge's own low end, a crossing is the same for the ground on both its sides. So a
		// middle right on a cut is in one of the two and never in both or neither.
		void addCrossings(const Ring& ring, std::int64_t standMm, const IndexRange& rows, std::vector<Crossing>& crossings) {
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				Vec2i64 low = ring[corner];
				Vec2i64 high = ring[(corner + 1) % ring.size()];
				if (high.y < low.y) {
					std::swap(low, high);
				}
				const std::int32_t end = std::min(firstWithMiddleFrom(high.y, standMm), rows.end);
				for (std::int32_t row = std::max(firstWithMiddleFrom(low.y, standMm), rows.first); row < end; ++row) {
					const std::int64_t middle = row * standMm + standMm / 2;
					crossings.push_back(
						{.row = row, .along = low.x + geometry::ceilDiv((high.x - low.x) * (middle - low.y), high.y - low.y)}
					);
				}
			}
		}

		// Takes the next few bits of a stand's hash.
		std::int64_t takeStep(std::uint64_t& bits) {
			const auto step = static_cast<std::int64_t>(bits % static_cast<std::uint64_t>(kSteps));
			bits >>= static_cast<unsigned>(kBitsEach);
			return step;
		}

		// From -most to most.
		float eitherWay(std::int64_t step, float most) {
			return most * (2.0F * static_cast<float>(step) / static_cast<float>(kSteps - 1) - 1.0F);
		}

		std::int64_t eitherWay(std::int64_t step, std::int64_t most) {
			return step * (2 * most + 1) / kSteps - most;
		}

		Stand standAt(std::uint64_t rowSeed, std::int32_t row, std::int32_t slot, std::int64_t standMm) {
			std::uint64_t	   bits = foundation::deriveSeed(rowSeed, static_cast<std::uint64_t>(std::int64_t{slot}));
			const std::int64_t mostOff = standMm / kOffsetsInAStand;
			Stand			   stand{.row = row, .slot = slot};
			stand.at.x = slot * standMm + standMm / 2 + eitherWay(takeStep(bits), mostOff);
			stand.at.y = row * standMm + standMm / 2 + eitherWay(takeStep(bits), mostOff);
			stand.size = 1.0F + eitherWay(takeStep(bits), kMostOffSize);
			stand.ahead = eitherWay(takeStep(bits), kMostAhead);
			stand.draw = static_cast<std::uint16_t>(bits); // the sixteen left
			return stand;
		}

	} // namespace

	std::uint32_t variantOf(const Stand& stand, std::uint32_t variants) {
		return (std::uint32_t{stand.draw} * variants) >> 16U;
	}

	std::int64_t standMillimeters(const assets::Cultivation& crop) {
		return std::llround(static_cast<double>(crop.standWidthMeters) * static_cast<double>(geometry::kMillimetersPerMeter));
	}

	StripSize sowingSize(const StripSize& tilling, std::int64_t standMm) {
		if (standMm <= 0) {
			return tilling;
		}
		const std::int64_t rows = std::max((tilling.widthMm + standMm / 2) / standMm, std::int64_t{1});
		return {.widthMm = rows * standMm, .lengthMm = tilling.lengthMm};
	}

	StandBlock blockOver(const std::vector<RegionPolygon>& ground, std::int64_t standMm) {
		if (ground.empty()) {
			return {};
		}
		geometry::TreeBox box = boxOf(ground.front().outer);
		for (const RegionPolygon& polygon : ground) {
			const geometry::TreeBox each = boxOf(polygon.outer);
			box.lowX = std::min(box.lowX, each.lowX);
			box.lowY = std::min(box.lowY, each.lowY);
			box.highX = std::max(box.highX, each.highX);
			box.highY = std::max(box.highY, each.highY);
		}
		const auto over = [standMm](double low, double high) -> IndexRange {
			return {.first = firstWithMiddleFrom(std::llround(low), standMm), .end = firstWithMiddleFrom(std::llround(high), standMm)};
		};
		return {.rows = over(box.lowY, box.highY), .slots = over(box.lowX, box.highX)};
	}

	std::vector<Stand>
	standsIn(const std::vector<RegionPolygon>& ground, PlantingId planting, std::int64_t standMm, const StandBlock& block) {
		assert(standMm > 0);
		std::vector<Crossing> crossings;
		for (const RegionPolygon& polygon : ground) {
			for (const Ring& ring : geometry::RegionRings(polygon)) {
				addCrossings(ring, standMm, block.rows, crossings);
			}
		}
		std::ranges::sort(crossings);

		// The rings are closed, so each row has an even number, and the ground lies from each odd one to the next.
		std::vector<Stand> stands;
		for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
			const std::int32_t	row = crossings[index].row;
			const std::uint64_t rowSeed = foundation::deriveSeed(planting, static_cast<std::uint64_t>(std::int64_t{row}));
			const std::int32_t	end = std::min(firstWithMiddleFrom(crossings[index + 1].along, standMm), block.slots.end);
			for (std::int32_t slot = std::max(firstWithMiddleFrom(crossings[index].along, standMm), block.slots.first); slot < end;
				 ++slot) {
				stands.push_back(standAt(rowSeed, row, slot, standMm));
			}
		}
		return stands;
	}

} // namespace fields
