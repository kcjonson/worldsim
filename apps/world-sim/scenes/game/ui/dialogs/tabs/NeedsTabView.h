#pragma once

// NeedsTabView - the dossier's Needs tab: a full-width Mood meter and its caption, then two columns.
// Left, the needs the colonist acts on, then the (dimmed) comfort needs it only tracks, as meters. Right, the mood breakdown (each need's
// cost, a line when the needs reach their floor of 0, each held thought's amount and time left, and the target they make) over a Body &
// Ailments empty state.

#include "scenes/game/ui/models/ThoughtLogModel.h"

#include <sitka/Component.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/shapes/Text.h>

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

	class NeedsTabView : public sitka::Component {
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

		sitka::Ref<sitka::ProgressBar>			  moodMeter;
		sitka::Ref<sitka::Component>				  needColumn;
		sitka::Ref<sitka::Component>				  needList;
		std::optional<NeedGroups>			  shownGroups;
		std::vector<sitka::Ref<sitka::ProgressBar>> needMeters;
		sitka::Ref<sitka::Component>				  needRows;
		sitka::Ref<sitka::Text>					  needsFloor;
		sitka::Ref<sitka::Component>				  thoughtRows;
		sitka::Ref<sitka::Text>					  noThoughts;
		sitka::Ref<sitka::Text>					  moodTarget;
		sitka::Ref<sitka::Text>					  clampedNote;
		MoodBreakdown						  shownBreakdown;
		bool								  breakdownShown = false;
	};

} // namespace world_sim
