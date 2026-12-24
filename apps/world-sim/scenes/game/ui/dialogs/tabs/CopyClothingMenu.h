#pragma once

// CopyClothingMenu - the colonists one colonist's clothing setup can be copied to, as checked items, over a Copy button
// that does it to them all and closes. The Equipped tab opens it.

#include "EquippedTabView.h"

#include <ecs/EntityID.h>

#include <sitka/components/Button.h>
#include <sitka/shapes/Rectangle.h>

#include <functional>
#include <vector>

namespace world_sim {

	class CopyClothingMenu : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::vector<EquippedData::OtherColonist>						 colonists; // at least one
			std::function<void(const std::vector<ecs::EntityID>& colonists)> onCopy;
		};

		explicit CopyClothingMenu(const Args& args);

		static sitka::Ref<CopyClothingMenu> open(sitka::Component& opener, const Args& args);

		[[nodiscard]] const char*	 typeName() const override { return "CopyClothingMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		void check(ecs::EntityID colonist, bool checked);

		std::vector<EquippedData::OtherColonist>						 colonists;
		std::function<void(const std::vector<ecs::EntityID>& colonists)> onCopy;
		std::vector<ecs::EntityID>										 chosen;
		sitka::Ref<sitka::Component>									 names;
		sitka::Ref<sitka::Button>										 copyButton;
	};

} // namespace world_sim
