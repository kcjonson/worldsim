#pragma once

// WorkFilterMenu - what the work table is narrowed to, as checked items: rows with open work, rows that differ from the
// default, and the colonists shown. It stays open as they are checked, and as colonists come and go. WorkFilterButton opens
// it, and says what is in force while it is closed.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/components/DropdownButton.h>
#include <sitka/shapes/Rectangle.h>

#include <functional>
#include <string>
#include <vector>

namespace world_sim {

	class WorkFilterButton : public sitka::DropdownButton {
	  public:
		struct Args {
			UI_COMMON_ARGS // with a width: what is in force is cut to it
			std::function<void(int player)> onOpen;
		};

		explicit WorkFilterButton(const Args& args);

		void			   showInForce(const std::string& text); // empty for nothing
		[[nodiscard]] bool isCut() const { return cut; }

		[[nodiscard]] const char* typeName() const override { return "WorkFilterButton"; }
		void					  describe(nlohmann::json& node) const override;

	  protected:
		void onMount() override;
		void activate() override { onOpen(activatingPlayer()); }

	  private:
		std::function<void(int player)> onOpen;
		std::string						inForce;
		bool							cut = false;
	};

	class WorkFilterMenu : public sitka::Rectangle {
	  public:
		struct Args {
			UI_COMMON_ARGS
			WorkPrioritiesModel::Filter									   filter;
			std::vector<WorkPrioritiesModel::Column>					   colonists; // the model's allColumns()
			std::function<void(const WorkPrioritiesModel::Filter& wanted)> onChange;
		};

		explicit WorkFilterMenu(const Args& args);

		static sitka::Ref<WorkFilterMenu> open(sitka::Component& opener, const Args& args, int player);

		// As one joined or went: the list with what is in force now, and the name under the pointer where it is, or the one with
		// the keyboard's place, or the first, of those in view.
		void show(const WorkPrioritiesModel::Filter& inForce, const std::vector<WorkPrioritiesModel::Column>& colony);

		[[nodiscard]] const char*	 typeName() const override { return "WorkFilterMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		[[nodiscard]] bool isInColony(const sitka::Component& name) const;
		// The keyboard's place on one who went goes to the next name, or the one before.
		void leaveTheGone();
		// The one in the list to keep where it is, of those still in the colony.
		[[nodiscard]] sitka::Component* nameToHold() const;
		void							showColonists();

		WorkPrioritiesModel::Filter									   filter;
		std::vector<WorkPrioritiesModel::Column>					   colonists;
		std::function<void(const WorkPrioritiesModel::Filter& wanted)> onChange;
		int															   player = 0; // whose menu it is
		sitka::Ref<sitka::Component>								   first;
		sitka::Ref<sitka::Component>								   line; // over the names
		sitka::Ref<sitka::Component>								   names;
	};

} // namespace world_sim
