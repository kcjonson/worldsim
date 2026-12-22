#pragma once

// A count of the changes to a set, and, once a reader asks for it, a log of what the latest changes were, so each reader
// looks at only what changed since it last looked, by the version it read then.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace world {

	/// No cap on what the log holds: its owner forgets what every reader has read (forgetBefore).
	inline constexpr std::size_t kChangeLogUnbounded = std::numeric_limits<std::size_t>::max();

	/// `Capacity` is how many of the latest changes the log names, in a ring allocated once when kept; past it the oldest
	/// is overwritten, and a reader further behind looks at everything again. An unbounded log grows until forgetBefore.
	template <typename Entry, std::size_t Capacity>
	class ChangeLog {
		static constexpr bool kBounded = Capacity != kChangeLogUnbounded;

	  public:
		static constexpr std::size_t kCapacity = Capacity;

		/// Moves on every change, so a reader can tell by one compare that nothing changed.
		[[nodiscard]] std::uint64_t version() const { return changes; }

		/// The set changed by `entry`.
		void record(Entry entry) {
			++changes;
			if (!kept) {
				loggedFrom = changes;
				return;
			}
			if constexpr (kBounded) {
				entries[(changes - 1) % Capacity] = std::move(entry);
				if (changes - loggedFrom > Capacity) {
					loggedFrom = changes - Capacity;
				}
			} else {
				entries.push_back(std::move(entry));
			}
		}

		/// The whole set changed at once (cleared): no reader can be told what.
		void recordAll() {
			++changes;
			loggedFrom = changes;
			if constexpr (!kBounded) {
				entries.clear();
			}
		}

		/// Start naming what changes; until a reader asks, only the count is kept, so a set no one reads the changes of
		/// costs nothing more.
		void keep() {
			if (kept) {
				return;
			}
			kept = true;
			if constexpr (kBounded) {
				entries.resize(Capacity);
			}
		}

		/// Visit each change since version() read `seen`, oldest first (one thing may come more than once). False, visiting
		/// nothing, when the log doesn't reach back that far (not kept then, more changes since than it holds, or
		/// recordAll since): the reader looks at everything again.
		template <typename Visit>
		bool forEachChangeSince(std::uint64_t seen, Visit&& visit) const {
			if (!kept || seen < loggedFrom || seen > changes) {
				return false;
			}
			if constexpr (kBounded) {
				for (std::uint64_t change = seen; change < changes; ++change) {
					visit(entries[change % Capacity]);
				}
			} else {
				for (auto entry = entries.begin() + static_cast<std::ptrdiff_t>(seen - loggedFrom); entry != entries.end(); ++entry) {
					visit(*entry);
				}
			}
			return true;
		}

		/// Drop what came before version `first`: every reader has read it.
		void forgetBefore(std::uint64_t first)
			requires(!kBounded)
		{
			while (loggedFrom < first && !entries.empty()) {
				entries.pop_front();
				++loggedFrom;
			}
		}

		/// How many changes the log holds now.
		[[nodiscard]] std::size_t held() const { return kept ? static_cast<std::size_t>(changes - loggedFrom) : 0; }

	  private:
		// Bounded: change n (version n) at (n - 1) % Capacity, Capacity slots once kept. Unbounded: the changes after
		// loggedFrom, oldest first.
		std::conditional_t<kBounded, std::vector<Entry>, std::deque<Entry>> entries;
		std::uint64_t														changes = 0;
		std::uint64_t loggedFrom = 0; // the version the oldest held change moved the log from
		bool		  kept = false;
	};

} // namespace world
