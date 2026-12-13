#pragma once

// ColonistListItem - a selectable colonist card in the roster: a mood-tinted Avatar, the
// colonist's first name with a mood percentage, and an activity meter (the current task and its
// progress). While he holds a mood episode, a "Low mood" badge sits beside his name and the meter reads the
// episode's label on an empty track. Selected, the card
// is raised with an amber left edge; under the player's direct control, a teal border and right edge. A
// press calls onSelect.

#include "scenes/game/ui/adapters/ColonistAdapter.h"

#include <theme/Avatar.h>

#include <sitka/components/Badge.h>
#include <sitka/components/Control.h>
#include <sitka/components/ProgressBar.h>
#include <sitka/shapes/Text.h>

#include <functional>
#include <string>

namespace world_sim {

	/// What the card's badge reads while its colonist holds a mood episode.
	inline constexpr const char* kEpisodeBadge = "Low mood";

	class ColonistListItem : public sitka::Control {
	  public:
		using SelectCallback = std::function<void(ecs::EntityID)>;

		struct Args {
			UI_COMMON_ARGS
			adapters::ColonistData colonist;
			bool				   isSelected = false;
			SelectCallback		   onSelect;
		};

		explicit ColonistListItem(const Args& args);

		void setSelected(bool value);
		void setColonistData(const adapters::ColonistData& data);

		[[nodiscard]] ecs::EntityID getEntityId() const { return data.id; }
		[[nodiscard]] bool			isSelected() const { return selected; }

		[[nodiscard]] const char* typeName() const override { return "ColonistListItem"; }

	  protected:
		void onMount() override;
		void activate() override;

	  private:
		void show();

		adapters::ColonistData	 data;
		bool					 selected;
		SelectCallback			 onSelect;
		sitka::Ref<theme::Avatar>	 avatar;
		sitka::Ref<sitka::Text>		 name;
		sitka::Ref<sitka::Badge>	 episode;
		sitka::Ref<sitka::Text>		 mood;
		sitka::Ref<sitka::ProgressBar> activity;
		sitka::Ref<sitka::Rectangle>	 selectedEdge;
		sitka::Ref<sitka::Rectangle>	 controlledEdge;
	};

} // namespace world_sim
