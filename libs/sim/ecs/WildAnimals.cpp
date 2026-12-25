#include "WildAnimals.h"

#include "ColonyMembership.h"
#include "EntityPosition.h"
#include "World.h"
#include "components/Action.h"
#include "components/AgentRadius.h"
#include "components/AnimationState.h"
#include "components/Appearance.h"
#include "components/DecisionTrace.h"
#include "components/FacingDirection.h"
#include "components/Inventory.h"
#include "components/Memory.h"
#include "components/Movement.h"
#include "components/Needs.h"
#include "components/SourceReachMemo.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "components/WildAnimal.h"

#include <algorithm>
#include <utility>

namespace ecs {

	std::vector<std::string> WildAnimals::load(const assets::EntryLibrary& library) {
		std::vector<Species>	 loaded;
		std::vector<std::string> errors;
		for (const assets::CreatureEntry& creature : library.creatures) {
			if (creature.name == kHumanDefinition) {
				continue;
			}
			Species kind{.name = creature.name, .needs = {}, .walkSpeed = creature.walkSpeed, .sightRadius = creature.sightRadius};
			std::vector<std::string> needErrors = kind.needs.load(library, creature.name);
			errors.insert(errors.end(), needErrors.begin(), needErrors.end());
			loaded.push_back(std::move(kind));
		}
		if (errors.empty()) {
			species = std::move(loaded);
		}
		return errors;
	}

	bool WildAnimals::isWild(std::string_view creature) const {
		return std::ranges::any_of(species, [creature](const Species& kind) { return kind.name == creature; });
	}

	EntityID WildAnimals::spawn(World& world, std::string_view creature, world::WorldPoint point) const {
		const auto kind = std::ranges::find(species, creature, &Species::name);
		if (kind == species.end()) {
			return kInvalidEntity;
		}
		const EntityID entity = world.createEntity();
		setPosition(world, entity, point);
		world.addComponent<Rotation>(entity, Rotation{0.0F});
		world.addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
		MovementTarget movement{.active = false};
		if (kind->walkSpeed) {
			movement.speed = *kind->walkSpeed;
		}
		world.addComponent<MovementTarget>(entity, movement);
		world.addComponent<FacingDirection>(entity, FacingDirection{});
		world.addComponent<AnimationState>(entity, AnimationState{});
		world.addComponent<Appearance>(entity, Appearance{kind->name, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		world.addComponent<NeedsComponent>(entity, NeedsComponent(kind->needs));
		// A route is planned over what its mover has seen, so an animal keeps a sight radius for its routes; it has no
		// colonist's Mood or Thoughts.
		Memory memory{.owner = entity};
		if (kind->sightRadius) {
			memory.sightRadius = *kind->sightRadius;
		}
		world.addComponent<Memory>(entity, std::move(memory));
		world.addComponent<Inventory>(entity, Inventory{});
		world.addComponent<Task>(entity, Task{});
		world.addComponent<DecisionTrace>(entity, DecisionTrace{});
		world.addComponent<SourceReachMemo>(entity, SourceReachMemo{});
		world.addComponent<Action>(entity, Action{});
		world.addComponent<AgentRadius>(entity, AgentRadius{});
		world.addComponent<WildAnimal>(entity, WildAnimal{});
		return entity;
	}

} // namespace ecs
