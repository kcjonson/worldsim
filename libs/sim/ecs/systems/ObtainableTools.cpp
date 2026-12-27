#include "ObtainableTools.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "GoalSystemHelpers.h"

#include "../ClaimIndex.h"
#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../FoodServices.h"
#include "../InventoryMass.h"
#include "../Ownership.h"
#include "../UniqueItems.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/ResourceStack.h"
#include "../components/Task.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>

namespace ecs {

	bool ObtainableTools::couldHave(const std::string& toolType, EntityID colonist, const Memory& memory) {
		if (toolType.empty()) {
			return true;
		}
		const auto* inventory = world.getComponent<Inventory>(colonist);
		return inventory != nullptr && (hasOwn(toolType, colonist) || heldToolOf(world, colonist, *inventory, registry, toolType) != 0 ||
										couldFetch(toolType, colonist, memory, [](uint32_t) { return true; }));
	}

	template <typename Fits>
	bool ObtainableTools::couldFetch(const std::string& toolType, EntityID colonist, const Memory& memory, const Fits& fits) {
		const bool	ownOnly = ownsTool(world, colonist, toolType);
		const Kind* kind = kindOf(toolType);
		if (kind != nullptr && ((!ownOnly && std::ranges::any_of(kind->anybodys, fits)) ||
								std::ranges::any_of(kind->stored, [&](const Kind::Stored& stored) { return stored.owner == colonist && fits(stored.item); }))) {
			return true;
		}
		return std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item) && fits(item) && knowsLoose(item, colonist, memory, ownOnly);
		});
	}

	bool ObtainableTools::knowsLoose(uint32_t item, EntityID colonist, const Memory& memory, bool ownOnly) {
		const auto* actions = world.tryGetSystem<ActionSystem>();
		return std::ranges::any_of(memory.worldEntitiesOfDef(item), [&](const PlaceKey& key) {
			if (actions == nullptr) {
				return true;
			}
			const world::WorldPoint at = placeKeyCentre(key);
			const EntityID			found = actions->loosePiles().find(world, item, at, colonist);
			return ownOnly ? found != kInvalidEntity && ownerOf(world, found) == colonist
						   : found != kInvalidEntity || actions->loosePiles().any(world, item, at) == kInvalidEntity;
		});
	}

	ToolAccess ObtainableTools::accessOf(const std::string& toolType, EntityID colonist, const Memory* memory) {
		if (toolType.empty() || hasOwn(toolType, colonist)) {
			return ToolAccess::Own;
		}
		if (memory == nullptr || !couldHave(toolType, colonist, *memory)) {
			return ToolAccess::None;
		}
		return othersHaveEach(toolType, colonist, *memory) ? ToolAccess::OthersGet : ToolAccess::CouldGet;
	}

	bool ObtainableTools::hasOwn(const std::string& toolType, EntityID colonist) {
		const Kind* kind = kindOf(toolType);
		return kind != nullptr && std::ranges::find(kind->holders, colonist) != kind->holders.end();
	}

	bool ObtainableTools::hasRoomForOne(const std::string& toolType, EntityID colonist, const Memory& memory) {
		const auto&					   inventory = *world.getComponent<Inventory>(colonist);
		const std::optional<Inventory> dressed = withLaidByPacks(world, colonist, inventory);
		const auto					   fits = [&](uint32_t item) { return roomForTool(dressed.has_value() ? *dressed : inventory, registry, item); };
		return heldToolOf(world, colonist, inventory, registry, toolType) != 0 || couldFetch(toolType, colonist, memory, fits);
	}

	bool ObtainableTools::othersHaveEach(const std::string& toolType, EntityID colonist, const Memory& memory) {
		const auto* decisions = world.tryGetSystem<AIDecisionSystem>();
		auto* actions = world.tryGetSystem<ActionSystem>();
		const Task* task = world.getComponent<Task>(colonist);
		if (decisions == nullptr || actions == nullptr || task == nullptr ||
			heldToolOf(world, colonist, *world.getComponent<Inventory>(colonist), registry, toolType) != 0) {
			return false;
		}
		const ItemsClaimed byId{.index = &decisions->claimIndex(), .self = ClaimExclusion::of(*task)};
		const auto		   claimed = [&](const ClaimTarget& source, uint32_t item) { return byId.index->sourceClaimed(source, item, byId.self); };
		const bool ownOnly = ownsTool(world, colonist, toolType);
		if (const Kind* kind = kindOf(toolType); kind != nullptr && std::ranges::any_of(kind->stored, [&](const Kind::Stored& stored) {
				if (ownOnly || stored.owner != kInvalidEntity) {
					return stored.owner == colonist && !byId.holderOf(stored.uniqueItem).has_value();
				}
				const Inventory* store = goodsAt(world, stored.storageContainer);
				return store != nullptr && sharedQuantity(world, *store, registry.getDefName(stored.item), byId) >
											   claimed(ClaimTarget::entity(stored.storageContainer), stored.item);
			})) {
			return false;
		}
		return std::ranges::none_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item) &&
				   std::ranges::any_of(memory.worldEntitiesOfDef(item), [&](const PlaceKey& key) {
					   const world::WorldPoint at = placeKeyCentre(key);
					   const EntityID		   found = actions->loosePiles().find(world, item, at, colonist, byId);
					   if (ownOnly) {
						   return found != kInvalidEntity && ownerOf(world, found) == colonist;
					   }
					   if (found == kInvalidEntity && actions->loosePiles().any(world, item, at) != kInvalidEntity) {
						   return false;
					   }
					   const auto*	  pile = world.getComponent<ResourceStack>(found);
					   const uint32_t taken = claimed(ClaimTarget::worldKey(key), item);
					   // One gone since he saw it is there for all he knows, until somebody claims it.
					   return sourceAvailability(pile != nullptr ? std::optional(pile->quantity) : std::nullopt, taken, taken, 1).left > 0;
				   });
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
				if (stored.owner == kInvalidEntity) {
					isAnybodys(stored.item);
				}
				if (Kind* kind = itemIsTwoHand(registry, stored.item) ? nullptr : kindFor(stored.item); kind != nullptr) {
					kind->stored.push_back({.storageContainer = stored.storageContainer, .item = stored.item, .uniqueItem = stored.uniqueItem, .owner = stored.owner});
				}
			}
		}
		std::vector<queries::KnownStorageContainer> inPack;
		for (const auto [holder, member, inventory] : world.view<ColonyMember, Inventory>()) {
			const Task* task = world.getComponent<Task>(holder);
			forEachHeldStack(inventory, [&, holder = holder, &inventory = inventory](const ItemStack& stack) {
				const uint32_t item = registry.getDefNameId(stack.defName);
				if (!mayTake(world, holder, stack.uniqueItem)) {
					return true;
				}
				if (Kind* kind = kindFor(item); kind != nullptr && (kind->holders.empty() || kind->holders.back() != holder) &&
												(task == nullptr || holdsOwnTool(world, holder, inventory, *task, registry, item))) {
					kind->holders.push_back(holder);
				}
				// One on the belt is never goods, though his task still claims to carry one given away since.
				if (task != nullptr && cargoClaimed(*task, item) > 0 && sharedQuantity(world, inventory, stack.defName) > 0) {
					isAnybodys(item);
				}
				return true;
			});
			// One in the pack beside their bed is theirs as if they had it on them.
			listOwnPack(world, registry, holder, inPack);
			for (const queries::KnownStorageContainer& row : inPack) {
				if (Kind* kind = kindFor(row.item); kind != nullptr && (kind->holders.empty() || kind->holders.back() != holder)) {
					kind->holders.push_back(holder);
				}
			}
		}
	}

} // namespace ecs
