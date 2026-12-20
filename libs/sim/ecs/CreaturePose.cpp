#include "CreaturePose.h"

#include "World.h"
#include "components/Action.h"
#include "components/Task.h"
#include "systems/PlacedItemSystem.h"

#include <assets/AssetRegistry.h>

#include <glm/vec2.hpp>

#include <cmath>

namespace ecs {

	CardinalDirection facingOfFront(float turnRadians) {
		const float x = -std::sin(turnRadians);
		const float y = std::cos(turnRadians);
		if (std::abs(x) > std::abs(y)) {
			return x > 0.0F ? CardinalDirection::Right : CardinalDirection::Left;
		}
		return y > 0.0F ? CardinalDirection::Down : CardinalDirection::Up;
	}

	CreaturePose creaturePose(const World& world, EntityID entity) {
		const auto* action = world.getComponent<Action>(entity);
		const auto* task = world.getComponent<Task>(entity);
		if (action == nullptr || !action->isActive() || task == nullptr || task->state != TaskState::Arrived) {
			return {};
		}
		CreaturePose pose{.motion = action->values->motion};
		// A sleeper lies on his back whichever way he walked up; a bed below turns him with it.
		if (action->values->asleep) {
			pose.facing = CardinalDirection::Down;
		}

		const ChainTarget&		target = task->chain.stepTarget;
		const ChainTarget::Kind kind = target.kind();
		if (kind != ChainTarget::Kind::Thing && kind != ChainTarget::Kind::Entity) {
			return pose;
		}
		const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinitionById(target.defNameId);
		if (def == nullptr || !def->usePose.has_value()) {
			return pose;
		}
		const auto*					  items = world.tryGetSystem<PlacedItemSystem>();
		const PlacedItemIndex::Entry* item = items != nullptr ? items->items().installedAt(target.position) : nullptr;
		if (item == nullptr) {
			return pose;
		}
		const assets::UsePose& use = *def->usePose;
		const float			   cosine = std::cos(item->turnRadians);
		const float			   sine = std::sin(item->turnRadians);
		pose.motion = use.motion;
		pose.height = use.height;
		pose.restsOn = CreaturePose::RestsOn{.defNameId = target.defNameId, .position = item->position, .turnRadians = item->turnRadians};
		pose.point = item->position + glm::vec2{use.point.x * cosine - use.point.y * sine, use.point.x * sine + use.point.y * cosine};
		if (use.turns) {
			pose.facing = CardinalDirection::Down;
			pose.rotation = item->turnRadians;
		} else {
			pose.facing = facingOfFront(item->turnRadians);
		}
		return pose;
	}

} // namespace ecs
