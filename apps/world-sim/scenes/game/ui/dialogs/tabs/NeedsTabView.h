#pragma once

// NeedsTabView - the dossier's Needs tab: a full-width Mood meter and its caption, then two columns.
// Left, the needs the colonist acts on, then the (dimmed) comfort needs it only tracks, as meters. Right, the mood breakdown (each need's
// cost, a line when the needs reach their floor of 0, each held thought's amount and time left, and the target they make) over a Body &
// Ailments empty state.

#include "scenes/game/ui/models/ThoughtLogModel.h"

#include <ui/Component.h>
#include <ui/components/ProgressBar.h>
#include <ui/shapes/Text.h>

#include <array>
#include <string>

namespace world_sim {

	struct NeedsData {
		// 0-100 for all 8 needs, by NeedType.
		std::array<float, 8> needValues{};
		// Below its seek threshold.
		std::array<bool, 8> needsAttention{};
		std::array<bool, 8> isCritical{};
		// The colonist acts on it (AIDecisionSystem::actsOn): listed under Needs, else dimmed under Comfort.
		std::array<bool, 8> actedOn{};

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
		void showNeedGroups(const std::array<bool, 8>& actedOn);
		void showBreakdown(const MoodBreakdown& breakdown);

		ui::Ref<ui::ProgressBar>				moodMeter;
		ui::Ref<ui::Component>					needColumn;
		ui::Ref<ui::Component>					needList;
		std::array<bool, 8>						shownActedOn{};
		std::array<ui::Ref<ui::ProgressBar>, 8> needMeters;
		ui::Ref<ui::Component>					needRows;
		ui::Ref<ui::Text>						needsFloor;
		ui::Ref<ui::Component>					thoughtRows;
		ui::Ref<ui::Text>						noThoughts;
		ui::Ref<ui::Text>						moodTarget;
		ui::Ref<ui::Text>						clampedNote;
		MoodBreakdown							shownBreakdown;
		bool									breakdownShown = false;
	};

} // namespace world_sim
