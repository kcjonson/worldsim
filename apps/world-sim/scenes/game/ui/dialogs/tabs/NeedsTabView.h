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

#include <array>
#include <optional>
#include <string>

namespace world_sim {

	struct NeedsData {
		// 0-100 for every need, by NeedType.
		std::array<float, ecs::kNeedCount> needValues{};
		// Below its seek threshold.
		std::array<bool, ecs::kNeedCount> needsAttention{};
		std::array<bool, ecs::kNeedCount> isCritical{};
		// The colonist acts on it (AIDecisionSystem::actsOn): listed under Needs, else dimmed under Comfort.
		std::array<bool, ecs::kNeedCount> actedOn{};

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
		void showNeedGroups(const std::array<bool, ecs::kNeedCount>& actedOn);
		void showBreakdown(const MoodBreakdown& breakdown);

		ui::Ref<ui::ProgressBar>							  moodMeter;
		ui::Ref<ui::Component>								  needColumn;
		ui::Ref<ui::Component>								  needList;
		std::optional<std::array<bool, ecs::kNeedCount>>	  shownActedOn;
		std::array<ui::Ref<ui::ProgressBar>, ecs::kNeedCount> needMeters;
		ui::Ref<ui::Component>								  needRows;
		ui::Ref<ui::Text>									  needsFloor;
		ui::Ref<ui::Component>								  thoughtRows;
		ui::Ref<ui::Text>									  noThoughts;
		ui::Ref<ui::Text>									  moodTarget;
		ui::Ref<ui::Text>									  clampedNote;
		MoodBreakdown										  shownBreakdown;
		bool												  breakdownShown = false;
	};

} // namespace world_sim
