#pragma once

#include "../core/Vec2i64.h"
#include "Cutting.h"
#include "Place.h"
#include "ShoreThinning.h"

#include <span>
#include <vector>

// Joins rivers, ponds, and the sea into one outline, and gives a chunk its part of it, the same to the last bit as its
// neighbours' parts where they meet (docs/technical/world-coordinates.md section 2.4).
//
// Everything is cut once (Cutting.h), and how deep in water each side of a link is comes from counting patches in and out
// across links, by which way their outlines run. A shore is a link with water on one side only. Shores are then thinned
// (ShoreThinning.h).
//
// Water comes in patches small enough to gather whole: a stretch of river between two cuts across it, a pond, a square of
// sea. Patches of the same water that sit side by side share every corner along the line between them, which then cancels
// out. Smooth a line before it is made into patches.

namespace geometry::globe {

	// How far past its border a chunk gathers for `shores` and `coveredBorder`.
	inline constexpr double kWaterGatherMeters = static_cast<double>(kGatherMillimeters) / static_cast<double>(kMillimetersPerMeter);

	// Ground inside closed loops of places, the last joined to the first: counter-clockwise seen from above round the
	// outside, clockwise round a hole. No loop crosses itself or another.
	struct GroundPatch {
		std::vector<std::vector<Place>> loops;
	};

	struct WaterOutlineArgs {
		Planet planet;

		// Every whole patch with any of its ground, not only its edge, within kWaterGatherMeters of the chunk, in any order.
		// More never changes the answer.
		std::span<const GroundPatch> water;

		// The chunk's own ground, by the mesh points it shares with its neighbours.
		const GroundPatch& chunk;

		// Every line of other chunks' borders within the same distance, a border that only touches this one's corner
		// included. Its own may be there again. The lines' names aren't read.
		std::span<const GroundLine> neighbourBorders;
	};

	// Sorted, each link once.
	struct WaterOutline {
		// The shores inside the chunk, water on the left seen from above. A shore that runs along the border belongs to the
		// chunk that has the water.
		std::vector<ShoreLink> shores;

		// The border where the water goes on over it, the chunk on the left. With `shores` it closes round all the
		// chunk's water. A chunk that is all water has its whole border here, and no shores.
		std::vector<ShoreLink> coveredBorder;

		// The shores of other chunks. To have them right for some distance past the border, gather water and borders that
		// far and kThinningLookMeters + kWaterGatherMeters more. Further out they mean nothing, and a shore that runs on out
		// there may end at the wrong corner.
		std::vector<ShoreLink> shoresBeyond;
	};

	// Throws std::invalid_argument for what cutLines refuses, and for water that goes a sixth of the way round the planet.
	WaterOutline waterOutline(const WaterOutlineArgs& args);

} // namespace geometry::globe
