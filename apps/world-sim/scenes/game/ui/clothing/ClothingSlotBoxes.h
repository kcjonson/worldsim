#pragma once

// ClothingSlotBoxes - the clothing slots in two columns, with room between them for whoever wears what they say: the
// colonist on the dossier's Equipped tab, a dummy where an outfit is made. Each box is a slot's name over what is there,
// and how it is set at the right. One is selected, always. Its size never changes with what it shows.

#include <assets/figure/FigureDef.h>
#include <outfits/ColonyOutfits.h>

#include <sitka/Component.h>

#include <functional>
#include <string>

namespace world_sim {

	struct ClothingSlotBoxData {
		std::string text;			  // what is there
		bool		isEmpty = false;  // `text` is of nothing being there, and dim
		std::string setting;		  // "Auto", "Dress Shirts", an outfit's name
		bool		isSet = false;	  // the player set it; else `setting` is dim
		bool		hasIssue = false; // something asked for isn't there

		bool operator==(const ClothingSlotBoxData&) const = default;
	};

	class ClothingSlotBox;

	class ClothingSlotBoxes : public sitka::Component {
	  public:
		static constexpr float kHeight = 294.0F;

		struct Args {
			UI_COMMON_ARGS
			std::function<void(assets::ClothingSlot)> onSelect;
		};

		explicit ClothingSlotBoxes(const Args& args);

		void show(const outfits::BySlot<ClothingSlotBoxData>& data, assets::ClothingSlot selected);

		// Between the columns, as tall as they are.
		[[nodiscard]] sitka::Ref<sitka::Component> middle() const { return between; }

		[[nodiscard]] const char* typeName() const override { return "ClothingSlotBoxes"; }

	  protected:
		void onMount() override;

	  private:
		std::function<void(assets::ClothingSlot)>	 onSelect;
		outfits::BySlot<sitka::Ref<ClothingSlotBox>> boxes;
		sitka::Ref<sitka::Component>				 between;
	};

} // namespace world_sim
