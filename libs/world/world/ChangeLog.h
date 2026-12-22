#pragma once

// A count of the changes to a set, and, once a reader asks for it, a log of what the latest changes were, so each reader
// looks at only what changed since it last looked, by the version it read then. A colonist's Memory logs the place keys
// of what he remembers and forgets, his SourceReachMemo those of his route verdicts, and the PlacementExecutor the
// entities it removes. It lives here, the lowest library they share.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <utility>

namespace world {

	/// No cap on what the log holds: its owner forgets what every reader has read (forgetBefore).
	inline constexpr std::size_t kChangeLogUnbounded = std::numeric_limits<std::size_t>::max();

	/// `Capacity` is how many of the latest changes the log names; past it the oldest is dropped, and a reader further
	/// behind looks at everything again.
	template <typename Entry, std::size_t Capacity>
	class ChangeLog {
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
			entries.push_back(std::move(entry));
			if (entries.size() > Capacity) {
				entries.pop_front();
				++loggedFrom;
			}
		}

		/// The whole set changed at once (cleared): no reader can be told what.
		void recordAll() {
			++changes;
			entries.clear();
			loggedFrom = changes;
		}

		/// Start naming what changes; until a reader asks, only the count is kept, so a set no one reads the changes of
		/// costs nothing more.
		void keep() { kept = true; }

		/// Visit each change since version() read `seen`, oldest first (one thing may come more than once). False, visiting
		/// nothing, when the log doesn't reach back that far (not kept then, more changes since than it holds, or
		/// recordAll since): the reader looks at everything again.
		template <typename Visit>
		bool forEachChangeSince(std::uint64_t seen, Visit&& visit) const {
			if (!kept || seen < loggedFrom || seen > changes) {
				return false;
			}
			for (auto entry = entries.begin() + static_cast<std::ptrdiff_t>(seen - loggedFrom); entry != entries.end(); ++entry) {
				visit(*entry);
			}
			return true;
		}

		/// Drop what came before version `first`: every reader has read it.
		void forgetBefore(std::uint64_t first) {
			while (loggedFrom < first && !entries.empty()) {
				entries.pop_front();
				++loggedFrom;
			}
		}

	  private:
		std::deque<Entry> entries; // the changes after loggedFrom, oldest first; empty until kept
		std::uint64_t	  changes = 0;
		std::uint64_t	  loggedFrom = 0; // the version the first entry moved the log from
		bool			  kept = false;
	};

} // namespace world
