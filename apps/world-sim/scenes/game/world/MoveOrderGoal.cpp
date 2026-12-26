#include "MoveOrderGoal.h"

#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Location.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

namespace world_sim {

	namespace {
		// How far apart the points tried on the way back from the seen edge are.
		constexpr double kStepBackMeters = 0.5;
		// Nearer than this he is as good as there already.
		constexpr double kWorthWalkingMeters = 1.0;
	} // namespace

	std::optional<world::WorldPoint> moveOrderGoal(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr || visibility->isSeen(clicked)) {
			return clicked;
		}
		const auto* location = world.getComponent<ecs::Location>(colonist);
		const auto* body = world.getComponent<ecs::AgentRadius>(colonist);
		if (location == nullptr || body == nullptr) {
			return std::nullopt;
		}
		const std::optional<world::WorldPoint> edge = visibility->lastSeenToward(location->point, clicked);
		if (!edge.has_value()) {
			return std::nullopt;
		}
		const auto& navigation = world.getSystem<ecs::NavigationSystem>();
		// Inside a placed obstacle he is on no ground until he is moved out of it.
		const geometry::nav::ComponentLabel his =
			navigation.componentAt(navigation.nearestPathablePoint(location->point).value_or(location->point));
		if (his == geometry::nav::kNoComponent) {
			return std::nullopt;
		}
		const double wayMeters = world::distanceMeters(location->point, *edge);
		for (double back = 0.0; wayMeters - back >= kWorthWalkingMeters; back += kStepBackMeters) {
			const world::WorldPoint point = world::lerp(*edge, location->point, back / wayMeters);
			if (navigation.componentAt(point) == his && navigation.discFitsAt(point, body->radiusMeters) && visibility->isSeen(point)) {
				return point;
			}
		}
		return std::nullopt;
	}

	bool MoveOrderWatch::takeNoWay(ecs::World& world) {
		if (waitingOn == ecs::kInvalidEntity) {
			return false;
		}
		// Let go of, he decides for himself, and no route of his is the player's.
		const auto* task = world.hasComponent<ecs::PlayerControlled>(waitingOn) ? world.getComponent<ecs::Task>(waitingOn) : nullptr;
		if (task != nullptr && (task->navState == ecs::NavState::AwaitingRoute || task->navState == ecs::NavState::AwaitingMesh)) {
			return false;
		}
		waitingOn = ecs::kInvalidEntity;
		return task != nullptr && task->navState == ecs::NavState::CantFindWayTo;
	}

} // namespace world_sim
