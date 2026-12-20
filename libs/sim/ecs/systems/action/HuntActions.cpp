// The `<kill>` row: a hunt's end. The creature it is on dies, what its huntable yields is left where it fell as a loose
// pile storage hauls, and its mark is done. See /docs/technical/colony-orders.md (Animals and hunting).

#include "../ActionSystem.h"
#include "../MarkSystem.h"

#include "../../PointText.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Location.h"

#include <assets/AssetRegistry.h>

#include <cedar/utils/Log.h>

#include <algorithm>

namespace ecs {

	ActionSystem::DoStart ActionSystem::buildKill(const ChainTarget& target, Action& started) {
		const EntityID creature = target.kind() == ChainTarget::Kind::Mover ? target.entity() : kInvalidEntity;
		const bool	   alive =
			creature != kInvalidEntity && world->isAlive(creature) && std::ranges::find(m_killed, creature) == m_killed.end();
		const auto*					   appearance = alive ? world->getComponent<Appearance>(creature) : nullptr;
		const assets::AssetDefinition* def =
			appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
		if (def == nullptr || !def->capabilities.huntable.has_value()) {
			LOG_DEBUG(Engine, "[Chain] Its kill's target is no huntable creature still about");
			return DoStart::Ended;
		}
		if (const auto* location = world->getComponent<Location>(creature)) {
			started.targetPosition = location->point;
		}
		if (started.values->duration == assets::ActionDuration::FromDurability) {
			started.duration = def->capabilities.huntable->durability;
		}
		started.rowTarget = HuntedCreature{.creature = creature, .yieldDefName = def->capabilities.huntable->yieldDefName};
		return DoStart::Started;
	}

	bool ActionSystem::applyKill(const Action& action) {
		const HuntedCreature* hunted = action.huntedCreature();
		if (hunted == nullptr) {
			return refuseWithoutTarget(action, "kill");
		}
		const auto* location = world->isAlive(hunted->creature) && std::ranges::find(m_killed, hunted->creature) == m_killed.end()
								   ? world->getComponent<Location>(hunted->creature)
								   : nullptr;
		if (location == nullptr) {
			LOG_DEBUG(Engine, "[Action] %s: the creature it hunted is gone, so it kills nothing", action.values->id.c_str());
			return false;
		}
		const world::WorldPoint fell = location->point;
		if (m_onDropResource) {
			m_onDropResource(hunted->yieldDefName, fell, 1, fell);
		}
		// The creature runs this update's chain too, so it goes once the update is over (update()).
		m_killed.push_back(hunted->creature);
		if (auto* marks = world->tryGetSystem<MarkSystem>()) {
			marks->completed(MoverKey{hunted->creature});
		}
		LOG_INFO(
			Engine,
			"[Action] Killed %llu, leaving a %s at %s",
			static_cast<unsigned long long>(hunted->creature),
			hunted->yieldDefName.c_str(),
			pointText(fell).c_str()
		);
		return true;
	}

	void ActionSystem::removeKilled() {
		for (const EntityID creature : m_killed) {
			if (world->isAlive(creature)) {
				world->destroyEntity(creature);
			}
		}
		m_killed.clear();
	}

} // namespace ecs
