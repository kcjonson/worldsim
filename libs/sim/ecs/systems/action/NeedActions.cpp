#include "../ActionSystem.h"

#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../PointText.h"
#include "../../StoreOrDrop.h"
#include "../../EntityPosition.h"
#include "../../World.h"
#include "../../WorldSource.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Inventory.h"
#include "../../components/LowMood.h"
#include "../../components/Task.h"
#include "../../components/Transform.h"

#include "assets/AssetRegistry.h"
#include "assets/ItemProperties.h"

#include <cedar/utils/Log.h>

#include <utility>

namespace ecs {

	float ActionSystem::nutritionOf(const std::string& food) {
		const auto edible = assets::getEdibleItemInfo(food);
		return edible ? edible->nutrition : 0.3F;
	}

	const std::string* ActionSystem::heldEdibleUnit(const Inventory& inventory, uint32_t preferred, const LowMoodEpisode* episode) {
		const auto&		   registry = assets::AssetRegistry::Get();
		const std::string* named = preferred != 0 ? &registry.getDefName(preferred) : nullptr;
		const uint32_t	   asideItem = episode != nullptr ? episode->takenItem : 0U;
		const uint32_t	   asideUnits = setAsideUnits(episode, asideItem);
		const std::string* aside = asideUnits > 0 ? &registry.getDefName(asideItem) : nullptr;
		const std::string* first = nullptr;
		for (const std::string& food : registry.edibleItemNames()) {
			if (availableQuantity(inventory, food) <= (aside != nullptr && food == *aside ? asideUnits : 0U)) {
				continue;
			}
			if (named == nullptr || food == *named) {
				return &food;
			}
			first = first != nullptr ? first : &food;
		}
		return first;
	}

	bool ActionSystem::applyConsume(const ConsumeRow& row, Action& action, Inventory& inventory, const LowMoodEpisode* episode) {
		// What it set out to eat while he holds it, so an eating that follows a take eats what was taken; never the units an
		// episode he is in took to set down, so a meal with only those left ends.
		const std::string* unit = heldEdibleUnit(inventory, action.context.consumedDefNameId, episode);
		if (unit == nullptr) {
			LOG_WARNING(Engine, "[Action] Failed to consume: no %s unit held", assets::capabilityName(row.capability));
			return false;
		}
		const auto&	   registry = assets::AssetRegistry::Get();
		const uint32_t removed = spend(*world, removeShared(*world, inventory, *unit, row.count));
		action.context.consumedDefNameId = registry.getDefNameId(*unit);
		const auto quality = [&](uint32_t definition) {
			const assets::AssetDefinition* def = definition != 0 ? registry.getDefinitionById(definition) : nullptr;
			return def != nullptr ? def->capabilities.qualityOf(row.capability) : std::nullopt;
		};
		if (action.context.bestConsumedDefNameId == 0 || quality(action.context.consumedDefNameId) > quality(action.context.bestConsumedDefNameId)) {
			action.context.bestConsumedDefNameId = action.context.consumedDefNameId;
		}
		action.context.nutrition = nutritionOf(*unit);
		LOG_INFO(Engine, "[Action] Consumed %u x %s from inventory", removed, unit->c_str());
		return true;
	}

	bool ActionSystem::applySpawn(const SpawnRow& row, EntityID spawner, world::WorldPoint standing, Inventory& inventory) {
		// What he walked to says it even when it has been taken away since: he finishes as he began.
		if (row.unlessAt.has_value() &&
			assets::AssetRegistry::Get().hasCapability(world->getComponent<Task>(spawner)->chain.stepTarget.defNameId, *row.unlessAt)) {
			return true;
		}
		if (row.intoHands) {
			auto&		registry = assets::AssetRegistry::Get();
			const auto* def = registry.getDefinition(row.def);
			giveItemToColonist(inventory, registry, makeGoods(*world, row.def, 1), [&](Goods goods) {
				storeOrDrop(*world, std::move(goods), standing, m_onDropResource);
			});
			LOG_INFO(Engine, "[Action] Spawned %s into the hands", def != nullptr ? def->label.c_str() : row.def.c_str());
			return true;
		}
		spawns.push_back({.def = row.def, .standing = standing});
		return true;
	}

	void ActionSystem::makeSpawns() {
		for (const GroundSpawn& spawn : spawns) {
			const auto* def = assets::AssetRegistry::Get().getDefinition(spawn.def);
			auto		spawned = world->createEntity();
			setPosition(*world, spawned, spawn.standing);
			world->addComponent<Rotation>(spawned, Rotation{0.0F});
			world->addComponent<Appearance>(spawned, Appearance{spawn.def, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
			if (def != nullptr && def->capabilities.carryable.has_value()) {
				makeLoosePile(*world, spawned, spawn.standing, makeGoods(*world, spawn.def, 1));
			}
			LOG_INFO(
				Engine, "[Action] Spawned %s at %s", def != nullptr ? def->label.c_str() : spawn.def.c_str(), pointText(spawn.standing).c_str()
			);
		}
		spawns.clear();
	}

} // namespace ecs
