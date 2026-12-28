#pragma once

// GlobalTaskListView - the colony's tasks, collapsible, in the top-right stack under ResourcesPanel.
// Collapsed, a "Tasks (N)" header with a down chevron; expanded, under it a box, shorter where the stack is short of room, whose rows
// (GlobalTaskRow: what, where and how far, then its status and detail) scroll. Display only.
// kWidth wide unless its size says otherwise.

#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"

#include <sitka/Component.h>
#include <sitka/components/Button.h>
#include <sitka/shapes/Icon.h>
#include <sitka/shapes/Rectangle.h>

#include <cstddef>
#include <vector>

namespace world_sim {

	class GlobalTaskListView : public sitka::Component {
	  public:
		static constexpr float kWidth = 232.0F;

		struct Args {
			UI_COMMON_ARGS
		};

		GlobalTaskListView() = default;

		// When the model's data changes; the count follows the rows.
		void setTasks(const std::vector<adapters::GlobalTaskDisplayData>& tasks);
		// The header's count, which can run ahead of the rows the model last sent.
		void setTaskCount(std::size_t count);

		[[nodiscard]] bool isExpanded() const { return expanded; }
		void			   toggle();

		[[nodiscard]] const char* typeName() const override { return "GlobalTaskListView"; }

	  protected:
		void onMount() override;

	  private:
		void show();

		bool				   expanded = false;
		std::size_t			   taskCount = 0;
		sitka::Ref<sitka::Button>	   header;
		sitka::Ref<sitka::Icon>	   chevron;
		sitka::Ref<sitka::Rectangle> content;
		sitka::Ref<sitka::Component> list;
	};

} // namespace world_sim
