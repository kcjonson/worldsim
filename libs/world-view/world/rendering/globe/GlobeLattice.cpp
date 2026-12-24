#include "GlobeLattice.h"

#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>

namespace worldview::globe {

	namespace {

		struct Icosahedron {
			std::array<glm::dvec3, 12>				   corners{};
			std::array<glm::u32vec2, 12>			   names{};
			std::array<std::array<std::size_t, 3>, 20> faces{};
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

	std::uint32_t latticeHash(const glm::u32vec2& corner, std::uint32_t seed) {
		std::uint32_t hash = (corner.x ^ seed) * 0xBF58476DU;
		hash ^= hash >> 16U;
		hash = (hash ^ corner.y) * 0x94D049BBU;
		hash ^= hash >> 15U;
		hash *= 0x85EBCA77U;
		hash ^= hash >> 13U;
		hash *= 0xC2B2AE3DU;
		return hash ^ (hash >> 16U);
	}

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
		for (const std::array<std::size_t, 3>& corners : solid.faces) {
			const glm::dmat3 sides(solid.corners[corners[0]], solid.corners[corners[1]], solid.corners[corners[2]]);
			// A direction's shares of the three corners, before they are made to add up to 1.
			const glm::dmat3 shares = glm::inverse(sides);
			const glm::dvec3 up = shares * frame.up();
			const glm::dvec3 east = shares * frame.east();
			const glm::dvec3 south = shares * frame.south();
			double			 inside = std::numeric_limits<double>::max();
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

	LatticeNoise::LatticeNoise(const Args& args)
		: seed(args.seed) {
		const GlobeLattice lattice(args.radiusMeters, args.waveMeters);
		steps = lattice.steps();
		faces = lattice.facesNear(args.frame, args.reachMeters);
	}

	LatticeNoise::Shares LatticeNoise::sharesAt(const glm::dvec2& flat) {
		const GlobeLattice::Face* face = &faces.front();
		glm::dvec2				  cells;
		for (const GlobeLattice::Face& candidate : faces) {
			const glm::dvec2 there = candidate.fraction + candidate.perMeter * flat / (1.0 + glm::dot(candidate.grow, flat));
			const bool		 isFirst = &candidate == &faces.front();
			const bool		 isInside = faces.size() == 1 || faceHas(candidate, steps, there);
			if (isFirst || isInside) {
				face = &candidate;
				cells = there;
			}
			if (isInside) {
				break;
			}
		}
		return sharesIn(*face, cells);
	}

	void LatticeNoise::moveTo(const GlobeLattice::Face& face, const glm::i32vec2& cell, bool isFar) {
		lastCell = cell;
		lastFar = isFar;
		lastFace = &face;
		const auto corner = [&](int u, int v) {
			const glm::u32vec2 at(face.origin + cell + glm::i32vec2(u, v));
			return latticeHash(face.first * static_cast<std::uint32_t>(steps) + at.x * face.stepU + at.y * face.stepV, seed);
		};
		hashes = {isFar ? corner(1, 1) : corner(0, 0), corner(1, 0), corner(0, 1)};
		for (std::size_t i = 0; i < 3; ++i) {
			firsts[static_cast<int>(i)] = static_cast<float>(hashes[i] & 0x3FFU);
		}
	}

	inline LatticeNoise::Shares LatticeNoise::sharesIn(const GlobeLattice::Face& face, const glm::dvec2& cells) {
		const auto floorOf = [](double number) {
			const auto whole = static_cast<std::int32_t>(number);
			return whole - (static_cast<double>(whole) > number ? 1 : 0);
		};
		const glm::i32vec2 cell{floorOf(cells.x), floorOf(cells.y)};
		const glm::vec2	   part{static_cast<float>(cells.x - cell.x), static_cast<float>(cells.y - cell.y)};
		const bool		   far = part.x + part.y >= 1.0F;
		if (cell.x != lastCell.x || cell.y != lastCell.y || far != lastFar || &face != lastFace) {
			moveTo(face, cell, far);
		}
		const auto smooth = [](float weight) {
			return weight * weight * (3.0F - 2.0F * weight);
		};
		const glm::vec3 of = far ? glm::vec3{smooth(part.x + part.y - 1.0F), smooth(1.0F - part.y), smooth(1.0F - part.x)}
								 : glm::vec3{smooth(1.0F - part.x - part.y), smooth(part.x), smooth(part.y)};
		return {.of = of, .total = of.x + of.y + of.z};
	}

	inline float LatticeNoise::firstOf(const Shares& shares) const {
		return (shares.of.x * firsts.x + shares.of.y * firsts.y + shares.of.z * firsts.z) / (shares.total * 1023.0F);
	}

	glm::vec3 LatticeNoise::at(const glm::dvec2& flat) {
		const Shares shares = sharesAt(flat);
		glm::vec3	 sum(0.0F);
		for (int i = 0; i < 3; ++i) {
			const std::uint32_t hash = hashes[static_cast<std::size_t>(i)];
			sum += shares.of[i] *
				   glm::vec3{
					   static_cast<float>(hash & 0x3FFU), static_cast<float>(hash >> 10U & 0x3FFU), static_cast<float>(hash >> 20U & 0x3FFU)
				   };
		}
		return sum / (shares.total * 1023.0F);
	}

	float LatticeNoise::firstAt(const glm::dvec2& flat) {
		return firstOf(sharesAt(flat));
	}

	void LatticeNoise::firstsAlong(const glm::dvec2& flat, double stepMeters, std::span<float> out) {
		if (faces.size() > 1) {
			for (std::size_t i = 0; i < out.size(); ++i) {
				out[i] = firstAt({flat.x + static_cast<double>(i) * stepMeters, flat.y});
			}
			return;
		}
		const GlobeLattice::Face& face = faces.front();
		for (std::size_t i = 0; i < out.size(); ++i) {
			const double	 east = flat.x + static_cast<double>(i) * stepMeters;
			const double	 scale = 1.0 + (face.grow.x * east + face.grow.y * flat.y);
			const glm::dvec2 cells{
				face.fraction.x + (face.perMeter[0][0] * east + face.perMeter[1][0] * flat.y) / scale,
				face.fraction.y + (face.perMeter[0][1] * east + face.perMeter[1][1] * flat.y) / scale
			};
			out[i] = firstOf(sharesIn(face, cells));
		}
	}

} // namespace worldview::globe
