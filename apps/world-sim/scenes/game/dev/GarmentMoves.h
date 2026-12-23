#pragma once

// The wear and stow dev verbs' moves of one garment, by its id: on, off, into a pack, and into a storage container.
// None of them lays one on the ground.

#include <ecs/EntityID.h>

#include <string>

namespace ecs {
	class World;
}

namespace world_sim {

	/// `colonist` puts on `garment`, from whoever wears it or the pack or storage container it is in; what it clashes
	/// with goes in their pack. What stood in the way, and then nothing moved; empty when it is on.
	std::string wearGarmentItem(ecs::World& world, ecs::EntityID colonist, ecs::EntityID garment);

	/// `colonist` puts on a new `garment` (a garment def's name) made of `madeOf`, or of its usual material with none;
	/// what it clashes with goes in their pack. What stood in the way, and then nothing was made; empty when it is on.
	std::string wearNewGarment(ecs::World& world, ecs::EntityID colonist, const std::string& garment, const std::string& madeOf);

	/// `garment`, from the same places, goes in `holder`: a colonist's pack or a storage container. What stood in the
	/// way, and then nothing moved; empty when it is in.
	std::string stowGarmentItem(ecs::World& world, ecs::EntityID garment, ecs::EntityID holder);

} // namespace world_sim
