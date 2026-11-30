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
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	using NeedThresholds = std::array<float, assets::kNeedThresholdNames.size()>;

	/// One need of a creature's list.
	struct NeedLevel {
		assets::NeedId id;
		/// The need's id as written (hunger), and its label (Hunger).
		std::string name;
		std::string label;
		/// The hand-written code's handle for it; Count for a need that code does not name.
		NeedType	   type = NeedType::Count;
		NeedThresholds thresholds{};
		/// Percent per game minute; 0 for a need a provider sets, which holds where it is put.
		float drain = 0.0F;
		/// 0 for every need of a creature with no mood.
		float moodCost = 0.0F;
	};

	/// A creature's needs in its order, and the slot of each need type it has. Shared by every creature of the kind.
	struct NeedList {
		std::vector<NeedLevel> needs;
		/// Each need type's slot in `needs`; kNoNeedSlot for one the creature lacks.
		std::array<uint8_t, kNeedTypeCount> typeSlots{};
	};

	class NeedLevels {
	  public:
		using Thresholds = NeedThresholds;

		/// Replaces the list with that of `library`'s creature `creatureName`. Returns every error, each naming the
		/// creature: no creature of that name, more needs than a creature holds (kNeedCapacity), a need's drain with
		/// <rate> rows, and a need the hand-written needs code meets (NeedsComponent::kActionableNeeds) it lacks.
		/// Nothing is kept when there are errors.
		std::vector<std::string> load(const assets::EntryLibrary& library, std::string_view creatureName);

		/// True once a load had no errors; a colonist's needs are built only from loaded levels.
		[[nodiscard]] bool loaded() const { return list != nullptr; }

		/// The creature's needs, in its order.
		[[nodiscard]] std::span<const NeedLevel> needs() const {
			return list != nullptr ? std::span<const NeedLevel>(list->needs) : std::span<const NeedLevel>();
		}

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
