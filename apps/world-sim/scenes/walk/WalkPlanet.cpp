#include "WalkPlanet.h"

#include <globe/Frame.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/PhysicalConstants.h>
#include <worldgen/data/PlanetParams.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/grid/SphereGrid.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace world_sim::walk {

	using geometry::globe::Place;
	using worldgen::Biome;

	WalkPlanet walkPlanetOf(std::shared_ptr<const worldgen::GeneratedWorld> world) {
		const auto planet = geometry::globe::Planet::ofRadiusMeters(world->params.planetRadius * worldgen::kEarthRadiusMeters);
		return {
			.chunks = std::make_shared<world::globe::GroundChunks>(planet),
			.biomes = std::make_shared<worldgen::globe::PlanetBiomes>(std::move(world)),
		};
	}

	worldgen::PlanetParams walkPlanetParams(double earthRadii) {
		worldgen::PlanetParams params;
		params.planetRadius = earthRadii;
		params.planetMass = earthRadii * earthRadii; // as heavy underfoot as Earth
		params.axialTilt = 54.0;
		params.semiMajorAxis = 0.8;
		params.waterAmount = 0.5;
		params.gridSubdivision = 128;
		params.seed = earthRadii < 0.5 ? 18 : 17;
		return params;
	}

	WalkPlanet makeWalkPlanet(double radiusMeters) {
		using namespace worldgen;
		constexpr std::uint32_t kSubdivision = 256;
		constexpr std::uint32_t kRolls = 26;

		auto world = std::make_shared<GeneratedWorld>();
		world->params.planetRadius = radiusMeters / kEarthRadiusMeters;
		world->params.gridSubdivision = kSubdivision;
		world->params.seed = 424242;
		setPlanet(*world, world->params);
		world->grid = std::make_shared<SphereGrid>(kSubdivision);
		world->data.allocate(world->grid->tileCount());
		world->validFields = static_cast<std::uint32_t>(WorldField::Elevation) | static_cast<std::uint32_t>(WorldField::Biome) |
							 static_cast<std::uint32_t>(WorldField::Flags);
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			const std::uint32_t roll = (tile * 2'654'435'761U >> 7U) % kRolls;
			const Biome			biome = roll < static_cast<std::uint32_t>(Biome::Count) ? static_cast<Biome>(roll) : Biome::Ocean;
			world->data.biome[tile] = static_cast<std::uint8_t>(biome);
			world->data.flags[tile] = biome == Biome::Ocean ? kFlagOcean : (biome == Biome::Lake ? kFlagLake : 0);
			world->data.elevation[tile] = biome == Biome::Ocean ? -100.0F : 100.0F;
		}
		return walkPlanetOf(std::move(world));
	}

	void layRiver(WalkPlanet& planet, const RiverArgs& args) {
		constexpr double			 kLengthMeters = 1400.0;
		constexpr double			 kStepMeters = 1.5;
		constexpr int				 kStretch = 16; // steps between two cuts across it
		constexpr int				 kSteps = static_cast<int>(kLengthMeters / kStepMeters) / kStretch * kStretch;
		const geometry::globe::Frame frame(planet.planet(), args.middle);
		const glm::dvec2			 ahead(std::cos(args.heading), std::sin(args.heading));
		const glm::dvec2			 aside(-ahead.y, ahead.x);

		std::vector<Place>			  left;
		std::vector<Place>			  right;
		worldview::globe::RiverCourse course;
		for (int i = 0; i <= kSteps; ++i) {
			const double	 along = (i - kSteps / 2) * kStepMeters;
			const double	 sway = 30.0 * std::sin(along / 45.0) + 6.0 * std::sin(along / 13.0);
			const double	 slope = 30.0 / 45.0 * std::cos(along / 45.0) + 6.0 / 13.0 * std::cos(along / 13.0);
			const double	 halfWidth = 0.5 * args.widthMeters * (1.0 + 0.25 * std::sin(along / 60.0));
			const glm::dvec2 middle = ahead * along + aside * sway;
			// To the right seen from above, because y runs south.
			const glm::dvec2 across = (aside - ahead * slope) / std::sqrt(1.0 + slope * slope) * halfWidth;
			left.push_back(frame.toPlace(middle - across));
			right.push_back(frame.toPlace(middle + across));
			course.points.push_back({.place = frame.toPlace(middle), .halfWidthMeters = halfWidth});
		}
		for (int from = 0; from < kSteps; from += kStretch) {
			geometry::globe::GroundPatch patch{.loops = {{}}};
			std::vector<Place>&			 loop = patch.loops.front();
			loop.assign(right.begin() + from, right.begin() + from + kStretch + 1);
			loop.insert(loop.end(), left.rend() - (from + kStretch + 1), left.rend() - from);
			planet.water.push_back(std::move(patch));
		}
		planet.rivers.push_back(std::move(course));
	}

	std::optional<Place> findBorder(const WalkPlanet& planet, const BorderArgs& args) {
		constexpr double kStepMeters = 400.0;
		constexpr double kRadians = std::numbers::pi / 180.0;
		constexpr int	 kHalvings = 24;
		constexpr float	 kPure = 0.999F;
		const double	 latitude = args.latitudeDegrees * kRadians;
		const double	 ring = std::max(planet.radiusMeters() * std::cos(latitude), 1.0);
		const auto		 at = [&](double meters) {
			  const double longitude = args.longitudeDegrees * kRadians + meters / ring;
			  return glm::dvec3{std::cos(latitude) * std::cos(longitude), std::cos(latitude) * std::sin(longitude), std::sin(latitude)};
		};
		const auto lead = [&](double meters) {
			const auto shares = planet.biomes->at(at(meters));
			return shares.of(args.one) - shares.of(args.other);
		};
		const double lap = 2.0 * std::numbers::pi * ring;
		for (double from = 0.0; from < lap; from += kStepMeters) {
			const auto shares = planet.biomes->at(at(from));
			if (args.one == args.other) {
				if (shares.of(args.one) > kPure && planet.biomes->at(at(from + 1000.0)).of(args.one) > kPure &&
					planet.biomes->at(at(from - 1000.0)).of(args.one) > kPure) {
					return geometry::globe::placeToward(planet.planet(), at(from));
				}
				continue;
			}
			double west = from;
			double east = from + kStepMeters;
			if (shares.of(args.one) + shares.of(args.other) < 0.95F || (lead(west) > 0.0F) == (lead(east) > 0.0F)) {
				continue;
			}
			const bool oneIsWest = lead(west) > 0.0F;
			for (int i = 0; i < kHalvings; ++i) {
				const double middle = 0.5 * (west + east);
				((lead(middle) > 0.0F) == oneIsWest ? west : east) = middle;
			}
			return geometry::globe::placeToward(planet.planet(), at(west));
		}
		return std::nullopt;
	}

} // namespace world_sim::walk
