#include "ObtainableTools.h"

#include "AIDecisionSystem.h"
#include "GoalSystemHelpers.h"
#include "SpareTools.h"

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

	bool ObtainableTools::couldHave(const std::string& toolType, EntityID colonist, const Memory& memory) {
		if (toolType.empty()) {
			return true;
		}
		if (!world.hasComponent<Inventory>(colonist)) {
			return false;
		}
		if (const Kind* kind = kindOf(toolType); kind != nullptr && (kind->anybodys || std::ranges::find(kind->held, colonist, &queries::HeldTool::holder) != kind->held.end())) {
			return true;
		}
		return std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item);
		});
	}

	// One he could get to and the holder could spare would have been offered him, so of the rest only a holder who can't spare
	// his is something to wait for.
	ObtainableTools::Withheld ObtainableTools::whyWithheld(const std::string& toolType, EntityID colonist, const Memory& memory) {
		const auto& inventory = *world.getComponent<Inventory>(colonist);
		const auto	fits = [&](uint32_t item) { return roomForTool(inventory, registry, item); };
		const Kind* kind = kindOf(toolType);
		if (kind != nullptr && std::ranges::any_of(kind->held, [&](const queries::HeldTool& each) {
				return each.holder != colonist && fits(each.item) && toolsToSpare(world, registry, each.holder, each.item) == 0;
			})) {
			return Withheld::InUse;
		}
		const bool roomForOne =
			(kind != nullptr && (std::ranges::any_of(kind->stored, fits) || std::ranges::any_of(kind->held, fits, &queries::HeldTool::item))) ||
			std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
				return registry.getToolType(item) == toolType && fits(item);
			});
		return roomForOne ? Withheld::NoWay : Withheld::NoRoom;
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
		const auto note = [&](uint32_t item) -> Kind* {
			const std::string& toolType = registry.getToolType(item);
			if (toolType.empty()) {
				return nullptr;
			}
			auto kind = std::ranges::find_if(kinds, [&](const Kind& each) { return *each.toolType == toolType; });
			if (kind == kinds.end()) {
				kind = kinds.insert(kinds.end(), Kind{.toolType = &toolType});
			}
			kind->anybodys = kind->anybodys || !itemIsTwoHand(registry, item);
			return &*kind;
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
				if (Kind* kind = note(stored.item); kind != nullptr && std::ranges::find(kind->stored, stored.item) == kind->stored.end()) {
					kind->stored.push_back(stored.item);
				}
			}
		}
		for (const auto [holder, member, inventory] : world.view<ColonyMember, Inventory>()) {
			forEachHeldItem(inventory, [&, holder = holder](const std::string& defName) {
				const uint32_t item = registry.getDefNameId(defName);
				Kind*		   kind = note(item);
				if (kind != nullptr && std::ranges::none_of(kind->held, [&](const auto& each) { return each.holder == holder && each.item == item; })) {
					kind->held.push_back({.holder = holder, .item = item});
				}
				return true;
			});
		}
	}

} // namespace ecs
