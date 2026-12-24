#include "PlanetWater.h"

#include <stdexcept>
#include <utility>

namespace worldgen::globe {

	namespace {

		std::size_t bytesOf(const std::vector<geometry::globe::GroundPatch>& patches) {
			std::size_t bytes = patches.capacity() * sizeof(geometry::globe::GroundPatch);
			for (const geometry::globe::GroundPatch& patch : patches) {
				bytes += patch.loops.capacity() * sizeof(patch.loops.front());
				for (const std::vector<geometry::globe::Place>& loop : patch.loops) {
					bytes += loop.capacity() * sizeof(geometry::globe::Place);
				}
			}
			return bytes;
		}

	} // namespace

	std::size_t WaterNear::bytes() const {
		std::size_t bytes = bytesOf(deep) + bytesOf(waded) + rivers.capacity() * sizeof(RiverLine) + ponds.capacity() * sizeof(Pond);
		for (const RiverLine& line : rivers) {
			bytes += line.points.capacity() * sizeof(RiverPoint);
		}
		return bytes;
	}

	PlanetWater::PlanetWater(std::shared_ptr<const GeneratedWorld> world)
		: biomes(std::move(world)),
		  ground(geometry::globe::Planet::ofRadiusMeters(biomes.world().derived.planetRadiusMeters)) {
		constexpr auto kNeeded = static_cast<std::uint32_t>(WorldField::FlowAccum) | static_cast<std::uint32_t>(WorldField::Downhill) |
								 static_cast<std::uint32_t>(WorldField::Precipitation);
		if ((biomes.world().validFields & kNeeded) != kNeeded) {
			throw std::invalid_argument("PlanetWater: the planet has no rivers yet");
		}
	}

	WaterNear PlanetWater::around(const GroundArea& area) const {
		WaterNear out;
		addRivers(area, false, out);
		addPonds(area, out);
		return out;
	}

	WaterNear PlanetWater::riversAround(const GroundArea& area) const {
		WaterNear out;
		addRivers(area, true, out);
		return out;
	}

} // namespace worldgen::globe
