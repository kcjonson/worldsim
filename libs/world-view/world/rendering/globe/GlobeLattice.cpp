#include "GlobeLattice.h"

#include <glm/geometric.hpp>

namespace worldview::globe {

	using world::globe::faceHas;
	using world::globe::latticeHash;

	LatticeNoise::LatticeNoise(const Args& args)
		: seed(args.seed) {
		const GlobeLattice lattice(args.radiusMeters, args.waveMeters, args.turn);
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
			sum += shares.of[i] * world::globe::latticeValues(hashes[static_cast<std::size_t>(i)]);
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
