#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace world::globe {

	// A window's rows are worked on this many points at a time.
	inline constexpr std::int64_t kBlockPoints = 32;

	// How steep numbers are at some points of a row, one after another, per metre, from the points round them. Those are found
	// once for all the numbers that are read. On the window's outer ring some are missing, and what stands there means nothing.
	class SlopeBlock {
	  public:
		struct Args {
			const GroundMesh&		mesh;
			const MeshWindow&		window;
			std::int64_t			row = 0;
			std::int64_t			first = 0; // counted from the west end of the row's run
			std::span<const double> turns;	   // the share of a lap each point is at, no more than kBlockPoints
		};
		explicit SlopeBlock(const Args& args);

		// The rows south and north, or the row itself where the window has none.
		std::int64_t southRow() const { return south.row; }
		std::int64_t northRow() const { return north.row; }

		// visit(row, from, to) for the points that the slopes of its points from `begin` to before `end` are read from, counted
		// from the west ends of the rows' runs.
		template <typename Visit>
		void eachRead(std::size_t begin, std::size_t end, const Visit& visit) const {
			if (isPole) {
				visit(row, 0, 1);
				visit(ringRow, 0, ringCount);
				return;
			}
			const std::int64_t from = first + static_cast<std::int64_t>(begin);
			const std::int64_t to = first + static_cast<std::int64_t>(end);
			visit(row, std::max<std::int64_t>(from - 1, 0), std::min(to + 1, runCount));
			if (begin == 0) {
				visit(row, westOfFirst, westOfFirst + 1);
			}
			if (to == first + count) {
				visit(row, eastOfLast, eastOfLast + 1);
			}
			for (const Beside* beside : {&south, &north}) {
				if (beside->isStraight) {
					visit(beside->row, beside->west + static_cast<std::int64_t>(begin), beside->west + static_cast<std::int64_t>(end) + 1);
					continue;
				}
				for (std::size_t i = begin; i < end; ++i) {
					if (beside->wests[i] >= 0) {
						visit(beside->row, beside->wests[i], beside->wests[i] + std::int64_t{1});
						visit(beside->row, beside->easts[i], beside->easts[i] + std::int64_t{1});
					}
				}
			}
		}

		// `values` begins at the west end of the row's run, and the other two at those of southRow() and northRow().
		void read(const float* southValues, const float* values, const float* northValues, std::span<float> out) const;

	  private:
		// For each point the two nearest it in a row beside, and the share of the way from one to the other.
		struct Beside {
			std::int64_t row = 0;
			bool		 isStraight = false; // the points follow each other there too, from `west`
			std::int64_t west = 0;

			std::array<float, kBlockPoints> share;
			// Where it isn't straight. Below 0 where the window doesn't have both.
			std::array<std::int32_t, kBlockPoints> wests;
			std::array<std::int32_t, kBlockPoints> easts;

			void find(const MeshWindow& window, std::int64_t inRow, std::span<const double> turns);
			void read(const float* values, const float* otherwise, std::span<float> out) const;
		};

		std::int64_t row;
		std::int64_t first;
		std::int64_t count;
		std::int64_t runCount;
		std::int64_t westOfFirst = 0;
		std::int64_t eastOfLast = 0;
		float		 apart = 1.0F; // the row south from the row north
		Beside		 south;
		Beside		 north;

		// A pole has only a ring round it.
		bool		 isPole;
		std::int64_t ringRow = 0;
		std::int64_t ringCount = 0;
	};

	// Metres from an edge are only told this far.
	inline constexpr float kFarthestFromEdge = 8.0F;

	// From a number whose zeros are an edge. `flattest` is the least slope to believe, or flat ground far from any edge would
	// seem beside one.
	inline float metersFromEdge(float value, float slope, float flattest) {
		return std::clamp(value / std::max(slope, flattest), -kFarthestFromEdge, kFarthestFromEdge);
	}

} // namespace world::globe
