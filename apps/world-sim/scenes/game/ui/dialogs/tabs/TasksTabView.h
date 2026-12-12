#pragma once

// TasksTabView - the dossier's Tasks tab: a "Currently" panel with an amber left edge for the running
// task and its progress, then a Known Work divider over the goal tasks the colonist's last decision
// offered work toward, each with its detail, its distance and a status badge.

#include "scenes/game/ui/adapters/GlobalTaskAdapter.h"

#include <sitka/Component.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/shapes/Text.h>

#include <string>
#include <vector>

namespace world_sim {

	struct TasksTabData {
		std::vector<adapters::GlobalTaskDisplayData> tasks;
		size_t										 totalCount = 0;

		// The colonist's own task (BioData's), for the "Currently" panel.
		std::string currentTask;
		// The running action's progress, 0 to 1; below 0 while idle or still travelling, with no meter.
		float currentProgress = -1.0F;
	};

	class TasksTabView : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void update(const TasksTabData& data);

		[[nodiscard]] const char* typeName() const override { return "TasksTabView"; }

	  protected:
		void onMount() override;

	  private:
		sitka::Ref<sitka::Text>		 current;
		sitka::Ref<sitka::ProgressBar> progress;
		sitka::Ref<sitka::Text>		 noWork;
		sitka::Ref<sitka::Component>	 taskList;
		sitka::Ref<sitka::Text>		 more;
	};

} // namespace world_sim
