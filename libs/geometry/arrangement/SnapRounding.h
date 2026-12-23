#pragma once

#include "../core/Int128.h"
#include "../core/Vec2i64.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Cuts flat lines where they cross, with every corner a whole number, in one pass (snap rounding).
//
// A hot point is any segment's end, or any crossing of two segments rounded half up. Each owns the unit square round
// it, low sides in and high sides out. A segment becomes the chain of hot points whose squares it passes through.
//
// Then no two links cross, overlap, or touch except at a shared end. Slide a segment's stretch between two squares
// onto the link between their centres, shrinking every square to its centre at the same rate: the stretch never meets
// a third square on the way, or the segment would have passed through that one too. So no link passes through another
// hot point, and two links could only come to cross by one's end passing over the other.
//
// This holds for the segments as they were given. Never run it on its own output: that can move lines again.

namespace geometry {

	// Every number of every point is at most this in size, which keeps all the sums within Int128.
	inline constexpr std::int64_t kLargestSnapCoordinate = 63'710'000'000;

	struct SnapSegment {
		Vec2i64 from;
		Vec2i64 to;
	};

	// Sorted, each once.
	std::vector<Vec2i64> hotPoints(std::span<const SnapSegment> segments);

	struct SnappedChains {
		std::vector<Vec2i64>	 points;
		std::vector<std::size_t> starts; // one more than there are segments

		std::span<const Vec2i64> chain(std::size_t segment) const {
			return std::span(points).subspan(starts[segment], starts[segment + 1] - starts[segment]);
		}
	};

	// Each segment's chain, from its `from` to its `to`. `hot` holds each point once, and all of hotPoints(segments). It
	// may hold others, from lines that meet these on another sheet.
	SnappedChains snapToHotPoints(std::span<const SnapSegment> segments, std::span<const Vec2i64> hot);

	// The whole number nearest numerator / denominator, halves up, for a denominator above zero, an answer under 2^50 in
	// size, and a numerator and denominator that leave room for the product of the two and four.
	std::int64_t nearestWhole(const Int128& numerator, const Int128& denominator);

} // namespace geometry
