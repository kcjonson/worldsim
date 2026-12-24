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
#include <vector>

namespace ecs {

	struct ChosenClothes {
		enum class Reason : std::uint8_t { None, FirstLook, Setup, Conditions, Activity, BoundForSleep, Woke, GarmentGone };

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
	};

	/// As the log and the dev server read it.
	[[nodiscard]] const char* clothesReasonName(ChosenClothes::Reason reason);

} // namespace ecs
