#include "FieldGround.h"

#include <construction/BuildableGround.h>
#include <construction/ConstructionValidator.h>
#include <construction/DrawnAreas.h>
#include <construction/OutlineRules.h>
#include <ecs/World.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

namespace fields {

	std::string
	judgeGround(ecs::World& world, const construction::DrawnAreas& areas, const world::Frame& frame, const geometry::Ring& ring) {
		if (construction::pointNearPole(frame, ring)) {
			return construction::validationReason(construction::ValidationCode::TooCloseToPole);
		}
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		const ecs::NavigationSystem*	   navigation = world.tryGetSystem<ecs::NavigationSystem>();
		if (std::string refusal = construction::groundRefusal(visibility, navigation, frame.ring(ring)); !refusal.empty()) {
			return refusal;
		}
		return areas.overlapRefusal(frame, ring);
	}

} // namespace fields
