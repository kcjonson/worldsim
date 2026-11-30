#pragma once

namespace ecs {

	class World;

	/// Tells the colony's box list (AIDecisionSystem::colonyBoxes) that a storage box changed in place: what it holds,
	/// its rules, or where it stands. Every such write calls it, or the list keeps showing the box as it was. A box's
	/// components added, replaced, or removed (a box built, destroyed, packaged, or placed) need no call: the list reads
	/// the component pools' revisions for those.
	void storageChanged(World& world);

} // namespace ecs
