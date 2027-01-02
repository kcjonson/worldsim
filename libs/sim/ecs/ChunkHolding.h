#pragma once

// The writes of a ChunkHolder (docs/technical/world-coordinates.md section 9): what a structure, a site, a field, a
// piece of furniture, or a crate holds, and the moves that change it. Each lays the footprint at the new place before the
// Location goes there, so a chunk both places cover is never given back and taken again.

#include "EntityID.h"
#include "components/ChunkHolder.h"
#include "components/Packaged.h"

#include <world/chunk/HoldKind.h>
#include <world/coordinates/WorldPoint.h>

#include <optional>
#include <span>

namespace ecs {

	class World;

	/// The one write of a ChunkHolder: lays `holder`'s footprint at `at`, then moves the entity's Location there
	/// (setPosition). A reshape, a kind swap, or a turn writes it again; a plain move is setPosition alone.
	void setChunkHolder(World& world, EntityID entity, world::WorldPoint at, ChunkHolder holder);

	/// The box round `position` holding it and every point of `outline`, its margin `marginMeters`.
	[[nodiscard]] Footprint footprintAround(world::WorldPoint position, std::span<const world::WorldPoint> outline, float marginMeters);

	/// A structure's kind of hold: Site for a removal order or a blueprint not yet built, Building otherwise.
	[[nodiscard]] world::HoldKind structureHoldKind(const World& world, EntityID entity);

	/// Put a structure at `at`, holding the chunks under `outline` widened by `marginMeters`, as structureHoldKind's
	/// kind; it must have its Structure.
	void placeStructure(World& world, EntityID entity, world::WorldPoint at, std::span<const world::WorldPoint> outline, float marginMeters);

	/// A finished blueprint's site becomes a Building, its footprint kept; a foundation's drops its scan reach.
	void holdAsBuilt(World& world, EntityID entity);

	/// Hold the chunks under an item's body at its turn where it stands: a Crate while Packaged, Furniture otherwise.
	void holdAsItem(World& world, EntityID entity);

	/// Crate an item where it stands: it holds as a Crate until it is installed. The placed item index has it at its target,
	/// or nowhere, at once. Whoever remembers the item there knows the crate (Memory::knownCrates).
	void package(World& world, EntityID entity, Packaged packaged);

	/// Install a crated item at `at`, turned to `turnRadians` when given: no longer Packaged, it holds as Furniture.
	void install(World& world, EntityID entity, world::WorldPoint at, std::optional<float> turnRadians);

} // namespace ecs
