#pragma once

#include <globe/Frame.h>
#include <globe/Place.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/ext/vector_uint2_sized.hpp>
#include <glm/mat2x2.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// The triangles that the ground's cells and noises are laid out on (docs/technical/world-coordinates.md section 2.5): the
// twenty faces of an icosahedron, each side cut into the same number of steps. Nothing closes at a pole or starts at
// longitude 0, and the cells are nearly the same size and shape everywhere.
//
// Seen from the planet's centre, a face's steps are a ratio of two linear functions of the metres in a chunk's flat
// frame, so a shader goes from one to the other with a handful of multiplications and reads nothing.

namespace worldview::globe {

	class GlobeLattice {
	  public:
		// The steps on a side divide by this, so that waves up to so many cells long can use every such corner.
		static constexpr std::int32_t kCoarsestCells = 64;

		// Cells of about `cellMeters`, from 0.75 to 1.2 of it.
		GlobeLattice(double radiusMeters, double cellMeters);

		std::int32_t steps() const { return stepsOnSide; }

		// One face in a flat frame. u and v count steps from its first corner toward the other two.
		struct Face {
			// Where the frame's origin is, as whole steps and the rest.
			glm::i32vec2 origin{0};
			glm::dvec2	 fraction{0.0};
			// At `flat`, (u, v) is `origin` + `fraction` + `perMeter` * flat / (1 + dot(grow, flat)).
			glm::dmat2 perMeter{1.0};
			glm::dvec2 grow{0.0};
			// The corner's name, in wrapping sums: first + u * stepU + v * stepV. A corner two faces share has the same in both.
			glm::u32vec2 first{0};
			glm::u32vec2 stepU{0};
			glm::u32vec2 stepV{0};
		};

		// The faces that come within `reachMeters` of the frame's origin, the one it is in first. No more than five.
		std::vector<Face> facesNear(const geometry::globe::Frame& frame, double reachMeters) const;

	  private:
		double		 radius;
		std::int32_t stepsOnSide;
	};

	// Whether a face has a place given in its steps, sides included.
	bool faceHas(const GlobeLattice::Face& face, std::int32_t steps, const glm::dvec2& fromOrigin);

	std::uint32_t latticeHash(const glm::u32vec2& corner, std::uint32_t seed);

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
