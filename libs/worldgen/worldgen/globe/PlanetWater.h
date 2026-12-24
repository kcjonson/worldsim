#pragma once

#include "GroundArea.h"
#include "PlanetBiomes.h"

#include "worldgen/data/GeneratedWorld.h"

#include <globe/Place.h>
#include <globe/WaterOutline.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// Rivers and ponds near a spot (docs/technical/world-coordinates.md section 8.1), worked out when they are asked for. The
// planet has only how much water drains from each tile and which way. The rest comes from that, the seed, and the place, so
// a stretch of river or a pond is the same to the last bit whoever asks, and nothing is kept.
//
// All lengths are metres on the ground, whatever the latitude.

namespace worldgen::globe {

	// A channel narrower than this can be waded.
	inline constexpr double kWadedWidthMeters = 1.2;

	// No river or pond comes nearer to either exact pole, where a rock stands.
	inline constexpr double kDryRoundPoleMeters = 10.0;

	enum class RiverKind : std::uint8_t {
		River,	// from one of the planet's river tiles to the next
		Stream, // a short one off a river's bank, from its spring
	};

	struct RiverPoint {
		geometry::globe::Place place;
		float				   halfWidthMeters = 0.0F; // without what a bend and the banks' own wander add
		float				   slope = 0.0F;		   // metres down for each metre along
		double				   alongMeters = 0.0;	   // begins again at each tile's middle
	};

	// The middle of a channel, about a metre from point to point, downstream.
	struct RiverLine {
		RiverKind				kind = RiverKind::River;
		std::vector<RiverPoint> points;
	};

	struct Pond {
		geometry::globe::Place middle;
		float				   radiusMeters = 0.0F; // its rim is up to a third nearer or farther
	};

	// Patches are as geometry::globe::waterOutline takes them: whole, and those of one channel share their cross cuts.
	struct WaterNear {
		std::vector<geometry::globe::GroundPatch> deep; // ponds, and rivers that can't be waded
		std::vector<geometry::globe::GroundPatch> waded;
		std::vector<RiverLine>					  rivers;
		std::vector<Pond>						  ponds;

		std::int64_t samples = 0; // spots worked out along channels and rims

		std::size_t bytes() const;
	};

	class PlanetWater {
	  public:
		// Needs elevation, biome, flags, flow, downhill, and precipitation.
		explicit PlanetWater(std::shared_ptr<const GeneratedWorld> world);

		// All water with any ground in the area, and some just past it.
		WaterNear around(const GroundArea& area) const;

		// Rivers alone, and those under wetlands too, which are left out of `around` as the ground has water there anyway. A
		// landing goes by them.
		WaterNear riversAround(const GroundArea& area) const;

		// Of a river with this much flow, before its riffles and pools.
		static double widthMeters(float flow);

		const geometry::globe::Planet& planet() const { return ground; }
		const GeneratedWorld&		   world() const { return biomes.world(); }

	  private:
		void addRivers(const GroundArea& area, bool underWetlands, WaterNear& out) const;
		void addPonds(const GroundArea& area, WaterNear& out) const;

		PlanetBiomes			biomes;
		geometry::globe::Planet ground;
	};

} // namespace worldgen::globe
