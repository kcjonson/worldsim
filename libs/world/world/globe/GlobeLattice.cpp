#include "GlobeLattice.h"

#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <tuple>
#include <utility>

namespace world::globe {

	namespace {

		constexpr int kSquares = 32;

		struct Icosahedron {
			std::array<glm::dvec3, 12>				   corners{};
			std::array<glm::u32vec2, 12>			   names{};
			std::array<std::array<std::size_t, 3>, 20> faces{};
			// For each face, what gives a direction's shares of its three corners, before they are made to add up to 1.
			std::array<glm::dmat3, 20> shares{};
			// The face in the middle of each square of a cube round it, a guess at the face of all else in the square.
			std::array<std::uint8_t, 6 * kSquares * kSquares> guesses{};

			static std::size_t squareOf(const glm::dvec3& direction) {
				const glm::dvec3 size = glm::abs(direction);
				const int		 axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
				const double	 scale = 0.5 * kSquares / size[axis];
				const auto		 across = [&](double number) {
					  return static_cast<std::size_t>(std::min(static_cast<int>(number * scale + 0.5 * kSquares), kSquares - 1));
				};
				const auto side = static_cast<std::size_t>(2 * axis + (direction[axis] > 0.0 ? 1 : 0));
				return (side * kSquares + across(direction[(axis + 1) % 3])) * kSquares + across(direction[(axis + 2) % 3]);
			}
		};

		// The face none of whose shares is below 0, but for what rounding does on a side, and the shares there.
		std::pair<std::size_t, glm::dvec3> faceOf(const Icosahedron& solid, const glm::dvec3& direction) {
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
			return {face, shares};
		}

		// Which way is up in one, and what its east is at right angles to.
		struct Turn {
			glm::dvec3 up;
			glm::dvec3 aside;
		};

		// The first so that no corner or side is at a pole or on a meridian. The others so that, all over the globe, no direction
		// is that of the cells' sides, or of what stretches them, in many of them at once.
		constexpr std::array<Turn, GlobeLattice::kTurns> kTurns{{
			{{0.36, 0.48, 0.8}, {0.9, -0.1, 0.42}},
			{{0.49, -1.08, 0.34}, {-0.18, 0.19, -0.33}},
			{{-1.00, 0.54, 0.18}, {0.28, 0.47, 0.48}},
			{{0.22, -0.41, 0.71}, {1.06, 0.08, -0.78}},
			{{0.87, -0.24, 0.32}, {-0.37, -0.62, -0.07}},
			{{0.72, -0.95, -0.03}, {-0.12, 0.20, 0.37}},
			{{0.33, -0.31, 0.14}, {0.72, 0.85, -0.36}},
			{{2.00, -1.14, -0.32}, {-0.47, -0.20, -0.20}},
		}};

		Icosahedron makeIcosahedron(const Turn& way) {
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
			const glm::dvec3 turned = glm::normalize(way.up);
			const glm::dvec3 aside = glm::normalize(glm::cross(turned, way.aside));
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
			for (std::size_t square = 0; square < out.guesses.size(); ++square) {
				const std::size_t side = square / (kSquares * kSquares);
				const auto		  axis = static_cast<int>(side / 2);
				glm::dvec3		  middle;
				middle[axis] = side % 2 == 1 ? 1.0 : -1.0;
				middle[(axis + 1) % 3] = (static_cast<double>(square / kSquares % kSquares) + 0.5) * 2.0 / kSquares - 1.0;
				middle[(axis + 2) % 3] = (static_cast<double>(square % kSquares) + 0.5) * 2.0 / kSquares - 1.0;
				out.guesses[square] = static_cast<std::uint8_t>(faceOf(out, middle).first);
			}
			return out;
		}

		const Icosahedron& icosahedron(int turn) {
			static const std::array<Icosahedron, GlobeLattice::kTurns> kMade = [] {
				std::array<Icosahedron, GlobeLattice::kTurns> made;
				std::ranges::transform(kTurns, made.begin(), makeIcosahedron);
				return made;
			}();
			return kMade[static_cast<std::size_t>(turn)];
		}

		// The angle a side of the icosahedron spans.
		constexpr double kSideRadians = 1.1071487177940904;

	} // namespace

	GlobeLattice::GlobeLattice(double radiusMeters, double cellMeters, int turn)
		: radius(radiusMeters),
		  stepsOnSide(
			  std::max(1, static_cast<std::int32_t>(std::lround(radiusMeters * kSideRadians / cellMeters / kCoarsestCells))) *
			  kCoarsestCells
		  ),
		  turned(turn) {}

	std::vector<GlobeLattice::Face> GlobeLattice::facesNear(const geometry::globe::Frame& frame, double reachMeters) const {
		const Icosahedron& solid = icosahedron(turned);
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
				 .face = {
					 .origin = glm::i32vec2(whole),
					 .fraction = origin - whole,
					 .perMeter = glm::dmat2(perEast, perSouth),
					 .grow = grow,
					 .first = first,
					 .stepU = solid.names[corners[1]] - first,
					 .stepV = solid.names[corners[2]] - first
				 }}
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
		const Icosahedron& solid = icosahedron(turned);
		std::size_t		   face = solid.guesses[Icosahedron::squareOf(direction)];
		glm::dvec3		   shares = solid.shares[face] * direction;
		// Well inside a face it is in no other. By a side, and where the guess is wrong, all are looked at.
		constexpr double kSure = 1.0e-9;
		if (std::min({shares.x, shares.y, shares.z}) <= kSure * (shares.x + shares.y + shares.z)) {
			std::tie(face, shares) = faceOf(solid, direction);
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
