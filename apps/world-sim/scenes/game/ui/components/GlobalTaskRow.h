#pragma once

// GlobalTaskRow - a task in the global task list: the description with its position and distance at
// the end, then its status (coloured) and its detail: who works it, what holds it up, what its root
// still needs and has on the way, and, while nobody works it, who knows of work toward it. Both wrap to
// the row's width. Display only.

#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>

namespace world_sim {

	class GlobalTaskRow : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			adapters::GlobalTaskDisplayData task;
		};

		explicit GlobalTaskRow(const Args& args);

		void setTaskData(const adapters::GlobalTaskDisplayData& value);

		[[nodiscard]] const char* typeName() const override { return "GlobalTaskRow"; }

	  protected:
		void onMount() override;

	  private:
		void show();

		adapters::GlobalTaskDisplayData task;
		sitka::Ref<sitka::Text>				description;
		sitka::Ref<sitka::Text>				where;
		sitka::Ref<sitka::Text>				line2;
	};

} // namespace world_sim
