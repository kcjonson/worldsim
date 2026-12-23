#pragma once

// WorkRowNumbers - the colony's side of a row of the work table, in columns between its label and its cells: how much is
// open, the hours done in a day, the trend, how many may do it and how many of those are idle, and why it isn't moving. The
// status's hover and the idle count's are filled by whoever makes it.

#include "scenes/game/ui/dialogs/WorkPrioritiesModel.h"

#include <sitka/Component.h>
#include <sitka/components/Badge.h>
#include <sitka/components/Tooltip.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	class WorkSparkline;

	class WorkRowNumbers : public sitka::Component {
	  public:
		static constexpr float kWidth = 424.0F; // of all its columns

		struct Args {
			UI_COMMON_ARGS
			std::function<void(sitka::Tooltip&)> onStatusHover;
			std::function<void(sitka::Tooltip&)> onIdleHover;
		};

		explicit WorkRowNumbers(const Args& args);

		// The heads over the columns, added to `row`, a flex row.
		static void addHeads(sitka::Component& row);

		// Draws again only the columns that differ from what is shown.
		void show(const WorkPrioritiesModel::Numbers& value);

		// The status as it is written, which may be cut short.
		[[nodiscard]] const std::string& statusShown() const;

		[[nodiscard]] const char* typeName() const override { return "WorkRowNumbers"; }
		void					  describe(nlohmann::json& node) const override;

	  protected:
		void onMount() override;

	  private:
		void showStatus();

		std::function<void(sitka::Tooltip&)>		onStatusHover;
		std::function<void(sitka::Tooltip&)>		onIdleHover;
		std::optional<WorkPrioritiesModel::Numbers> shown;
		uint32_t									columnsDrawn = 0; // since it was made
		sitka::Ref<sitka::Text>						open;
		sitka::Ref<sitka::Text>						done;
		sitka::Ref<WorkSparkline>					trend;
		sitka::Ref<sitka::Text>						allowed;
		sitka::Ref<sitka::Component>				idleBox;
		sitka::Ref<sitka::Text>						idle;
		sitka::Ref<sitka::Component>				statusBox;
		sitka::Ref<sitka::Text>						status;
		sitka::Ref<sitka::Badge>					alarm; // a Critical status, in place of `status`
	};

} // namespace world_sim
