#pragma once

#include "../core/PagedVector.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace geometry::globe {

	// Mixes three numbers into one that says nothing of any of them.
	inline std::uint64_t mixOf(std::uint64_t first, std::uint64_t second, std::uint64_t third) {
		std::uint64_t mix = first * 0x9E3779B97F4A7C15U;
		mix = (mix ^ (mix >> 32U) ^ second) * 0xC2B2AE3D27D4EB4FU;
		mix = (mix ^ (mix >> 32U) ^ third) * 0x9E3779B97F4A7C15U;
		return mix ^ (mix >> 32U);
	}

	// A key whose slot is in a run of 64 that all keys of one neighbourhood have, so that whoever changes things near each
	// other writes a few pages of the table and not one for each. `own` tells the keys there apart, and its low six bits say
	// where in the run each belongs.
	inline std::uint64_t keyNear(std::uint64_t neighbourhood, std::uint64_t own) {
		constexpr std::uint64_t kLow = 0xFFFFFFFFU;
		return (own & ~kLow) | ((neighbourhood << 6U) & kLow) | (own & 63U);
	}

	// core/IncrementalHashMap.h on pages that copies share, for ids by key: it grows without a pause in the same way, a few
	// slots of the old table moved by each later change. A key's low bits are its slot, so they must be mixed already.
	class PagedKeyMap {
	  public:
		static constexpr std::int32_t kNone = -1;

		// kNone when it isn't there.
		std::int32_t find(std::uint64_t key) const {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				return table[at].id;
			}
			const std::size_t at = slotIn(old, key);
			return at == kNowhere ? kNone : old[at].id;
		}

		// For a key that is there.
		void change(std::uint64_t key, std::int32_t id) {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				table.write(at).id = id;
				return;
			}
			const std::size_t at = slotIn(old, key);
			assert(at != kNowhere);
			old.write(at).id = id;
		}

		// For a key that isn't, and an id from 0 up.
		void insert(std::uint64_t key, std::int32_t id) {
			if (2 * (live + 1) > table.size()) {
				startGrowth();
			}
			place({key, id});
			++live;
			drainSome(kDrainPerChange);
		}

		// For a key that is there.
		void erase(std::uint64_t key) {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				closeGap(at);
				--live;
			} else {
				// Only marked: shifting would move an entry behind the cursor.
				const std::size_t before = slotIn(old, key);
				assert(before != kNowhere);
				old.write(before).id = kGone;
				--oldLive;
			}
			drainSome(kDrainPerChange);
		}

	  private:
		static constexpr std::int32_t kGone = -2;
		static constexpr std::size_t  kNowhere = std::numeric_limits<std::size_t>::max();
		static constexpr std::size_t  kDrainPerChange = 8; // IncrementalHashMap says why that is enough

		struct Slot {
			std::uint64_t key = 0;
			std::int32_t  id = kNone; // kNone for an empty slot, kGone for one whose key went or was moved
		};
		using Slots = PagedVector<Slot>;

		static std::size_t slotIn(const Slots& slots, std::uint64_t key) {
			if (slots.empty()) {
				return kNowhere;
			}
			const std::size_t mask = slots.size() - 1;
			for (std::size_t at = key & mask;; at = (at + 1) & mask) {
				const Slot& slot = slots[at];
				if (slot.id == kNone) {
					return kNowhere;
				}
				if (slot.key == key && slot.id != kGone) {
					return at;
				}
			}
		}

		void place(const Slot& slot) {
			const std::size_t mask = table.size() - 1;
			std::size_t		  at = slot.key & mask;
			while (table[at].id != kNone) {
				at = (at + 1) & mask;
			}
			table.write(at) = slot;
		}

		// So that every run of probes stays unbroken. Nothing in `table` is kGone.
		void closeGap(std::size_t gap) {
			const std::size_t mask = table.size() - 1;
			for (std::size_t at = (gap + 1) & mask; table[at].id != kNone; at = (at + 1) & mask) {
				const Slot slot = table[at];
				if (((at - (slot.key & mask)) & mask) >= ((at - gap) & mask)) {
					table.write(gap) = slot;
					gap = at;
				}
			}
			table.write(gap) = Slot{};
		}

		void startGrowth() {
			drainSome(old.size()); // a growth still going on ends first
			const std::size_t size = table.empty() ? 64 : 2 * table.size();
			old = std::exchange(table, Slots{});
			oldLive = std::exchange(live, 0);
			cursor = 0;
			table.growTo(size);
		}

		void drainSome(std::size_t slots) {
			for (std::size_t each = 0; each < slots && cursor < old.size(); ++each, ++cursor) {
				if (const Slot slot = old[cursor]; slot.id >= 0) {
					place(slot);
					old.write(cursor).id = kGone;
					++live;
					--oldLive;
				}
			}
			if (!old.empty() && oldLive == 0) {
				old = {};
				cursor = 0;
			}
		}

		Slots		table;
		Slots		old; // being emptied into the other
		std::size_t live = 0;
		std::size_t oldLive = 0;
		std::size_t cursor = 0;
	};

} // namespace geometry::globe
