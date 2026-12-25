#pragma once

#include "../core/Vec2i64.h"
#include "Frame.h"
#include "Place.h"
#include "SeenGround.h"
#include "SpaceGrid.h"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// The seen ground as it is drawn: its triangles and its edge, flat in a frame.

namespace geometry::globe {

	// Counter-clockwise by the flat tests.
	using FlatTriangle = std::array<Vec2i64, 3>;
	// The seen ground on the left by the flat tests.
	using FlatEdge = std::pair<Vec2i64, Vec2i64>;

	// All of it near one frame's origin, `reach` millimetres to each side and some more, in that frame. Corners that triangles
	// share stay shared.
	void appendSeenTriangles(
		const SeenGround&		   seen,
		const Planet&			   planet,
		const Frame&			   around,
		std::int64_t			   reach,
		std::vector<FlatTriangle>& out
	);
	void appendSeenEdges(const SeenGround& seen, const Frame& around, std::int64_t reach, std::vector<FlatEdge>& out);

	// Or in pieces, each small enough to be drawn flat, with a turn of its own. A piece's name lasts, so what is made from it can
	// be kept until the record changes near its box: its edge changes nowhere else, and neither does what its triangles cover.
	struct SeenCell {
		std::int8_t	 face = 0; // of the cube places are on
		std::int32_t first = 0;
		std::int32_t second = 0;

		auto operator<=>(const SeenCell&) const = default;
	};

	class SeenCells {
	  public:
		// On the middle of a face of the cube, and down to half that on the ground toward its corners.
		static constexpr std::int64_t kCellMillimeters = 32'000;

		// `seen` outlives this.
		SeenCells(const Planet& planet, const SeenGround& seen)
			: planet(planet),
			  seen(seen) {}

		// Those near `view` that seen ground may reach, sorted. What waits to go in isn't in any.
		std::vector<SeenCell> near(const SpaceBox& view) const;

		SpaceBox box(const SeenCell& cell) const;
		Frame	 frame(const SeenCell& cell) const;

		// What the cell holds of the record, in the cell's frame. It runs a centimetre into the next cells, so that nothing shows
		// between two that are each rounded to their own frame.
		void appendTriangles(const SeenCell& cell, std::vector<FlatTriangle>& out) const;
		// The record's edge in the cell, cut where it leaves: the next cell's begins at the same spot, and what runs along the line
		// between two cells is in one of them. With a margin, what lies up to that many millimetres past its sides as well. By a
		// corner of the cube a cell is sharp, and that reaches twice as far from the box.
		void appendEdges(const SeenCell& cell, std::int64_t margin, std::vector<FlatEdge>& out) const;

	  private:
		std::array<Place, 4> corners(const SeenCell& cell) const;

		Planet			  planet;
		const SeenGround& seen;
	};

} // namespace geometry::globe
