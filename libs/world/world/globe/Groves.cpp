#include "Groves.h"

#include <glm/geometric.hpp>

#include <utility>

namespace world::globe {

	float forestFloor(float cover, float stand, float gap) {
		const float edge = grove::smooth01(grove::kFloorEdgeLo, grove::kFloorEdgeHi, stand);
		if (edge <= 0.0F) {
			return 0.0F;
		}
		const float open = grove::smooth01(grove::kGapBandLo, grove::kGapBandHi, gap);
		// Spelled out rather than std::lerp, whose rounding is left to each standard library, and every machine has to grow the same plants.
		const float loose = grove::kFloorLoose + (1.0F - grove::kFloorLoose) * grove::gladeWeight(stand);
		return cover * edge * loose * (grove::kFloorInGap + (1.0F - grove::kFloorInGap) * open);
	}

	Groves::Groves(double radiusMeters, std::uint64_t worldSeed)
		: radius(radiusMeters),
		  bend(waveOf(radiusMeters, worldSeed, kStandBendWave)),
		  stand(wavesOf(radiusMeters, worldSeed, kStandWaves)),
		  standFine(wavesOf(radiusMeters, worldSeed, kStandFineWaves)),
		  gap(wavesOf(radiusMeters, worldSeed, kGapWaves)),
		  gapFine(wavesOf(radiusMeters, worldSeed, kGapFineWaves)),
		  ageBend(waveOf(radiusMeters, worldSeed, kAgeBendWave)),
		  age(waveOf(radiusMeters, worldSeed, kAgeWave)),
		  ageFine(waveOf(radiusMeters, worldSeed, kAgeFineWave)) {}

	Groves::Wave Groves::waveOf(double radiusMeters, std::uint64_t worldSeed, const GroveWave& wave) {
		return {.lattice = {radiusMeters, wave.meters, wave.turn}, .seed = groveSeed(worldSeed, wave.salt)};
	}

	float Groves::firstOf(const Wave& wave, const glm::dvec3& direction) {
		return latticeNoiseAt(wave.lattice, wave.seed, direction).x;
	}

	template <std::size_t kCount>
	std::array<Groves::Wave, kCount>
	Groves::wavesOf(double radiusMeters, std::uint64_t worldSeed, const std::array<GroveWave, kCount>& waves) {
		return [&]<std::size_t... kEach>(std::index_sequence<kEach...>) {
			return std::array<Wave, kCount>{waveOf(radiusMeters, worldSeed, waves[kEach])...};
		}(std::make_index_sequence<kCount>());
	}

	template <std::size_t kCount>
	float Groves::firstOf(const std::array<Wave, kCount>& waves, const glm::dvec3& direction) {
		float sum = 0.0F;
		for (const Wave& wave : waves) {
			sum += firstOf(wave, direction);
		}
		return evenly(sum, kCount);
	}

	glm::dvec3 Groves::moved(const Wave& by, double meters, const glm::dvec3& direction) const {
		return direction * (radius / glm::length(direction)) + bendOf(latticeNoiseAt(by.lattice, by.seed, direction), meters);
	}

	float Groves::standAt(const glm::dvec3& direction) const {
		return twoWaves(firstOf(stand, moved(bend, kStandMeters, direction)), firstOf(standFine, direction));
	}

	float Groves::ageAt(const glm::dvec3& direction) const {
		return twoWaves(firstOf(age, moved(ageBend, kAgeMeters, direction)), firstOf(ageFine, direction));
	}

	float Groves::gapAt(const glm::dvec3& direction) const {
		return twoWaves(firstOf(gap, direction), firstOf(gapFine, direction));
	}

	float Groves::spawnScale(float standThere, const glm::dvec3& direction) const {
		const float open = grove::gladeWeight(standThere) * grove::smooth01(grove::kGapBandLo, grove::kGapBandHi, gapAt(direction));
		return grove::kGladeSpawnMin + (1.0F - grove::kGladeSpawnMin) * open; // not std::lerp, as above
	}

} // namespace world::globe
