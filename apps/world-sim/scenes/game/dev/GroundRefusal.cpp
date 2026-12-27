#include "scenes/game/dev/GroundRefusal.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/world/placement/PlacementSystem.h"

#include <assets/AssetRegistry.h>
#include <ecs/systems/NavigationSystem.h>

namespace world_sim {

	namespace {

		// A place as the dev API prints it: metres from the landing.
		std::string placeText(world::WorldPoint point) {
			const glm::dvec2 meters = devMetersFromLanding(point);
			return "(" + std::to_string(static_cast<float>(meters.x)) + ", " + std::to_string(static_cast<float>(meters.y)) + ")";
		}

	} // namespace

	std::string foundationGroundRefusal(const ecs::NavigationSystem* navigation, const std::vector<world::WorldPoint>& pts) {
		switch (navigation != nullptr ? navigation->areaOnceCleared(pts) : ecs::Buildability::Buildable) {
			case ecs::Buildability::Unbuildable:
				return "foundation: footprint not on buildable ground (water or a fordable stream)";
			case ecs::Buildability::NotMeshed:
				return "foundation: footprint not on ground a mover has meshed (off the nav mesh)";
			case ecs::Buildability::Buildable:
				break;
		}
		return {};
	}

	std::string wallChainGroundRefusal(const ecs::NavigationSystem* navigation, const std::vector<world::WorldPoint>& pts) {
		if (navigation == nullptr || navigation->isLineBuildableOnceCleared(pts)) {
			return {};
		}
		return "walls: chain not on buildable ground (water, a fordable stream, or ground no mover has meshed)";
	}

	std::string spawnGroundRefusal(
		const PlacementSystem& placement, const ecs::NavigationSystem* navigation, const std::string& def, world::WorldPoint at, uint32_t turnQuanta
	) {
		const auto where = [&] { return "spawn: " + def + " at " + placeText(at) + " "; };
		if (navigation == nullptr) {
			return where() + "has no nav mesh to stand on";
		}
		if (const assets::AssetDefinition* asset = assets::AssetRegistry::Get().getDefinition(def);
			asset != nullptr && asset->isPlacedItem() && asset->parts == nullptr) {
			return where() + "is a station, storage, or furniture with no <parts>, so it can't be placed (rule 14)";
		}
		if (PlacementSystem::isPartsDef(def)) {
			if (placement.insideConstructionSite(at)) {
				return where() + "is inside a foundation that is not built yet";
			}
			const std::optional<construction::PlacementRefusal> refusal =
				placement.refusalAt(def, at, turnQuanta, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev);
			if (!refusal.has_value()) {
				return {};
			}
			return where() + "is refused: " + std::string(construction::placementRefusalLabel(*refusal));
		}
		const std::string refusal = putDownRefusal(navigation, at);
		return refusal.empty() ? refusal : "spawn: " + def + " at " + refusal;
	}

	std::string putDownRefusal(const ecs::NavigationSystem* navigation, world::WorldPoint at) {
		const std::string where = placeText(at) + " ";
		if (navigation == nullptr) {
			return where + "has no nav mesh to stand on";
		}
		if (navigation->isValidPosition(at)) {
			return {};
		}
		return where + (navigation->inSimArea(at) ? "is water or a placed obstacle" : "is ground no mover has meshed (off the nav mesh)");
	}

	std::string moverGroundRefusal(const ecs::NavigationSystem* navigation, world::WorldPoint at) {
		if (navigation != nullptr && !navigation->inSimArea(at)) {
			return {};
		}
		return putDownRefusal(navigation, at);
	}

} // namespace world_sim
