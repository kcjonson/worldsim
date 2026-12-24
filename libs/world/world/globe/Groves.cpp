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
		return cover * edge * std::lerp(grove::kFloorLoose, 1.0F, grove::gladeWeight(stand)) * std::lerp(grove::kFloorInGap, 1.0F, open);
	}

	Groves::Groves(double radiusMeters, std::uint64_t worldSeed)
		: radius(radiusMeters),
		  bend{.lattice = {radiusMeters, kStandBendWave.meters}, .seed = groveSeed(worldSeed, kStandBendWave.salt)},
		  stand{.lattice = {radiusMeters, kStandWave.meters}, .seed = groveSeed(worldSeed, kStandWave.salt)},
		  standFine{.lattice = {radiusMeters, kStandFineWave.meters}, .seed = groveSeed(worldSeed, kStandFineWave.salt)},
		  gap{.lattice = {radiusMeters, kGapWave.meters}, .seed = groveSeed(worldSeed, kGapWave.salt)},
		  gapFine{.lattice = {radiusMeters, kGapFineWave.meters}, .seed = groveSeed(worldSeed, kGapFineWave.salt)} {}

	float Groves::firstOf(const Wave& wave, const glm::dvec3& direction) {
		return latticeNoiseAt(wave.lattice, wave.seed, direction).x;
	}

	float Groves::standAt(const glm::dvec3& direction) const {
		const glm::dvec3 moved =
			direction * (radius / glm::length(direction)) + standBend(latticeNoiseAt(bend.lattice, bend.seed, direction));
		return twoWaves(firstOf(stand, moved), firstOf(standFine, direction));
	}

	float Groves::gapAt(const glm::dvec3& direction) const {
		return twoWaves(firstOf(gap, direction), firstOf(gapFine, direction));
	}

	float Groves::spawnScale(float standThere, const glm::dvec3& direction) const {
		const float open = grove::gladeWeight(standThere) * grove::smooth01(grove::kGapBandLo, grove::kGapBandHi, gapAt(direction));
		return std::lerp(grove::kGladeSpawnMin, 1.0F, open);
	}

} // namespace world::globe
