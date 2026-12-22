#pragma once

// A count of the changes to a set of place keys, and, once a reader asks for it, a log of the keys the latest changes
// were on, so the reader looks at only what changed since it last looked. Memory keeps one for the world entities it
// remembers, SourceReachMemo one for its route verdicts; MarkSystem reads both.

#include "PlaceKey.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecs {

	class PlaceKeyChangeLog {
	  public:
		/// How many of the latest changes the log names.
		static constexpr std::size_t kCapacity = 1024;

		/// Moves on every change, so a reader can tell by one compare that nothing changed.
		[[nodiscard]] std::uint64_t version() const { return changes; }

		/// The set changed at `key`.
		void record(PlaceKey key) {
			if (!keys.empty()) {
				keys[changes % kCapacity] = key;
			}
			++changes;
		}

		/// The whole set changed at once (cleared): no reader can be told which keys.
		void recordAll() {
			++changes;
			loggedFrom = changes;
		}

		/// Start naming the keys changes are on; until a reader asks, only the count is kept, so a set no one reads the
		/// keys of costs nothing more.
		void keep() {
			if (keys.empty()) {
				keys.resize(kCapacity);
				loggedFrom = changes;
			}
			assert(keys.size() == kCapacity && "the log holds exactly kCapacity keys once kept");
		}

		/// Visit the key of each change since version() read `seen`, oldest first (a key may come more than once). False,
		/// visiting nothing, when the log doesn't reach back that far (not kept then, more changes since than it holds, or
		/// recordAll since): the reader looks at everything again.
		template <typename Visit>
		bool forEachChangeSince(std::uint64_t seen, Visit&& visit) const {
			if (keys.empty() || seen < loggedFrom || seen > changes || changes - seen > kCapacity) {
				return false;
			}
			for (std::uint64_t change = seen; change < changes; ++change) {
				visit(keys[change % kCapacity]);
			}
			return true;
		}

	  private:
		std::vector<PlaceKey> keys; // change n at n % kCapacity; empty until kept
		std::uint64_t		  changes = 0;
		std::uint64_t		  loggedFrom = 0; // the first change the log names
	};

} // namespace ecs
