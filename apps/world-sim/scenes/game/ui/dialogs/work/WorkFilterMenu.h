#pragma once

// WorkFilterMenu - what the work table is narrowed to, as checked items: rows with open work, rows that differ from the
// default, and the colonists shown. It stays open as they are checked. WorkFilterButton opens it, and says what is in force
// while it is closed.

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
			std::vector<WorkPrioritiesModel::Column>					   colonists;
			std::function<void(const WorkPrioritiesModel::Filter& wanted)> onChange;
		};

		explicit WorkFilterMenu(const Args& args);

		static sitka::Ref<WorkFilterMenu> open(sitka::Component& opener, const Args& args, int player);

		[[nodiscard]] const char*	 typeName() const override { return "WorkFilterMenu"; }
		[[nodiscard]] sitka::StyleId themeStyle() const override;

	  protected:
		void							   onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::Auto; }

	  private:
		WorkPrioritiesModel::Filter									   filter;
		std::vector<WorkPrioritiesModel::Column>					   colonists;
		std::function<void(const WorkPrioritiesModel::Filter& wanted)> onChange;
		sitka::Ref<sitka::Component>								   first;
	};

} // namespace world_sim
