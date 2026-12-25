#pragma once

#include "GlobeLattice.h"

#include "world/generation/GroveShape.h"

#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

// The grove field on the globe (GroveShape.h, its noises read from the globe instead of a sheet): where trees stand close,
// where they thin out to glades, and the forest floor under them. What it gives comes from the place alone, in true metres, so
// a wood is as thick and its glades as wide at any latitude.

namespace world::globe {

	// One wave alone runs straight along the sides of its lattice's triangles, and longer the way they are stretched. So what
	// is seen from above, the edges of woods and gaps, is made of several that are turned each its own way.
	struct GroveWave {
		double		  meters = 0.0;
		std::uint32_t salt = 0;
		int			  turn = 0; // of its GlobeLattice
	};
	inline constexpr double					  kStandMeters = grove::kFeatureMeters;
	inline constexpr double					  kGapMeters = grove::kGapFeatureMeters;
	inline constexpr GroveWave				  kStandBendWave = {.meters = kStandMeters / 0.6, .salt = 0x6A0F0001U, .turn = 5};
	inline constexpr std::array<GroveWave, 3> kStandWaves{{
		{.meters = kStandMeters, .salt = 0x6A0F0002U, .turn = 0},
		{.meters = kStandMeters, .salt = 0x6A0F0009U, .turn = 1},
		{.meters = kStandMeters, .salt = 0x6A0F000AU, .turn = 2},
	}};
	inline constexpr std::array<GroveWave, 2> kStandFineWaves{{
		{.meters = kStandMeters / 2.1, .salt = 0x6A0F0003U, .turn = 4},
		{.meters = kStandMeters / 2.1, .salt = 0x6A0F000BU, .turn = 5},
	}};
	inline constexpr std::array<GroveWave, 2> kGapWaves{{
		{.meters = kGapMeters, .salt = 0x6A0F0004U, .turn = 0},
		{.meters = kGapMeters, .salt = 0x6A0F000CU, .turn = 1},
	}};
	inline constexpr std::array<GroveWave, 2> kGapFineWaves{{
		{.meters = kGapMeters / 2.1, .salt = 0x6A0F0005U, .turn = 4},
		{.meters = kGapMeters / 2.1, .salt = 0x6A0F000DU, .turn = 5},
	}};

	// Old stands and young growth, in patches of their own.
	inline constexpr double	   kAgeMeters = 30.0;
	inline constexpr GroveWave kAgeBendWave = {.meters = kAgeMeters / 0.6, .salt = 0x6A0F0006U};
	inline constexpr GroveWave kAgeWave = {.meters = kAgeMeters, .salt = 0x6A0F0007U};
	inline constexpr GroveWave kAgeFineWave = {.meters = kAgeMeters / 2.1, .salt = 0x6A0F0008U};

	constexpr std::uint32_t groveSeed(std::uint64_t worldSeed, std::uint32_t salt) {
		return static_cast<std::uint32_t>(worldSeed ^ worldSeed >> 32U) ^ salt;
	}

	// How far the first wave of a field is moved, on the planet's axes, by the bend's three numbers there.
	inline glm::dvec3 bendOf(const glm::vec3& bend, double meters) {
		return (glm::dvec3(bend) - 0.5) * (1.1 * meters);
	}
	inline glm::dvec3 standBend(const glm::vec3& bend) {
		return bendOf(bend, kStandMeters);
	}

	// Two or three waves of one length into one that is spread as each of them is, from their sum.
	inline float evenly(float sum, std::size_t count) {
		assert(count == 2 || count == 3);
		const float spread = count == 2 ? 0.70710678F : 0.57735027F; // one over the square root of so many
		return std::clamp(0.5F + (sum - 0.5F * static_cast<float>(count)) * spread, 0.0F, 1.0F);
	}

	// A wide wave and a fine one into one, for a stand and for a gap.
	inline float twoWaves(float wide, float fine) {
		return 0.65F * wide + 0.35F * fine;
	}

	// How much forest floor there is, 0 to 1, where a biome has so much tree cover.
	float forestFloor(float cover, float stand, float gap);

	class Groves {
	  public:
		Groves(double radiusMeters, std::uint64_t worldSeed);

		// 0 in the middle of a glade to 1 in the middle of a thicket: what grove::gladeWeight and thicketWeight go by.
		// `direction` is from the planet's centre.
		float standAt(const glm::dvec3& direction) const;

		// Low in a small gap inside a stand.
		float gapAt(const glm::dvec3& direction) const;

		// The share of its chance to grow that a spaced plant keeps where `stand` is standAt.
		float spawnScale(float stand, const glm::dvec3& direction) const;

		// How old the plants are, 0 to 1: spread as standAt is.
		float ageAt(const glm::dvec3& direction) const;

	  private:
		struct Wave {
			GlobeLattice  lattice;
			std::uint32_t seed;
		};
		static Wave	 waveOf(double radiusMeters, std::uint64_t worldSeed, const GroveWave& wave);
		static float firstOf(const Wave& wave, const glm::dvec3& direction);

		template <std::size_t kCount>
		static std::array<Wave, kCount> wavesOf(double radiusMeters, std::uint64_t worldSeed, const std::array<GroveWave, kCount>& waves);
		template <std::size_t kCount>
		static float firstOf(const std::array<Wave, kCount>& waves, const glm::dvec3& direction);

		glm::dvec3 moved(const Wave& bend, double meters, const glm::dvec3& direction) const;

		double									 radius;
		Wave									 bend;
		std::array<Wave, kStandWaves.size()>	 stand;
		std::array<Wave, kStandFineWaves.size()> standFine;
		std::array<Wave, kGapWaves.size()>		 gap;
		std::array<Wave, kGapFineWaves.size()>	 gapFine;
		Wave									 ageBend;
		Wave									 age;
		Wave									 ageFine;
	};

} // namespace world::globe
