#include "OutfitsModel.h"

#include "scenes/game/ui/clothing/ClothingTypes.h"
#include "scenes/game/ui/clothing/OutfitNames.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>
#include <assets/figure/FigureLook.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace world_sim {

	namespace {

		using assets::ClothingSlot;
		using outfits::Outfit;
		using outfits::OutfitId;

		constexpr const char* kNewOutfit = "New outfit";
		constexpr const char* kCopy = " copy";
		constexpr const char* kNoSay = "-";

		const assets::GarmentDef* garmentOf(const std::string& defName) {
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().getDefinition(defName);
			return def != nullptr ? def->garment.get() : nullptr;
		}

		/// Whether `outfit` may have `garment` on: each slot it goes in ticks it, or has no say.
		bool allows(const Outfit& outfit, const assets::GarmentDef& garment, const std::string& defName) {
			return std::ranges::all_of(garment.wornIn, [&](ClothingSlot slot) {
				const outfits::TypeTicks& ticks = outfit.slots[static_cast<std::size_t>(slot)];
				return ticks.noneTicked() || ticks.includes(garment.type, defName);
			});
		}

	} // namespace

	bool OutfitsModel::refresh(ecs::World& world) {
		colony = ecs::colonyOutfits(world);
		const bool otherTypes = typesOf != assets::AssetRegistry::Get().generation();
		if (!std::exchange(stale, false) && !otherTypes && revision == colony->revision()) {
			return false;
		}
		revision = colony->revision();
		readTypes();
		const std::vector<Row> before = std::exchange(list, {});
		for (const Outfit* outfit : outfitsByName(*colony)) {
			list.push_back({.id = outfit->id, .name = outfit->name});
		}
		if (openOutfit() == nullptr) {
			// Deleted, here or by whatever else can: what came after it in the list, else the last.
			const auto was = openId.has_value() ? std::ranges::find(before, *openId, &Row::id) : before.end();
			openId.reset();
			for (auto next = was; next != before.end() && !openId.has_value(); ++next) {
				if (colony->outfit(next->id) != nullptr) {
					openId = next->id;
				}
			}
			if (!openId.has_value() && !list.empty()) {
				openId = was != before.end() ? list.back().id : list.front().id;
			}
		}
		if (const Outfit* outfit = openOutfit()) {
			readOpen(*outfit);
		} else {
			shown.reset();
		}
		return true;
	}

	const Outfit* OutfitsModel::openOutfit() const {
		return openId.has_value() ? colony->outfit(*openId) : nullptr;
	}

	void OutfitsModel::readTypes() {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (typesOf == registry.generation()) {
			return;
		}
		typesOf = registry.generation();
		for (std::size_t slot = 0; slot < types.size(); ++slot) {
			types[slot] = assets::garmentTypes(registry, static_cast<ClothingSlot>(slot));
		}
	}

	void OutfitsModel::readOpen(const Outfit& outfit) {
		shown = Open{.id = outfit.id, .name = outfit.name, .selected = selected};
		for (std::size_t slot = 0; slot < types.size(); ++slot) {
			const std::string ticked = tickedLine(types[slot], outfit.slots[slot]);
			shown->slots[slot] = {.text = ticked.empty() ? kNoSay : ticked, .isEmpty = ticked.empty()};
		}
		const auto		  index = static_cast<std::size_t>(selected);
		const std::string slotName(assets::kClothingSlotNames[index]);
		shown->sidebar = {
			.of = std::to_string(static_cast<std::uint32_t>(outfit.id)) + " " + slotName,
			.heading = slotName,
			.types = clothingTypeRows(types[index], outfit.slots[index]),
		};
		shown->dummy = {.defName = std::string(ecs::kHumanDefinition), .worn = examples(outfit), .isDummy = true};
	}

	ecs::WornLooks OutfitsModel::examples(const Outfit& outfit) const {
		using Garment = ecs::WornLooks::Garment;
		std::vector<Garment> worn;
		const auto			 defOf = [](const Garment& garment) {
			  return garmentOf(garment.defName);
		};
		for (std::size_t slot = 0; slot < types.size(); ++slot) {
			for (const ClothingTypeRow& row : clothingTypeRows(types[slot], outfit.slots[slot])) {
				if (!row.at.has_value() || row.at->garment.empty() || row.state != outfits::TickState::Ticked) {
					continue;
				}
				const std::string&		  defName = row.at->garment;
				const assets::GarmentDef* garment = garmentOf(defName);
				if (garment == nullptr || !allows(outfit, *garment, defName) || std::ranges::any_of(worn, [&](const Garment& other) {
						return assets::clashingPlace(*garment, *defOf(other)).has_value();
					})) {
					continue;
				}
				(void)assets::putOn(
					worn, Garment{.defName = defName, .material = assets::usualMaterial(assets::AssetRegistry::Get(), defName)}, defOf
				);
				break;
			}
		}
		return {.garments = std::move(worn)};
	}

	void OutfitsModel::open(OutfitId id) {
		openId = id;
		stale = true;
	}

	void OutfitsModel::makeNew() {
		open(colony->createOutfit(freeOutfitName(*colony, kNewOutfit)));
	}

	void OutfitsModel::copy() {
		if (const Outfit* outfit = openOutfit()) {
			open(*colony->copyOutfit(outfit->id, freeOutfitName(*colony, outfit->name, kCopy)));
		}
	}

	void OutfitsModel::remove() {
		if (openId.has_value()) {
			colony->deleteOutfit(*openId);
		}
	}

	bool OutfitsModel::canRename(std::string_view typed) const {
		return openId.has_value() && canNameOutfit(*colony, typed, openId);
	}

	void OutfitsModel::rename(std::string_view typed) {
		if (canRename(typed)) {
			colony->renameOutfit(*openId, outfitName(typed));
		}
	}

	void OutfitsModel::select(ClothingSlot slot) {
		selected = slot;
		stale = true;
	}

	void OutfitsModel::tick(const std::optional<outfits::TypePath>& at, bool ticked) {
		if (const Outfit* outfit = openOutfit()) {
			const auto		   index = static_cast<std::size_t>(selected);
			outfits::TypeTicks ticks = outfit->slots[index];
			if (at.has_value()) {
				ticks.set(*at, ticked, types[index]);
			} else {
				ticks.setNothing(ticked);
			}
			colony->setSlot(outfit->id, selected, std::move(ticks));
		}
		stale = true;
	}

} // namespace world_sim
