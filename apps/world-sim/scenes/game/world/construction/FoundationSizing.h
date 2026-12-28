#pragma once

// What a foundation or a part of one needs built and where its entity stands, for everything that makes, reshapes, or
// takes one down.

#include <polygon/Region.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	/// Where a foundation's entity stands: the build, haul, and deconstruct goals all target it, so it lies on the
	/// footprint, which the area centroid of a concave outline (a U's notch) or of one with a hole does not.
	[[nodiscard]] world::WorldPoint sitePosition(const world::PointRing& ring, const std::vector<world::PointRing>& holes);

	/// How many items a floor or a wall of an area needs: whole ones, and one at least. Its corners are rounded to places,
	/// which may leave the area a little over what was drawn, and that little never costs an item.
	[[nodiscard]] std::uint32_t itemsFor(double areaSquareMeters, double perimeterMeters, double itemsPerSquareMeter);

	/// The one formula for a foundation new, reshaped, or partly taken up. The manifest's defName is the material's name:
	/// construction config keys materials by it and the haul chain resolves items by the same.
	struct FoundationSizing {
		std::uint32_t requiredQty = 0;
		float		  workTotal = 0.0F;
		float		  maxHp = 0.0F;
	};
	[[nodiscard]] FoundationSizing sizeFoundation(const geometry::RegionRings& region, const std::string& materialName);

} // namespace world_sim
