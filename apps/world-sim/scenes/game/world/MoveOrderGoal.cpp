#include "MoveOrderGoal.h"

#include <ecs/World.h>
#include <ecs/components/AgentRadius.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/Task.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>

namespace world_sim {

	namespace {
		// How far apart the points tried on the way back from the seen edge are.
		constexpr double kStepBackMeters = 0.5;
		// Nearer than this he is as good as there already.
		constexpr double kWorthWalkingMeters = 1.0;

		// The point itself when he has a way there, else the seen one nearest it that he has. He has a place and a body.
		std::optional<world::WorldPoint> nearestWalkTo(ecs::World& world, ecs::EntityID colonist, world::WorldPoint point) {
			const auto*						  memory = world.getComponent<ecs::Memory>(colonist);
			const geometry::nav::BeliefFilter belief =
				memory != nullptr ? geometry::nav::BeliefFilter{&memory->knownSegments, &memory->knownOpenings} : geometry::nav::BeliefFilter{};
			const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
			return world.getSystem<ecs::NavigationSystem>().moveOrderPoint(
				point, world.getComponent<ecs::Location>(colonist)->point, world.getComponent<ecs::AgentRadius>(colonist)->radiusMeters, belief, colonist,
				[visibility](world::WorldPoint goal) { return visibility == nullptr || visibility->isSeen(goal); }
			);
		}

		// With nowhere to go he is sent to where he stands. He has a place.
		world::WorldPoint placeSentTo(const ecs::World& world, ecs::EntityID colonist, std::optional<world::WorldPoint> to) {
			return to.value_or(world.getComponent<ecs::Location>(colonist)->point);
		}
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
			return nearestWalkTo(world, colonist, clicked);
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
				return nearestWalkTo(world, colonist, point);
			}
		}
		return std::nullopt;
	}

	std::optional<world::WorldPoint> MoveOrder::give(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clickedAt) {
		walker = ecs::kInvalidEntity;
		if (world.getComponent<ecs::Location>(colonist) == nullptr) {
			return std::nullopt;
		}
		clicked = clickedAt;
		return send(world, colonist, moveOrderGoal(world, colonist, clicked));
	}

	std::optional<world::WorldPoint> MoveOrder::placeFor(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clickedAt) const {
		if (world.getComponent<ecs::Location>(colonist) == nullptr) {
			return std::nullopt;
		}
		const world::WorldPoint place = placeSentTo(world, colonist, moveOrderGoal(world, colonist, clickedAt));
		// His own spot can be no ground to stand on (inside a placed item): the order then takes him off it.
		const auto& navigation = world.getSystem<ecs::NavigationSystem>();
		const auto* body = world.getComponent<ecs::AgentRadius>(colonist);
		return navigation.isValidPosition(place) ? place : navigation.nearestPathablePoint(place, (body != nullptr ? *body : ecs::AgentRadius{}).radiusMeters);
	}

	void MoveOrder::follow(ecs::World& world) {
		if (walker == ecs::kInvalidEntity) {
			return;
		}
		// Let go of, he decides for himself, and no route of his is the player's.
		auto* task = world.hasComponent<ecs::PlayerControlled>(walker) ? world.getComponent<ecs::Task>(walker) : nullptr;
		if (task == nullptr || task->state != ecs::TaskState::Moving) {
			walker = ecs::kInvalidEntity;
			return;
		}
		if (task->navState != ecs::NavState::CantFindWayTo) {
			return;
		}
		if (isStopping) {
			// Not even his own place takes him (he is held in something): he stands there, with nothing said of it.
			task->state = ecs::TaskState::Arrived;
			task->navState = ecs::NavState::Traveling;
			walker = ecs::kInvalidEntity;
			return;
		}
		// With a way there still, it is one he can't follow (MovementSystem gave it up): he is as near as he gets.
		const bool isWayOpen = nearestWalkTo(world, walker, goal) == goal;
		send(world, walker, isWayOpen ? std::nullopt : moveOrderGoal(world, walker, clicked));
	}

	std::optional<world::WorldPoint> MoveOrder::send(ecs::World& world, ecs::EntityID colonist, std::optional<world::WorldPoint> to) {
		isStopping = !to.has_value();
		goal = placeSentTo(world, colonist, to);
		const std::optional<world::WorldPoint> ordered = world.getSystem<ecs::AIDecisionSystem>().issuePlayerMoveOrder(colonist, goal);
		walker = ordered.has_value() ? colonist : ecs::kInvalidEntity;
		return ordered;
	}

} // namespace world_sim
