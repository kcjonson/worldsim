#pragma once

// HeldPlace - keeps something in a vertical scroller where it is on the screen while what is before it comes or goes. It
// sees it move only within its own parent, so what comes or goes is beside it there: a parent that moves goes unseen.
//
// A scroller goes no further than its content, so one that isn't full, or is near its end, can fall short of it.

#include <sitka/Component.h>

namespace world_sim {

	class HeldPlace {
	  public:
		// `held` is in `scroller`, as the last layout left both, and is still in it at restore().
		HeldPlace(sitka::Component& scroller, const sitka::Component& held);

		// Once what is before it has changed: lays it out, and scrolls by as much as it moved. Returns how much more content
		// below it would take to scroll that far.
		[[nodiscard]] float restore() const;

	  private:
		sitka::Ref<sitka::Component> scroller;
		sitka::Ref<sitka::Component> held;
		cedar::Vec2					 scrolled;
		float						 top;
	};

	// The first of `list`'s children, its rows, that shows by half or more in `scroller`, at whose top `list` is. Null with none.
	[[nodiscard]] sitka::Component* firstInView(const sitka::Component& scroller, const sitka::Component& list);

} // namespace world_sim
