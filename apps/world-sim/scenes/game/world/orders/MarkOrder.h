#pragma once

// The single order (colony-orders.md, Single order: the selection panel): a selected thing or creature that a mark takes
// shows one button, its kind's label while it is unmarked and "Cancel <label>" while the player's mark is on it. A mark a
// region placed shows none, and neither does a thing no longer standing or a creature gone. It decides the button and
// what pressing it does; the panel draws it.

#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/EntityID.h>
#include <ecs/MarkRegistry.h>
#include <ecs/SpawnedThings.h>
#include <ecs/World.h>
#include <world/coordinates/WorldPoint.h>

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

	/// The kind of mark that takes things of `defName`: its harvestable's order. Invalid for a thing no mark takes.
	[[nodiscard]] assets::EntryHandle<assets::MarkEntry>
	markKindOf(const assets::EntryLibrary& entries, const assets::AssetRegistry& registry, std::string_view defName);

	/// The button of a thing a mark of `kind` takes, with `mark` the mark on it (null when unmarked): "Cancel" names the
	/// kind of the mark on it. None when no kind takes it or a region owns the mark.
	[[nodiscard]] std::optional<MarkButton>
	markButton(const assets::EntryLibrary& entries, assets::EntryHandle<assets::MarkEntry> kind, const ecs::Mark* mark);

	/// What a press does to a thing with `mark` on it (null when unmarked): the player's own mark comes off, a region's
	/// is left alone.
	enum class MarkPress : uint8_t { Mark, Unmark, Leave };
	[[nodiscard]] MarkPress markPress(const ecs::Mark* mark);

	/// A selected world thing, and what its order is read against: the placement index holds what world generation put
	/// down, and `spawned` the harvestables put down since (ecs/SpawnedThings.h).
	struct MarkOrderArgs {
		const assets::EntryLibrary&		 entries;
		const assets::AssetRegistry&	 registry;
		const assets::PlacementExecutor& placement;
		const ecs::SpawnedHarvestables&	 spawned;
		const WorldEntitySelection&		 thing;
	};

	/// The thing's button; none while no kind takes it, or once it no longer stands at its point (felled, cleared).
	[[nodiscard]] std::optional<MarkButton> markButtonFor(const MarkOrderArgs& args, const ecs::MarkRegistry& marks);

	/// The button pressed: the thing is marked, or the player's mark taken off it. Nothing happens to a thing no longer
	/// standing. `now` is the simulation clock, for a mark placed now.
	void toggleMarkOn(const MarkOrderArgs& args, ecs::MarkRegistry& marks, double now);

	/// A selected creature, and what its order is read against.
	struct CreatureOrderArgs {
		const assets::EntryLibrary&	 entries;
		const assets::AssetRegistry& registry;
		const ecs::World&			 world;
		ecs::EntityID				 creature = ecs::kInvalidEntity;
		/// The player sees it now. It is marked only then, as the Hunt tool finds it; its mark comes off at any time.
		bool inSight = true;
	};

	/// The creature's button: Hunt while it is in sight and unmarked, "Cancel hunt" while the player's mark is on it. None
	/// once it is gone or while no kind takes it.
	[[nodiscard]] std::optional<MarkButton> markButtonFor(const CreatureOrderArgs& args, const ecs::MarkRegistry& marks);

	/// The creature's button pressed: it is marked, or the player's mark taken off it, as its button reads.
	void toggleMarkOn(const CreatureOrderArgs& args, ecs::MarkRegistry& marks, double now);

	/// What the panel asks the game for a selected world thing or creature: its button, and the press.
	struct MarkOrderCallbacks {
		std::function<std::optional<MarkButton>(const WorldEntitySelection& thing)> buttonFor;
		std::function<void(const WorldEntitySelection& thing)>					   toggle;
		std::function<std::optional<MarkButton>(ecs::EntityID creature)>			   creatureButtonFor;
		std::function<void(ecs::EntityID creature)>								   toggleCreature;
	};

} // namespace world_sim
