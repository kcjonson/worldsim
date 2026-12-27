#include "ColonyMembership.h"

#include "ColonyClothing.h"
#include "UniqueItems.h"
#include "WorkPriorities.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Task.h"
#include "systems/AIDecisionSystem.h"

#include <cedar/utils/Log.h>

namespace ecs {

	void joinColony(World& world, EntityID human) {
		if (!world.hasComponent<ColonyMember>(human)) {
			world.addComponent<ColonyMember>(human);
			copyWorkPriorities(world, kEveryone, human);
		}
	}

	void leaveColony(World& world, EntityID human) {
		if (!world.hasComponent<ColonyMember>(human)) {
			return;
		}
		world.removeComponent<ColonyMember>(human);
		shareLeftBehind(world, human);
		forgetClothing(world, human);
		if (Task* task = world.getComponent<Task>(human)) {
			requestDecision(*task, DecisionCause::LeftColony);
		}
		const Colonist* person = world.getComponent<Colonist>(human);
		LOG_INFO(
			Engine,
			"[Colony] %s (#%llu) left the colony",
			person != nullptr ? person->name.c_str() : "A human",
			static_cast<unsigned long long>(human)
		);
	}

	bool isColonyMember(const World& world, EntityID entity) {
		return world.hasComponent<ColonyMember>(entity);
	}

} // namespace ecs
