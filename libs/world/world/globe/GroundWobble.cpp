#include "GroundWobble.h"

#include <glm/geometric.hpp>
#include <math/DeterministicMath.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace world::globe {

	namespace {

		// As in GlobeGroundRenderer.cpp and globe_land.glsl.
		constexpr double		kCellMeters = 4.0;
		constexpr float			kShare = 0.55F;
		constexpr int			kWaves = 3;
		constexpr std::uint32_t kSeed = 0x1A7D0001U;

		// As far apart as nine ways can be, near enough, so that no two grounds' edges are moved alike.
		glm::vec3 wayOf(std::size_t level) {
			namespace det_math = foundation::det_math;
			const double height = 1.0 - (2.0 * static_cast<double>(level) + 1.0) / static_cast<double>(kGroundSurfaces.size());
			const double turn = 2.399963229728653 * static_cast<double>(level);
			const double ring = std::sqrt(1.0 - height * height);
			return {
				static_cast<float>(ring * det_math::cos(turn)), static_cast<float>(ring * det_math::sin(turn)), static_cast<float>(height)
			};
		}

	} // namespace

	GroundWobble::GroundWobble(double radiusMeters, const SurfaceFieldParams& field)
		: lattice(radiusMeters, kCellMeters) {
		for (std::size_t level = 0; level < ways.size(); ++level) {
			const float height = field.warpFineM[static_cast<std::size_t>(kGroundSurfaces[level])] * kShare;
			ways[level] = wayOf(level) * height;
			reach = std::max(reach, height * std::numbers::sqrt3_v<float>);
		}
	}

	std::array<float, kGroundSurfaces.size()> GroundWobble::at(const glm::dvec3& direction) const {
		glm::vec3 sum(0.0F);
		float	  strength = 1.0F;
		float	  total = 0.0F;
		for (int wave = 0; wave < kWaves; ++wave) {
			const GlobeLattice::Triangle triangle = lattice.triangleAt(direction, 1 + wave);
			const glm::vec3				 weights = smoothWeights(triangle.weights);
			glm::vec3					 noise(0.0F);
			for (int i = 0; i < 3; ++i) {
				const std::uint32_t hash =
					latticeHash(triangle.names[static_cast<std::size_t>(i)], kSeed + static_cast<std::uint32_t>(wave) * 101U);
				noise +=
					weights[i] *
					glm::vec3(
						static_cast<float>(hash & 0xFFU), static_cast<float>(hash >> 8U & 0xFFU), static_cast<float>(hash >> 16U & 0xFFU)
					);
			}
			sum += strength * (noise * (2.0F / 255.0F / (weights.x + weights.y + weights.z)) - 1.0F);
			total += strength;
			strength *= 0.5F;
		}
		sum /= total;

		std::array<float, kGroundSurfaces.size()> out{};
		for (std::size_t level = 0; level < ways.size(); ++level) {
			out[level] = glm::dot(ways[level], sum);
		}
		return out;
	}

} // namespace world::globe
