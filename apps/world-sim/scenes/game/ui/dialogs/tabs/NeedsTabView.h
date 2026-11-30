#pragma once

// NeedsTabView - the dossier's Needs tab: a full-width Mood meter and its caption, then two columns.
// Left, the needs the colonist acts on, then the (dimmed) comfort needs it only tracks, as meters. Right, the mood breakdown (each need's
// cost, a line when the needs reach their floor of 0, each held thought's amount and time left, and the target they make) over a Body &
// Ailments empty state.

#include "scenes/game/ui/models/ThoughtLogModel.h"

#include <ecs/components/Mood.h>
#include <ui/Component.h>
#include <ui/components/ProgressBar.h>
#include <ui/shapes/Text.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace world_sim {

	/// One need of the colonist's list.
	struct NeedRow {
		std::string label;
		// 0-100.
		float value = 100.0F;
		// Below its seek threshold.
		bool needsAttention = false;
		bool isCritical = false;
		// The colonist acts on it (AIDecisionSystem::actsOn): listed under Needs, else dimmed under Comfort.
		bool actedOn = false;
	};

	struct NeedsData {
		// Every need of the colonist's list, in its order.
		std::vector<NeedRow> needs;

		float		  mood = 100.0F;
		std::string	  moodLabel;
		MoodBreakdown moodBreakdown;
	};

	class NeedsTabView : public ui::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void update(const NeedsData& data);

		[[nodiscard]] const char* typeName() const override { return "NeedsTabView"; }

	  protected:
		void onMount() override;

	  private:
		/// The meters' grouping, which is rebuilt when a need's label or whether it is acted on changes.
		using NeedGroups = std::vector<std::pair<std::string, bool>>;

		void showNeedGroups(const std::vector<NeedRow>& needs);
		void showBreakdown(const MoodBreakdown& breakdown);

		ui::Ref<ui::ProgressBar>			  moodMeter;
		ui::Ref<ui::Component>				  needColumn;
		ui::Ref<ui::Component>				  needList;
		std::optional<NeedGroups>			  shownGroups;
		std::vector<ui::Ref<ui::ProgressBar>> needMeters;
		ui::Ref<ui::Component>				  needRows;
		ui::Ref<ui::Text>					  needsFloor;
		ui::Ref<ui::Component>				  thoughtRows;
		ui::Ref<ui::Text>					  noThoughts;
		ui::Ref<ui::Text>					  moodTarget;
		ui::Ref<ui::Text>					  clampedNote;
		MoodBreakdown						  shownBreakdown;
		bool								  breakdownShown = false;
	};

} // namespace world_sim
