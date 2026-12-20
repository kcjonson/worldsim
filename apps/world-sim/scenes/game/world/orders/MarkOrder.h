#pragma once

// The single order (colony-orders.md, Single order: the selection panel): a selected thing that a mark takes shows one
// button, its kind's label while it is unmarked and "Cancel <label>" while the player's mark is on it. A mark a region
// placed shows none. It decides the button and what pressing it does; the panel draws it.

#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>
#include <world/coordinates/WorldPoint.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace world_sim {

	struct MarkButton {
		std::string label;
		/// Pressing it takes the player's mark off, rather than marking.
		bool cancels = false;
	};

	/// The button of a thing a mark of `kind` takes, with `mark` the mark on it (null when unmarked); none when no kind
	/// takes it or a region owns the mark.
	[[nodiscard]] std::optional<MarkButton> markButton(const assets::MarkEntry* kind, const ecs::Mark* mark);

	struct ToggleMarkArgs {
		assets::EntryHandle<assets::MarkEntry> kind;
		uint32_t							   defNameId = 0;
		world::WorldPoint					   point;
		/// The simulation clock, for a mark placed now.
		double now = 0.0;
	};

	/// The button pressed: marks the thing, or takes the player's mark off it. A region's mark is left alone. True when
	/// the thing is marked after it.
	bool toggleMark(ecs::MarkRegistry& marks, const ToggleMarkArgs& args);

	/// What the panel asks the game for a selected world thing: its button, and the press.
	struct MarkOrderCallbacks {
		std::function<std::optional<MarkButton>(const std::string& defName, world::WorldPoint point)> buttonFor;
		std::function<void(const std::string& defName, world::WorldPoint point)>					   toggle;
	};

} // namespace world_sim
