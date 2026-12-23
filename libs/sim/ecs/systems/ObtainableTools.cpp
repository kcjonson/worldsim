#include "ObtainableTools.h"

#include "AIDecisionSystem.h"
#include "ChainClaims.h"
#include "GoalSystemHelpers.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Task.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cstdint>
#include <span>

namespace ecs {

	bool ObtainableTools::couldHave(const std::string& toolType, EntityID colonist, const Memory& memory) {
		if (toolType.empty()) {
			return true;
		}
		if (!world.hasComponent<Inventory>(colonist)) {
			return false;
		}
		if (const Kind* kind = kindOf(toolType); hasOwn(toolType, colonist) || (kind != nullptr && !kind->anybodys.empty())) {
			return true;
		}
		return std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item);
		});
	}

	bool ObtainableTools::hasOwn(const std::string& toolType, EntityID colonist) {
		const Kind* kind = kindOf(toolType);
		return kind != nullptr && std::ranges::find(kind->holders, colonist) != kind->holders.end();
	}

	bool ObtainableTools::hasRoomForOne(const std::string& toolType, EntityID colonist, const Memory& memory) {
		const auto& inventory = *world.getComponent<Inventory>(colonist);
		const auto	fits = [&](uint32_t item) { return roomForTool(inventory, registry, item); };
		const Kind* kind = kindOf(toolType);
		return (kind != nullptr && std::ranges::any_of(kind->anybodys, fits)) ||
			   std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
				   return registry.getToolType(item) == toolType && fits(item);
			   });
	}

	const ObtainableTools::Kind* ObtainableTools::kindOf(const std::string& toolType) {
		if (!gathered) {
			gathered = true;
			gather();
		}
		const auto found = std::ranges::find_if(kinds, [&](const Kind& kind) { return *kind.toolType == toolType; });
		return found != kinds.end() ? &*found : nullptr;
	}

	void ObtainableTools::gather() {
		// Null for an item that is no tool.
		const auto kindFor = [&](uint32_t item) -> Kind* {
			const std::string& toolType = registry.getToolType(item);
			if (toolType.empty()) {
				return nullptr;
			}
			const auto kind = std::ranges::find_if(kinds, [&](const Kind& each) { return *each.toolType == toolType; });
			return kind != kinds.end() ? &*kind : &kinds.emplace_back(Kind{.toolType = &toolType});
		};
		const auto isAnybodys = [&](uint32_t item) {
			Kind* kind = itemIsTwoHand(registry, item) ? nullptr : kindFor(item);
			if (kind != nullptr && std::ranges::find(kind->anybodys, item) == kind->anybodys.end()) {
				kind->anybodys.push_back(item);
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
				isAnybodys(stored.item);
			}
		}
		for (const auto [holder, member, inventory] : world.view<ColonyMember, Inventory>()) {
			const Task* task = world.getComponent<Task>(holder);
			forEachHeldItem(inventory, [&, holder = holder, &inventory = inventory](const std::string& defName) {
				const uint32_t item = registry.getDefNameId(defName);
				if (Kind* kind = kindFor(item); kind != nullptr && (kind->holders.empty() || kind->holders.back() != holder) &&
												(task == nullptr || holdsOwnTool(inventory, *task, registry, item))) {
					kind->holders.push_back(holder);
				}
				if (task != nullptr && cargoClaimed(*task, item) > 0) {
					isAnybodys(item);
				}
				return true;
			});
		}
	}

} // namespace ecs
