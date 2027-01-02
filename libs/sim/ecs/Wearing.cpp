#include "Wearing.h"

#include "UniqueItems.h"
#include "World.h"
#include "components/Colonist.h"
#include "components/Inventory.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <algorithm>
#include <cassert>
#include <iterator>
#include <string>
#include <utility>

namespace ecs {

	namespace {
		const assets::GarmentDef* garmentDefOf(const std::string& defName) {
			const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinition(defName);
			return definition != nullptr ? definition->garment.get() : nullptr;
		}
	} // namespace

	std::vector<EntityID> wouldComeOff(const Inventory& inventory, const std::string& defName) {
		std::vector<EntityID>	  off;
		const assets::GarmentDef* garment = garmentDefOf(defName);
		for (const ItemStack& worn : inventory.worn) {
			const assets::GarmentDef* other = garmentDefOf(worn.defName);
			if (garment != nullptr && other != nullptr && assets::clashingPlace(*garment, *other).has_value()) {
				off.push_back(worn.uniqueItem);
			}
		}
		return off;
	}

	std::vector<Goods> putOn(World& world, EntityID colonist, Goods garment, const outfits::PutOnFor& putOnFor) {
		std::vector<Goods> off;
		auto*			   inventory = world.getComponent<Inventory>(colonist);
		if (inventory == nullptr || !world.hasComponent<Colonist>(colonist) || garment.uniqueItems().size() != 1 || garmentDefOf(garment.defName()) == nullptr) {
			off.push_back(std::move(garment));
			return off;
		}
		const EntityID item = garment.uniqueItems().front();
		garment.askedFor = false;
		setOwner(world, item, colonist);
		if (auto* thing = world.getComponent<UniqueItem>(item)) {
			thing->putOnFor = putOnFor;
		}
		for (const EntityID clashing : wouldComeOff(*inventory, garment.defName())) {
			off.push_back(takeOff(world, colonist, clashing));
		}
		[[maybe_unused]] const std::vector<ItemStack> left =
			assets::putOn(inventory->worn, stackFrom(garment, 1), [](const ItemStack& worn) { return garmentDefOf(worn.defName); });
		assert(left.empty() && "what clashes is off");
		return off;
	}

	Goods takeOff(World& world, EntityID colonist, EntityID garment) {
		auto* inventory = world.getComponent<Inventory>(colonist);
		if (inventory == nullptr) {
			return {};
		}
		const auto worn = std::ranges::find(inventory->worn, garment, &ItemStack::uniqueItem);
		if (worn == inventory->worn.end()) {
			return {};
		}
		Goods off = liftFrom(*worn, 1);
		inventory->worn.erase(worn);
		if (auto* thing = world.getComponent<UniqueItem>(garment)) {
			thing->putOnFor = {};
		}
		return off;
	}

	bool comesOffToSleep(const std::string& defName) {
		const assets::GarmentDef* garment = garmentDefOf(defName);
		return garment != nullptr && (garment->onBack || garment->armour);
	}

	void dressIn(World& world, EntityID colonist, const WornLooks& looks) {
		for (const WornLooks::Garment& look : looks.garments) {
			// Nothing comes off: no two garments of a look clash.
			for (Goods& unworn : putOn(world, colonist, makeGoods(world, look.defName, 1, look.material))) {
				spend(world, std::move(unworn));
			}
		}
	}

	WornLooks wornLooks(const World& world, const Inventory& inventory) {
		WornLooks looks;
		looks.garments.reserve(inventory.worn.size());
		for (const ItemStack& garment : inventory.worn) {
			const auto* item = world.getComponent<UniqueItem>(garment.uniqueItem);
			looks.garments.push_back({.defName = garment.defName, .material = item != nullptr ? item->material : std::string{}});
		}
		return looks;
	}

	std::vector<EntityID> wornItems(const Inventory& inventory) {
		std::vector<EntityID> garments;
		garments.reserve(inventory.worn.size());
		std::ranges::transform(inventory.worn, std::back_inserter(garments), &ItemStack::uniqueItem);
		return garments;
	}

	bool wearsExactly(const Inventory& inventory, std::span<const EntityID> garments) {
		return std::ranges::equal(inventory.worn, garments, {}, &ItemStack::uniqueItem);
	}

} // namespace ecs
