#pragma once

#include "GroundMesh.h"
#include "MeshWindow.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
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

		// How steep they are at its points from `begin` to before `end`, put in the same places of `out`.
		// `valuesOf(row, from, to)` is asked for all that is read, and nothing else is: it answers with the numbers of a row's run
		// from its west end, of which those from `from` to before `to` have to be there. What it answered for a row has to stay.
		template <typename ValuesOf>
		void read(std::size_t begin, std::size_t end, const ValuesOf& valuesOf, std::span<float> out) const {
			assert(begin < end && end <= static_cast<std::size_t>(count) && end <= out.size());
			if (isPole) {
				const float		   own = valuesOf(row, 0, 1)[0];
				const float* const ring = valuesOf(ringRow, 0, ringCount);
				float			   steepest = 0.0F;
				for (std::int64_t i = 0; i < ringCount; ++i) {
					steepest = std::max(steepest, std::abs(ring[i] - own) / apart);
				}
				out[0] = steepest;
				return;
			}
			const std::int64_t from = first + static_cast<std::int64_t>(begin);
			const std::int64_t to = first + static_cast<std::int64_t>(end);
			const float* const values = valuesOf(row, std::max<std::int64_t>(from - 1, 0), std::min(to + 1, runCount));

			std::array<float, kBlockPoints> below;
			std::array<float, kBlockPoints> above;
			south.read(begin, end, valuesOf, values + first, below);
			north.read(begin, end, valuesOf, values + first, above);

			std::array<float, kBlockPoints + 2> along; // one place on from `out`, for the point west of the first
			const std::int64_t					west = begin == 0 ? westOfFirst : from - 1;
			const std::int64_t					east = to == first + count ? eastOfLast : to;
			along[begin] = valuesOf(row, west, west + 1)[west];
			std::copy(values + from, values + to, along.begin() + static_cast<std::ptrdiff_t>(begin) + 1);
			along[end + 1] = valuesOf(row, east, east + 1)[east];
			for (std::size_t i = begin; i < end; ++i) {
				const float alongRow = 0.5F * (along[i + 2] - along[i]);
				const float acrossRows = (above[i] - below[i]) / apart;
				out[i] = std::sqrt(alongRow * alongRow + acrossRows * acrossRows);
			}
		}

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

			template <typename ValuesOf>
			void read(
				std::size_t						 begin,
				std::size_t						 end,
				const ValuesOf&					 valuesOf,
				const float*					 otherwise,
				std::array<float, kBlockPoints>& out
			) const {
				if (isStraight) {
					const float* const from =
						valuesOf(row, west + static_cast<std::int64_t>(begin), west + static_cast<std::int64_t>(end) + 1) + west;
					for (std::size_t i = begin; i < end; ++i) {
						out[i] = from[i] + share[i] * (from[i + 1] - from[i]);
					}
					return;
				}
				for (std::size_t i = begin; i < end; ++i) {
					if (wests[i] < 0) {
						out[i] = otherwise[i];
						continue;
					}
					const float westward = valuesOf(row, wests[i], std::int64_t{wests[i]} + 1)[wests[i]];
					const float eastward = valuesOf(row, easts[i], std::int64_t{easts[i]} + 1)[easts[i]];
					out[i] = westward + share[i] * (eastward - westward);
				}
			}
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
