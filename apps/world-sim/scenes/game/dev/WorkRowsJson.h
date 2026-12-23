#pragma once

// /api/state?what=work-rows: the colony's side of the player's work table (ecs/systems/WorkHistorySystem.h). The settings
// themselves are what=work-priorities.

#include <string>

namespace assets {
	struct EntryLibrary;
}
namespace ecs {
	class World;
	struct WorkTable;
} // namespace ecs

namespace world_sim {

	/// `{"open","idle","reads":{"goals","storageContainers","roomChecks","piles"},"rows":[..],"colonists":[..]}`.
	///
	/// A row, in the table's order, is `{"id","open","hoursDone","allowed","idle","stalled","openByHour"}`: "hoursDone" is
	/// colonist-hours over the last game day, "stalled" null while its work is moving, else `{"why","missing"}` with why one
	/// of nobody_allowed, missing, not_ready, unreachable, and everyone_busy, and each thing missing `{"tool":type}` or
	/// `{"item":defName}`.
	///
	/// A colonist is `{"colonist","name","idle","noWork","on","row","lastDone"}`: "noWork" is null, nothing_open,
	/// nothing_allowed_within_reach, or under_control, "on" is need, work, idle, order, episode, or none, with the need's id in "need", and "lastDone"
	/// holds the game hours since he last did each row he has done.
	std::string workRowsJson(const ecs::World& world, const assets::EntryLibrary& library, const ecs::WorkTable& table);

} // namespace world_sim
