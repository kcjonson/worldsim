#pragma once

#include "GroundAmounts.h"
#include "GroundChunks.h"
#include "GroundEdges.h"

#include <globe/WaterOutline.h>
#include <worldgen/globe/PlanetBiomes.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// The ground of one chunk, from the planet and the place alone (docs/technical/world-coordinates.md section 2). A chunk needs
// nothing of its neighbours, and where the two meet they hold the same points, amounts, and corners, to the last bit.

namespace world::globe {

	// Rivers and ponds with any ground this near a chunk have to be there when it is made.
	inline constexpr double kChunkWaterMeters = 20.0;

	struct ChunkGround {
		ChunkName  name;
		MeshWindow points; // the chunk's own, its borders and corners included

		// kGroundSurfaces.size() bytes for each point, in the order of `points`. See amountOf.
		std::vector<std::uint8_t> amounts;

		// An edge between two grounds, under water too, as far as it goes on alone: `left` and `right` are their numbers in
		// kGroundSurfaces, the higher on the left seen from above. After its first place it is kept as steps.
		struct EdgeRun {
			geometry::globe::Place start{0, 0, 0};
			std::uint32_t		   firstStep = 0;
			std::uint32_t		   stepCount = 0;
			std::uint8_t		   left = 0;
			std::uint8_t		   right = 0;
		};
		std::vector<EdgeRun> edges;

		// Millimetres to the next place, which is never far enough to need more bits.
		using Step = std::array<std::int16_t, 3>;
		std::vector<Step> edgeSteps;

		// Every place along a run, both ends included.
		template <typename Visit>
		void eachPlace(const EdgeRun& run, const Visit& visit) const {
			geometry::globe::Place place = run.start;
			visit(place);
			for (std::uint32_t i = 0; i < run.stepCount; ++i) {
				const Step& step = edgeSteps[run.firstStep + i];
				place = {place.x + step[0], place.y + step[1], place.z + step[2]};
				visit(place);
			}
		}

		// Its `shoresBeyond` is empty: for those, a chunk would have to look 20 m further.
		geometry::globe::WaterOutline water;

		std::int64_t noiseSamples = 0;

		std::size_t bytes() const;
	};

	struct ChunkGroundArgs {
		const GroundChunks&							  chunks;
		const worldgen::globe::PlanetBiomes&		  planet;
		std::span<const geometry::globe::GroundPatch> water; // rivers and ponds, whole, in any order; more changes nothing
		ChunkName									  name;
	};
	ChunkGround makeChunkGround(const ChunkGroundArgs& args);

} // namespace world::globe
