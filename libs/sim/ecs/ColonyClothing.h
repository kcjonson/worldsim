#pragma once

// Where a world keeps the player's outfits, conditions, and each colonist's setup (outfits::ColonyOutfits), for the
// screens and the choosing to reach the same ones, and how each colonist's last choice came out. A colonist who dies or
// leaves drops out of both, and a garment that is destroyed or changes hands is dropped by whoever was told to wear it.
//
// See /docs/technical/outfits.md (In the game).

#include "EntityID.h"

#include <outfits/ChooseClothes.h>
#include <outfits/ColonyOutfits.h>

namespace ecs {

	class World;

	/// Gives `world` a colony's outfits, with none made yet. Once for each world, before it holds any colonist.
	/// `definitions` must outlive it.
	void setUpColonyOutfits(World& world, const outfits::ClothingConditions& definitions);

	/// Null in a world that was given none, which only a test's is. Good until the world is; written directly.
	[[nodiscard]] outfits::ColonyOutfits*		colonyOutfits(World& world);
	[[nodiscard]] const outfits::ColonyOutfits* colonyOutfits(const World& world);

	/// How each slot came out when `colonist` last chose their clothes, as why something asked for isn't worn
	/// (outfits::describe). Null before they have chosen, and from when what they are asked to wear changes until they
	/// choose again: a reason is never for an ask that is gone.
	[[nodiscard]] const outfits::BySlot<outfits::SlotAnswer>* slotAnswersOf(const World& world, EntityID colonist);

	/// Keeps `answers`, just chosen by what `colonist` is asked to wear now.
	void keepSlotAnswers(World& world, EntityID colonist, outfits::BySlot<outfits::SlotAnswer> answers);

	/// `colonist` has left the colony or is gone, and their setup goes.
	void forgetClothing(World& world, EntityID colonist);

} // namespace ecs
