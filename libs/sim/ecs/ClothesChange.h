#pragma once

// The entrance to changing clothes: what a colonist is to put on and take off, which they do between jobs, one garment
// at a time. Who chooses the garments, and why, is the caller's.
//
// Related docs:
// - /docs/design/game-systems/colonists/clothing/dressing.md
// - /docs/technical/queries-and-chains.md (Changing clothes)

#include "EntityID.h"
#include "components/ClothesChange.h"
#include "components/Inventory.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ecs {

	class World;

	/// `colonist` is to go through `steps`, puts on and takes off, in order. They replace the ones given before that
	/// aren't done; what already came off is still put away, what was set down is still picked up, and what was laid by to
	/// sleep still goes back on first. One they had taken up to put on and are to no longer is put away, shared again if it
	/// was. A garment that is on already only has its reason changed, and one that is off already is left. Returns the items
	/// refused: no garment, somebody else's, on another colonist, or a shared one `colonist` doesn't know the place of.
	std::vector<EntityID> changeClothes(World& world, EntityID colonist, std::span<const ClothesStep> steps);

	/// Whether `colonist` knows where `item` is, which `holder` has: they do of anything of theirs, and of what they have
	/// on them, and else must have seen the pile or the storage container.
	[[nodiscard]] bool knowsPlaceOf(const World& world, EntityID colonist, EntityID item, EntityID holder);

	/// Whether `colonist` still has a garment to put on, take off, or put away.
	[[nodiscard]] bool isChanging(const World& world, EntityID colonist);

	/// The step of `kind` for `item` `colonist` has still to do; null for none. Good until their steps next change.
	[[nodiscard]] const ClothesStep* clothesStepFor(const World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item);

	/// Files that `item`, laid by to sleep, goes back on `colonist` before anything else, for `putOnFor` as before.
	void fileLaidByStep(World& world, EntityID colonist, EntityID item, outfits::PutOnFor putOnFor);

	/// Which packs laid by to sleep withLaidByPacks counts.
	enum class LaidByPacks : std::uint8_t {
		WithAWayTo, ///< those the step that puts them on again finds a way to (AIDecisionSystem::hasWayTo)
		All,
	};

	/// What `colonist` carries once the packs they laid by to sleep are on again: `inventory`, theirs, with what is in those
	/// packs. Nothing when none is laid by with anything in it, and `inventory` says it all.
	[[nodiscard]] std::optional<Inventory>
	withLaidByPacks(const World& world, EntityID colonist, const Inventory& inventory, LaidByPacks counted = LaidByPacks::WithAWayTo);

	/// Files that `item`, which came off `colonist` and is still on them, goes in a storage container.
	void fileAwayStep(World& world, EntityID colonist, EntityID item);

	/// `colonist` has taken up `item`, which they are to put on, and it is theirs from now on.
	void noteTakenUp(World& world, EntityID colonist, EntityID item);

	/// `colonist` has set `item` down to have a hand for the garment of the step of `kind` for `garment`: right after that
	/// step they pick it up again.
	void fileTakeBackStep(World& world, EntityID colonist, EntityID item, ClothesStep::Kind kind, EntityID garment);

	/// What `colonist` sets down to have a hand for a garment, or a slot, when they have neither (roomForTool): the first
	/// one-hand thing of theirs in the hands, on the belt, or in the pack that no step of theirs is about. kInvalidEntity
	/// when there is none.
	[[nodiscard]] EntityID thingToSetDown(const World& world, EntityID colonist);

	/// The step of `kind` for `item` is over, done or given up.
	void endClothesStep(World& world, EntityID colonist, ClothesStep::Kind kind, EntityID item);

} // namespace ecs
