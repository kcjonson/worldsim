#pragma once

#include <globe/Frame.h>
#include <world/globe/GlobeLattice.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace worldview::globe {

	using world::globe::GlobeLattice;

	// Smooth noise from the lattice, a function of the place alone, read in a chunk's flat frame. Cheapest from one place to
	// another near it, as it keeps the last triangle's corners. Not for two threads at once.
	class LatticeNoise {
	  public:
		struct Args {
			double						  radiusMeters = 0.0;
			double						  waveMeters = 1.0;
			std::uint32_t				  seed = 0;
			const geometry::globe::Frame& frame;
			double						  reachMeters = 0.0; // the furthest from the frame's origin it is read
			int							  turn = 0;			 // of the lattice
		};
		explicit LatticeNoise(const Args& args);

		// Three numbers from 0 to 1 that have nothing to do with each other.
		glm::vec3 at(const glm::dvec2& flat);
		// The first of them, and the same at places in a line east from one.
		float firstAt(const glm::dvec2& flat);
		void  firstsAlong(const glm::dvec2& flat, double stepMeters, std::span<float> out);

	  private:
		// The share each corner of a place's triangle has of it. They don't add up to 1.
		struct Shares {
			glm::vec3 of{0.0F};
			float	  total = 1.0F;
		};
		Shares sharesAt(const glm::dvec2& flat);
		Shares sharesIn(const GlobeLattice::Face& face, const glm::dvec2& cells); // and moves to that triangle
		float  firstOf(const Shares& shares) const;
		void   moveTo(const GlobeLattice::Face& face, const glm::i32vec2& cell, bool isFar);

		std::int32_t					steps;
		std::vector<GlobeLattice::Face> faces;
		std::uint32_t					seed;

		const GlobeLattice::Face*	 lastFace = nullptr;
		glm::i32vec2				 lastCell{0};
		bool						 lastFar = false;
		std::array<std::uint32_t, 3> hashes{}; // of the last triangle's corners
		glm::vec3					 firsts{0.0F};
	};

} // namespace worldview::globe
