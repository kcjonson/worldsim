#include "WornByChoice.h"

#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/UniqueItem.h>
#include <outfits/ColonyOutfits.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		/// The slots `item` is worn in; none for anything but clothes.
		std::vector<assets::ClothingSlot> slotsOf(const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item) {
			const auto* thing = world.getComponent<ecs::UniqueItem>(item);
			const auto* definition = thing != nullptr ? registry.getDefinition(thing->defName) : nullptr;
			return definition != nullptr && definition->garment != nullptr ? definition->garment->wornIn : std::vector<assets::ClothingSlot>{};
		}

		std::string valueOf(ecs::EntityID colonist) {
			return colonist != ecs::kInvalidEntity ? std::to_string(static_cast<uint64_t>(colonist)) : std::string{};
		}
	} // namespace

	std::optional<ChoiceSlot> wornByChoice(
		const ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item, const WearerChosenCallback& onWearerChosen
	) {
		const outfits::ColonyOutfits* colony = ecs::colonyOutfits(world);
		if (colony == nullptr || slotsOf(world, registry, item).empty()) {
			return std::nullopt;
		}
		std::vector<ecs::EntityID> colonists;
		world.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
			if (ecs::isColonyMember(world, entity)) {
				colonists.push_back(entity);
			}
			return true;
		});
		std::ranges::sort(colonists);
		ChoiceSlot choice{
			.label = "Worn by",
			.options = {{.label = "Nobody", .value = valueOf(ecs::kInvalidEntity)}},
			.value = valueOf(colony->toldToWear(item)),
			.onChoose =
				[onWearerChosen, item](const std::string& value) {
					onWearerChosen(item, value.empty() ? ecs::kInvalidEntity : static_cast<ecs::EntityID>(std::stoull(value)));
				},
		};
		for (const ecs::EntityID colonist : colonists) {
			choice.options.push_back({.label = world.getComponent<ecs::Colonist>(colonist)->name, .value = valueOf(colonist)});
		}
		return choice;
	}

	void chooseWearer(ecs::World& world, const assets::AssetRegistry& registry, ecs::EntityID item, ecs::EntityID colonist) {
		outfits::ColonyOutfits*			  colony = ecs::colonyOutfits(world);
		std::vector<assets::ClothingSlot> slots = slotsOf(world, registry, item);
		if (colony == nullptr || slots.empty()) {
			return;
		}
		if (colonist == ecs::kInvalidEntity) {
			if (const ecs::EntityID told = colony->toldToWear(item); told != ecs::kInvalidEntity) {
				colony->setSlot(told, slots.front(), std::nullopt); // ends it in all its slots
			}
		} else if (ecs::isColonyMember(world, colonist)) {
			colony->tellToWear(colonist, {.item = item, .slots = std::move(slots)});
		}
	}

} // namespace world_sim
