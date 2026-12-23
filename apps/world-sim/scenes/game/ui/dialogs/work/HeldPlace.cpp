#include "HeldPlace.h"

#include <sitka/Context.h>

#include <algorithm>

namespace world_sim {

	HeldPlace::HeldPlace(sitka::Component& scroller, const sitka::Component& held)
		: scroller(scroller.self()),
		  held(held.self()),
		  scrolled(scroller.getScroll()),
		  top(held.getBounds().y) {}

	float HeldPlace::restore() const {
		sitka::Component& moved = *scroller.get();
		moved.getContext()->layout();
		const float wanted = scrolled.y + held.get()->getBounds().y - top;
		moved.scrollTo({scrolled.x, wanted});
		moved.getContext()->layout();
		return std::max(0.0F, wanted - moved.getScrollMax().y);
	}

	sitka::Component* firstInView(const sitka::Component& scroller, const sitka::Component& list) {
		for (const sitka::ComponentId id : list.getChildren()) {
			sitka::Component* row = list.getContext()->find(id);
			const cedar::Rect box = row->getBounds();
			if (box.y + (box.height * 0.5F) >= scroller.getScroll().y) {
				return row;
			}
		}
		return nullptr;
	}

} // namespace world_sim
