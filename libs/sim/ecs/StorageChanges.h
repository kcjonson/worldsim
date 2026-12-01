#pragma once

namespace ecs {

	class World;

	/// Tells the storage container list (AIDecisionSystem::storageContainers) that a storage container changed in place:
	/// what it holds, its rules, or where it stands. Every such write calls it, or the list keeps showing the storage
	/// container as it was. Its components added, replaced, or removed (one built, destroyed, packaged, or placed) need
	/// no call: the list reads the component pools' revisions for those.
	void storageChanged(World& world);

} // namespace ecs
