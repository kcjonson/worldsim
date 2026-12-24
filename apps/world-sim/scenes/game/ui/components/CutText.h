#pragma once

// A text cut to the room it has, with "..." where it was cut: the ui's Text runs on past its box.

#include <ecs/ThoughtTypes.h>

#include <sitka/shapes/Text.h>

#include <cstddef>
#include <string>

namespace world_sim {

	/// Shows `whole` in `text`, which doesn't wrap, in its style, or as much of it as `room` px take.
	inline void cutToFit(sitka::Text& text, const std::string& whole, float room) {
		text.setText(whole);
		for (std::size_t length = whole.size(); length > 1 && text.measureExtent().size.x > room; --length) {
			text.setText(ecs::shortenSubjectName(whole, length - 1) + "...");
		}
	}

} // namespace world_sim
