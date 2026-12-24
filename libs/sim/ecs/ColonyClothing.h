#pragma once

// Where a world keeps the player's outfits, conditions, and each colonist's setup (outfits::ColonyOutfits), for the
// screens and the choosing to reach the same ones, and how each colonist's last choice came out. A colonist who dies or
// leaves drops out of both, and a garment that is destroyed or changes hands is dropped by whoever was told to wear it.
//
// See /docs/technical/outfits.md (In the game).

#include "EntityID.h"

#include <outfits/ChooseClothes.h>
#include <outfits/ColonyOutfits.h>

#include <assets/figure/FigureDef.h>

#include <world/ChangeLog.h>

#include <string_view>
#include <utility>
#include <vector>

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
	///
	/// Whether there is a garment they could have is read as it is now, and with one there is no reason given: they look at
	/// it next. For that every garment is gone through, so a screen reads this as it refreshes and not each frame.
	[[nodiscard]] const outfits::BySlot<outfits::SlotAnswer>* slotAnswersOf(const World& world, EntityID colonist);

	/// Keeps `answers`, just chosen by what `colonist` is asked to wear now.
	void keepSlotAnswers(World& world, EntityID colonist, outfits::BySlot<outfits::SlotAnswer> answers);

	/// `colonist` has left the colony or is gone, and their setup goes.
	void forgetClothing(World& world, EntityID colonist);

	/// The clothes that changed hands or were put down or away: whoever goes without something looks at these, and at what
	/// they come to see, rather than at every garment.
	using GarmentMoves = world::ChangeLog<EntityID, 256>;
	/// `item` is somebody else's now, or nobody's, or lies or is stored in a new place. Anything but clothes is left out.
	void							  garmentMoved(World& world, EntityID item);
	[[nodiscard]] const GarmentMoves* garmentMoves(const World& world);

	/// Whether `asked`, a setting of `colonist`'s, has `garment` ticked in `slot`.
	[[nodiscard]] bool isTickedBy(
		const outfits::ColonyOutfits& colony, EntityID colonist, const outfits::AskedBy& asked, assets::ClothingSlot slot,
		const assets::GarmentDef& garment, std::string_view defName
	);

	/// The garments other colonists than `colonist` are to put on, each with who is.
	[[nodiscard]] std::vector<std::pair<EntityID, EntityID>> garmentsSpokenFor(const World& world, EntityID colonist);
	/// Whose `item`, which `holder` has, is to wear: that of whoever was told to wear it, or else its owner's, or of a shared
	/// one whoever has it on them or is to put it on (`spokenFor`). kInvalidEntity for one anybody may have.
	[[nodiscard]] EntityID whoseToWear(
		const World& world, const std::vector<std::pair<EntityID, EntityID>>& spokenFor, EntityID item, EntityID holder
	);

} // namespace ecs
