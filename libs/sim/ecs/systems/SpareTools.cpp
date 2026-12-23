#include "SpareTools.h"

#include "ChainClaims.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/Inventory.h"
#include "../components/Task.h"

#include <assets/AssetRegistry.h>

#include <algorithm>

namespace ecs {

	namespace {
		[[nodiscard]] bool cutWith(const assets::AssetRegistry& registry, uint32_t definition, const std::string& toolType) {
			return !toolType.empty() && toolToCut(registry.getDefinitionById(definition)) == toolType;
		}

		/// The units of `defName` in his hands, on his belt, and in his pack.
		[[nodiscard]] uint32_t unitsHeld(const Inventory& inventory, const std::string& defName) {
			uint32_t held = inventory.getQuantity(defName);
			for (const auto* seat : {&inventory.leftHand, &inventory.rightHand, &inventory.belt[0], &inventory.belt[1]}) {
				held += seat->has_value() && (*seat)->defName == defName ? (*seat)->quantity : 0U;
			}
			return held;
		}
	} // namespace

	bool cutsWith(const Task& task, const assets::AssetRegistry& registry, const std::string& toolType) {
		return task.chain.active() &&
			   (cutWith(registry, task.chain.source.defNameId, toolType) || cutWith(registry, task.chain.target.defNameId, toolType));
	}

	uint32_t toolCutOf(const Task& task, const assets::AssetRegistry& registry) {
		for (const uint32_t cut : {task.chain.source.defNameId, task.chain.target.defNameId, task.chain.goal.cutsAgain, task.cutLast}) {
			if (!toolToCut(registry.getDefinitionById(cut)).empty()) {
				return cut;
			}
		}
		return 0;
	}

	uint32_t toolsToSpare(const World& world, const assets::AssetRegistry& registry, EntityID holder, uint32_t tool) {
		const Inventory*   inventory = world.isAlive(holder) ? world.getComponent<Inventory>(holder) : nullptr;
		const std::string& toolType = registry.getToolType(tool);
		if (inventory == nullptr || toolType.empty() || itemIsTwoHand(registry, tool) || !isColonyMember(world, holder)) {
			return 0;
		}
		if (const auto* action = world.getComponent<Action>(holder); action != nullptr && action->asleep()) {
			return 0;
		}
		const std::string& defName = registry.getDefName(tool);
		uint32_t		   kept = 0;
		if (const auto* task = world.getComponent<Task>(holder)) {
			kept = cargoClaimed(*task, tool);
			for (const AbandonedCargo& cargo : task->abandoned) {
				kept += cargo.itemDefNameId == tool ? cargo.quantity : 0U;
			}
			if (cutWith(registry, toolCutOf(*task, registry), toolType)) {
				// Of several kinds he keeps the one nearest his hand.
				forEachHeldItem(*inventory, [&](const std::string& each) {
					if (registry.getToolType(registry.getDefNameId(each)) != toolType) {
						return true;
					}
					kept += each == defName ? 1U : 0U;
					return false;
				});
			}
		}
		const uint32_t held = unitsHeld(*inventory, defName);
		return held > kept ? held - kept : 0U;
	}

	void listSpareTools(World& world, const assets::AssetRegistry& registry, std::vector<queries::HeldTool>& tools) {
		tools.clear();
		for (const auto [holder, member, inventory] : world.view<ColonyMember, Inventory>()) {
			const std::size_t first = tools.size();
			forEachHeldItem(inventory, [&, holder = holder](const std::string& defName) {
				const uint32_t item = registry.getDefNameId(defName);
				const bool	   listed = std::any_of(tools.begin() + static_cast<std::ptrdiff_t>(first), tools.end(), [item](const auto& each) {
					return each.item == item;
				});
				if (!listed && toolsToSpare(world, registry, holder, item) > 0) {
					tools.push_back({.holder = holder, .item = item});
				}
				return true;
			});
		}
	}

	bool takeToolFrom(Inventory& holder, const std::string& defName) {
		return holder.removeItem(defName, 1) == 1 || holder.takeFromBelt(defName) || removeFromHands(holder, defName, 1) == 1;
	}

} // namespace ecs
