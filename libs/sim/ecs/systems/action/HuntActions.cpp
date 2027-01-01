// The `<kill>` row: a hunt's end. The creature it is on dies, what its huntable yields is left where it fell as a loose
// pile storage hauls, and its mark is done. See /docs/technical/colony-orders.md (Animals and hunting).

#include "../ActionSystem.h"
#include "../MarkSystem.h"

#include "../../MoverNames.h"
#include "../../PointText.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Location.h"
#include "../../components/Memory.h"

#include <assets/AssetRegistry.h>

#include <cedar/utils/Log.h>

#include <algorithm>

namespace ecs {

	ActionSystem::DoStart ActionSystem::buildKill(const ChainActor& actor, const ChainTarget& target, Action& started) {
		const EntityID creature = target.kind() == ChainTarget::Kind::Mover ? target.entity() : kInvalidEntity;
		const auto*	   appearance =
			   creature != kInvalidEntity && world->isAlive(creature) ? world->getComponent<Appearance>(creature) : nullptr;
		const assets::AssetDefinition* def =
			appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
		if (def == nullptr || !def->capabilities.huntable.has_value()) {
			LOG_DEBUG(Engine, "[Chain] Its kill's target is no huntable creature still about");
			return DoStart::Ended;
		}
		// A walk that ended where the creature was last seen, with it gone from there, finds nothing to kill. Out of sight,
		// he has looked where he saw it and it is not there: that sighting is forgotten, so he takes the hunt up again only
		// once he sees it.
		if (!besideCreature(actor, target, true)) {
			if (const MoverName who = moverNameOf(*world, creature); !inSight(actor.memory, who)) {
				actor.memory.forgetDynamicEntity(who);
			}
			LOG_DEBUG(
				Engine,
				"[Chain] Entity %llu: the creature it hunts is not where it was last seen",
				static_cast<unsigned long long>(actor.entity)
			);
			return DoStart::Refused;
		}
		started.targetPosition = world->getComponent<Location>(creature)->point;
		if (started.values->duration == assets::ActionDuration::FromDurability) {
			started.duration = def->capabilities.huntable->durability;
		}
		started.rowTarget = KilledCreature{.creature = creature, .yieldDefName = def->capabilities.huntable->yieldDefName};
		return DoStart::Started;
	}

	bool ActionSystem::applyKill(const Action& action) {
		const KilledCreature* killing = action.killedCreature();
		if (killing == nullptr) {
			return refuseWithoutTarget(action, "kill");
		}
		// One killed earlier this update is destroyed only as it ends, so it is still alive here; another kill on it is none.
		const bool	gone =
			!world->isAlive(killing->creature) || std::ranges::find(killed, killing->creature, &Killed::entity) != killed.end();
		const auto* location = gone ? nullptr : world->getComponent<Location>(killing->creature);
		if (location == nullptr) {
			LOG_DEBUG(Engine, "[Action] %s: the creature it hunted is gone, so it kills nothing", action.values->id.c_str());
			return false;
		}
		const world::WorldPoint fell = location->point;
		const MoverName			who = moverNameOf(*world, killing->creature);
		const auto*				animal = std::get_if<AnimalKey>(&who);
		auto*					marks = world->tryGetSystem<MarkSystem>();
		if (m_onDropResource) {
			const Mark* mark = marks != nullptr && animal != nullptr ? marks->registry().find(*animal) : nullptr;
			Goods		yield = makeGoods(*world, killing->yieldDefName, 1);
			yield.askedFor = mark != nullptr && mark->byPlayer;
			m_onDropResource(std::move(yield), fell, fell);
		} else {
			LOG_WARNING(Engine, "[Action] No drop callback: the %s a kill leaves is lost", killing->yieldDefName.c_str());
		}
		killed.push_back({.entity = killing->creature, .who = who});
		if (marks != nullptr && animal != nullptr) {
			marks->killed(*animal);
		}
		LOG_INFO(
			Engine,
			"[Action] Killed %llu, leaving a %s at %s",
			static_cast<unsigned long long>(killing->creature),
			killing->yieldDefName.c_str(),
			pointText(fell).c_str()
		);
		return true;
	}

	void ActionSystem::removeKilled() {
		if (killed.empty()) {
			return;
		}
		// The update's view walks the component pools by index, and destroying an entity moves another into its slot, so
		// a creature killed mid-walk goes only once the walk is over.
		for (const Killed& creature : killed) {
			world->destroyEntity(creature.entity);
		}
		for (auto [entity, memory] : world->view<Memory>()) {
			for (const Killed& creature : killed) {
				memory.forgetDynamicEntity(creature.who);
			}
		}
		killed.clear();
	}

} // namespace ecs
