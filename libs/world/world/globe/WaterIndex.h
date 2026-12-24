#pragma once

#include <globe/Frame.h>
#include <globe/WaterOutline.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace world::globe {

	// A chunk's water outline, laid out so that a spot in the chunk is found in it, and its distance to the shore, without going
	// through all of it. Lines are straight in a flat frame as they are on the ground.
	class WaterIndex {
	  public:
		WaterIndex(const geometry::globe::Frame& frame, const geometry::globe::WaterOutline& water);

		// A spot that rounding has left just past the border is in the water that goes on over it there.
		bool has(const glm::dvec2& flat) const;

		// To the nearest shore, from either side of it, or infinity when none is within `searchMeters`.
		double metersToShore(const glm::dvec2& flat, double searchMeters) const;

		// Whether a straight line meets a shore.
		bool crossesShore(const glm::dvec2& from, const glm::dvec2& to) const;

		std::size_t bytes() const;

	  private:
		struct Line {
			glm::dvec2 from{0.0};
			glm::dvec2 to{0.0};
		};
		// Lines by the strips of ground, west to east, that they come into.
		class Strips {
		  public:
			void						   fill(std::span<const Line> lines);
			std::span<const std::uint32_t> in(std::int64_t strip) const;
			std::int64_t				   count() const { return static_cast<std::int64_t>(starts.size()) - 1; }
			std::int64_t				   stripAt(double y) const;
			double						   north(std::int64_t strip) const;
			std::size_t					   bytes() const;

		  private:
			double					   top = 0.0;
			std::vector<std::uint32_t> starts = {0};
			std::vector<std::uint32_t> numbers;
		};

		static double squaredMetersFrom(const Line& line, const glm::dvec2& flat);
		bool		  isOnCoveredBorder(const glm::dvec2& flat) const;

		std::span<const Line> outline() const { return std::span(lines).first(outlined); } // closed
		std::span<const Line> shores() const { return std::span(lines).subspan(covered); }

		std::vector<Line> lines; // the covered border's, then the chunk's own shores, then those beyond
		std::size_t		  covered = 0;
		std::size_t		  outlined = 0;
		Strips			  outlineStrips;
		Strips			  shoreStrips;
	};

} // namespace world::globe
