#include "GroundAnswers.h"

#include "ShorePoints.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <limits>

namespace world::globe {

	using geometry::globe::Place;

	namespace {

		constexpr std::size_t kGrounds = kGroundSurfaces.size();

		// A ground that is neither of a point's nearest two is this much further off than they are, and no more than the last
		// (globe_land.glsl).
		constexpr float kThirdMeters = 0.75F;
		constexpr float kFurthestThird = 4.0F;

	} // namespace

	GroundAnswers::GroundAnswers(const GroundChunks& chunks, const ChunkGround& ground, const SurfaceFieldParams& field)
		: mesh(chunks.mesh()),
		  ground(ground),
		  frame(chunks.frame(ground.name)),
		  wobble(chunks.mesh().rows().radiusMeters(), field),
		  water(frame, ground.water),
		  shorePoints(world::globe::shorePoints(frame, ground.water.shores, water)) {}

	template <typename Visit>
	void GroundAnswers::eachPoint(const MeshTriangle& triangle, const Visit& visit) const {
		for (std::size_t i = 0; i < triangle.points.size(); ++i) {
			if (ground.points.has(triangle.points[i])) {
				visit(ground.points.number(triangle.points[i]), static_cast<float>(triangle.weights[i]));
			}
		}
	}

	std::optional<Surface> GroundAnswers::surfaceAt(const Place& place) const {
		const glm::dvec3			direction(directionOf(place));
		std::array<float, kGrounds> into{};
		std::array<bool, kGrounds>	isNear{};
		eachPoint(meshTriangleAt(mesh, direction), [&](std::size_t point, float weight) {
			const std::uint8_t* amounts = &ground.amounts[point * kGrounds];
			const std::size_t	here = static_cast<std::size_t>(std::max_element(amounts, amounts + kGrounds) - amounts);
			const auto			nearest = static_cast<std::uint8_t>(255 - amounts[here]);
			const std::size_t	other = static_cast<std::size_t>(std::find(amounts, amounts + kGrounds, nearest) - amounts);
			const float			meters = metersOf(amounts[here]);
			for (std::size_t level = 0; level < kGrounds; ++level) {
				into[level] += weight * (level == here	  ? meters
										 : level == other ? -meters
														  : std::max(-meters - kThirdMeters, -kFurthestThird));
			}
			isNear[here] = true;
			isNear[other] = true;
		});

		const auto highest = [&] {
			std::size_t best = kGrounds;
			for (std::size_t level = 0; level < kGrounds; ++level) {
				if (isNear[level] && (best == kGrounds || into[level] > into[best])) {
					best = level;
				}
			}
			return best;
		};
		const std::size_t plain = highest();
		if (plain == kGrounds) {
			return std::nullopt;
		}
		if (into[plain] > wobble.reachMeters()) {
			return kGroundSurfaces[plain];
		}
		const std::array<float, kGrounds> further = wobble.at(direction);
		for (std::size_t level = 0; level < kGrounds; ++level) {
			into[level] += further[level];
		}
		return kGroundSurfaces[highest()];
	}

	std::optional<Biome> GroundAnswers::biomeAt(const Place& place) const {
		const MeshTriangle triangle = meshTriangleAt(mesh, glm::dvec3(directionOf(place)));
		const auto		   nearest = std::ranges::max_element(triangle.weights) - triangle.weights.begin();
		const MeshPoint&   point = triangle.points[static_cast<std::size_t>(nearest)];
		if (!ground.biomes.has(point)) {
			return std::nullopt;
		}
		return ground.biomes.at(point);
	}

	bool GroundAnswers::isInsideWater(const Place& place) const {
		return water.has(frame.toMeters(place));
	}

	double GroundAnswers::metersToWater(const Place& place, double searchMeters) const {
		const glm::dvec2 flat = frame.toMeters(place);
		return water.has(flat) ? 0.0 : water.metersToShore(flat, searchMeters);
	}

	std::vector<Place> GroundAnswers::shorePointsNear(const Place& place, double meters) const {
		const glm::dvec2 middle = frame.toMeters(place);
		const auto		 southOf = [&](const Place& point) {
			  return frame.toMeters(point).y;
		};
		const auto		   first = std::ranges::lower_bound(shorePoints, middle.y - meters, std::less(), southOf);
		const auto		   end = std::ranges::upper_bound(shorePoints, middle.y + meters, std::less(), southOf);
		std::vector<Place> out;
		std::copy_if(first, end, std::back_inserter(out), [&](const Place& point) {
			return glm::length(frame.toMeters(point) - middle) <= meters;
		});
		return out;
	}

	std::optional<float> GroundAnswers::speedModifierAt(const Place& place, const SurfaceSpeedModifiers& land, float wading) const {
		if (isInsideWater(place)) {
			return wading;
		}
		const std::optional<Surface> surface = surfaceAt(place);
		if (!surface) {
			return std::nullopt;
		}
		return land[static_cast<std::size_t>(*surface)];
	}

} // namespace world::globe
