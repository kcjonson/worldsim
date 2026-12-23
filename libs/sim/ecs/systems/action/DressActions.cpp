// The `<wear>` and `<undress>` rows: a garment goes on or comes off, and what came off goes where it goes; packs and
// armour are laid by to sleep. See /docs/technical/queries-and-chains.md (Changing clothes).

#include "../ActionSystem.h"

#include "../../ClothesChange.h"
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
		if (!there || !world->hasComponent<Colonist>(actor.entity)) {
			LOG_DEBUG(Engine, "[Chain] Its garment is not %s him", puttingOn ? "his to put on, or not with" : "on");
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
		if (!holdsItem(actor.inventory, changed->item) || !mayTake(*world, actor.entity, changed->item)) {
			return false;
		}
		const ClothesStep* step = clothesStepFor(*world, actor.entity, ClothesStep::Kind::PutOn, changed->item);
		const std::string  putOnFor = step != nullptr ? step->putOnFor : std::string{};
		endClothesStep(*world, actor.entity, ClothesStep::Kind::PutOn, changed->item);
		for (Goods& off : putOn(*world, actor.entity, takeItem(actor.inventory, changed->item), putOnFor)) {
			settleTakenOff(actor, std::move(off));
		}
		return true;
	}

	bool ActionSystem::applyUndress(const Actor& actor, const Action& action) {
		const ChangedGarment* changed = action.changedGarment();
		if (changed == nullptr) {
			return refuseWithoutTarget(action, "undress");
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
			std::string putOnFor = thing.putOnFor;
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
			storeOrDrop(*world, std::move(off), actor.position, m_onDropResource);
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
		const EntityID	   item = garment.uniqueItems().front();
		const PutAwayPlace place = whereItGoes(*world, actor.entity, item, putAwayWithin(*world, *chainWiring.library, actor.entity));
		if (place.kind == PutAwayPlace::Kind::OnThem) {
			garment = actor.inventory.addItem(std::move(garment));
		} else if (place.kind == PutAwayPlace::Kind::Container) {
			garment = actor.inventory.addItem(actor.inventory.pickUp(std::move(garment)));
			if (garment.empty()) {
				fileAwayStep(*world, actor.entity, item);
			}
		}
		// Still his where it lands: what is somebody's goes in no storage by itself.
		storeOrDrop(*world, std::move(garment), actor.position, m_onDropResource);
	}

} // namespace ecs
