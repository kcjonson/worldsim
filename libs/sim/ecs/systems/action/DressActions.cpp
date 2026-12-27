// The `<wear>` and `<undress>` rows: a garment goes on or comes off, and what came off goes where it goes; packs and
// armour are laid by to sleep. See /docs/technical/queries-and-chains.md (Changing clothes).

#include "../ActionSystem.h"

#include "../../ClothesChange.h"
#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../StoreOrDrop.h"
#include "../../UniqueItems.h"
#include "../../Wearing.h"
#include "../../WhereItGoes.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Colonist.h"
#include "../../components/Inventory.h"
#include "../../components/LaidByPack.h"
#include "../../components/Location.h"
#include "../../components/Task.h"
#include "../../components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/figure/FigureDef.h>
#include <assets/figure/FigureGarments.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		[[nodiscard]] bool hasOn(const Inventory& inventory, EntityID item) {
			return std::ranges::find(inventory.worn, item, &ItemStack::uniqueItem) != inventory.worn.end();
		}

		/// How far `creature` takes what came off, by its behavior's `<changeClothes>`; 0 for one that never changes.
		[[nodiscard]] float putAwayWithin(const World& world, const assets::EntryLibrary& library, EntityID creature) {
			const auto* appearance = world.getComponent<Appearance>(creature);
			const auto* entry = appearance != nullptr ? library.findCreature(appearance->defName) : nullptr;
			const auto* row = entry != nullptr ? assets::changeClothesOf(library, *entry) : nullptr;
			return row != nullptr ? row->putAwayWithin : 0.0F;
		}
	} // namespace

	ActionSystem::DoStart
	ActionSystem::buildChangeOfClothes(const ChainActor& actor, const ChainTarget& target, bool puttingOn, Action& started) {
		const EntityID item = target.uniqueItem;
		const bool	   there = puttingOn ? holdsItem(actor.inventory, item) && mayTake(*world, actor.entity, item) : hasOn(actor.inventory, item);
		// The step may have been taken back while he walked: what he is no longer told to do he does not begin.
		const bool told = clothesStepFor(*world, actor.entity, puttingOn ? ClothesStep::Kind::PutOn : ClothesStep::Kind::TakeOff, item) != nullptr;
		if (!there || !told || !world->hasComponent<Colonist>(actor.entity)) {
			LOG_DEBUG(Engine, "[Chain] Its garment is not %s him, or he is no longer told to change it", puttingOn ? "his to put on, or not with" : "on");
			return DoStart::Refused;
		}
		started.targetPosition = actor.position;
		started.rowTarget = ChangedGarment{item};
		return DoStart::Started;
	}

	bool ActionSystem::applyWear(const Actor& actor, const Action& action) {
		const ChangedGarment* changed = action.changedGarment();
		if (changed == nullptr) {
			return refuseWithoutTarget(action, "wear");
		}
		const ClothesStep* step = clothesStepFor(*world, actor.entity, ClothesStep::Kind::PutOn, changed->item);
		if (step == nullptr || !holdsItem(actor.inventory, changed->item) || !mayTake(*world, actor.entity, changed->item)) {
			return false;
		}
		const outfits::PutOnFor putOnFor = step->putOnFor;
		endClothesStep(*world, actor.entity, ClothesStep::Kind::PutOn, changed->item);
		for (Goods& off : putOn(*world, actor.entity, takeItem(actor.inventory, changed->item), putOnFor)) {
			settleTakenOff(actor, std::move(off));
		}
		putAwayWhatItReplaces(actor, changed->item);
		return true;
	}

	void ActionSystem::putAwayWhatItReplaces(const Actor& actor, EntityID garment) {
		const auto garmentOf = [this](EntityID item) { return assets::AssetRegistry::Get().getDefinition(world->getComponent<UniqueItem>(item)->defName)->garment.get(); };
		std::vector<EntityID> replaced;
		forEachStackIn(actor.entity, actor.inventory, [&](const PlacedStack& stack) {
			if (stack.place == ItemPlace::Worn || stack.uniqueItem == kInvalidEntity || ownerOf(*world, stack.uniqueItem) != actor.entity) {
				return;
			}
			const assets::GarmentDef* spare = garmentOf(stack.uniqueItem);
			if (spare != nullptr && assets::clashingPlace(*spare, *garmentOf(garment)).has_value() &&
				clothesStepFor(*world, actor.entity, ClothesStep::Kind::PutOn, stack.uniqueItem) == nullptr) {
				replaced.push_back(stack.uniqueItem);
			}
		});
		for (const EntityID item : replaced) {
			fileAwayStep(*world, actor.entity, item);
		}
	}

	void ActionSystem::makeRoomForGarment(const ChainActor& actor, EntityID garment) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (roomForTool(actor.inventory, registry, registry.getDefNameId(world->getComponent<UniqueItem>(garment)->defName))) {
			return;
		}
		for (const ClothesStep::Kind kind : {ClothesStep::Kind::PutOn, ClothesStep::Kind::PutAway}) {
			if (clothesStepFor(*world, actor.entity, kind, garment) == nullptr) {
				continue;
			}
			// A spare goes for good: he has no use for it to pick it up again.
			if (partWithSpareTool(*world, actor.entity, actor.position, m_onDropResource)) {
				return;
			}
			if (const EntityID thing = thingToSetDown(*world, actor.entity); thing != kInvalidEntity) {
				LOG_INFO(
					Engine, "[Action] Entity %llu sets down %s to have a hand for a garment", static_cast<unsigned long long>(actor.entity),
					world->getComponent<UniqueItem>(thing)->defName.c_str()
				);
				fileTakeBackStep(*world, actor.entity, thing, kind, garment);
				storeOrDrop(*world, takeItem(actor.inventory, thing), actor.position, m_onDropResource);
			} else if (const auto slot = slotToMakeWay(actor.inventory, registry)) {
				storeOrDrop(*world, actor.inventory.takeFromSlot(*slot, actor.inventory.items[*slot].quantity), actor.position, m_onDropResource);
			}
			return;
		}
	}

	bool ActionSystem::applyUndress(const Actor& actor, const Action& action) {
		const ChangedGarment* changed = action.changedGarment();
		if (changed == nullptr) {
			return refuseWithoutTarget(action, "undress");
		}
		if (clothesStepFor(*world, actor.entity, ClothesStep::Kind::TakeOff, changed->item) == nullptr) {
			return false;
		}
		endClothesStep(*world, actor.entity, ClothesStep::Kind::TakeOff, changed->item);
		Goods off = takeOff(*world, actor.entity, changed->item);
		if (off.empty()) {
			return false;
		}
		settleTakenOff(actor, std::move(off));
		return true;
	}

	void ActionSystem::layGearBy(const Actor& actor) {
		const Task* task = world->getComponent<Task>(actor.entity);
		const std::string* cargo = task != nullptr && task->suspended.has_value()
									   ? &assets::AssetRegistry::Get().getDefName(task->suspended->itemDefNameId)
									   : nullptr;
		// The pack, outermost, is laid by last and so goes back on first.
		for (const EntityID item : wornItems(actor.inventory)) {
			const UniqueItem& thing = *world->getComponent<UniqueItem>(item);
			if (!comesOffToSleep(thing.defName)) {
				continue;
			}
			outfits::PutOnFor putOnFor = thing.putOnFor;
			const bool	pack = assets::AssetRegistry::Get().getDefinition(thing.defName)->garment->onBack;
			Goods		off = takeOff(*world, actor.entity, item);
			// One given to somebody else while it was on goes to them, empty, and doesn't go back on.
			if (mayTake(*world, actor.entity, item)) {
				// A pack that is nobody's is anybody's to take, so what he has in it stays on him.
				if (pack && ownerOf(*world, item) == actor.entity) {
					std::vector<ItemStack>& items = actor.inventory.items;
					const auto				stays = std::stable_partition(items.begin(), items.end(), [cargo](const ItemStack& stack) {
						 return cargo != nullptr && stack.uniqueItem == kInvalidEntity && stack.defName == *cargo;
					 });
					if (stays != items.end()) {
						LaidByPack laidBy{.colonist = actor.entity};
						laidBy.goods.maxCapacity = actor.inventory.maxCapacity;
						laidBy.goods.items.assign(std::make_move_iterator(stays), std::make_move_iterator(items.end()));
						world->addComponent<LaidByPack>(item, std::move(laidBy));
						items.erase(stays, items.end());
					}
				}
				fileLaidByStep(*world, actor.entity, item, std::move(putOnFor));
			}
			storeOrDrop(*world, std::move(off), actor.position, m_onLayGearBy);
		}
	}

	void ActionSystem::settleLaidByPacks() {
		std::vector<EntityID> packs;
		world->visitEach<LaidByPack>([&packs](EntityID pack, const LaidByPack&) {
			packs.push_back(pack);
			return true;
		});
		for (const EntityID pack : packs) {
			const EntityID colonist = world->getComponent<LaidByPack>(pack)->colonist;
			auto*		   inventory = world->getComponent<Inventory>(colonist);
			const bool	   theirs = inventory != nullptr && ownerOf(*world, pack) == colonist;
			const bool	   on = theirs && hasOn(*inventory, pack);
			if (theirs && !on) {
				continue;
			}
			// Looked for only when it has something to give back; between two places, it waits for the next tick.
			const std::optional<ItemWhere> where = on ? ItemWhere{.holder = colonist} : findItem(*world, pack);
			const auto*					   at = where.has_value() ? world->getComponent<Location>(where->holder) : nullptr;
			if (at == nullptr) {
				continue;
			}
			const world::WorldPoint point = at->point;
			std::vector<ItemStack>	items = std::move(world->getComponent<LaidByPack>(pack)->goods.items);
			world->removeComponent<LaidByPack>(pack);
			for (ItemStack& stack : items) {
				Goods goods = liftFrom(stack, stack.quantity);
				if (on) {
					goods = inventory->addItem(std::move(goods));
				}
				storeOrDrop(*world, std::move(goods), point, m_onDropResource);
			}
		}
	}

	void ActionSystem::settleTakenOff(const Actor& actor, Goods garment) {
		const EntityID item = garment.uniqueItems().front();
		// One given to somebody else while it was on lies here for them.
		if (!mayTake(*world, actor.entity, item)) {
			storeOrDrop(*world, std::move(garment), actor.position, m_onDropResource);
			return;
		}
		const PutAwayPlace place = whereItGoes(*world, actor.entity, item, putAwayWithin(*world, *chainWiring.library, actor.entity));
		if (place.kind == PutAwayPlace::Kind::OnThem) {
			garment = actor.inventory.addItem(std::move(garment));
		} else if (place.kind == PutAwayPlace::Kind::Container) {
			// With no room on him it waits beside him: he picks it up to carry it there (makeRoomForGarment).
			garment = actor.inventory.addItem(actor.inventory.pickUp(std::move(garment)));
			fileAwayStep(*world, actor.entity, item);
		}
		// Still his where it lands, in storage at hand or on the ground until somebody hauls it.
		storeOrDrop(*world, std::move(garment), actor.position, m_onDropResource);
	}

} // namespace ecs
