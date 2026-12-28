#include "FoundationSizing.h"

#include <assets/ConstructionRegistry.h>
#include <construction/BuilderSpots.h>
#include <construction/ConstructionWorld.h>
#include <construction/StructureFrame.h>

#include <algorithm>
#include <cmath>

namespace world_sim {

	world::WorldPoint sitePosition(const world::PointRing& ring, const std::vector<world::PointRing>& holes) {
		const world::Frame		frame = construction::ringFrame(ring);
		geometry::RegionPolygon region{frame.millimeters(ring), {}};
		for (const world::PointRing& hole : holes) {
			region.holes.push_back(frame.millimeters(hole));
		}
		const geometry::Vec2d mm = geometry::interiorPoint(region);
		const double		  mmPerM = static_cast<double>(geometry::kMillimetersPerMeter);
		return frame.point(glm::dvec2{mm.x / mmPerM, mm.y / mmPerM});
	}

	std::uint32_t itemsFor(double areaSquareMeters, double perimeterMeters, double itemsPerSquareMeter) {
		if (areaSquareMeters <= 0.0 || itemsPerSquareMeter <= 0.0) {
			return 0;
		}
		const double roundedOver =
			perimeterMeters * static_cast<double>(construction::kRoundingMm) / static_cast<double>(geometry::kMillimetersPerMeter);
		return static_cast<std::uint32_t>(std::max(1.0, std::ceil((areaSquareMeters - roundedOver) * itemsPerSquareMeter)));
	}

	FoundationSizing sizeFoundation(const geometry::RegionRings& region, const std::string& materialName) {
		FoundationSizing sizing;
		const auto*		 material = assets::ConstructionRegistry::Get().getMaterial(materialName);
		if (material == nullptr) {
			return sizing;
		}
		const double area = geometry::regionAreaSquareMeters(region);
		const auto	 areaSquareMeters = static_cast<float>(area);
		double		 perimeterMeters = 0.0;
		for (const geometry::Ring& ring : region) {
			perimeterMeters += construction::ringPerimeterMeters(ring);
		}
		sizing.requiredQty = itemsFor(area, perimeterMeters, static_cast<double>(material->costRatePerSquareMeter));
		sizing.workTotal = areaSquareMeters * material->workRatePerSquareMeter;
		sizing.maxHp = areaSquareMeters * material->hp;
		return sizing;
	}

} // namespace world_sim
