#pragma once

#include "Polygon.h"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <vector>

// Outlines with holes. The holes wind clockwise, so the region lies to the left of every edge of every ring, and
// a loop over edges reads a hole's the way it reads the outer ring's.

namespace geometry {

	// One piece of a region: a simple CCW outline and the simple CW outlines of its holes.
	struct RegionPolygon {
		Ring			  outer;
		std::vector<Ring> holes;

		bool operator==(const RegionPolygon& rhs) const = default;
	};

	// Every ring of a region held elsewhere, 0 the outer and the holes after. Copies nothing, and a ring by itself
	// is a region without holes. What it was made from outlives it.
	class RegionRings {
	  public:
		RegionRings(const Ring& outer) : outer_(&outer) {}
		RegionRings(const Ring& outer, std::span<const Ring> holes) : outer_(&outer), holes_(holes) {}
		RegionRings(const RegionPolygon& region) : RegionRings(region.outer, region.holes) {}

		[[nodiscard]] std::size_t			size() const { return 1 + holes_.size(); }
		[[nodiscard]] const Ring&			operator[](std::size_t index) const { return index == 0 ? *outer_ : holes_[index - 1]; }
		[[nodiscard]] const Ring&			outer() const { return *outer_; }
		[[nodiscard]] std::span<const Ring> holes() const { return holes_; }
		[[nodiscard]] RegionPolygon			copy() const { return {*outer_, {holes_.begin(), holes_.end()}}; }

		class Iterator {
		  public:
			using iterator_category = std::forward_iterator_tag;
			using value_type = Ring;
			using difference_type = std::ptrdiff_t;
			using pointer = const Ring*;
			using reference = const Ring&;

			Iterator() = default;
			Iterator(const Ring* outer, const Ring* holes, std::size_t index) : outer_(outer), holes_(holes), index_(index) {}

			reference operator*() const { return index_ == 0 ? *outer_ : holes_[index_ - 1]; }
			pointer	  operator->() const { return &**this; }
			Iterator& operator++() {
				++index_;
				return *this;
			}
			Iterator operator++(int) {
				const Iterator before = *this;
				++index_;
				return before;
			}
			bool operator==(const Iterator& rhs) const { return index_ == rhs.index_; }

		  private:
			const Ring* outer_ = nullptr;
			const Ring* holes_ = nullptr;
			std::size_t index_ = 0;
		};
		[[nodiscard]] Iterator begin() const { return {outer_, holes_.data(), 0}; }
		[[nodiscard]] Iterator end() const { return {outer_, holes_.data(), size()}; }

	  private:
		const Ring*			  outer_;
		std::span<const Ring> holes_;
	};

	// Exact. On a hole's outline is on the boundary, and in a hole is outside.
	[[nodiscard]] PointInPolygon pointInRegion(const Vec2i64& point, const RegionRings& region);

	// The outer ring's area less its holes', in square metres.
	[[nodiscard]] double regionAreaSquareMeters(const RegionRings& region);

	// A point strictly inside a region with non-zero area, in mm (double). Unlike the area centroid it cannot fall
	// outside a concave ring (a U's notch) or in a hole: the horizontal line half a millimeter off the centroid's y
	// never passes through a vertex, and the midpoint of its widest inside span is returned.
	[[nodiscard]] Vec2d interiorPoint(const RegionRings& region);

	// Whether `point` lies within `toleranceMm` of any ring's outline. Exact.
	[[nodiscard]] bool vertexTouchesRegion(const Vec2i64& point, const RegionRings& region, std::int64_t toleranceMm);

	// Whether a ring of one and a ring of the other share a stretch of outline, as ringsTouch has it.
	[[nodiscard]] bool regionsTouch(const RegionRings& first, const RegionRings& second, std::int64_t toleranceMm);

} // namespace geometry
