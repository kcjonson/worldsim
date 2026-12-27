#include "Ownership.h"

#include "ClothesChange.h"
#include "ColonyMembership.h"
#include "InventoryMass.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Action.h"
#include "components/Inventory.h"
#include "components/LaidByPack.h"
#include "components/Memory.h"
#include "components/Owner.h"
#include "components/Task.h"
#include "components/UniqueItem.h"

#include <assets/AssetDefinition.h>
#include <assets/AssetRegistry.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <optional>
#include <span>
#include <vector>

namespace ecs {

	namespace {
		/// What a take of `defName` by name may have: a shared stack nobody else has claimed by its id.
		[[nodiscard]] auto freeByName(const World& world, const std::string& defName, const ItemsClaimed& claimed) {
			return [&world, &defName, &claimed](const ItemStack& stack) {
				return stack.defName == defName && mayTake(world, kInvalidEntity, stack.uniqueItem) && !claimed.holderOf(stack.uniqueItem).has_value();
			};
		}

		/// The tool type of the unique item `item`; empty for anything else.
		[[nodiscard]] std::string toolTypeOf(const World& world, EntityID item) {
			const auto*					 thing = world.getComponent<UniqueItem>(item);
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			return thing != nullptr ? registry.getToolType(registry.getDefNameId(thing->defName)) : std::string{};
		}

		/// Call visit(EntityID) for each one-hand tool of `toolType` that `colonist` owns, until it returns false.
		template <typename Visit>
		void forEachOwnTool(const World& world, EntityID colonist, std::string_view toolType, const Visit& visit) {
			world.visitEach<Owner>([&](EntityID thing, const Owner& owner) {
				const bool his = owner.colonist == colonist && toolTypeOf(world, thing) == toolType &&
								 !itemIsTwoHand(assets::AssetRegistry::Get(), world.getComponent<UniqueItem>(thing)->defName);
				return !his || visit(thing);
			});
		}
	} // namespace

	bool canHaveOwner(const assets::AssetDefinition* definition) {
		return definition != nullptr && (definition->garment != nullptr || !definition->toolType.empty() ||
										 definition->capabilities.sleepable.has_value() || definition->capabilities.storage.has_value());
	}

	std::optional<ClaimHolder> ItemsClaimed::holderOf(EntityID item) const {
		return index != nullptr && item != kInvalidEntity ? index->useHolder(ClaimTarget::entity(item), self) : std::nullopt;
	}

	bool mayTake(const World& world, EntityID colonist, EntityID item) {
		if (item == kInvalidEntity) {
			return true;
		}
		const EntityID owner = ownerOf(world, item);
		return owner == kInvalidEntity || owner == colonist;
	}

	uint32_t sharedQuantity(const World& world, const Inventory& inventory, const std::string& defName, const ItemsClaimed& claimed) {
		const auto free = freeByName(world, defName, claimed);
		uint64_t   total = unitsInHands(inventory, free);
		for (const ItemStack& stack : inventory.items) {
			total += free(stack) ? stack.quantity : 0U;
		}
		return static_cast<uint32_t>(std::min<uint64_t>(total, UINT32_MAX));
	}

	Goods removeShared(const World& world, Inventory& inventory, const std::string& defName, uint32_t quantity, const ItemsClaimed& claimed) {
		const auto free = freeByName(world, defName, claimed);
		Goods	   removed;
		// From the back, so erasing an emptied slot doesn't disturb the walk.
		for (size_t slot = inventory.items.size(); slot-- > 0 && removed.quantity() < quantity;) {
			if (free(inventory.items[slot])) {
				removed.join(inventory.takeFromSlot(slot, quantity - removed.quantity()));
			}
		}
		removed.join(takeFromHands(inventory, quantity - removed.quantity(), free));
		return removed;
	}

	bool holdsItem(const Inventory& inventory, EntityID item) {
		const auto isIt = [item](const std::optional<ItemStack>& slot) { return slot.has_value() && slot->uniqueItem == item; };
		return item != kInvalidEntity && (isIt(inventory.leftHand) || isIt(inventory.rightHand) || std::ranges::any_of(inventory.belt, isIt) ||
										  std::ranges::find(inventory.items, item, &ItemStack::uniqueItem) != inventory.items.end());
	}

	Goods takeItem(Inventory& inventory, EntityID item) {
		if (item == kInvalidEntity) {
			return {};
		}
		for (size_t slot = 0; slot < inventory.items.size(); ++slot) {
			if (inventory.items[slot].uniqueItem == item) {
				return inventory.takeFromSlot(slot, 1);
			}
		}
		for (std::optional<ItemStack>& slot : inventory.belt) {
			if (slot.has_value() && slot->uniqueItem == item) {
				return liftFrom(slot, 1);
			}
		}
		return takeFromHands(inventory, 1, [item](const ItemStack& stack) { return stack.uniqueItem == item; });
	}

	bool ownsTool(const World& world, EntityID colonist, std::string_view toolType) {
		bool ownsOne = false;
		forEachOwnTool(world, colonist, toolType, [&ownsOne](EntityID) {
			ownsOne = true;
			return false;
		});
		return ownsOne;
	}

	std::vector<EntityID> ownTools(const World& world, EntityID colonist, std::string_view toolType) {
		std::vector<EntityID> his;
		forEachOwnTool(world, colonist, toolType, [&his](EntityID tool) {
			his.push_back(tool);
			return true;
		});
		return his;
	}

	EntityID toolToPartWith(const World& world, EntityID colonist, const Inventory& inventory, EntityID lifted) {
		const auto*				 task = world.getComponent<Task>(colonist);
		const EntityID			 hauled = task != nullptr && task->chain.active() ? task->chain.goal.uniqueItem : kInvalidEntity;
		struct Tool {
			EntityID	item = kInvalidEntity;
			std::string type;
			bool		given = false;
			bool		inHand = false;
		};
		const auto isGiven = [&world](EntityID item) {
			const auto* owner = world.getComponent<Owner>(item);
			return owner != nullptr && owner->given;
		};
		std::vector<Tool> tools{{.item = lifted, .type = toolTypeOf(world, lifted), .given = isGiven(lifted), .inHand = true}};
		forEachStackIn(colonist, inventory, [&](const PlacedStack& stack) {
			const EntityID item = stack.uniqueItem;
			std::string	   toolType = toolTypeOf(world, item);
			if (toolType.empty() || item == hauled || ownerOf(world, item) != colonist ||
				itemIsTwoHand(assets::AssetRegistry::Get(), stack.defName) ||
				isInClothesSteps(world, colonist, item)) {
				return;
			}
			const bool inHand = stack.place == ItemPlace::LeftHand || stack.place == ItemPlace::RightHand;
			tools.push_back({.item = item, .type = std::move(toolType), .given = isGiven(item), .inHand = inHand});
		});
		const auto isAtWork = [&](const Tool& tool) {
			const auto	workedWithLast = [lifted](const Tool& each) { return std::pair(each.item != lifted, !each.given); };
			const Tool* used = nullptr;
			for (const Tool& each : tools) {
				if (each.inHand && each.type == tool.type && (used == nullptr || workedWithLast(each) < workedWithLast(*used))) {
					used = &each;
				}
			}
			return used == &tool;
		};
		const auto spare = std::find_if(tools.rbegin(), tools.rend(), [&](const Tool& tool) {
			return tool.item != lifted && !tool.given && std::ranges::count(tools, tool.type, &Tool::type) > 1 && !isAtWork(tool);
		});
		return spare != tools.rend() ? spare->item : kInvalidEntity;
	}

	bool canTakeTool(const World& world, EntityID colonist, const Inventory& inventory, uint32_t item) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		return roomForTool(inventory, registry, item) || (!itemIsTwoHand(registry, registry.getDefName(item)) &&
														  toolToPartWith(world, colonist, inventory) != kInvalidEntity);
	}

	EntityID carrierOf(const World& world, EntityID tool) {
		EntityID carrier = kInvalidEntity;
		world.visitEach<Inventory>([&](EntityID holder, const Inventory& inventory) {
			carrier = world.hasComponent<Task>(holder) && holdsItem(inventory, tool) ? holder : kInvalidEntity;
			return carrier == kInvalidEntity;
		});
		if (carrier == kInvalidEntity) {
			world.visitEach<LaidByPack>([&](EntityID, const LaidByPack& pack) {
				carrier = world.isAlive(pack.colonist) && holdsItem(pack.goods, tool) ? pack.colonist : kInvalidEntity;
				return carrier == kInvalidEntity;
			});
		}
		return carrier;
	}

	bool isMovingThing(const World& world, EntityID mover, EntityID item) {
		const auto* task = world.getComponent<Task>(mover);
		if (task == nullptr || !task->chain.active() || item == kInvalidEntity) {
			return false;
		}
		const ChainProgress& doing = task->chain;
		return (doing.carriesOff && doing.takenUniqueItem == item) || (doing.entryKind == ChainEntryKind::Work && doing.goal.uniqueItem == item);
	}

	EntityID holderToTakeFrom(const World& world, EntityID colonist, EntityID tool) {
		const auto* owner = world.getComponent<Owner>(tool);
		if (owner == nullptr || !owner->given || owner->colonist != colonist) {
			return kInvalidEntity;
		}
		const EntityID carrier = carrierOf(world, tool);
		const auto*	   action = world.getComponent<Action>(carrier);
		if (carrier == colonist || action == nullptr || !action->isActive() || !isColonyMember(world, carrier)) {
			return kInvalidEntity;
		}
		if (isMovingThing(world, carrier, tool)) {
			return kInvalidEntity;
		}
		if (holdsItem(*world.getComponent<Inventory>(carrier), tool)) {
			return carrier;
		}
		const std::optional<ItemWhere> pack = findItem(world, tool);
		const std::optional<ItemWhere> where = pack.has_value() ? findItem(world, pack->holder) : std::nullopt;
		return where.has_value() && where->place == ItemPlace::Pile ? where->holder : kInvalidEntity;
	}

	bool isToBeSetDown(const World& world, EntityID colonist, EntityID tool) {
		if (const EntityID carrier = carrierOf(world, tool); carrier != kInvalidEntity) {
			return carrier != colonist && holderToTakeFrom(world, colonist, tool) == kInvalidEntity;
		}
		const auto* memory = world.getComponent<Memory>(colonist);
		return memory != nullptr && std::ranges::find(memory->ownToolPlaces, tool, &Memory::OwnToolPlace::tool) == memory->ownToolPlaces.end() &&
			   !findItem(world, tool).has_value();
	}

	bool ownToolToBeSetDown(const World& world, EntityID colonist, std::string_view toolType) {
		return std::ranges::any_of(ownTools(world, colonist, toolType), [&](EntityID tool) { return isToBeSetDown(world, colonist, tool); });
	}

	void ownToolEquipped(World& world, EntityID colonist, EntityID item, std::span<const EntityID> givenUpOn) {
		const std::string toolType = toolTypeOf(world, item);
		if (toolType.empty() || !mayTake(world, colonist, item) || !isColonyMember(world, colonist)) {
			return;
		}
		const std::vector<EntityID> his = ownTools(world, colonist, toolType);
		const auto					lost = [&](EntityID tool) { return tool != item && std::ranges::find(givenUpOn, tool) != givenUpOn.end(); };
		if (ownerOf(world, item) == kInvalidEntity && !std::ranges::all_of(his, lost)) {
			return;
		}
		for (const EntityID old : his) {
			if (lost(old)) {
				letGoFor(world, old, item);
			}
		}
		setOwner(world, item, colonist);
	}

	void letGoFor(World& world, EntityID old, EntityID better) {
		LOG_INFO(
			Engine, "[AI] Entity %llu lets go of item %llu for item %llu", static_cast<unsigned long long>(ownerOf(world, old)),
			static_cast<unsigned long long>(old), static_cast<unsigned long long>(better)
		);
		setOwner(world, old, kInvalidEntity);
	}

	bool anyOwned(const World& world, const Goods& goods) {
		return std::ranges::any_of(goods.uniqueItems(), [&world](EntityID item) { return ownerOf(world, item) != kInvalidEntity; });
	}

} // namespace ecs
