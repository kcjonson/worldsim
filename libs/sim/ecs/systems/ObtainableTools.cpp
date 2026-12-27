#include "ObtainableTools.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "GoalSystemHelpers.h"

#include "../ClaimIndex.h"
#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../FoodServices.h"
#include "../InventoryMass.h"
#include "../Ownership.h"
#include "../UniqueItems.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/ResourceStack.h"
#include "../components/Task.h"
#include "../components/UniqueItem.h"

#include <assets/AssetRegistry.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace ecs {

	namespace {
		/// What places `colonist` could walk to for work; every one with nobody deciding.
		/// `standsIn` is his component, looked up once one is needed.
		[[nodiscard]] auto
		inReachOf(World& world, EntityID colonist, ReachMemory* memory, std::optional<geometry::nav::ComponentLabel>& standsIn) {
			return [decisions = world.tryGetSystem<AIDecisionSystem>(), colonist, memory, &standsIn](
					   uint32_t, world::WorldPoint place, const PlaceKey& key
				   ) {
				return decisions == nullptr || decisions->inReach(colonist, place, key, standsIn, memory);
			};
		}
	} // namespace

	float ToolWays::metersTo(world::WorldPoint place) const {
		float best = has ? 0.0F : std::numeric_limits<float>::max();
		for (const Way& way : ways) {
			best = std::min(best, way.meters + metersApart(way.position, place));
		}
		return best;
	}

	bool ToolWays::lacksFor(world::WorldPoint place) {
		if (has || ways.empty() || !from.has_value()) {
			return !any();
		}
		const float byWay = metersTo(place);
		const float straight = metersApart(*from, place);
		margin = std::min({margin, std::abs(kWorkDistanceLimitMeters - byWay), std::abs(kWorkDistanceLimitMeters - straight)});
		return byWay > kWorkDistanceLimitMeters && straight <= kWorkDistanceLimitMeters;
	}

	bool ToolWays::sameTools(const ToolWays& other) const {
		return has == other.has && std::ranges::equal(ways, other.ways, {}, &Way::position, &Way::position);
	}

	const ToolWays& ObtainableTools::waysTo(const std::string& toolType, EntityID colonist, const Memory& memory) {
		const auto known = std::ranges::find_if(asked, [&](const Asked& each) { return each.colonist == colonist && each.toolType == toolType; });
		if (known != asked.end()) {
			return known->ways;
		}
		ToolWays&	ways = asked.emplace_back(Asked{.toolType = toolType, .colonist = colonist}).ways;
		const auto* inventory = world.getComponent<Inventory>(colonist);
		if (const auto* location = world.getComponent<Location>(colonist)) {
			ways.from = location->point;
		}
		ways.has = toolType.empty() || (inventory != nullptr && hasOwn(toolType, colonist));
		if (ways.has || inventory == nullptr) {
			return ways;
		}
		std::vector<EntityID> setAside = ownTools(world, colonist, toolType);
		std::erase_if(setAside, [&, decisions = world.tryGetSystem<AIDecisionSystem>(), task = world.getComponent<Task>(colonist)](EntityID tool) {
			return decisions == nullptr || task == nullptr ||
				   !ItemsClaimed{.index = &decisions->claimIndex(), .self = ClaimExclusion::of(*task)}.holderOf(tool).has_value();
		});
		const bool	waitsForHis = !setAside.empty() || ownToolToBeSetDown(world, colonist, toolType);
		const Kind* kind = kindOf(toolType);
		ways.has = !waitsForHis && (heldToolOf(world, colonist, *inventory, registry, toolType) != 0 || (kind != nullptr && !kind->carried.empty()));
		if (ways.has) {
			return ways;
		}
		static_cast<void>(anyPlaced(
			toolType, colonist, memory, waitsForHis, [&, reaches = inReachOf(world, colonist, reachMemory, standsIn[colonist])](uint32_t item, world::WorldPoint place, const PlaceKey& key) {
				if (std::ranges::any_of(setAside, [&](EntityID tool) { return restsAt(tool, item, key, colonist, memory); })) {
					return false;
				}
				// A storage container has a row for each kind of tool in it, and each owned one.
				if (std::ranges::find(ways.ways, place, &ToolWays::Way::position) == ways.ways.end() && reaches(item, place, key)) {
					ways.ways.push_back({.position = place, .meters = ways.from.has_value() ? metersApart(*ways.from, place) : 0.0F});
				}
				return false;
			}
		));
		return ways;
	}

	bool ObtainableTools::couldCut(uint32_t definition, EntityID colonist, const Memory& memory) {
		const ToolWays& ways = waysTo(toolToCut(registry.getDefinitionById(definition)), colonist, memory);
		if (ways.has || ways.ways.empty() || !ways.from.has_value()) {
			return ways.any();
		}
		const auto reaches = inReachOf(world, colonist, reachMemory, standsIn[colonist]);
		bool	   withOneInHand = false;
		for (const PlaceKey& key : memory.worldEntitiesOfDef(definition)) {
			const world::WorldPoint place = memory.getWorldEntity(key)->position;
			const bool				byWay = ways.metersTo(place) <= kWorkDistanceLimitMeters;
			if ((byWay || (!withOneInHand && metersApart(*ways.from, place) <= kWorkDistanceLimitMeters)) && reaches(definition, place, key)) {
				if (byWay) {
					return true;
				}
				withOneInHand = true;
			}
		}
		return !withOneInHand;
	}

	std::vector<EntityID> ObtainableTools::lostTools(const std::string& toolType, EntityID colonist, const Memory& memory) {
		std::vector<EntityID> tools = ownTools(world, colonist, toolType);
		std::erase_if(tools, [&, reaches = inReachOf(world, colonist, nullptr, standsIn[colonist])](EntityID tool) {
			if (carrierOf(world, tool) == colonist) {
				if (holdsItem(*world.getComponent<Inventory>(colonist), tool)) {
					return true;
				}
				const std::optional<ItemWhere> where = findItem(world, tool);
				return !where.has_value() || hasWayToPack(world, colonist, {.pack = where->holder, .where = findItem(world, where->holder)});
			}
			return isToBeSetDown(world, colonist, tool) ||
				   anyPlaced(toolType, colonist, memory, true, [&](uint32_t item, world::WorldPoint place, const PlaceKey& key) {
					   return restsAt(tool, item, key, colonist, memory) && reaches(item, place, key);
				   });
		});
		return tools;
	}

	bool ObtainableTools::restsAt(EntityID tool, uint32_t item, const PlaceKey& key, EntityID colonist, const Memory& memory) {
		if (const Kind* kind = kindOf(registry.getToolType(item)); kind != nullptr && std::ranges::any_of(kind->stored, [&](const Kind::Stored& stored) {
				return stored.uniqueItem == tool && stored.key == key;
			})) {
			return true;
		}
		const auto*			  actions = world.tryGetSystem<ActionSystem>();
		const LoosePileIndex* piles = actions != nullptr ? &actions->loosePiles() : nullptr;
		return (piles != nullptr && piles->holding(world, item, placeKeyCentre(key), tool) != kInvalidEntity) ||
			   (std::ranges::any_of(memory.ownToolPlaces, [&](const Memory::OwnToolPlace& each) { return each.tool == tool && each.place == key; }) &&
				looksForOwnToolAt(world, piles, colonist, memory, key));
	}

	template <typename Takes>
	bool ObtainableTools::anyPlaced(const std::string& toolType, EntityID colonist, const Memory& memory, bool ownOnly, const Takes& takes) {
		const Kind* kind = kindOf(toolType);
		if (kind != nullptr && std::ranges::any_of(kind->stored, [&](const Kind::Stored& stored) {
				return (stored.owner == colonist || (!ownOnly && stored.owner == kInvalidEntity)) && takes(stored.item, stored.position, stored.key);
			})) {
			return true;
		}
		return std::ranges::any_of(memory.definitionsWith(assets::CapabilityType::Carryable), [&](uint32_t item) {
			return registry.getToolType(item) == toolType && !itemIsTwoHand(registry, item) &&
				   std::ranges::any_of(memory.worldEntitiesOfDef(item), [&](const PlaceKey& key) {
					   return liesAt(key, colonist, memory, ownOnly) && takes(item, memory.getWorldEntity(key)->position, key);
				   });
		});
	}

	bool ObtainableTools::liesAt(const PlaceKey& key, EntityID colonist, const Memory& memory, bool ownOnly) {
		const auto*			  actions = world.tryGetSystem<ActionSystem>();
		const LoosePileIndex* piles = actions != nullptr ? &actions->loosePiles() : nullptr;
		const EntityID		  found = piles != nullptr ? piles->find(world, key.defNameId, placeKeyCentre(key), colonist) : kInvalidEntity;
		if (ownOnly) {
			return (found != kInvalidEntity && ownerOf(world, found) == colonist) || looksForOwnToolAt(world, piles, colonist, memory, key);
		}
		return found != kInvalidEntity || piles == nullptr || piles->any(world, key.defNameId, placeKeyCentre(key)) == kInvalidEntity;
	}

	ToolAccess ObtainableTools::accessOf(const std::string& toolType, EntityID colonist, const Memory* memory) {
		if (toolType.empty() || hasOwn(toolType, colonist)) {
			return ToolAccess::Own;
		}
		const auto* inventory = world.getComponent<Inventory>(colonist);
		if (memory == nullptr || inventory == nullptr) {
			return ToolAccess::None;
		}
		const Kind* kind = kindOf(toolType);
		const bool	waitsForHis = ownToolToBeSetDown(world, colonist, toolType);
		if ((waitsForHis || (heldToolOf(world, colonist, *inventory, registry, toolType) == 0 && (kind == nullptr || kind->carried.empty()))) &&
			!anyPlaced(toolType, colonist, *memory, waitsForHis, [](uint32_t, world::WorldPoint, const PlaceKey&) { return true; })) {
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
		const auto					   fits = [&](uint32_t item) { return canTakeTool(world, colonist, dressed.has_value() ? *dressed : inventory, item); };
		const Kind*					   kind = kindOf(toolType);
		return heldToolOf(world, colonist, inventory, registry, toolType) != 0 || (kind != nullptr && std::ranges::any_of(kind->carried, fits)) ||
			   anyPlaced(toolType, colonist, memory, false, [&fits](uint32_t item, world::WorldPoint, const PlaceKey&) { return fits(item); });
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
		if (const Kind* kind = kindOf(toolType); kind != nullptr && std::ranges::any_of(kind->stored, [&](const Kind::Stored& stored) {
				if (stored.owner != kInvalidEntity) {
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
		const auto keep = [&](const queries::KnownStorageContainer& stored) {
			if (!stored.packaged && !stored.nowhereToStand && stored.quantity > 0) {
				if (Kind* kind = itemIsTwoHand(registry, stored.item) ? nullptr : kindFor(stored.item); kind != nullptr) {
					kind->stored.push_back(
						{.storageContainer = stored.storageContainer,
						 .key = stored.key,
						 .position = stored.position,
						 .item = stored.item,
						 .uniqueItem = stored.uniqueItem,
						 .owner = stored.owner}
					);
				}
			}
		};
		std::ranges::for_each(stores, keep);
		std::vector<queries::KnownStorageContainer> given;
		listGivenTools(world, registry, kInvalidEntity, given);
		std::ranges::for_each(given, keep);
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
					if (Kind* kind = itemIsTwoHand(registry, item) ? nullptr : kindFor(item);
						kind != nullptr && std::ranges::find(kind->carried, item) == kind->carried.end()) {
						kind->carried.push_back(item);
					}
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
