#pragma once

// The single order (colony-orders.md, Single order: the selection panel): a selected thing or creature that a mark takes
// shows one button, its kind's label while it is unmarked and "Cancel <label>" while the player's mark is on it. A mark a
// region placed shows none, and neither does a thing no longer standing or a creature gone. The selection is read as the
// order tools read what they find (OrderTool.h), so the panel and the tools agree on what a thing is and where; this
// decides the button and what pressing it does, and the panel draws it.

#include "OrderTool.h"

#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <ecs/MarkRegistry.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace world_sim {

	struct MarkButton {
		std::string label;
		/// Pressing it takes the player's mark off, rather than marking.
		bool cancels = false;
	};

	/// What a mark would go on: a placed thing, by its place, or a creature, by its animal key (ecs::MarkTarget).
	enum class MarkTargetType : uint8_t { Placed, Creature };

	/// The kind of mark that takes a thing of `defName` as a `type` target: a placed thing by its harvestable's order (no
	/// other kind is looked at), a creature by the kind on a capability it has other than harvestable (Hunt, on a
	/// huntable). Invalid when no kind takes it.
	[[nodiscard]] assets::EntryHandle<assets::MarkEntry>
	markKindOf(const assets::EntryLibrary& entries, const assets::AssetRegistry& registry, std::string_view defName, MarkTargetType type);

	/// Whether `kind` is the order of sites alone (AssetDefinition::isSite), which are put down with it on, so no tool gives it.
	[[nodiscard]] bool isForSitesOnly(const assets::AssetRegistry& registry, const assets::MarkEntry& kind);

	/// The button of a thing a mark of `kind` takes, with `mark` the mark on it (null when unmarked): "Cancel" names the
	/// kind of the mark on it. None when no kind takes it or a region owns the mark.
	[[nodiscard]] std::optional<MarkButton>
	markButton(const assets::EntryLibrary& entries, assets::EntryHandle<assets::MarkEntry> kind, const ecs::Mark* mark);

	/// What a press does to a thing with `mark` on it (null when unmarked): the player's own mark comes off, a region's
	/// is left alone.
	enum class MarkPress : uint8_t { Mark, Unmark, Leave };
	[[nodiscard]] MarkPress markPress(const ecs::Mark* mark);

	/// The selection as the order tools see it: a world thing while it still stands at its point (placed, or a spawned
	/// harvestable), or a wild animal as orderCreature finds it. None for any other selection, or when no kind takes it.
	[[nodiscard]] std::optional<OrderThing> selectedOrderThing(const OrderWorld& from, const Selection& selection);

	/// The selection's button; none while it is no order thing.
	[[nodiscard]] std::optional<MarkButton> markButtonFor(const OrderWorld& from, const Selection& selection);

	/// The button pressed: the selection is marked, or the player's mark taken off it, as its button reads. Nothing
	/// happens while it is no order thing. `now` is the simulation clock, for a mark placed now.
	void toggleMarkOn(const OrderWorld& from, ecs::MarkRegistry& marks, const Selection& selection, double now);

	/// What the panel asks the game for a selection: its button, and the press.
	struct MarkOrderCallbacks {
		std::function<std::optional<MarkButton>(const Selection& selection)> buttonFor;
		std::function<void(const Selection& selection)>					   toggle;
	};

} // namespace world_sim
