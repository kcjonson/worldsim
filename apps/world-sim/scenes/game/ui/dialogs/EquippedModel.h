#pragma once

// EquippedModel - the dossier's Equipped tab: what a colonist has on, slot by slot, how each slot is set, and what the
// player does there. The rules are outfits::ColonyOutfits'; this puts them in words. Read only while the tab is shown.
// See /docs/design/game-systems/colonists/clothing/screens.md (Colonist details, Equipped tab).

#include "tabs/EquippedTabView.h"

#include <assets/figure/GarmentTypes.h>
#include <ecs/EntityID.h>
#include <ecs/World.h>
#include <ecs/components/Inventory.h>
#include <outfits/ChooseClothes.h>
#include <outfits/ColonyOutfits.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace world_sim {

	class EquippedModel {
	  public:
		static constexpr float kRefreshInterval = 0.5F;

		/// True when what the tab shows changed, and after the player did something, whatever came of it: a box they pressed
		/// has already changed. What is worn is looked at each time, and the rest on an interval or after invalidate(). Keeps
		/// hold of `world`'s outfits for what the player does next, so it is one that has them and outlives this.
		[[nodiscard]] bool refresh(ecs::World& world, ecs::EntityID colonist, float deltaTime);

		/// Read it all again on the next refresh.
		void invalidate() { stale = true; }

		[[nodiscard]] const EquippedData& equipped() const { return data; }

		// --- What the player does, for the colonist last read ---

		void select(assets::ClothingSlot slot);
		/// A value of EquippedData::outfits.
		void assign(const std::string& outfit);
		/// One of the selected slot's ClothingSlotSidebarData::choices.
		void choose(int choice);
		/// Ticks or unticks a box of the selected slot; none for Nothing.
		void tick(const std::optional<outfits::TypePath>& at, bool ticked);
		void copyTo(const std::vector<ecs::EntityID>& colonists);

	  private:
		using ClothingSlot = assets::ClothingSlot;

		/// What decides a slot, the one that counts most first.
		enum class SetBy : uint8_t { Told, Hand, Outfit, Nobody };

		void									 readPerson(const ecs::World& world, const ecs::Inventory* inventory);
		void									 readTypes();
		void									 readSlots(const ecs::World& world, const ecs::Inventory* inventory);
		void									 readSidebar(const ecs::World& world);
		[[nodiscard]] SetBy						 setBy(ClothingSlot slot) const;
		[[nodiscard]] const outfits::ToldToWear* toldIn(ClothingSlot slot) const;
		/// The assigned outfit where it says something about the slot, else null.
		[[nodiscard]] const outfits::Outfit* outfitIn(ClothingSlot slot) const;
		[[nodiscard]] std::string			 settingOf(ClothingSlot slot) const;
		/// What was asked for in the slot, as outfits::describe takes it. Empty when the setting that asked no longer does.
		[[nodiscard]] std::string				 askedFor(ClothingSlot slot, const outfits::NotWorn& notWorn) const;
		[[nodiscard]] const assets::GarmentType& typesIn(ClothingSlot slot) const { return types[static_cast<std::size_t>(slot)]; }

		outfits::ColonyOutfits*				 colony = nullptr;
		EquippedData						 data;
		ecs::EntityID						 colonist = ecs::kInvalidEntity;
		std::vector<ecs::EntityID>			 wornIds; // the garments data's person was read from
		outfits::BySlot<std::string>		 worn;	  // what is on in each slot, whole; empty for nothing
		outfits::BySlot<std::string>		 issues;  // and why something asked for there isn't
		outfits::BySlot<assets::GarmentType> types;
		std::optional<uint64_t>				 typesOf; // the registry's generation `types` was read at
		ClothingSlot						 selected = ClothingSlot::Tops;
		/// The selected slot is off Auto or was since it was selected, so that unticking its last box, which puts it back on
		/// Auto, leaves the tree there for the next one.
		bool  isPicking = false;
		float timeSinceRefresh = 0.0F;
		bool  stale = true;
	};

} // namespace world_sim
