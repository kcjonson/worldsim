#include "Groves.h"

#include <glm/geometric.hpp>

#include <cmath>

namespace world::globe {

	float forestFloor(float cover, float stand, float gap) {
		const float edge = grove::smooth01(grove::kFloorEdgeLo, grove::kFloorEdgeHi, stand);
		if (edge <= 0.0F) {
			return 0.0F;
		}
		const float open = grove::smooth01(grove::kGapBandLo, grove::kGapBandHi, gap);
		// Spelled out rather than std::lerp, whose rounding is left to each standard library (D14).
		const float loose = grove::kFloorLoose + (1.0F - grove::kFloorLoose) * grove::gladeWeight(stand);
		return cover * edge * loose * (grove::kFloorInGap + (1.0F - grove::kFloorInGap) * open);
	}

	Groves::Groves(double radiusMeters, std::uint64_t worldSeed)
		: radius(radiusMeters),
		  bend(waveOf(radiusMeters, worldSeed, kStandBendWave)),
		  stand(waveOf(radiusMeters, worldSeed, kStandWave)),
		  standFine(waveOf(radiusMeters, worldSeed, kStandFineWave)),
		  gap(waveOf(radiusMeters, worldSeed, kGapWave)),
		  gapFine(waveOf(radiusMeters, worldSeed, kGapFineWave)),
		  ageBend(waveOf(radiusMeters, worldSeed, kAgeBendWave)),
		  age(waveOf(radiusMeters, worldSeed, kAgeWave)),
		  ageFine(waveOf(radiusMeters, worldSeed, kAgeFineWave)) {}

	Groves::Wave Groves::waveOf(double radiusMeters, std::uint64_t worldSeed, const GroveWave& wave) {
		return {.lattice = {radiusMeters, wave.meters}, .seed = groveSeed(worldSeed, wave.salt)};
	}

	float Groves::firstOf(const Wave& wave, const glm::dvec3& direction) {
		return latticeNoiseAt(wave.lattice, wave.seed, direction).x;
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
