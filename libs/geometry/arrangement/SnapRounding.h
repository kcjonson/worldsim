#pragma once

#include "../core/Int128.h"
#include "../core/NearestWhole.h"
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

	// The ends of the segments and where they cross each other and the `standing` ones, sorted, each once. The standing
	// segments' own ends and the crossings between them aren't among them.
	std::vector<Vec2i64> hotPoints(std::span<const SnapSegment> segments, std::span<const SnapSegment> standing = {});

	struct SnappedChains {
		std::vector<std::uint32_t> points; // into the hot points
		std::vector<std::size_t>   starts; // one more than there are segments

		std::span<const std::uint32_t> chain(std::size_t segment) const {
			return std::span(points).subspan(starts[segment], starts[segment + 1] - starts[segment]);
		}
	};

	// The points of `hot`, which holds each once, that each segment passes through, in order. With all of hotPoints(segments)
	// among them that is its chain, from its `from` to its `to`.
	SnappedChains snapToHotPoints(std::span<const SnapSegment> segments, std::span<const Vec2i64> hot);

} // namespace geometry
