#pragma once

// A planet whose climate a test sets.

#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundTestWorld.h>
#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/data/WorldData.h>

#include <algorithm>
#include <cstdint>
#include <memory>

namespace ecs::test {

	/// Land all over, its mean and half its yearly swing in tenths of a degree.
	inline std::shared_ptr<const worldgen::GeneratedWorld> planetAt(std::int16_t mean, std::int16_t swing) {
		using worldgen::WorldField;
		auto made = world::globe::test_support::makeUniform(world::WorldGrid::active().planet(), worldgen::Biome::TemperateDeciduousForest);
		std::ranges::fill(made->data.temperatureMean, mean);
		std::ranges::fill(made->data.temperatureRange, swing);
		made->validFields |=
			static_cast<std::uint32_t>(WorldField::TemperatureMean) | static_cast<std::uint32_t>(WorldField::TemperatureRange);
		return made;
	}

} // namespace ecs::test
