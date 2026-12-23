#include "Wearing.h"

#include "UniqueItems.h"
#include "World.h"
#include "components/GarmentColors.h"
#include "components/Inventory.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <algorithm>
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

	std::vector<Goods> putOn(World& world, EntityID colonist, Goods garment) {
		std::vector<Goods> off;
		auto*			   inventory = world.getComponent<Inventory>(colonist);
		if (inventory == nullptr || garment.uniqueItems().size() != 1 || garmentDefOf(garment.defName()) == nullptr) {
			off.push_back(std::move(garment));
			return off;
		}
		setOwner(world, garment.uniqueItems().front(), colonist);
		for (ItemStack& clashing :
			 assets::putOn(inventory->worn, stackFrom(garment, 1), [](const ItemStack& worn) { return garmentDefOf(worn.defName); })) {
			off.push_back(liftFrom(clashing, 1));
		}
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
		return off;
	}

	void dressIn(World& world, EntityID colonist, const Worn& looks) {
		for (const Worn::Garment& look : looks.garments) {
			Goods garment = makeGoods(world, look.defName, 1);
			for (const EntityID item : garment.uniqueItems()) {
				world.addComponent<GarmentColors>(item, GarmentColors{look.colors});
			}
			// Nothing comes off: no two garments of a look clash.
			for (Goods& unworn : putOn(world, colonist, std::move(garment))) {
				spend(world, std::move(unworn));
			}
		}
	}

	std::vector<cedar::Color> garmentColors(const World& world, EntityID garment) {
		if (const auto* own = world.getComponent<GarmentColors>(garment)) {
			return own->colors;
		}
		std::vector<cedar::Color> colors;
		const auto*				  item = world.getComponent<UniqueItem>(garment);
		if (const assets::GarmentDef* def = item != nullptr ? garmentDefOf(item->defName) : nullptr) {
			std::ranges::transform(def->colors, std::back_inserter(colors), &assets::GarmentColorDef::value);
		}
		return colors;
	}

	Worn wornLooks(const World& world, const Inventory& inventory) {
		Worn looks;
		looks.garments.reserve(inventory.worn.size());
		for (const ItemStack& garment : inventory.worn) {
			looks.garments.push_back({.defName = garment.defName, .colors = garmentColors(world, garment.uniqueItem)});
		}
		return looks;
	}

	std::vector<EntityID> wornItems(const Inventory& inventory) {
		std::vector<EntityID> garments;
		garments.reserve(inventory.worn.size());
		std::ranges::transform(inventory.worn, std::back_inserter(garments), &ItemStack::uniqueItem);
		return garments;
	}

	bool wearsOnly(const Inventory& inventory, std::span<const EntityID> garments) {
		return std::ranges::equal(inventory.worn, garments, {}, &ItemStack::uniqueItem);
	}

} // namespace ecs
