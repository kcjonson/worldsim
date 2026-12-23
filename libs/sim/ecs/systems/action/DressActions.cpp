// The `<wear>` and `<undress>` rows: a garment goes on or comes off, and what came off goes where it goes. See
// /docs/technical/queries-and-chains.md (Changing clothes).

#include "../ActionSystem.h"

#include "../../ClothesChange.h"
#include "../../Ownership.h"
#include "../../StoreOrDrop.h"
#include "../../Wearing.h"
#include "../../WhereItGoes.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/Appearance.h"
#include "../../components/Colonist.h"
#include "../../components/Inventory.h"
#include "../../components/Task.h"

#include <assets/Entries.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <string>
#include <utility>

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
