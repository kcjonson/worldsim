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
		const auto* location = world.getComponent<ecs::Location>(colonist);
		const auto* body = world.getComponent<ecs::AgentRadius>(colonist);
		if (location == nullptr || body == nullptr) {
			return std::nullopt;
		}
		const auto&						   navigation = world.getSystem<ecs::NavigationSystem>();
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr || visibility->isSeen(clicked)) {
			const std::optional<world::WorldPoint> goal = navigation.moveOrderPoint(clicked, location->point, body->radiusMeters);
			// The ground nearest a seen click on water can be unseen: he is sent as for an unseen click.
			if (visibility == nullptr || !goal.has_value() || visibility->isSeen(*goal)) {
				return goal;
			}
		}
		const std::optional<world::WorldPoint> edge = visibility->lastSeenToward(location->point, clicked);
		if (!edge.has_value()) {
			return std::nullopt;
		}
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
		if (walker == ecs::kInvalidEntity) {
			return false;
		}
		// Let go of, he decides for himself, and no route of his is the player's.
		const auto* task = world.hasComponent<ecs::PlayerControlled>(walker) ? world.getComponent<ecs::Task>(walker) : nullptr;
		const bool walks = task != nullptr && task->state == ecs::TaskState::Moving;
		// Under direct control he makes no decisions, so a wait on the snap has no end of its own to report.
		const bool held = walks && task->awaitingSnap && task->routeWaitTicks >= ecs::Task::kFindingWayTicks;
		const bool failed = held || (walks && task->navState == ecs::NavState::CantFindWayTo);
		if (failed || !walks) {
			walker = ecs::kInvalidEntity;
		}
		return failed;
	}

} // namespace world_sim
