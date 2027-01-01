#include "HeldOrders.h"

#include <ecs/World.h>
#include <ecs/components/HeldControl.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/systems/TimeSystem.h>

#include <algorithm>
#include <utility>

namespace world_sim {

	using OrderRefusal = ecs::AIDecisionSystem::OrderRefusal;

	OrderRefusal HeldOrders::control(ecs::World& world, ecs::EntityID colonist) {
		if (!holds(world)) {
			return world.getSystem<ecs::AIDecisionSystem>().enterControl(colonist);
		}
		if (world.hasComponent<ecs::LowMoodEpisode>(colonist)) {
			return OrderRefusal::InEpisode;
		}
		if (drop(Kind::Release, colonist)) {
			world.removeComponent<ecs::HeldControl>(colonist);
		} else if (!ecs::shownAsControlled(world, colonist)) {
			orders.push_back({.kind = Kind::Control, .colonist = colonist, .clicked = {}});
			world.addComponent<ecs::HeldControl>(colonist, ecs::HeldControl{.controlled = true});
		}
		return OrderRefusal::None;
	}

	void HeldOrders::release(ecs::World& world, ecs::EntityID colonist) {
		if (!holds(world)) {
			world.getSystem<ecs::AIDecisionSystem>().releaseControl(colonist);
			return;
		}
		drop(Kind::Walk, colonist);
		if (drop(Kind::Control, colonist)) {
			world.removeComponent<ecs::HeldControl>(colonist);
		} else if (ecs::shownAsControlled(world, colonist)) {
			orders.push_back({.kind = Kind::Release, .colonist = colonist, .clicked = {}});
			world.addComponent<ecs::HeldControl>(colonist, ecs::HeldControl{.controlled = false});
		}
	}

	std::optional<world::WorldPoint> HeldOrders::walk(ecs::World& world, ecs::EntityID colonist, world::WorldPoint clicked) {
		if (!holds(world)) {
			return walks.give(world, colonist, clicked);
		}
		const std::optional<world::WorldPoint> place = walks.placeFor(world, colonist, clicked);
		if (place.has_value()) {
			drop(Kind::Walk, colonist);
			orders.push_back({.kind = Kind::Walk, .colonist = colonist, .clicked = clicked});
		}
		return place;
	}

	std::vector<ecs::EntityID> HeldOrders::give(ecs::World& world) {
		std::vector<ecs::EntityID> refused;
		auto&					   decisions = world.getSystem<ecs::AIDecisionSystem>();
		for (const Order& order : std::exchange(orders, {})) {
			if (!world.isAlive(order.colonist)) {
				continue;
			}
			world.removeComponent<ecs::HeldControl>(order.colonist);
			if (order.kind == Kind::Control) {
				if (decisions.enterControl(order.colonist) != OrderRefusal::None) {
					refused.push_back(order.colonist);
				}
				continue;
			}
			// An episode begun in the pause took him from the player: what he does now is its own.
			if (!world.hasComponent<ecs::PlayerControlled>(order.colonist)) {
				continue;
			}
			if (order.kind == Kind::Release) {
				decisions.releaseControl(order.colonist);
			} else {
				walks.give(world, order.colonist, order.clicked);
			}
		}
		return refused;
	}

	bool HeldOrders::holdsWalk(ecs::EntityID colonist) const {
		return std::ranges::any_of(orders, [colonist](const Order& order) { return order.kind == Kind::Walk && order.colonist == colonist; });
	}

	bool HeldOrders::holds(const ecs::World& world) const {
		return !orders.empty() || world.getSystem<ecs::TimeSystem>().isPaused();
	}

	bool HeldOrders::drop(Kind kind, ecs::EntityID colonist) {
		return std::erase_if(orders, [&](const Order& order) { return order.kind == kind && order.colonist == colonist; }) > 0;
	}

} // namespace world_sim
