#pragma once

// Each need's levels, drain, and mood cost from data: a creature's needs as its behaviors and its <creature>
// block settle them (assets::CreatureEntry), which a colonist's NeedsComponent is built from. See
// /docs/technical/queries-and-chains.md (Needs) and /docs/technical/interruptable-crafts.md (Needs in three levels).

#include "components/Needs.h"

#include <assets/Entries.h>
#include <assets/NeedLevelNames.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {

	class NeedLevels {
	  public:
		using Thresholds = std::array<float, assets::kNeedThresholdNames.size()>;

		/// Replaces every need's levels, drain, and mood cost with those of `library`'s creature `creatureName`.
		/// Returns every error, each naming the creature and the need: a need of the creature's the sim does not
		/// track, a need the sim tracks that the creature lacks, a drain with <rate> rows, and no creature of
		/// that name. Nothing is kept when there are errors.
		std::vector<std::string> load(const assets::EntryLibrary& library, std::string_view creatureName);

		/// True once a load had no errors; a colonist's needs are built only from loaded levels.
		[[nodiscard]] bool loaded() const { return isLoaded; }

		[[nodiscard]] const Thresholds& thresholdsOf(NeedType need) const { return thresholds[static_cast<std::size_t>(need)]; }
		/// Percent per game minute; 0 for a need a provider sets, which holds where it is put.
		[[nodiscard]] float drainOf(NeedType need) const { return drains[static_cast<std::size_t>(need)]; }
		/// 0 for every need of a creature with no mood.
		[[nodiscard]] float moodCostOf(NeedType need) const { return moodCosts[static_cast<std::size_t>(need)]; }

	  private:
		std::array<Thresholds, static_cast<std::size_t>(NeedType::Count)> thresholds{};
		std::array<float, static_cast<std::size_t>(NeedType::Count)>	  drains{};
		std::array<float, static_cast<std::size_t>(NeedType::Count)>	  moodCosts{};
		bool															  isLoaded = false;
	};

	/// One line for each need of `library`'s creature `creatureName` set by a provider (<setBy>) that nothing in
	/// the sim answers, which holds the need at full; for the load to log once.
	[[nodiscard]] std::vector<std::string> unansweredNeedProviders(const assets::EntryLibrary& library, std::string_view creatureName);

} // namespace ecs
