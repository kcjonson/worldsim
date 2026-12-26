#include "UniqueItems.h"

#include "ColonyClothing.h"
#include "ColonyMembership.h"
#include "LoosePileIndex.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Colonist.h"
#include "components/Communal.h"
#include "components/Inventory.h"
#include "components/LaidByPack.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "components/StorageConfiguration.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace ecs {

	namespace {
		std::vector<EntityID> ownedBy(const World& world, EntityID colonist) {
			std::vector<EntityID> owned;
			world.visitEach<Owner>([&](EntityID thing, const Owner& owner) {
				if (owner.colonist == colonist) {
					owned.push_back(thing);
				}
				return true;
			});
			return owned;
		}

		/// The bed `colonist` owns, standing or in its crate; kInvalidEntity with none.
		EntityID bedOf(const World& world, EntityID colonist) {
			const std::vector<EntityID> owned = ownedBy(world, colonist);
			const auto					bed = std::ranges::find_if(owned, [&world](EntityID thing) { return isBed(world, thing); });
			return bed != owned.end() ? *bed : kInvalidEntity;
		}

		std::string named(EntityID entity) {
			return std::to_string(static_cast<unsigned long long>(entity));
		}

		/// `colonist` knows the `defName` standing or lying at `placed`, seen or not, unless it is in its crate.
		/// Its place in his memory; none when he learns nothing.
		std::optional<PlaceKey> rememberPlaced(World& world, EntityID colonist, EntityID placed, const std::string& defName) {
			const auto* location = world.getComponent<Location>(placed);
			auto*		memory = world.getComponent<Memory>(colonist);
			if (memory == nullptr || location == nullptr || world.hasComponent<Packaged>(placed)) {
				return std::nullopt;
			}
			const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
			const std::uint32_t			 defNameId = registry.getDefNameId(defName);
			memory->rememberWorldEntity(location->point, defNameId, registry.getCapabilityMask(defNameId));
			return placeKey(location->point, defNameId);
		}

		void makeOwner(World& world, EntityID thing, Owner owner) {
			if (!world.isAlive(thing)) {
				return;
			}
			world.removeComponent<Communal>(thing);
			const auto* before = world.getComponent<Owner>(thing);
			if (before != nullptr ? *before == owner : owner.colonist == kInvalidEntity) {
				return;
			}
			world.removeComponent<Owner>(thing);
			if (owner.colonist != kInvalidEntity) {
				if (isBed(world, thing)) {
					if (const EntityID former = bedOf(world, owner.colonist); former != kInvalidEntity) {
						world.removeComponent<Owner>(former);
					}
				}
				world.addComponent<Owner>(thing, owner);
				rememberOwnBed(world, thing);
				rememberOwnTool(world, thing);
			}
			if (outfits::ColonyOutfits* colony = colonyOutfits(world)) {
				colony->ownerChanged(thing, owner.colonist);
			}
			garmentMoved(world, thing);
		}
	} // namespace

	EntityID ownedThing(const World& world, EntityID entity) {
		const auto* pile = world.getComponent<ResourceStack>(entity);
		return pile != nullptr ? pile->uniqueItem : entity;
	}

	EntityID ownerOf(const World& world, EntityID entity) {
		const auto* owner = world.getComponent<Owner>(ownedThing(world, entity));
		return owner != nullptr ? owner->colonist : kInvalidEntity;
	}

	void setOwner(World& world, EntityID entity, EntityID colonist) {
		const EntityID thing = ownedThing(world, entity);
		if (ownerOf(world, thing) != colonist || isCommunal(world, thing)) {
			makeOwner(world, thing, {.colonist = colonist});
		}
	}

	void giveTo(World& world, EntityID entity, EntityID colonist) {
		makeOwner(world, ownedThing(world, entity), {.colonist = colonist, .given = colonist != kInvalidEntity});
	}

	bool isBed(const World& world, EntityID entity) {
		const auto* appearance = world.getComponent<Appearance>(entity);
		const auto* definition = appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
		return definition != nullptr && definition->capabilities.sleepable.has_value();
	}

	bool isCommunal(const World& world, EntityID entity) { return world.hasComponent<Communal>(entity); }

	void setCommunal(World& world, EntityID bed) {
		if (!world.isAlive(bed) || !isBed(world, bed) || isCommunal(world, bed)) {
			return;
		}
		world.removeComponent<Owner>(bed);
		world.addComponent<Communal>(bed);
	}

	void ownBedSleptIn(World& world, EntityID colonist, EntityID bed) {
		if (isBed(world, bed) && !isCommunal(world, bed) && ownerOf(world, bed) == kInvalidEntity && isColonyMember(world, colonist) &&
			bedOf(world, colonist) == kInvalidEntity) {
			setOwner(world, bed, colonist);
		}
	}

	void rememberOwnBed(World& world, EntityID bed) {
		if (isBed(world, bed)) {
			rememberPlaced(world, ownerOf(world, bed), bed, world.getComponent<Appearance>(bed)->defName);
		}
	}

	void rememberOwnTool(World& world, EntityID tool) {
		const EntityID owner = ownerOf(world, tool);
		const auto*	   item = world.getComponent<UniqueItem>(tool);
		const auto*	   definition = item != nullptr ? assets::AssetRegistry::Get().getDefinition(item->defName) : nullptr;
		if (owner == kInvalidEntity || definition == nullptr || definition->toolType.empty()) {
			return;
		}
		const std::optional<ItemWhere> where = findItem(world, tool);
		if (!where.has_value()) {
			return;
		}
		const auto*				appearance = world.getComponent<Appearance>(where->holder);
		std::optional<PlaceKey> place;
		if (where->place == ItemPlace::Pile) {
			place = rememberPlaced(world, owner, where->holder, item->defName);
		} else if (appearance != nullptr && world.hasComponent<StorageConfiguration>(where->holder)) {
			place = rememberPlaced(world, owner, where->holder, appearance->defName);
		}
		if (place.has_value()) {
			world.getComponent<Memory>(owner)->rememberOwnTool(tool, *place);
		}
	}

	bool looksForOwnToolAt(const World& world, const LoosePileIndex* piles, EntityID colonist, const Memory& memory, PlaceKey place) {
		const bool his = std::ranges::any_of(memory.ownToolPlaces, [&](const Memory::OwnToolPlace& each) {
			return each.place == place && ownerOf(world, each.tool) == colonist;
		});
		return his && (piles == nullptr || piles->any(world, place.defNameId, placeKeyCentre(place)) == kInvalidEntity);
	}

	uint32_t knownOwnTools(const World& world, EntityID colonist, const Memory& memory, std::string_view toolType) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		return static_cast<uint32_t>(std::ranges::count_if(memory.ownToolPlaces, [&](const Memory::OwnToolPlace& each) {
			const auto* item = world.getComponent<UniqueItem>(each.tool);
			return item != nullptr && ownerOf(world, each.tool) == colonist && registry.getToolType(registry.getDefNameId(item->defName)) == toolType;
		}));
	}

	const Inventory* goodsAt(const World& world, EntityID place) {
		if (!world.isAlive(place)) {
			return nullptr;
		}
		if (const auto* inventory = world.getComponent<Inventory>(place)) {
			return inventory;
		}
		const auto* laidBy = world.getComponent<LaidByPack>(ownedThing(world, place));
		return laidBy != nullptr ? &laidBy->goods : nullptr;
	}

	Inventory* goodsAt(World& world, EntityID place) {
		return const_cast<Inventory*>(goodsAt(std::as_const(world), place));
	}

	void readThingsOn(const World& world, EntityID colonist, std::vector<EntityID>& things) {
		things.clear();
		const auto* inventory = world.getComponent<Inventory>(colonist);
		if (inventory == nullptr) {
			return;
		}
		forEachStackIn(colonist, *inventory, [&things](const PlacedStack& stack) {
			if (stack.uniqueItem != kInvalidEntity) {
				things.push_back(stack.uniqueItem);
			}
		});
		if (inventory->carryingPackagedEntity.has_value()) {
			things.push_back(static_cast<EntityID>(*inventory->carryingPackagedEntity));
		}
	}

	void shareLeftBehind(World& world, EntityID colonist) {
		std::vector<EntityID> onThem;
		readThingsOn(world, colonist, onThem);
		// A crate in their arms is set down as they turn to go.
		if (const auto* inventory = world.getComponent<Inventory>(colonist); inventory != nullptr && inventory->carryingPackagedEntity.has_value()) {
			std::erase(onThem, static_cast<EntityID>(*inventory->carryingPackagedEntity));
		}
		for (const EntityID thing : ownedBy(world, colonist)) {
			if (std::ranges::find(onThem, thing) == onThem.end()) {
				world.removeComponent<Owner>(thing);
				garmentMoved(world, thing);
			}
		}
	}

	void followDestroyedHoldersAndOwners(World& world) {
		world.addDestroyObserver([&world](EntityID holder) {
			if (world.hasComponent<Colonist>(holder)) {
				for (const EntityID thing : ownedBy(world, holder)) {
					world.removeComponent<Owner>(thing);
					garmentMoved(world, thing);
				}
			}
			std::vector<EntityID> held;
			const auto			  hold = [&held](EntityID item) {
				   if (item != kInvalidEntity) {
					   held.push_back(item);
				   }
			};
			if (const auto* inventory = world.getComponent<Inventory>(holder)) {
				forEachStackIn(holder, *inventory, [&hold](const PlacedStack& stack) { hold(stack.uniqueItem); });
			}
			if (const auto* pile = world.getComponent<ResourceStack>(holder)) {
				hold(pile->uniqueItem);
			}
			if (const auto* laidBy = world.getComponent<LaidByPack>(holder)) {
				std::ranges::for_each(laidBy->goods.items, hold, &ItemStack::uniqueItem);
			}
			for (const EntityID item : held) {
				world.destroyEntity(item);
			}
		});
	}

	const char* itemPlaceName(ItemPlace place) {
		switch (place) {
			case ItemPlace::LeftHand:
				return "left hand";
			case ItemPlace::RightHand:
				return "right hand";
			case ItemPlace::BothHands:
				return "both hands";
			case ItemPlace::Belt:
				return "belt";
			case ItemPlace::Worn:
				return "worn";
			case ItemPlace::Pack:
				return "pack";
			case ItemPlace::Pile:
				return "pile";
		}
		return "";
	}

	void forEachStackIn(EntityID holder, const Inventory& inventory, const std::function<void(const PlacedStack&)>& visit) {
		const auto show = [&](ItemPlace place, const ItemStack& stack) {
			visit({.holder = holder, .place = place, .defName = stack.defName, .quantity = stack.quantity, .uniqueItem = stack.uniqueItem});
		};
		if (!inventory.carryingPackagedEntity.has_value()) {
			const std::optional<ItemStack>& left = inventory.leftHand;
			const std::optional<ItemStack>& right = inventory.rightHand;
			if (inventory.handsHoldOneItem()) {
				show(ItemPlace::BothHands, *left);
			} else {
				if (left.has_value()) {
					show(ItemPlace::LeftHand, *left);
				}
				if (right.has_value()) {
					show(ItemPlace::RightHand, *right);
				}
			}
		}
		for (const std::optional<ItemStack>& slot : inventory.belt) {
			if (slot.has_value()) {
				show(ItemPlace::Belt, *slot);
			}
		}
		for (const ItemStack& garment : inventory.worn) {
			show(ItemPlace::Worn, garment);
		}
		for (const ItemStack& stack : inventory.items) {
			show(ItemPlace::Pack, stack);
		}
	}

	void forEachPlacedStack(const World& world, const std::function<void(const PlacedStack&)>& visit) {
		world.visitEach<Inventory>([&](EntityID holder, const Inventory& inventory) {
			forEachStackIn(holder, inventory, visit);
			return true;
		});
		static const std::string kUnnamed;
		world.visitEach<ResourceStack>([&](EntityID pile, const ResourceStack& stack) {
			if (stack.quantity > 0 || stack.uniqueItem != kInvalidEntity) {
				const auto* appearance = world.getComponent<Appearance>(pile);
				visit({.holder = pile,
					   .place = ItemPlace::Pile,
					   .defName = appearance != nullptr ? appearance->defName : kUnnamed,
					   .quantity = stack.quantity,
					   .uniqueItem = stack.uniqueItem});
			}
			return true;
		});
		world.visitEach<LaidByPack>([&](EntityID pack, const LaidByPack& laidBy) {
			forEachStackIn(pack, laidBy.goods, visit);
			return true;
		});
	}

	std::optional<ItemWhere> findItem(const World& world, EntityID item) {
		std::optional<ItemWhere> where;
		if (item == kInvalidEntity) {
			return where;
		}
		forEachPlacedStack(world, [&](const PlacedStack& stack) {
			if (stack.uniqueItem == item) {
				where = ItemWhere{.holder = stack.holder, .place = stack.place};
			}
		});
		return where;
	}

	std::vector<std::string> uniqueItemFaults(const World& world, std::span<const EntityID> onTheirWay) {
		std::vector<std::string>		faults;
		std::map<EntityID, std::uint32_t> placesOf; // an item with none is here too, at 0
		world.visitEach<UniqueItem>([&placesOf](EntityID item, const UniqueItem&) {
			placesOf.emplace(item, 0U);
			return true;
		});
		for (const EntityID item : onTheirWay) {
			++placesOf[item];
		}

		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::map<EntityID, std::vector<const assets::AssetDefinition*>> wornBy;
		forEachPlacedStack(world, [&](const PlacedStack& stack) {
			const std::string where = stack.defName + " in " + named(stack.holder) + "'s " + itemPlaceName(stack.place);
			const auto*		  definition = registry.getDefinition(stack.defName);
			if (stack.place == ItemPlace::Worn) {
				if (definition == nullptr || definition->garment == nullptr) {
					faults.push_back(stack.defName + " is worn by " + named(stack.holder) + " and is no garment");
				} else {
					std::vector<const assets::AssetDefinition*>& worn = wornBy[stack.holder];
					for (const assets::AssetDefinition* other : worn) {
						if (assets::clashingPlace(*other->garment, *definition->garment).has_value()) {
							faults.push_back(other->defName + " and " + stack.defName + " clash, and " + named(stack.holder) + " wears both");
						}
					}
					worn.push_back(definition);
				}
			}
			const bool		  unique = definition != nullptr && definition->isUniqueItem();
			if (stack.uniqueItem != kInvalidEntity) {
				++placesOf[stack.uniqueItem];
			}
			if (!unique) {
				if (stack.uniqueItem != kInvalidEntity) {
					faults.push_back(where + " is counted and has item id " + named(stack.uniqueItem));
				}
				return;
			}
			if (stack.quantity != 1) {
				faults.push_back(where + " is a unique item with quantity " + std::to_string(stack.quantity));
			}
			if (stack.uniqueItem == kInvalidEntity) {
				faults.push_back(where + " is a unique item with no id");
			} else if (const auto* item = world.getComponent<UniqueItem>(stack.uniqueItem); item != nullptr && item->defName != stack.defName) {
				faults.push_back(where + " has the id of a " + item->defName + ", " + named(stack.uniqueItem));
			}
		});

		for (const auto& [item, places] : placesOf) {
			const auto* data = world.getComponent<UniqueItem>(item);
			if (data == nullptr) {
				faults.push_back("item " + named(item) + " is gone, and " + std::to_string(places) + " places still hold it");
			} else if (places != 1) {
				faults.push_back(data->defName + " " + named(item) + " is in " + std::to_string(places) + " places");
			}
		}
		return faults;
	}

} // namespace ecs
