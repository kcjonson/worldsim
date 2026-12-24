#pragma once

// ConditionOutfitMenu - the colony's outfits as checked items, for the one or several a condition triggers. It stays open as
// they are checked. New outfit, under them, is a name to type, and what it makes is checked at once.

#include "scenes/game/ui/dialogs/ConditionsModel.h"

#include <sitka/components/Button.h>
#include <sitka/components/TextInput.h>
#include <sitka/shapes/Rectangle.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <string>
#include <vector>

namespace world_sim {

	class ConditionOutfitMenu : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<std::vector<ConditionsModel::OutfitChoice>()> choices; // as they are now
			std::function<void(outfits::OutfitId outfit, bool ticked)>	onTick;
			std::function<bool(const std::string& name)>				canName;
			std::function<void(const std::string& name)>				onNew;
		};

		explicit ConditionOutfitMenu(const Args& args);

		static sitka::Ref<ConditionOutfitMenu> open(sitka::Component& opener, const Args& args, int player);

		// After a change to the outfits, whoever made it.
		void show();

		[[nodiscard]] const char*	 typeName() const override { return "ConditionOutfitMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		void askForName(bool asking);
		void make();

		std::function<std::vector<ConditionsModel::OutfitChoice>()> choices;
		std::function<void(outfits::OutfitId outfit, bool ticked)>	onTick;
		std::function<bool(const std::string& name)>				canName;
		std::function<void(const std::string& name)>				onNew;
		int															player = 0;
		sitka::Ref<sitka::Text>										nameProbe; // measures an outfit's name, which a checkbox can't cut
		sitka::Ref<sitka::Component>								names;
		sitka::Ref<sitka::Component>								line; // under the names
		sitka::Ref<sitka::Button>									newOutfit;
		sitka::Ref<sitka::Component>								naming;
		sitka::Ref<sitka::TextInput>								name;
		sitka::Ref<sitka::Button>									makeButton;
	};

} // namespace world_sim
