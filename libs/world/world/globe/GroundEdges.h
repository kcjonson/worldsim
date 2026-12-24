#pragma once

#include "GroundAmounts.h"
#include "GroundChunks.h"

#include <globe/Place.h>

#include <array>
#include <cstdint>
#include <vector>

namespace world::globe {

	// How far past its chunk a window has to go for the edges inside the chunk to be right: the crossings either side that a
	// curve bends to, the shore whose mud ends there, and the slopes at the points those lie between.
	inline constexpr std::int64_t kGroundEdgeMeters = 11;

	// The edges between the grounds of a chunk.
	struct GroundEdges {
		// One edge as far as it goes on alone. `left` and `right` are the numbers in kGroundSurfaces of what lies either side,
		// the higher on the left seen from above. After its first place it is kept as steps.
		struct Run {
			geometry::globe::Place start{0, 0, 0};
			std::uint32_t		   firstStep = 0;
			std::uint32_t		   stepCount = 0;
			std::uint8_t		   left = 0;
			std::uint8_t		   right = 0;

			bool operator==(const Run&) const = default;
		};
		std::vector<Run> runs;

		// Millimetres to the next place, which is never far enough to need more bits.
		using Step = std::array<std::int16_t, 3>;
		std::vector<Step> steps;

		// Every place along a run, both ends included.
		template <typename Visit>
		void eachPlace(const Run& run, const Visit& visit) const {
			geometry::globe::Place place = run.start;
			visit(place);
			for (std::uint32_t i = 0; i < run.stepCount; ++i) {
				const Step& step = steps[run.firstStep + i];
				place = {place.x + step[0], place.y + step[1], place.z + step[2]};
				visit(place);
			}
		}

		bool operator==(const GroundEdges&) const = default;
	};

	// Smoothed and thinned. An edge that goes on into another chunk always has a corner where it does, and the other has the
	// same one. What a chunk drops between two such corners is its own affair, so nothing of a neighbour's is needed.
	struct GroundEdgesArgs {
		const GroundChunks& chunks;
		ChunkName			name;
		const MeshWindow&	window;
		const GroundCover&	cover; // of the same window
	};
	GroundEdges groundEdges(const GroundEdgesArgs& args);

} // namespace world::globe
