#pragma once

#include <globe/Frame.h>

#include <glm/ext/vector_int2_sized.hpp>
#include <glm/ext/vector_uint2_sized.hpp>
#include <glm/mat2x2.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <cstdint>
#include <vector>

// The triangles that the ground's cells and noises are laid out on (docs/technical/world-coordinates.md section 2.5): the
// twenty faces of an icosahedron, each side cut into the same number of steps. Nothing closes at a pole or starts at
// longitude 0, and the cells are nearly the same size and shape everywhere.
//
// Seen from the planet's centre, a face's steps are a ratio of two linear functions of the metres in a chunk's flat
// frame, so a shader goes from one to the other with a handful of multiplications and reads nothing.

namespace world::globe {

	class GlobeLattice {
	  public:
		// The steps on a side divide by this, so that waves up to so many cells long can use every such corner.
		static constexpr std::int32_t kCoarsestCells = 64;

		// The ways an icosahedron is turned to have cells that lie in other directions than the first's.
		static constexpr int kTurns = 8;

		// Cells of about `cellMeters`, from 0.75 to 1.2 of it.
		GlobeLattice(double radiusMeters, double cellMeters, int turn = 0);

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

		// The triangle a spot is in, by its corners' names, and how much of the spot each of them is. The weights add up to 1.
		// `direction` is from the planet's centre, of any length but zero. Each step is halved `finer` times.
		struct Triangle {
			std::array<glm::u32vec2, 3> names{};
			glm::vec3					weights{0.0F};
		};
		Triangle triangleAt(const glm::dvec3& direction, int finer = 0) const;

	  private:
		double		 radius;
		std::int32_t stepsOnSide;
		int			 turned;
	};

	// Whether a face has a place given in its steps, sides included.
	bool faceHas(const GlobeLattice::Face& face, std::int32_t steps, const glm::dvec2& fromOrigin);

	inline std::uint32_t latticeHash(const glm::u32vec2& corner, std::uint32_t seed) {
		std::uint32_t hash = (corner.x ^ seed) * 0xBF58476DU;
		hash ^= hash >> 16U;
		hash = (hash ^ corner.y) * 0x94D049BBU;
		hash ^= hash >> 15U;
		hash *= 0x85EBCA77U;
		hash ^= hash >> 13U;
		hash *= 0xC2B2AE3DU;
		return hash ^ (hash >> 16U);
	}

	// Three numbers from 0 to 1023 out of a corner's hash.
	inline glm::vec3 latticeValues(std::uint32_t hash) {
		return {static_cast<float>(hash & 0x3FFU), static_cast<float>(hash >> 10U & 0x3FFU), static_cast<float>(hash >> 20U & 0x3FFU)};
	}

	// How far the corners' values reach into a triangle, from its weights, so that nothing shows at its sides. They don't add up
	// to 1.
	inline glm::vec3 smoothWeights(const glm::vec3& weights) {
		return weights * weights * (3.0F - 2.0F * weights);
	}

	// Three numbers from 0 to 1 that have nothing to do with each other, smooth from place to place. A chunk's picture reads the
	// same noise in its own flat frame (worldview::globe::LatticeNoise), which is much faster for places in a line.
	glm::vec3 latticeNoiseAt(const GlobeLattice& lattice, std::uint32_t seed, const glm::dvec3& direction);

} // namespace world::globe
