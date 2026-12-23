#pragma once

// WorkRowLabel - a row of the work table's name, indented by how deep it is. One with rows under it has a chevron, and a
// press folds or unfolds them.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/components/Control.h>
#include <sitka/shapes/Icon.h>

#include <functional>

namespace world_sim {

	class WorkRowLabel : public sitka::Control {
	  public:
		struct Args {
			UI_COMMON_ARGS
			WorkPrioritiesModel::Row row;
			std::function<void()>	 onFold;
		};

		explicit WorkRowLabel(const Args& args);

		void setFolded(bool folded);

		[[nodiscard]] const char* typeName() const override { return "WorkRowLabel"; }

	  protected:
		void onMount() override;
		void activate() override;

	  private:
		WorkPrioritiesModel::Row row;
		std::function<void()>	 onFold;
		sitka::Ref<sitka::Icon>	 chevron;
	};

} // namespace world_sim
