#pragma once

// ColonistListView - the colonist roster down the left of the screen: a ColonistListItem card for each
// colonist, in the model's order. A press selects the colonist; a second press on the same card within
// kDoubleClickSeconds also follows it. As tall as its cards, or as its parent leaves it: then the cards
// scroll, with the bar beside them. The gaps between cards are the roster's, so a press there goes no
// further; the room beside them is the world's, but for the bar's while there is one.

#include "scenes/game/ui/components/ColonistListItem.h"
#include "scenes/game/ui/models/ColonistListModel.h"

#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <sitka/Animator.h>
#include <sitka/Component.h>

#include <functional>
#include <optional>
#include <vector>

namespace world_sim {

	class ColonistListView : public sitka::Component {
	  public:
		// A card's width: room in its activity meter for the longest activity, DECONSTRUCTING 100%.
		static constexpr float	kWidth = 224.0F;
		static constexpr double kDoubleClickSeconds = 0.4;

		struct Args {
			UI_COMMON_ARGS
			std::function<void(ecs::EntityID)> onColonistSelected;
			std::function<void(ecs::EntityID)> onColonistFollowed;
		};

		explicit ColonistListView(const Args& args);

		// Each frame: refreshes the model from the world, then the cards from the model. A colonist joining or
		// leaving moves no card in view that need not move.
		void update(ColonistListModel& model, ecs::World& world);

		// Each frame, once everything the list shares its room with is up to date: brings the card of a newly
		// selected colonist wholly into view, by the least it can. A card the player pressed stays where it is,
		// so the second press of a double click lands on it too.
		void showSelected(ecs::EntityID selected);

		[[nodiscard]] const char* typeName() const override { return "ColonistListView"; }

	  protected:
		void onMount() override;

	  private:
		struct Held {
			ecs::EntityID id;
			float		  top; // from the top of the view
		};

		void clicked(ecs::EntityID id, double time);
		// Keeps the list from growing until a double click's second press is past: a click that closes what was open
		// under it would otherwise move the cards of a list scrolled near its end.
		void								  holdSize();
		[[nodiscard]] const ColonistListItem* cardOf(ecs::EntityID id) const;
		// The first card in view, and where it is, that is still there with `colonists`.
		[[nodiscard]] std::optional<Held> firstInView(const std::vector<adapters::ColonistData>& colonists) const;

		std::function<void(ecs::EntityID)> onColonistSelected;
		std::function<void(ecs::EntityID)> onColonistFollowed;
		sitka::Ref<sitka::Component>	   cards;
		std::vector<ecs::EntityID>		   shownIds;
		ecs::EntityID					   shownSelection{0};
		ecs::EntityID					   lastClickedId{0};
		double							   lastClickTime = 0.0;
		sitka::TimerId					   release;
	};

} // namespace world_sim
