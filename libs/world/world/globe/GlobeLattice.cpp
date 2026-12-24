#include "GlobeLattice.h"

#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

namespace world::globe {

	namespace {

		struct Icosahedron {
			std::array<glm::dvec3, 12>				   corners{};
			std::array<glm::u32vec2, 12>			   names{};
			std::array<std::array<std::size_t, 3>, 20> faces{};
			// For each face, what gives a direction's shares of its three corners, before they are made to add up to 1.
			std::array<glm::dmat3, 20> shares{};
		};

		// Turned so that no corner or side is at a pole or on a meridian.
		Icosahedron makeIcosahedron() {
			Icosahedron		 out;
			constexpr double kGolden = std::numbers::phi;
			std::size_t		 corner = 0;
			for (const double one : {-1.0, 1.0}) {
				for (const double golden : {-kGolden, kGolden}) {
					out.corners[corner++] = {0.0, one, golden};
					out.corners[corner++] = {one, golden, 0.0};
					out.corners[corner++] = {golden, 0.0, one};
				}
			}
			const glm::dvec3 turned = glm::normalize(glm::dvec3{0.36, 0.48, 0.8});
			const glm::dvec3 aside = glm::normalize(glm::cross(turned, glm::dvec3{0.9, -0.1, 0.42}));
			const glm::dmat3 turn(aside, glm::cross(turned, aside), turned);
			for (std::size_t i = 0; i < out.corners.size(); ++i) {
				out.corners[i] = turn * glm::normalize(out.corners[i]);
				const auto number = static_cast<std::uint32_t>(i);
				out.names[i] = {latticeHash({number, 0x51F0A3C7U}, 0x2C1B3C6DU) | 1U, latticeHash({number, 0x9E3779B9U}, 0x297A2D39U) | 1U};
			}
			// Corners joined by a side are 63.4 degrees apart, and the next nearest 116.6.
			const auto joined = [&](std::size_t a, std::size_t b) {
				return glm::dot(out.corners[a], out.corners[b]) > 0.0;
			};
			std::size_t face = 0;
			for (std::size_t a = 0; a < 12; ++a) {
				for (std::size_t b = a + 1; b < 12; ++b) {
					for (std::size_t c = b + 1; c < 12; ++c) {
						if (joined(a, b) && joined(b, c) && joined(a, c)) {
							out.shares[face] = glm::inverse(glm::dmat3(out.corners[a], out.corners[b], out.corners[c]));
							out.faces[face++] = {a, b, c};
						}
					}
				}
			}
			return out;
		}

		const Icosahedron& icosahedron() {
			static const Icosahedron made = makeIcosahedron();
			return made;
		}

		// The angle a side of the icosahedron spans.
		constexpr double kSideRadians = 1.1071487177940904;

	} // namespace

	GlobeLattice::GlobeLattice(double radiusMeters, double cellMeters)
		: radius(radiusMeters),
		  stepsOnSide(
			  std::max(1, static_cast<std::int32_t>(std::lround(radiusMeters * kSideRadians / cellMeters / kCoarsestCells))) *
			  kCoarsestCells
		  ) {}

	std::vector<GlobeLattice::Face> GlobeLattice::facesNear(const geometry::globe::Frame& frame, double reachMeters) const {
		const Icosahedron& solid = icosahedron();
		struct Found {
			double inside;
			Face   face;
		};
		std::vector<Found> found;
		for (std::size_t number = 0; number < solid.faces.size(); ++number) {
			const std::array<std::size_t, 3>& corners = solid.faces[number];
			const glm::dmat3&				  shares = solid.shares[number];
			const glm::dvec3				  up = shares * frame.up();
			const glm::dvec3				  east = shares * frame.east();
			const glm::dvec3				  south = shares * frame.south();
			double							  inside = std::numeric_limits<double>::max();
			for (int side = 0; side < 3; ++side) {
				const glm::dvec3 normal(shares[0][side], shares[1][side], shares[2][side]);
				inside = std::min(inside, up[side] / std::sqrt(glm::dot(normal, normal)) * radius);
			}
			if (inside < -reachMeters) {
				continue;
			}
			const auto		 count = static_cast<double>(stepsOnSide);
			const double	 sum = up.x + up.y + up.z;
			const glm::dvec2 grow = glm::dvec2{east.x + east.y + east.z, south.x + south.y + south.z} / (sum * radius);
			const glm::dvec2 origin = glm::dvec2{up.y, up.z} / sum * count;
			const glm::dvec2 perEast = glm::dvec2{east.y, east.z} / (sum * radius) * count - origin * grow.x;
			const glm::dvec2 perSouth = glm::dvec2{south.y, south.z} / (sum * radius) * count - origin * grow.y;
			const glm::dvec2 whole = glm::floor(origin);

			const glm::u32vec2 first = solid.names[corners[0]];
			found.push_back(
				{.inside = inside,
				 .face =
					 {.origin = glm::i32vec2(whole),
					  .fraction = origin - whole,
					  .perMeter = glm::dmat2(perEast, perSouth),
					  .grow = grow,
					  .first = first,
					  .stepU = solid.names[corners[1]] - first,
					  .stepV = solid.names[corners[2]] - first}}
			);
		}
		std::ranges::sort(found, std::greater{}, &Found::inside);
		std::vector<Face> out;
		for (const Found& entry : found) {
			out.push_back(entry.face);
		}
		return out;
	}

	bool faceHas(const GlobeLattice::Face& face, std::int32_t steps, const glm::dvec2& fromOrigin) {
		const glm::dvec2 at = glm::dvec2(face.origin) + fromOrigin;
		return at.x >= 0.0 && at.y >= 0.0 && at.x + at.y <= static_cast<double>(steps);
	}

	GlobeLattice::Triangle GlobeLattice::triangleAt(const glm::dvec3& direction, int finer) const {
		const Icosahedron& solid = icosahedron();
		// A spot is in the one face where none of its shares is below 0, but for what rounding does on a side.
		std::size_t face = 0;
		glm::dvec3	shares(0.0);
		double		best = std::numeric_limits<double>::lowest();
		for (std::size_t i = 0; i < solid.faces.size(); ++i) {
			const glm::dvec3 of = solid.shares[i] * direction;
			if (const double least = std::min({of.x, of.y, of.z}); least > best) {
				best = least;
				face = i;
				shares = of;
			}
		}
		const auto		 count = static_cast<std::uint32_t>(stepsOnSide) << static_cast<unsigned>(finer);
		const glm::dvec2 at = glm::dvec2(shares.y, shares.z) / (shares.x + shares.y + shares.z) * static_cast<double>(count);
		const glm::dvec2 whole = glm::floor(at);
		const glm::vec2	 part(at - whole);
		const bool		 isFar = part.x + part.y >= 1.0F;

		const std::array<std::size_t, 3>& corners = solid.faces[face];
		const glm::u32vec2				  first = solid.names[corners[0]];
		const auto						  nameOf = [&](int u, int v) {
			   const glm::u32vec2 cell(glm::i32vec2(whole) + glm::i32vec2(u, v));
			   return first * count + cell.x * (solid.names[corners[1]] - first) + cell.y * (solid.names[corners[2]] - first);
		};
		return {
			.names = {isFar ? nameOf(1, 1) : nameOf(0, 0), nameOf(1, 0), nameOf(0, 1)},
			.weights =
				isFar ? glm::vec3{part.x + part.y - 1.0F, 1.0F - part.y, 1.0F - part.x} : glm::vec3{1.0F - part.x - part.y, part.x, part.y},
		};
	}

	glm::vec3 latticeNoiseAt(const GlobeLattice& lattice, std::uint32_t seed, const glm::dvec3& direction) {
		const GlobeLattice::Triangle triangle = lattice.triangleAt(direction);
		const glm::vec3				 weights = smoothWeights(triangle.weights);
		glm::vec3					 sum(0.0F);
		for (int i = 0; i < 3; ++i) {
			sum += weights[i] * latticeValues(latticeHash(triangle.names[static_cast<std::size_t>(i)], seed));
		}
		return sum / ((weights.x + weights.y + weights.z) * 1023.0F);
	}

} // namespace world::globe
