#pragma once

// A creature's need list from data: each need its behaviors and its <creature> block bring (assets::CreatureEntry), in
// the creature's order, with its levels, drain, and mood cost, which a colonist's NeedsComponent is built from. See
// /docs/technical/queries-and-chains.md (Needs) and /docs/technical/interruptable-crafts.md (Needs in three levels).

#include "components/Needs.h"

#include <assets/Entries.h>
#include <assets/NeedLevelNames.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	using NeedThresholds = std::array<float, assets::kNeedThresholdNames.size()>;

	/// One need of a creature's list.
	struct NeedLevel {
		/// The need's id as written (hunger), and its label (Hunger).
		std::string name;
		std::string	   label;
		/// The label of the behavior that brings it (Eating); empty for a creature's own need, and for a behavior that gives
		/// none.
		std::string	   behaviorLabel;
		NeedThresholds thresholds{};
		/// Percent per game minute; 0 for a need a provider sets, which holds where it is put.
		float drain = 0.0F;
		/// 0 for every need of a creature with no mood.
		float moodCost = 0.0F;
	};

	/// A creature's needs in its order, which is the order two of its equally pressing needs go in. Shared by every creature
	/// of the kind.
	struct NeedList {
		/// The creature's definition name, which a system holding a library finds the creature's entry by (NeedsDecaySystem
		/// its needs' rate rows).
		std::string			   creature;
		/// Whether the creature has a mood (its <creature mood>); MoodSystem keeps one only for a creature that does.
		bool				   mood = false;
		std::vector<NeedLevel> needs;
	};

	class NeedLevels {
	  public:
		using Thresholds = NeedThresholds;

		/// Replaces the list with that of `library`'s creature `creatureName`. Returns every error, each naming the
		/// creature: no creature of that name, and more needs than a creature holds (kNeedCapacity). Nothing is kept when
		/// there are errors. A drain's <rate> rows are the decay's (NeedsDecaySystem::setRates), not the list's.
		std::vector<std::string> load(const assets::EntryLibrary& library, std::string_view creatureName);

		/// True once a load had no errors; a colonist's needs are built only from loaded levels.
		[[nodiscard]] bool loaded() const { return list != nullptr; }

		/// The creature's list, which every colonist's needs built from these share; null until a load succeeds.
		[[nodiscard]] const std::shared_ptr<const NeedList>& shared() const { return list; }

	  private:
		std::shared_ptr<const NeedList> list;
	};

	/// The slots in creatures' need lists of one library's need ids: what lets a system holding entries of a library (its
	/// chains' rows and steps, its actions' rows) act on a creature's needs. Each list is matched by name once, the first
	/// time a creature of it is asked about, and kept; after that a need is an index and a slot. A list may come from
	/// another library than the entries (a test's synthetic chains on the shipped human), which is why it goes by name.
	class NeedSlots {
	  public:
		/// The library's need ids, by NeedId index; forgets every list matched before.
		void wire(std::vector<std::string> needIds);

		/// The slot of the library's need `id` in `needs`' list; kNoNeedSlot for a need the creature lacks.
		[[nodiscard]] uint8_t slotOf(const NeedsComponent& needs, assets::NeedId id) const;

	  private:
		struct Matched {
			/// Held so the list, the key, outlives its entry here.
			std::shared_ptr<const NeedList> list;
			std::vector<uint8_t>			slots;
		};

		std::vector<std::string>	 names;
		mutable std::vector<Matched> matched;
	};

	/// One line for each need of `library`'s creature `creatureName` set by a provider (<setBy>) that nothing in
	/// the sim answers, which holds the need at full; for the load to log once.
	[[nodiscard]] std::vector<std::string> unansweredNeedProviders(const assets::EntryLibrary& library, std::string_view creatureName);

} // namespace ecs
