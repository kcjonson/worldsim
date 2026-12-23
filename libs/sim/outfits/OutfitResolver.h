#pragma once

// Works out what one colonist should have on, and why (docs/technical/outfits.md). It walks nobody anywhere and changes
// nothing: the same question always gets the same answer, and one that is still good (stillGood) needn't be asked again.

#include "ColonyOutfits.h"
#include "Outfit.h"

#include <ecs/EntityID.h>

#include <assets/figure/FigureDef.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace outfits {

	/// A garment the colony knows of, seen from the colonist who is dressing.
	struct Garment {
		ecs::EntityID			  id = ecs::kInvalidEntity;
		const assets::GarmentDef* def = nullptr; ///< null when its definition is gone: it fits no entry and clashes with nothing
		std::string				  defName;
		std::string				  material;
		std::string				  color;
		ecs::EntityID			  owner = ecs::kInvalidEntity;	///< none for a shared one
		ecs::EntityID			  wornBy = ecs::kInvalidEntity; ///< whoever has it on, this colonist included
		float distance = 0.0F; ///< metres they would go for it; 0 for what they wear or carry, not a number for no way there
	};

	/// What a colonist's clothes have been through, which what they have on doesn't show. Kept with the colonist and
	/// changed only by the functions below.
	struct Dressing {
		/// The garment that filled an entry last. They'd sooner have it again than another as good.
		struct Usual {
			SetId		  set = kNoSet;
			Spot		  spot;
			ecs::EntityID garment = ecs::kInvalidEntity;

			bool operator==(const Usual&) const = default;
		};
		/// What a garment is to them (docs/technical/outfits.md, "What a garment is to them"), on or off. One they wear with
		/// no record is theirs, and one that is off with none is nothing to them.
		struct Record {
			ecs::EntityID garment = ecs::kInvalidEntity;
			SetId		  set = kNoSet; ///< the set they put it on for; kNoSet for one of theirs that is off

			bool operator==(const Record&) const = default;
		};

		std::vector<Usual>	usual;
		std::vector<Record> records; ///< the last to come off last

		[[nodiscard]] ecs::EntityID usualFor(SetId set, const Spot& spot) const;
		/// The set they put `garment` on for; kNoSet for none.
		[[nodiscard]] SetId setBehind(ecs::EntityID garment) const;

		bool operator==(const Dressing&) const = default;
	};

	// ─── The answer ──────────────────────────────────────────────────────────────────────────────────────

	/// Why a spot is as it is, or why an entry isn't filled, for the ui to put in words. Reason's comment says which of
	/// its parts each one fills.
	enum class Why : uint8_t {
		Fills,	   ///< the garment is on for the set: "Wearing Work Gloves for Fell trees"
		Covered,   ///< a garment chosen for another spot reaches over this one: "Covered by Nightshirt"
		Outranked, ///< a set above has the spot, with the garment or, with none, with nothing
		AskedBare, ///< the set says to wear nothing here
		LeftOut,   ///< the set is an only set, and neither it nor one above names the spot
		Asleep,	   ///< armour and packs come off to sleep
		NoneInColony,
		OutOfReach,	  ///< the garment is the nearest that would do, and too far: "No gloves within reach"
		SomeoneElses, ///< the garment is one that would do, and the colonist its owner: "The only Work Gloves are Dex's"
		InTheWay,	  ///< the garment would do, but it also covers a spot that is taken
		NotNeeded,	  ///< worn as needed, and the garment they could wear is off
		BackOn,		  ///< what had taken the garment's place is off again
		LeftAsItIs,	  ///< no set names the spot: the garment they had on, or bare
	};

	struct Reason {
		Why			  why = Why::LeftAsItIs;
		SetId		  set = kNoSet; ///< the set that decided it; the set whose entry it was, for one not filled
		ecs::EntityID garment = ecs::kInvalidEntity;
		ecs::EntityID colonist = ecs::kInvalidEntity; ///< SomeoneElses: whose it is, or whom it is kept for
		float		  distance = 0.0F;				  ///< OutOfReach: metres to the garment
		size_t		  howMany = 0;					  ///< OutOfReach and SomeoneElses: how many there are like it, 1 for the only one

		bool operator==(const Reason&) const = default;
	};

	/// An entry of a set that applies, whether or not it was the one to fill its spot.
	struct EntryAnswer {
		SetId		  set = kNoSet;
		Spot		  spot;
		ecs::EntityID garment = ecs::kInvalidEntity; ///< what fills it; none when nothing of its own does
		Reason		  reason;

		bool operator==(const EntryAnswer&) const = default;
	};

	struct SpotAnswer {
		Spot		  spot;
		ecs::EntityID garment = ecs::kInvalidEntity; ///< what is there once they are dressed; none for bare
		/// With a garment there, one of the reasons an entry isn't filled says why it is still what they had on.
		Reason reason;

		bool operator==(const SpotAnswer&) const = default;
	};

	/// One thing done between one state of dress and the next: a garment put on with what comes off for it, or, with
	/// none put on, what comes off for nothing.
	struct Step {
		ecs::EntityID			   putOn = ecs::kInvalidEntity;
		SetId					   set = kNoSet; ///< the set it is put on for; kNoSet for one that goes back on
		Spot					   spot;		 ///< the entry's
		std::vector<ecs::EntityID> takesOff;
		std::vector<ecs::EntityID> goesBackLater; ///< those of `takesOff` that go back on when they can
		/// Theirs no longer, but shared: each filled this entry before, and nothing of theirs asks for it by name.
		std::vector<ecs::EntityID> letsGo;

		bool operator==(const Step&) const = default;
	};

	/// What an answer was worked out from. A colonist whose stamp is the same has the same answer.
	struct Stamp {
		uint64_t				   outfits = 0; ///< ColonyOutfits::revision
		uint64_t				   clothes = 0; ///< Question::clothes
		std::vector<SetId>		   applying;	///< the sets whose conditions hold
		bool					   sleeping = false;
		std::vector<ecs::EntityID> wearing; ///< in order of id

		bool operator==(const Stamp&) const = default;
	};

	struct Answer {
		std::vector<EntryAnswer>   entries;		 ///< in the order they were asked
		std::vector<SpotAnswer>	   spots;		 ///< every spot there is, in order
		std::vector<ecs::EntityID> wearing;		 ///< what they have on once every step is taken, innermost first
		std::vector<Step>		   steps;		 ///< none when they are dressed as they should be
		std::vector<ecs::EntityID> becameTheirs; ///< were a set's until now
		std::vector<ecs::EntityID> unwanted;	 ///< a set's and off, and nothing to them any more
		Stamp					   stamp;
		/// How much nearer they have to come before a garment now out of reach could be within it.
		float outOfReachBy = std::numeric_limits<float>::infinity();

		[[nodiscard]] const SpotAnswer&	 at(const Spot& spot) const;
		[[nodiscard]] const EntryAnswer* entry(SetId set, const Spot& spot) const;

		bool operator==(const Answer&) const = default;
	};

	/// Everything one colonist's answer depends on.
	struct Question {
		const ColonyOutfits&	 outfits;
		const Choosing&			 choosing;
		ecs::EntityID			 colonist = ecs::kInvalidEntity;
		const Circumstances&	 circumstances;
		const Dressing&			 dressing;
		std::span<const Garment> garments; ///< every one cut for their figure, theirs and others', in any order
		/// A count that goes up whenever a garment is made, moved, given, or gone.
		uint64_t clothes = 0;
	};

	[[nodiscard]] Answer resolve(const Question& question);

	// ─── Asking no more than needed ──────────────────────────────────────────────────────────────────────

	struct StampArgs {
		const ColonyOutfits&		   outfits;
		uint64_t					   clothes = 0;
		ecs::EntityID				   colonist = ecs::kInvalidEntity;
		const Circumstances&		   circumstances;
		std::span<const ecs::EntityID> wearing;
	};

	[[nodiscard]] Stamp stampOf(const StampArgs& args);

	/// Whether `answer` still does for a colonist who has since gone `metersMoved` from where it was asked. A move alone
	/// is no reason to change, but it can bring something they lack within reach.
	[[nodiscard]] bool stillGood(const Answer& answer, const Stamp& now, float metersMoved);

	// ─── What a colonist's clothes have been through ─────────────────────────────────────────────────────

	/// Notes what an answer found their garments to be, and which of those they had on already are an entry's usual one.
	/// Done once with each new answer, before its steps.
	void settle(Dressing& dressing, const Answer& answer);

	/// Notes a step they have taken.
	void taken(Dressing& dressing, const Step& step);

	/// A garment that is gone, or no longer theirs.
	void forget(Dressing& dressing, ecs::EntityID garment);

} // namespace outfits
