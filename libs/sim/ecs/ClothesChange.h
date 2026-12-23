#pragma once

// The entrance to changing clothes: what a colonist is to put on and take off, which they do between jobs, one garment
// at a time. Who chooses the garments, and why, is the caller's.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/dressing.md
// - /docs/technical/queries-and-chains.md (Changing clothes)

#include "EntityID.h"
#include "components/ClothesChange.h"

#include <span>
#include <string>
#include <vector>

namespace ecs {

	class World;

	/// `colonist` is to go through `steps`, puts on and takes off, in order. They replace the ones given before that
	/// aren't done; what already came off is still put away, and what was laid by to sleep still goes back on first. A
	/// garment that is on already only has its reason changed, and one that is off already is left. Returns the items refused: no garment, somebody else's, or on another colonist.
	std::vector<EntityID> changeClothes(World& world, EntityID colonist, std::span<const ClothesStep> steps);

	/// Whether `colonist` still has a garment to put on, take off, or put away.
	[[nodiscard]] bool isChanging(const World& world, EntityID colonist);

	/// The step of `kind` for `item` `colonist` has still to do; null for none. Good until their steps next change.
	[[nodiscard]] const ClothesStep* clothesStepFor(const World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item);

	/// Files that `item`, laid by to sleep, goes back on `colonist` before anything else, for `putOnFor` as before.
	void fileLaidByStep(World& world, EntityID colonist, EntityID item, std::string putOnFor);

	/// Files that `item`, which came off `colonist` and is still on them, goes in a storage container.
	void fileAwayStep(World& world, EntityID colonist, EntityID item);

	/// The step of `kind` for `item` is over, done or given up.
	void endClothesStep(World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item);

} // namespace ecs
