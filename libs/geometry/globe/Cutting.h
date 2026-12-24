#pragma once

#include "Place.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Cuts lines on the ground where they cross, so that what comes back meets only at shared places. It ends because it
// is a single pass (arrangement/SnapRounding.h), run on each face of the cube that places lie on: seen from the
// planet's centre, a straight line on the ground is a straight line on a face, on whole-number points.
//
// For two chunks to get the same links to the last bit, each gathers every whole line, never a clipped one, that comes
// within kGatherMillimeters of it. That takes in its own border and its neighbours' borders, one that only touches its
// corner included.
//
// What comes back is never cut again: that can move it. To add a line, cut the original lines again with it.
//
// Lines under 2.83 mm apart can merge.
//
// For a line that crosses a cube edge, which is split and rounded there first, intersectSegments can name another corner
// than the one cut here: never match one against the other.

namespace geometry::globe {

	inline constexpr std::int64_t kGatherMillimeters = 8;

	// The shortest line on the ground between two places less than a quarter of the way round from each other. `line` is
	// the caller's own name for it. A line of no length is ignored.
	struct GroundLine {
		Place		 from;
		Place		 to;
		std::int64_t line = 0;
	};

	// An input line that runs along a link, and whether it runs from the link's `from` to its `to`. Walked along its
	// sources, an input line still goes unbroken from its start to its end, so an outline that was closed still is.
	struct LinkSource {
		std::int64_t line = 0;
		bool		 forward = true;

		auto operator<=>(const LinkSource&) const = default;
	};

	struct CutLink {
		Place		from; // the lesser of its two places
		Place		to;
		std::size_t firstSource = 0;
		std::size_t sourceCount = 0;

		bool operator==(const CutLink&) const = default;
	};

	// Links are sorted, each there once, and the sources within a link are sorted, whatever order the lines came in.
	struct CutLines {
		std::vector<CutLink>	links;
		std::vector<LinkSource> sources;

		std::span<const LinkSource> sourcesOf(const CutLink& link) const {
			return std::span(sources).subspan(link.firstSource, link.sourceCount);
		}

		bool operator==(const CutLines&) const = default;
	};

	// The same with the places apart from the links, each there once and sorted.
	struct IndexedLink {
		std::size_t from = 0; // into the places, less than `to`
		std::size_t to = 0;
		std::size_t firstSource = 0;
		std::size_t sourceCount = 0;

		bool operator==(const IndexedLink&) const = default;
	};

	struct IndexedCutLines {
		std::vector<Place>		 places;
		std::vector<IndexedLink> links;
		std::vector<LinkSource>	 sources;
	};

	// Both throw std::invalid_argument for an end that isn't a place on this planet, or for ends a quarter of the way round
	// apart or more.
	IndexedCutLines cutLinesIndexed(const Planet& planet, std::span<const GroundLine> lines);
	CutLines		cutLines(const Planet& planet, std::span<const GroundLine> lines);

	// The places that each of some lines runs through, in order, by where the line is among those given.
	class LineChains {
	  public:
		std::span<const Place> chain(std::size_t line) const {
			return std::span(places).subspan(starts[line], starts[line + 1] - starts[line]);
		}

		std::vector<Place>		 places;
		std::vector<std::size_t> starts{0};
	};

	struct AddedLines {
		LineChains fresh;	 // whole, each from its line's `from` to its `to`
		LineChains standing; // only what the fresh lines bring: places where one of them ends, or crosses another or a standing one
	};

	// Adds fresh lines to standing ones that were cut already. `cutAt` holds every place the standing ones run through near a
	// fresh one, in any order and as often as may be. Together with those the answer is what cutLines gives for all of the
	// lines, without crossing the standing ones with each other again. No standing line crosses an edge of the cube.
	AddedLines
	addLines(const Planet& planet, std::span<const GroundLine> fresh, std::span<const GroundLine> standing, std::span<const Place> cutAt);

} // namespace geometry::globe
