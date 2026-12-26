#pragma once

// OutfitsModel - the Outfits screen's rules, with nothing drawn: the colony's outfits by name, the one that is open, slot
// by slot, and what each thing the player does there writes to outfits::ColonyOutfits.
//
// See docs/design/game-systems/colonists/clothing/screens.md (Outfits).

#include "scenes/game/ui/clothing/ClothingFigure.h"
#include "scenes/game/ui/clothing/ClothingSlotBoxes.h"
#include "scenes/game/ui/clothing/ClothingSlotSidebar.h"

#include <assets/figure/GarmentTypes.h>
#include <ecs/World.h>
#include <outfits/ColonyOutfits.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace world_sim {

	class OutfitsModel {
	  public:
		struct Row {
			outfits::OutfitId id{};
			std::string		  name;
			bool			  operator==(const Row&) const = default;
		};

		/// The open outfit.
		struct Open {
			outfits::OutfitId					 id{};
			std::string							 name;
			outfits::BySlot<ClothingSlotBoxData> slots;
			assets::ClothingSlot				 selected = assets::ClothingSlot::Tops;
			ClothingSlotSidebarData				 sidebar;
			ClothingPerson						 dummy; ///< in one example of what is ticked in each slot
		};

		/// Takes in the outfits as they are now. True when what is shown may differ from the last time, and after the player
		/// did something, whatever came of it: a box they pressed has already changed. `world`'s outfits outlive this.
		[[nodiscard]] bool refresh(ecs::World& world);

		[[nodiscard]] const std::vector<Row>& rows() const { return list; } ///< by name
		/// The one the player opened last, or the first; none only with no outfits.
		[[nodiscard]] const std::optional<Open>& opened() const { return shown; }

		// --- What the player does ---

		void open(outfits::OutfitId id);
		/// Each opens the one it makes, under a name nothing has yet.
		void makeNew();
		void copy();
		/// The next in the list opens, or the last when there is none after it.
		void remove();

		/// Whether the open outfit can be called `typed`: not nothing, and not what another one is.
		[[nodiscard]] bool canRename(std::string_view typed) const;
		void			   rename(std::string_view typed);

		void select(assets::ClothingSlot slot);
		/// Ticks or unticks a box of the selected slot; none for Nothing.
		void tick(const std::optional<outfits::TypePath>& at, bool ticked);

	  private:
		void								 readTypes();
		void								 readOpen(const outfits::Outfit& outfit);
		[[nodiscard]] ecs::WornLooks		 examples(const outfits::Outfit& outfit) const;
		[[nodiscard]] const outfits::Outfit* openOutfit() const;

		outfits::ColonyOutfits*				 colony = nullptr; // the world's, from refresh
		std::vector<Row>					 list;
		std::optional<Open>					 shown;
		std::optional<outfits::OutfitId>	 openId;
		assets::ClothingSlot				 selected = assets::ClothingSlot::Tops;
		outfits::BySlot<assets::GarmentType> types;
		std::optional<uint64_t>				 typesOf;  // the registry's generation `types` was read at
		std::optional<uint64_t>				 revision; // the outfits' that is shown
		bool								 stale = true;
	};

} // namespace world_sim
