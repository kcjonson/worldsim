#include "AreaTarget.h"

#include <assets/ConstructionRegistry.h>
#include <construction/LeastDistance.h>

#include <algorithm>

namespace world_sim {

	std::optional<geometry::RegionAttach> AreaTarget::landOn(
		const geometry::RegionRings&  outline,
		geometry::Vec2d				  pointMillimeters,
		const assets::SnappingConfig& snapping
	) const {
		const double mmPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
		// An end closer to a corner than the vertex spacing would make an outline refused as points too
		// close, so it takes the corner.
		const double cornerCatchMm = std::max(
			static_cast<double>(snapping.vertexSnapRadiusMeters) * mmPerMeter,
			static_cast<double>(construction::leastMeasuredMm(leastPointDistanceMm()))
		);
		const double edgeCatchMm = static_cast<double>(snapping.edgeSnapRadiusMeters) * mmPerMeter;
		return geometry::attachPoint(outline, pointMillimeters, cornerCatchMm, edgeCatchMm);
	}

} // namespace world_sim
