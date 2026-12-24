#include "EquippedModel.h"

#include "scenes/game/ui/adapters/ColonistAdapter.h"
#include "scenes/game/ui/adapters/ItemLabel.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/Wearing.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/UniqueItem.h>

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace world_sim {

	namespace {

		constexpr const char* kAuto = "Auto";
		constexpr const char* kNothingWorn = "Nothing";
		constexpr const char* kToldToWear = "Told to wear";

		/// The sidebar's choices, by index. The last is there only while they are told to wear something.
		constexpr int kAsAssigned = 0; // Auto, or the assigned outfit where it fills the slot
		constexpr int kOnlyThese = 1;
		constexpr int kTold = 2;

		std::string_view slotName(assets::ClothingSlot slot) {
			return assets::kClothingSlotNames[static_cast<std::size_t>(slot)];
		}

		std::string outfitValue(outfits::OutfitId id) {
			return std::to_string(static_cast<uint32_t>(id));
		}

		/// Makes `kept` what `now` points at, none for null.
		template <typename Component>
		void copyOf(std::optional<Component>& kept, const Component* now) {
			kept = now != nullptr ? std::optional(*now) : std::nullopt;
		}

	} // namespace

	bool EquippedModel::refresh(ecs::World& world, ecs::EntityID newColonist, float deltaTime) {
		timeSinceRefresh += deltaTime;
		const auto* inventory = world.getComponent<ecs::Inventory>(newColonist);
		const bool	otherClothes = inventory != nullptr && !ecs::wearsExactly(*inventory, wornIds);
		if (!stale && newColonist == colonist && !otherClothes && timeSinceRefresh < kRefreshInterval) {
			return false;
		}
		timeSinceRefresh = 0.0F;
		const bool isAsked = std::exchange(stale, false);
		if (newColonist != colonist) {
			colonist = newColonist;
			isPicking = false;
		}
		colony = ecs::colonyOutfits(world);
		const EquippedData before = data;
		const auto* named = world.getComponent<ecs::Colonist>(colonist);
		data.name = named != nullptr ? named->name : std::string{};
		readPerson(world, inventory);
		readTypes();
		data.outfits = {{.label = kAuto, .value = ""}};
		for (const outfits::Outfit& outfit : colony->outfits()) {
			data.outfits.push_back({.label = outfit.name, .value = outfitValue(outfit.id)});
		}
		const std::optional<outfits::OutfitId> assigned = colony->clothingOf(colonist).assigned;
		data.assigned = assigned.has_value() ? outfitValue(*assigned) : std::string{};
		data.others.clear();
		for (const adapters::ColonistData& other : adapters::getColonists(world)) {
			if (other.id != colonist) {
				data.others.push_back({.id = other.id, .name = other.name});
			}
		}
		readSlots(world, inventory);
		readSidebar(world);
		return isAsked || data != before;
	}

	void EquippedModel::readPerson(const ecs::World& world, const ecs::Inventory* inventory) {
		const auto* appearance = world.getComponent<ecs::Appearance>(colonist);
		data.person.defName = appearance != nullptr ? appearance->defName : std::string{};
		copyOf(data.person.body, world.getComponent<ecs::Body>(colonist));
		wornIds = inventory != nullptr ? ecs::wornItems(*inventory) : std::vector<ecs::EntityID>{};
		data.person.worn = inventory != nullptr ? std::optional(ecs::wornLooks(world, *inventory)) : std::nullopt;
	}

	void EquippedModel::readTypes() {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (typesOf == registry.generation()) {
			return;
		}
		typesOf = registry.generation();
		for (std::size_t slot = 0; slot < types.size(); ++slot) {
			types[slot] = assets::garmentTypes(registry, static_cast<ClothingSlot>(slot));
		}
	}

	const outfits::ToldToWear* EquippedModel::toldIn(ClothingSlot slot) const {
		const std::vector<outfits::ToldToWear>& told = colony->clothingOf(colonist).told;
		const auto								found = std::ranges::find_if(told, [slot](const outfits::ToldToWear& garment) {
			 return std::ranges::find(garment.slots, slot) != garment.slots.end();
		 });
		return found != told.end() ? &*found : nullptr;
	}

	const outfits::Outfit* EquippedModel::outfitIn(ClothingSlot slot) const {
		const std::optional<outfits::OutfitId> assigned = colony->clothingOf(colonist).assigned;
		const outfits::Outfit*				   outfit = assigned.has_value() ? colony->outfit(*assigned) : nullptr;
		return outfit != nullptr && !outfit->slots[static_cast<std::size_t>(slot)].noneTicked() ? outfit : nullptr;
	}

	EquippedModel::SetBy EquippedModel::setBy(ClothingSlot slot) const {
		if (toldIn(slot) != nullptr) {
			return SetBy::Told;
		}
		if (colony->clothingOf(colonist).slots[static_cast<std::size_t>(slot)].has_value()) {
			return SetBy::Hand;
		}
		return outfitIn(slot) != nullptr ? SetBy::Outfit : SetBy::Nobody;
	}

	std::string EquippedModel::settingOf(ClothingSlot slot) const {
		switch (setBy(slot)) {
			case SetBy::Told:
				return kToldToWear;
			case SetBy::Hand:
				return tickedLine(typesIn(slot), *colony->clothingOf(colonist).slots[static_cast<std::size_t>(slot)]);
			case SetBy::Outfit:
				return outfitIn(slot)->name;
			case SetBy::Nobody:
				break;
		}
		return kAuto;
	}

	std::string EquippedModel::askedFor(ClothingSlot slot, const outfits::NotWorn& notWorn) const {
		const outfits::AskedBy&	 asked = notWorn.askedBy;
		const auto				 index = static_cast<std::size_t>(slot);
		std::vector<std::string> names;
		bool					 isBareAsked = false;
		const auto				 add = [&](const outfits::TypeTicks& ticks) {
			  isBareAsked = isBareAsked || ticks.nothing();
			  for (std::string& name : tickedTypes(typesIn(slot), ticks)) {
				  if (std::ranges::find(names, name) == names.end()) {
					  names.push_back(std::move(name));
				  }
			  }
		};
		switch (asked.from) {
			case outfits::AskedFrom::Hand:
				if (const auto& ticks = colony->clothingOf(colonist).slots[index]) {
					add(*ticks);
				}
				break;
			case outfits::AskedFrom::Assigned:
				if (const outfits::Outfit* outfit = outfitIn(slot)) {
					add(outfit->slots[index]);
				}
				break;
			case outfits::AskedFrom::Condition:
				for (const outfits::ColonistCondition& each : colony->conditionsOf(colonist)) {
					if (each.condition->id == asked.condition) {
						for (const outfits::OutfitId id : each.outfits) {
							if (const outfits::Outfit* outfit = colony->outfit(id)) {
								add(outfit->slots[index]);
							}
						}
					}
				}
				break;
		}
		// Bare is always to be had, so the one reason for it is that something else stays on.
		if (names.empty() && isBareAsked && notWorn.why == outfits::WhyNot::RatherAnother && !worn[index].empty()) {
			return "nothing";
		}
		return askedForText(std::move(names));
	}

	void EquippedModel::readSlots(const ecs::World& world, const ecs::Inventory* inventory) {
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		worn = {};
		issues = {};
		if (inventory != nullptr) {
			for (const ecs::ItemStack& garment : inventory->worn) {
				const assets::AssetDefinition* def = registry.getDefinition(garment.defName);
				if (def == nullptr || def->garment == nullptr) {
					continue;
				}
				for (const ClothingSlot slot : def->garment->wornIn) {
					worn[static_cast<std::size_t>(slot)] = oneLine(itemNameFor(world, registry, colonist, garment));
				}
			}
		}
		const outfits::BySlot<outfits::SlotAnswer>* answers = ecs::slotAnswersOf(world, colonist);
		for (std::size_t index = 0; index < data.slots.size(); ++index) {
			const auto			 slot = static_cast<ClothingSlot>(index);
			ClothingSlotBoxData& box = data.slots[index];
			box = {.text = worn[index], .setting = settingOf(slot), .isSet = setBy(slot) != SetBy::Nobody};
			const std::optional<outfits::NotWorn> notWorn = answers != nullptr ? (*answers)[index].notWorn : std::nullopt;
			std::string							  asked;
			bool								  isMissing = false; // there is none they could have
			if (notWorn.has_value()) {
				asked = askedFor(slot, *notWorn);
			}
			// With nothing left that asks, the answer is of a setting the player has changed since.
			if (!asked.empty()) {
				const auto* owner = world.getComponent<ecs::Colonist>(notWorn->owner);
				issues[index] = outfits::describe(*notWorn, asked, owner != nullptr ? owner->name : "somebody");
				box.hasIssue = true;
				isMissing = notWorn->why == outfits::WhyNot::NoneInColony || notWorn->why == outfits::WhyNot::SomebodyElses ||
							notWorn->why == outfits::WhyNot::TooFar || notWorn->why == outfits::WhyNot::Unseen ||
							notWorn->why == outfits::WhyNot::OutOfReach;
			}
			if (worn[index].empty()) {
				box.isEmpty = true;
				box.text = isMissing ? "no " + asked : kNothingWorn;
			}
		}
	}

	void EquippedModel::readSidebar(const ecs::World& world) {
		const auto				 index = static_cast<std::size_t>(selected);
		ClothingSlotSidebarData& side = data.sidebar;
		data.selected = selected;
		side = {.of = std::to_string(colonist) + " " + std::string(slotName(selected)), .heading = std::string(slotName(selected))};
		side.issue = issues[index];
		side.isEmpty = worn[index].empty();
		// "no gloves" in the box is the start of the reason, which says it by itself.
		const bool isSaidByIssue = side.isEmpty && data.slots[index].text != kNothingWorn;
		side.text = isSaidByIssue ? "" : side.isEmpty ? kNothingWorn : worn[index];

		const outfits::Outfit* outfit = outfitIn(selected);
		side.choices = {
			outfit != nullptr ? outfit->name + ": " + tickedLine(typesIn(selected), outfit->slots[index]) : kAuto, "Only these"
		};
		const SetBy by = setBy(selected);
		if (const outfits::ToldToWear* told = toldIn(selected)) {
			const auto* item = world.getComponent<ecs::UniqueItem>(told->item);
			side.choices.emplace_back(kToldToWear);
			side.detail = item != nullptr ? kindLabel(assets::AssetRegistry::Get(), item->defName, item->material) : std::string{};
		}
		side.chosen = by == SetBy::Told ? kTold : by == SetBy::Hand ? kOnlyThese : kAsAssigned;

		isPicking = by == SetBy::Hand || (isPicking && by != SetBy::Told);
		if (isPicking) {
			const std::optional<outfits::TypeTicks>& ticks = colony->clothingOf(colonist).slots[index];
			side.types = clothingTypeRows(typesIn(selected), ticks.value_or(outfits::TypeTicks{}));
		}
	}

	void EquippedModel::select(ClothingSlot slot) {
		if (slot != selected) {
			selected = slot;
			isPicking = false;
		}
		stale = true;
	}

	void EquippedModel::assign(const std::string& outfit) {
		const auto chosen = std::ranges::find(colony->outfits(), outfit, [](const outfits::Outfit& each) { return outfitValue(each.id); });
		colony->assign(colonist, chosen != colony->outfits().end() ? std::optional(chosen->id) : std::nullopt);
		isPicking = false;
		stale = true;
	}

	void EquippedModel::choose(int choice) {
		if (choice == kAsAssigned) {
			colony->setSlot(colonist, selected, std::nullopt);
			isPicking = false;
		} else if (choice == kOnlyThese) {
			colony->setSlot(colonist, selected, outfits::TypeTicks::startOf(selected));
			isPicking = true;
		}
		stale = true;
	}

	void EquippedModel::tick(const std::optional<outfits::TypePath>& at, bool ticked) {
		outfits::TypeTicks ticks = colony->clothingOf(colonist).slots[static_cast<std::size_t>(selected)].value_or(outfits::TypeTicks{});
		if (at.has_value()) {
			ticks.set(*at, ticked, typesIn(selected));
		} else {
			ticks.setNothing(ticked);
		}
		colony->setSlot(colonist, selected, std::move(ticks));
		isPicking = true;
		stale = true;
	}

	void EquippedModel::copyTo(const std::vector<ecs::EntityID>& colonists) {
		for (const ecs::EntityID other : colonists) {
			colony->copyClothing(colonist, other);
		}
	}

} // namespace world_sim
