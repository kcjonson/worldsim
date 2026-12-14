#pragma once

// NeedsDecaySystem - Decays colonist needs over time.
//
// Drains are per game minute, read from the frame's game seconds (TimeSystem::gameTimeScale()).
// When game is paused, needs don't decay.

#include "../ISystem.h"

#include <assets/Entries.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace conditions {
	class RowConditions;
}

namespace ecs {

struct NeedList;

/// Decays all needs over time based on game-time scaling from TimeSystem. A need's drain is multiplied by each of its
/// `<rate>` rows whose condition holds of the creature that tick (a sleeper's energy holds). See
/// /docs/technical/queries-and-chains.md (Needs).
/// Priority: 50 (runs early, before movement decisions)
class NeedsDecaySystem : public ISystem {
  public:
	void update(float deltaTime) override;

	/// Give the decay the behavior library and its compiled row conditions, whose `<rate>` rows it asks. The conditions
	/// must be the ones compiled from this library (RowConditions::compiledFrom); any others stop the game with a logged
	/// error, as does an update before this is called and a creature whose kind or need the library lacks. Both must
	/// outlive the system; whoever reloads the library rewires it.
	void setRates(const assets::EntryLibrary& wiredLibrary, const conditions::RowConditions& wiredConditions);

	[[nodiscard]] int priority() const override { return 50; }
	[[nodiscard]] const char* name() const override { return "NeedsDecay"; }

  private:
	struct Rate {
		uint32_t condition;
		float	 multiply;
	};

	/// One creature's need list matched to the library once: each slot's rate rows, by begin and end in `rates`.
	struct ListRates {
		/// Held so the list, the key, outlives its entry here.
		std::shared_ptr<const NeedList>				list;
		std::vector<Rate>							rates;
		std::vector<std::pair<uint16_t, uint16_t>> slotRates;
	};

	[[nodiscard]] const ListRates& ratesOf(const std::shared_ptr<const NeedList>& list);

	const assets::EntryLibrary*		 library = nullptr;
	const conditions::RowConditions* rowConditions = nullptr;
	std::vector<ListRates>			 matched;
};

}  // namespace ecs
