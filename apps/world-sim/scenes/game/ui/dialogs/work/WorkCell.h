#pragma once

// WorkCell - one colonist's setting for one row of the work table: a check, a cross or "~" in Simple mode, the number,
// a cross or "~" in Detailed, with his skill in the work small and faint at its right, and all of it dim where he has no
// tool to do it with. A press calls onPress, and in Detailed 1 to 9 and X set the focused cell.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <optional>

namespace world_sim {

	class WorkCell : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::function<void(WorkCell&, int player)> onPress;
			std::function<void(std::optional<int>)>	   onLevel; // a number typed, or none for off
		};

		explicit WorkCell(const Args& args);

		void									   show(const WorkPrioritiesModel::Cell& value, WorkPrioritiesModel::Mode shownMode);
		[[nodiscard]] const WorkPrioritiesModel::Cell& getShown() const { return *cell; }
		// Its strip of numbers is open: it is drawn active, and a press on it only closes the strip, where a press on
		// another cell opens that one's.
		void setPicking(bool value);

		[[nodiscard]] const char* typeName() const override { return "WorkCell"; }
		void					  describe(nlohmann::json& node) const override;

	  protected:
		void onMount() override;
		void activate() override { onPress(*this, activatingPlayer()); }
		void handleKey(sitka::KeyEvent& event) override;

	  private:
		std::function<void(WorkCell&, int player)> onPress;
		std::function<void(std::optional<int>)>	   onLevel;
		std::optional<WorkPrioritiesModel::Cell>   cell; // none until it is first shown
		WorkPrioritiesModel::Mode				   mode = WorkPrioritiesModel::Mode::Simple;
		sitka::Ref<sitka::Icon>					   icon;
		sitka::Ref<sitka::Text>					   setting;
		sitka::Ref<sitka::Text>					   skill;
		sitka::Ref<sitka::Component>			   skillPlace; // holds it at the right, and is hidden with it
	};

} // namespace world_sim
