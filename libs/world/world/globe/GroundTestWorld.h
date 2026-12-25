#pragma once

// Planets made by hand for the ground's tests and benchmarks: a biome for each tile by its number, so that every kind of
// edge between biomes is somewhere, and rivers and ponds put where they are wanted.

#include "ChunkGround.h"
#include "GroundChunks.h"

#include "world/Biome.h"

#include <globe/Frame.h>
#include <globe/WaterOutline.h>
#include <math/DeterministicMath.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/PlanetParams.h>
#include <worldgen/data/WorldData.h>
#include <worldgen/globe/PlanetBiomes.h>
#include <worldgen/grid/SphereGrid.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace world::globe::test_support {

	inline constexpr double kEarthRadiusMeters = 6'371'000.0;

	template <typename BiomeOfTile>
	std::shared_ptr<worldgen::GeneratedWorld>
	makeWorld(const geometry::globe::Planet& planet, std::uint32_t subdivision, const BiomeOfTile& biomeOfTile) {
		using namespace worldgen;
		auto world = std::make_shared<GeneratedWorld>();
		world->params.planetRadius = static_cast<double>(planet.radiusMillimeters()) / 1000.0 / kEarthRadiusMeters;
		world->params.gridSubdivision = subdivision;
		world->params.seed = 0xDEADBEEF1234ULL;
		setPlanet(*world, world->params);
		world->grid = std::make_shared<SphereGrid>(subdivision);
		world->data.allocate(world->grid->tileCount());
		world->validFields = static_cast<std::uint32_t>(WorldField::Elevation) | static_cast<std::uint32_t>(WorldField::Biome) |
							 static_cast<std::uint32_t>(WorldField::Flags);
		for (TileId tile = 0; tile < world->grid->tileCount(); ++tile) {
			const worldgen::Biome biome = biomeOfTile(tile);
			world->data.biome[tile] = static_cast<std::uint8_t>(biome);
			world->data.flags[tile] = biome == worldgen::Biome::Ocean ? kFlagOcean : (biome == worldgen::Biome::Lake ? kFlagLake : 0);
			world->data.elevation[tile] = biome == worldgen::Biome::Ocean ? -100.0F : 100.0F;
		}
		return world;
	}

	// Every biome, the sea more often than the rest.
	inline std::shared_ptr<worldgen::GeneratedWorld> makePatchwork(const geometry::globe::Planet& planet) {
		return makeWorld(planet, 64, [](worldgen::TileId tile) {
			const std::uint32_t roll = (tile * 2'654'435'761U >> 8U) % 28U;
			return roll < static_cast<std::uint32_t>(worldgen::Biome::Count) ? static_cast<worldgen::Biome>(roll) : worldgen::Biome::Ocean;
		});
	}

	inline std::shared_ptr<worldgen::GeneratedWorld> makeUniform(const geometry::globe::Planet& planet, worldgen::Biome biome) {
		return makeWorld(planet, 8, [biome](worldgen::TileId) { return biome; });
	}

	inline glm::dvec3 directionOfMiddle(const GroundChunks& chunks, ChunkName name) {
		return chunks.frame(name).up();
	}

	// The next chunk east in its band with a shore between land and water through its middle, or the same one if none has.
	inline ChunkName nextShoreChunk(const GroundChunks& chunks, const worldgen::globe::PlanetBiomes& planet, ChunkName name) {
		const std::int32_t count = chunks.chunksIn(name.band);
		for (std::int32_t step = 0; step < count; ++step) {
			const ChunkName candidate{.band = name.band, .number = (name.number + step) % count};
			float			wet = 0.0F;
			const worldgen::globe::BiomeShares shares = planet.at(directionOfMiddle(chunks, candidate));
			for (const worldgen::globe::BiomeShare& entry : shares.all()) {
				wet += isBiomeWater(entry.biome) ? entry.share : 0.0F;
			}
			if (wet > 0.35F && wet < 0.65F) {
				return candidate;
			}
		}
		return name;
	}

	// A river that winds past `middle`, in stretches cut straight across, as geometry::globe::waterOutline wants it.
	struct RiverArgs {
		const geometry::globe::Planet& planet;
		geometry::globe::Place		   middle{0, 0, 0};
		double						   lengthMeters = 1400.0;
		double						   widthMeters = 8.0;
		double						   heading = 0.6; // radians south of east
		bool						   winds = true;
	};
	inline std::vector<geometry::globe::GroundPatch> makeRiver(const RiverArgs& args) {
		namespace det_math = foundation::det_math;
		using geometry::globe::Place;
		constexpr double			 kStepMeters = 1.5;
		constexpr int				 kStretch = 16;
		const geometry::globe::Frame frame(args.planet, args.middle);
		const glm::dvec2			 ahead(det_math::cos(args.heading), det_math::sin(args.heading));
		const glm::dvec2			 aside(-ahead.y, ahead.x);
		const int					 steps = static_cast<int>(args.lengthMeters / kStepMeters / kStretch) * kStretch;
		std::vector<Place>			 left;
		std::vector<Place>			 right;
		for (int i = 0; i <= steps; ++i) {
			const double	 along = (i - steps / 2) * kStepMeters;
			const double	 sway = !args.winds ? 0.0 : 30.0 * det_math::sin(along / 45.0) + 6.0 * det_math::sin(along / 13.0);
			const double	 slope = !args.winds ? 0.0 : 30.0 / 45.0 * det_math::cos(along / 45.0) + 6.0 / 13.0 * det_math::cos(along / 13.0);
			const glm::dvec2 middle = ahead * along + aside * sway;
			// `aside` is to the right seen from above, as y runs south.
			const glm::dvec2 across = (aside - ahead * slope) / std::sqrt(1.0 + slope * slope) * (args.widthMeters / 2.0);
			left.push_back(frame.toPlace(middle - across));
			right.push_back(frame.toPlace(middle + across));
		}
		std::vector<geometry::globe::GroundPatch> out;
		for (int from = 0; from < steps; from += kStretch) {
			geometry::globe::GroundPatch patch{.loops = {{}}};
			for (int i = from; i <= from + kStretch; ++i) {
				patch.loops.front().push_back(right[static_cast<std::size_t>(i)]);
			}
			for (int i = from + kStretch; i >= from; --i) {
				patch.loops.front().push_back(left[static_cast<std::size_t>(i)]);
			}
			out.push_back(std::move(patch));
		}
		return out;
	}

} // namespace world::globe::test_support
