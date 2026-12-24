#pragma once

// ChosenClothes Component
//
// What a colonist last chose to wear, and what was asked of them then, so they choose again only for a new reason
// (AIDecisionSystem::chooseClothes). On whoever has looked at their clothes once.
//
// Related docs:
// - /docs/technical/outfits.md (When they choose)

#include "../EntityID.h"

#include <outfits/PutOnFor.h>

#include <assets/Entries.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ecs {

	struct ChosenClothes {
		enum class Reason : std::uint8_t { None, FirstLook, Setup, Conditions, Activity, BoundForSleep, Woke, GarmentGone, TurnedUp };

		/// What is asked of them at one moment.
		struct Asked {
			std::uint64_t					  revision = 0;	  ///< ColonyOutfits::revisionOf them
			std::vector<outfits::ConditionId> conditions;	  ///< those that hold
			std::vector<std::size_t>		  amounts;		  ///< the definitions with an amount that hold, by index
			std::vector<EntityID>			  keptFromThem; ///< what they were told to wear and can't have yet: another colonist has it, or it is being put down

			bool operator==(const Asked&) const = default;
		};

		Asked  asked;
		Reason reason = Reason::None; ///< of the last choice
		double chosenAt = 0.0;		  ///< simulation seconds

		/// The kinds of work they are at a real stretch of: each one a condition of theirs names.
		std::vector<assets::EntryHandle<assets::WorkRow>> activities;
		std::optional<double>							  idleSince;

		/// From setting off to bed until they are up. `sleepAsks` says it asks for other clothes than being up does; with it
		/// unset they sleep in what they have on, and nothing is chosen for it.
		bool forBed = false;
		bool sleepAsks = false;

		std::vector<EntityID> wearing; ///< what they'd have on once they have changed, packs left out
		/// Chosen and never put on, since it couldn't be reached or taken off them again: not chosen again until something
		/// else gives a reason, or they'd go for it for ever.
		std::vector<EntityID> gaveUp;

		struct Replaced {
			EntityID garment = kInvalidEntity;
			EntityID by = kInvalidEntity;
		};
		/// Shared, and put away, once `by` is on.
		std::vector<Replaced> replaced;

		/// What they went without as they last chose, for them to look again once a garment that would do turns up.
		struct Lacking {
			using Kind = std::pair<std::uint32_t, std::string>; ///< a garment's definition and its material

			std::vector<std::uint32_t> wouldDo; ///< the garment definitions, sorted; empty for somebody who lacks nothing
			std::vector<Kind>		   offered; ///< of those, what they could have had, and rather didn't
			/// Of those, near enough and seen, and not to be had: no way there, or another colonist is at it.
			std::vector<EntityID> outOfReach;
			float				  farthest = 0.0F; ///< metres they walk for one; 0 before they have chosen

			// What had changed as they last looked for one.
			std::uint64_t memory = 0;	///< Memory::worldEntityChanges
			std::uint64_t garments = 0; ///< garmentMoves
			std::uint64_t colony = 0;	///< ColonyOutfits::revision
			double		  lookedAt = 0.0;
		};
		Lacking lacking;
	};

	/// As the log and the dev server read it.
	[[nodiscard]] const char* clothesReasonName(ChosenClothes::Reason reason);

} // namespace ecs
