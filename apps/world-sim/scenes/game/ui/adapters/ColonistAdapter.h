#pragma once

// ColonistAdapter - Centralizes ECS queries for colonist data
//
// This adapter isolates ECS knowledge from the ViewModel layer.
// The ViewModel calls getColonists() and receives domain types,
// without needing to know about ecs::Colonist, NeedsComponent, etc.

#include <ecs/EntityID.h>
#include <ecs/World.h>

#include <world/coordinates/WorldPoint.h>

#include <string>
#include <vector>

namespace ecs {
	struct Action;
	struct Task;
}

namespace world_sim::adapters {

/// Data for a single colonist (extracted from ECS)
struct ColonistData {
	ecs::EntityID id;
	std::string name;
	float mood;  // 0-100, the sim's mood

	// Where he stands. Ticks every frame while walking; deliberately
	// excluded from ColonistListModel's change detection (it feeds the region
	// minimap, not the roster rebuild).
	world::WorldPoint point;

	// Current activity, for the roster tile's task meter. `activity` is a concise verb
	// ("Harvesting"), empty when idle. `activityProgress` is 0..1 once the action is
	// running, or <0 while the colonist is still traveling to it or in a mood episode
	// (tile shows an empty track in that case).
	std::string activity;
	float activityProgress = -1.0F;

	// True when the colonist is under direct player control (drives the roster tile's
	// controlled-state styling so the player can spot the driven colonist in the list).
	bool playerControlled = false;

	// True while the colonist holds a mood episode, from its pick to its end: the roster tile's "Low mood" badge.
	bool inEpisode = false;
};

/// A colonist's current activity: a concise label and the running action's progress.
struct ColonistActivity {
	std::string label;	  // "" when idle
	float		progress;  // 0..1 while the action runs; <0 before it starts, idle, or in a mood episode
};

/// The label of the behavior whose need `task`'s chain serves ("Eating"); null for any other task, a search for a source
/// of the need included, and for a need with no such label.
[[nodiscard]] const std::string* servedBehaviorLabel(const ecs::World& world, ecs::EntityID colonist, const ecs::Task& task);

/// What `creature` is doing on `task`: its behavior's label on a need's chain ("Drinking"), else the task's reason, which
/// is empty for none.
[[nodiscard]] std::string taskText(const ecs::World& world, ecs::EntityID creature, const ecs::Task& task);

/// How far along a running action is, 0..1: what a build, a craft, or a cut works on keeps its own progress, across
/// interruptions; anything else reads the action clock. <0 when the blueprint is gone.
[[nodiscard]] float actionProgress(const ecs::World& world, const ecs::Action& action);

/// Current activity + action progress for one colonist. Shared by the roster tile and
/// the dossier.
[[nodiscard]] ColonistActivity getColonistActivity(ecs::World& world, ecs::EntityID colonist);

/// Query all colonists from the ECS world
/// @param world The ECS world to query
/// @return Vector of colonist data, one per colonist entity
/// @note Takes non-const world because ecs::World::view() is not const
[[nodiscard]] std::vector<ColonistData> getColonists(ecs::World& world);

/// "Ada" of "Ada Lovelace", for a card or a column too narrow for the whole name.
[[nodiscard]] std::string firstNameOf(const std::string& full);

} // namespace world_sim::adapters
