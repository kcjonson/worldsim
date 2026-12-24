#pragma once

#include <world/rendering/globe/ChunkPicture.h>

#include <glm/ext/vector_int2.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// How much of a view is near an edge, under water, or near a shore. Those cost the ground's shader the most, so two grounds are
// only timed against each other over views with about as much of each.

namespace world_sim::walk {

	struct GroundShares {
		double edge = 0.0; // dry, with another ground within 1 m
		double water = 0.0;
		double shore = 0.0; // within 2 m of one, on either side

		double furthestFrom(const GroundShares& other) const;
	};

	// The country round a place, in squares of half a metre.
	class GroundSurvey {
	  public:
		static constexpr std::uint8_t kWater = 255;
		using KindAt = std::function<std::uint8_t(const glm::dvec2& meters)>; // a ground's number, or kWater

		GroundSurvey(const glm::dvec2& size, const KindAt& kindAt);

		const glm::dvec2& size() const { return whole; }

		// Of a view, by its middle's metres from the country's. All of it has to be in the country.
		GroundShares in(const glm::dvec2& middle, const glm::dvec2& view) const;

	  private:
		// How many squares there are above and left of each corner.
		class Sums {
		  public:
			void		  add(const std::vector<bool>& marked, const glm::ivec2& count);
			std::uint32_t in(const glm::ivec2& from, const glm::ivec2& to) const;

		  private:
			std::size_t				   columns = 0;
			std::vector<std::uint32_t> sums;
		};

		glm::dvec2 whole;
		glm::ivec2 count;
		Sums	   edges;
		Sums	   water;
		Sums	   shores;
	};

	// Two views of one size, a spot in each country.
	struct AlikeViews {
		glm::dvec2	 oneAt{0.0};
		glm::dvec2	 otherAt{0.0};
		GroundShares one;
		GroundShares other;
	};

	// `count` pairs of views as alike as can be found, from what is common in `other` to its views with the most of `share`.
	std::vector<AlikeViews>
	alikeViews(const GroundSurvey& one, const GroundSurvey& other, const glm::dvec2& view, double GroundShares::* share, std::size_t count);

	// The ground in a direction from the planet's centre, for a GroundSurvey: as the shader finds it but for the edges' wobble.
	// Not for a chunk at a pole.
	std::uint8_t kindOfGround(const worldview::globe::ChunkPicture& chunk, const glm::dvec3& direction);

} // namespace world_sim::walk
