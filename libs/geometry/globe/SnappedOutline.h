#pragma once

#include "Place.h"
#include "PlacePredicates.h"

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A closed outline on the ground as cutLines left it, and what is inside it.

namespace geometry::globe {

	// Whether two places are less than a hair under a sixteenth of the way round the planet apart. Places that all are that
	// near to one of them are less than an eighth apart, which is what buildConstrainedDelaunay needs of a hole's places,
	// whichever of them comes first.
	bool withinASixteenth(const Place& first, const Place& second);

	// Every answer is exact, for the outline as it was cut and not as it was drawn: which side of a link is inside is
	// asked at the middle of the link itself, and nothing is measured off it.
	//
	// An outline may cross or touch itself. A place is inside when a line from it to anywhere far off crosses the outline an
	// odd number of times.
	//
	// It doesn't keep the corners it was drawn with. Whoever does gives them to each question that reads them.
	class SnappedOutline {
	  public:
		// Whether an outline has corners enough, and all of them withinASixteenth of the first.
		static bool canHold(std::span<const Place> corners);

		// Uncut: each edge runs straight from its corner to the next.
		SnappedOutline(const Planet& planet, std::span<const Place> corners);

		// The places an edge runs through once cut, from its corner to the next.
		std::span<const Place> chain(std::span<const Place> corners, std::size_t edge) const;
		// An empty chain is an edge that runs straight.
		void setChain(std::size_t edge, std::vector<Place> chain);

		// Whether the ground just beside the middle of a link is inside, on that side of it walking from `from` to `to`.
		// The link is one of the cut the chains came from, whether or not this outline runs along it.
		bool holdsBeside(std::span<const Place> corners, const Place& from, const Place& to, Side side) const;

		// The same for the middle of a triangle. When it is exactly on a link of this outline, `on` is that link and `inside`
		// says nothing.
		struct Middle {
			bool				   inside = false;
			std::optional<Segment> on = std::nullopt;
		};
		Middle middleOf(std::span<const Place> corners, const Place& first, const Place& second, const Place& third) const;

		// About how large it is, in square millimetres: for telling a smaller outline from a larger. The same bits on every
		// machine.
		double area() const { return squareMillimeters; }

	  private:
		// Whether chains cross the line from `middle` to the axis an odd number of times, and run an odd number of times along
		// the link `middle` is given as the middle of.
		struct Crossings {
			bool				   odd = false;
			bool				   oddAlong = false;
			std::optional<Segment> on = std::nullopt;
		};
		// `middle` is `parts` places added up.
		Crossings crossingsFrom(std::span<const Place> corners, const glm::i64vec3& middle, std::int64_t parts, const Segment* along) const;

		std::size_t slotOf(double angle) const;
		double		angleOf(const glm::dvec3& direction) const;

		// An edge that doesn't run straight.
		struct CutEdge {
			std::size_t		   edge;
			std::vector<Place> chain;
		};

		std::vector<CutEdge> cutEdges; // by edge
		std::array<Place, 2> closing;  // the last corner and the first
		double				 squareMillimeters = 0.0;

		// The far-off place every line is drawn to, and the edges by the angle they are seen at round it.
		glm::i64vec3			   axis{0};
		glm::dvec3				   ahead{0.0};
		glm::dvec3				   aside{0.0};
		double					   lowAngle = 0.0;
		double					   slotAngle = 1.0;
		std::size_t				   edgeCount = 0; // and how many slots there are
		std::vector<std::uint32_t> slotStart;
		std::vector<std::uint32_t> slotEdges;
	};

} // namespace geometry::globe
