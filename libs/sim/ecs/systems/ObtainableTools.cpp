#include "ObtainableTools.h"

#include "AIDecisionSystem.h"
#include "GoalSystemHelpers.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cstdint>
#include <span>

namespace ecs {

	bool ObtainableTools::couldHave(const std::string& toolType, const Memory& memory, const Inventory* inventory) {
		if (toolType.empty()) {
			return true;
		}
		if (inventory == nullptr) {
			return false;
		}
		if (inventoryHoldsToolType(*inventory, registry, toolType)) {
			return true;
		}
		const bool seenLoose = std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item);
		});
		return seenLoose || std::ranges::find(anybodys(), toolType) != anybodys().end();
	}

	const std::vector<std::string>& ObtainableTools::anybodys() {
		if (anybodysRead) {
			return anybodysTypes;
		}
		anybodysRead = true;
		const auto note = [&](uint32_t item) {
			const std::string& toolType = registry.getToolType(item);
			if (!toolType.empty() && !itemIsTwoHand(registry, item) &&
				std::ranges::find(anybodysTypes, toolType) == anybodysTypes.end()) {
				anybodysTypes.push_back(toolType);
			}
		};
		// The decision's own list, which it keeps between changes, where there is one.
		std::vector<queries::KnownStorageContainer>		listed;
		std::span<const queries::KnownStorageContainer> stores;
		if (auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
			uint64_t stamp = 0;
			stores = decisions->storageContainers(stamp);
		} else {
			ColonyStorageKnowledge knowledge;
			listStorageContainers(world, registry, knowledge, listed);
			stores = listed;
		}
		for (const queries::KnownStorageContainer& stored : stores) {
			if (!stored.packaged && !stored.nowhereToStand && stored.quantity > 0) {
				note(stored.item);
			}
		}
		for (const auto [holder, member, inventory] : world.view<ColonyMember, Inventory>()) {
			forEachHeldItem(inventory, [&](const std::string& defName) {
				note(registry.getDefNameId(defName));
				return true;
			});
		}
		return anybodysTypes;
	}

} // namespace ecs
