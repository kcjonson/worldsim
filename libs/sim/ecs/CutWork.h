#pragma once

// The work done on each part-cut plant or rock, by the place key Memory and the claims name it by, in the units of its
// harvestable's durability. A cut put down leaves its work here for whoever cuts next. Kept apart from the chunks, so it
// outlives one unloading. ActionSystem owns the one instance.

#include "PlaceKey.h"

#include <map>

namespace ecs {

	class CutWork {
	  public:
		/// A cut of the thing starts, on whatever was done before.
		void start(const PlaceKey& thing) { done.try_emplace(thing); }

		/// Nothing for a thing forgotten since the cut started: it is gone, or another's cut finished it.
		void add(const PlaceKey& thing, float work) {
			if (const auto found = done.find(thing); found != done.end()) {
				found->second += work;
			}
		}

		/// The thing's cut is finished, or the thing is gone.
		void forget(const PlaceKey& thing) { done.erase(thing); }

		[[nodiscard]] float doneOn(const PlaceKey& thing) const {
			const auto found = done.find(thing);
			return found != done.end() ? found->second : 0.0F;
		}

		/// Every thing a cut was started on, in place key order.
		[[nodiscard]] const std::map<PlaceKey, float>& all() const { return done; }

	  private:
		std::map<PlaceKey, float> done;
	};

} // namespace ecs
