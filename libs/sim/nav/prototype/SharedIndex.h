#pragma once

#include "SharedVector.h"

#include <globe/Place.h>
#include <globe/SpaceGrid.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

// The game's core/IncrementalHashMap.h, globe/IdsByHash.h, and globe/SpaceGrid.h on shared pages (SharedVector.h).
//
// With one difference beside the storage: what is near on the ground is near in the tables. A key's low six bits say where in
// a run of 64 slots it belongs and the rest which run, so a patch writes a few pages of an index instead of one for every key.

namespace geometry::globe {

	inline std::uint32_t nearbyKey(std::uint32_t coarse, std::uint32_t fine) {
		return (coarse << 6U) | (fine & 63U);
	}

	inline std::uint32_t mixedKey(std::uint64_t first, std::uint64_t second, std::uint64_t third) {
		std::uint64_t mixed = first * 0x9E3779B97F4A7C15U;
		mixed = (mixed ^ (mixed >> 32U) ^ second) * 0xC2B2AE3D27D4EB4FU;
		mixed = (mixed ^ (mixed >> 32U) ^ third) * 0x9E3779B97F4A7C15U;
		return static_cast<std::uint32_t>(mixed >> 32U);
	}

	// By the 4 m a place is in.
	inline std::uint32_t runOf(const Place& place) {
		constexpr int kShift = 12;
		return mixedKey(
			static_cast<std::uint64_t>(place.x >> kShift),
			static_cast<std::uint64_t>(place.y >> kShift),
			static_cast<std::uint64_t>(place.z >> kShift)
		);
	}
	inline std::uint32_t keyOf(const Place& place) {
		return nearbyKey(runOf(place), static_cast<std::uint32_t>(std::hash<Place>{}(place)));
	}
	inline std::uint32_t keyOf(const Place& from, const Place& to) {
		return nearbyKey(runOf(from), static_cast<std::uint32_t>(std::hash<Place>{}(from) * 31 + std::hash<Place>{}(to)));
	}

	class SharedKeyMap {
	  public:
		explicit SharedKeyMap(ShareWriter& writer)
			: table(writer, Slot{}),
			  old(writer, Slot{}) {}
		SharedKeyMap(const SharedKeyMap& other, const Carry& carry)
			: table(other.table, carry),
			  old(other.old, carry),
			  live(other.live),
			  oldLive(other.oldLive),
			  cursor(other.cursor) {}

		// -1 for none.
		std::int32_t find(std::uint32_t key) const {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				return table[at].value;
			}
			const std::size_t at = slotIn(old, key);
			return at == kNowhere ? -1 : old[at].value;
		}

		// For a key that is there.
		void change(std::uint32_t key, std::int32_t value) {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				table.write(at).value = value;
				return;
			}
			const std::size_t at = slotIn(old, key);
			assert(at != kNowhere);
			old.write(at).value = value;
		}

		// For a key that isn't.
		void insert(std::uint32_t key, std::int32_t value) {
			if (2 * (live + 1) > table.size()) {
				startGrowth();
			}
			place(key, value);
			++live;
			drain();
		}

		// For a key that is there.
		void erase(std::uint32_t key) {
			if (const std::size_t at = slotIn(table, key); at != kNowhere) {
				closeGap(at);
				--live;
			} else {
				// Only marked: shifting would move an entry behind the cursor.
				const std::size_t before = slotIn(old, key);
				assert(before != kNowhere);
				old.write(before).state = State::Gone;
				--oldLive;
			}
			drain();
		}

		// SharedVector's.
		void countCopied(const SharedKeyMap& base, CopiedPages& copied) const {
			const bool hasGrown = table.size() != base.table.size();
			(hasGrown ? old : table).countCopied(base.table, copied);
			if (!hasGrown) {
				old.countCopied(base.old, copied);
			}
		}

	  private:
		enum class State : std::uint8_t { Empty, Full, Gone };
		struct Slot {
			std::uint32_t key = 0;
			std::int32_t  value = 0;
			State		  state = State::Empty;
		};
		using Slots = SharedVector<Slot, 64>;

		static constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();
		static constexpr std::size_t kDrainPerOperation = 8;

		static std::size_t slotIn(const Slots& slots, std::uint32_t key) {
			if (slots.empty()) {
				return kNowhere;
			}
			const std::size_t mask = slots.size() - 1;
			for (std::size_t at = key & mask;; at = (at + 1) & mask) {
				const Slot& slot = slots[at];
				if (slot.state == State::Empty) {
					return kNowhere;
				}
				if (slot.state == State::Full && slot.key == key) {
					return at;
				}
			}
		}

		void place(std::uint32_t key, std::int32_t value) {
			const std::size_t mask = table.size() - 1;
			std::size_t		  at = key & mask;
			while (table[at].state == State::Full) {
				at = (at + 1) & mask;
			}
			table.write(at) = {key, value, State::Full};
		}

		// So that every run of probes stays unbroken.
		void closeGap(std::size_t gap) {
			const std::size_t mask = table.size() - 1;
			for (std::size_t at = (gap + 1) & mask; table[at].state == State::Full; at = (at + 1) & mask) {
				const Slot slot = table[at];
				if (((at - (slot.key & mask)) & mask) >= ((at - gap) & mask)) {
					table.write(gap) = slot;
					gap = at;
				}
			}
			table.write(gap) = Slot{};
		}

		void startGrowth() {
			while (!old.empty()) {
				drainSome(old.size());
			}
			std::swap(old, table);
			oldLive = std::exchange(live, 0);
			cursor = 0;
			table.growTo(old.empty() ? 64 : 2 * old.size());
			if (oldLive == 0) {
				old.clear();
			}
		}

		void drain() {
			if (!old.empty()) {
				drainSome(kDrainPerOperation);
			}
		}

		void drainSome(std::size_t slots) {
			for (std::size_t each = 0; each < slots && cursor < old.size(); ++each, ++cursor) {
				if (old[cursor].state == State::Full) {
					Slot& slot = old.write(cursor);
					place(slot.key, slot.value);
					slot.state = State::Gone;
					++live;
					--oldLive;
				}
			}
			if (cursor >= old.size() || oldLive == 0) {
				old.clear();
				cursor = 0;
			}
		}

		Slots		table;
		Slots		old; // being emptied into the other, a few slots an operation
		std::size_t live = 0;
		std::size_t oldLive = 0;
		std::size_t cursor = 0;
	};

	class SharedIds {
	  public:
		explicit SharedIds(ShareWriter& writer)
			: firstWith(writer),
			  nextWith(writer, -1) {}
		SharedIds(const SharedIds& other, const Carry& carry)
			: firstWith(other.firstWith, carry),
			  nextWith(other.nextWith, carry),
			  count(other.count) {}

		// The id under `key` that `same` says is the one, or -1.
		template <typename Same>
		std::int32_t find(std::uint32_t key, const Same& same) const {
			std::int32_t id = firstWith.find(key);
			while (id >= 0 && !same(id)) {
				id = nextWith[static_cast<std::size_t>(id)];
			}
			return id;
		}

		std::size_t size() const { return count; }

		// For an id that isn't in it.
		void insert(std::uint32_t key, std::int32_t id) {
			++count;
			const std::int32_t first = firstWith.find(key);
			nextWith.growTo(static_cast<std::size_t>(id) + 1);
			if (nextWith[static_cast<std::size_t>(id)] != first) {
				nextWith.write(static_cast<std::size_t>(id)) = first;
			}
			if (first < 0) {
				firstWith.insert(key, id);
			} else {
				firstWith.change(key, id);
			}
		}

		// For an id put in under the same key.
		void erase(std::uint32_t key, std::int32_t id) {
			--count;
			const std::int32_t next = nextWith[static_cast<std::size_t>(id)];
			std::int32_t	   at = firstWith.find(key);
			if (at == id) {
				if (next < 0) {
					firstWith.erase(key);
				} else {
					firstWith.change(key, next);
				}
				return;
			}
			while (nextWith[static_cast<std::size_t>(at)] != id) {
				at = nextWith[static_cast<std::size_t>(at)];
			}
			nextWith.write(static_cast<std::size_t>(at)) = next;
		}

		// SharedVector's.
		void countCopied(const SharedIds& base, CopiedPages& copied) const {
			firstWith.countCopied(base.firstWith, copied);
			nextWith.countCopied(base.nextWith, copied);
		}

	  private:
		SharedKeyMap					firstWith;
		SharedVector<std::int32_t, 512> nextWith; // by id: another with the same key, or -1
		std::size_t						count = 0;
	};

	// The ids of an array that can be given out: those given back, and then new ones.
	//
	// The last given back is the first given out, as in the game. After long play that hands a patch ids from all over the
	// array, and each is on a page of its own to copy. By block they come from one block of 64 until it has none, and then from
	// another at least half free, or a new one. So a patch that takes many writes few pages, however long the play has gone on,
	// and at most half the array lies idle.
	class SharedFreeIds {
	  public:
		struct Args {
			bool		 isByBlock = false;
			std::int32_t area = 0; // by block alone: gives new blocks that none of the others gives
			std::int32_t areas = 1;
		};

		SharedFreeIds(ShareWriter& writer, const Args& args)
			: args(args),
			  ready(writer, 0),
			  freeIn(writer, 0) {}
		SharedFreeIds(const SharedFreeIds& other, const Carry& carry)
			: args(other.args),
			  ready(other.ready, carry),
			  freeIn(other.freeIn, carry),
			  open(other.open),
			  made(other.made),
			  moves(other.moves) {}

		std::int32_t take() {
			++moves;
			if (!args.isByBlock) {
				if (ready.empty()) {
					return made++;
				}
				const std::int32_t id = ready.back();
				ready.pop_back();
				return id;
			}
			if (open < 0 || freeIn[static_cast<std::size_t>(open)] == 0) {
				openAnother();
			}
			std::uint64_t&	   free = freeIn.write(static_cast<std::size_t>(open));
			const std::int32_t slot = std::countr_zero(free);
			free &= free - 1;
			return open * kBlock + slot;
		}

		// For an id that was taken, by this one or another area's.
		void giveBack(std::int32_t id) {
			++moves;
			if (!args.isByBlock) {
				ready.push_back(id);
				return;
			}
			const std::int32_t block = id / kBlock;
			std::uint64_t&	   free = freeIn.make(static_cast<std::size_t>(block));
			free |= std::uint64_t{1} << (id % kBlock);
			// Just as it becomes half free, so once until it has been open again.
			if (block != open && std::popcount(free) == kBlock / 2) {
				ready.push_back(block);
			}
		}

		// How many there are, given out or not.
		std::int32_t slots() const { return made; }

		// Makes the changes here that `next` has made to `base`. False where this one has given or taken any since.
		bool takeOver(const SharedFreeIds& base, const SharedFreeIds& next) {
			if (next.moves == base.moves) {
				return true;
			}
			if (moves != base.moves) {
				return false;
			}
			ready.copyChanges(base.ready, next.ready);
			freeIn.copyChanges(base.freeIn, next.freeIn);
			open = next.open;
			made = next.made;
			moves = next.moves;
			return true;
		}

		// SharedVector's.
		void countCopied(const SharedFreeIds& base, CopiedPages& copied) const {
			ready.countCopied(base.ready, copied);
			freeIn.countCopied(base.freeIn, copied);
		}

	  private:
		static constexpr std::int32_t kBlock = 64;
		static constexpr std::int32_t kBlocksTogether = 16; // of one area's new ones

		void openAnother() {
			if (!ready.empty()) {
				open = ready.back();
				ready.pop_back();
				return;
			}
			const std::int32_t block = made / kBlock;
			open = (block / kBlocksTogether * args.areas + args.area) * kBlocksTogether + block % kBlocksTogether;
			freeIn.make(static_cast<std::size_t>(open)) = ~std::uint64_t{0};
			made += kBlock;
		}

		Args							args;
		SharedVector<std::int32_t, 128> ready;	// ids given back, or by block the blocks at least half free
		SharedVector<std::uint64_t, 64> freeIn; // by block: a bit for each id that can be taken
		std::int32_t					open = -1;
		std::int32_t					made = 0;
		std::uint64_t					moves = 0; // ids taken and given back, ever
	};

	class SharedGrid {
	  public:
		explicit SharedGrid(ShareWriter& writer)
			: boxes(writer, kNowhere),
			  lists(writer, Entries{}),
			  listIds(writer, {.isByBlock = true}), // no result hangs on which list a cell has
			  cells(writer) {}
		SharedGrid(const SharedGrid& other, const Carry& carry)
			: boxes(other.boxes, carry),
			  lists(other.lists, carry),
			  listIds(other.listIds, carry),
			  cells(other.cells, carry),
			  idsAt(other.idsAt) {}

		// For an id that isn't in it. Ids index an array, so they should be small.
		void insert(std::int32_t id, const SpaceBox& box) {
			boxes.make(static_cast<std::size_t>(id)) = box;
			const int level = levelFor(box);
			++idsAt[static_cast<std::size_t>(level)];
			forEachFace(box, [&](int face) {
				const FaceBox flat = flatOn(face, box);
				return forEachCell(level, face, flat, [&](const Cell& cell) {
					add(cell.key, {id, partIn(cell, level, flat)});
					return false;
				});
			});
		}

		// For an id that is in it.
		void erase(std::int32_t id) {
			const SpaceBox box = boxes[static_cast<std::size_t>(id)];
			const int	   level = levelFor(box);
			--idsAt[static_cast<std::size_t>(level)];
			forEachFace(box, [&](int face) {
				return forEachCell(level, face, flatOn(face, box), [&](const Cell& cell) {
					take(cell.key, id);
					return false;
				});
			});
			boxes.write(static_cast<std::size_t>(id)) = kNowhere;
		}

		// SharedVector's.
		void countCopied(const SharedGrid& base, CopiedPages& ofBoxes, CopiedPages& ofLists, CopiedPages& ofCells) const {
			boxes.countCopied(base.boxes, ofBoxes);
			lists.countCopied(base.lists, ofLists);
			listIds.countCopied(base.listIds, ofLists);
			cells.countCopied(base.cells, ofCells);
		}

		// The box an id in it was put in with.
		const SpaceBox& boxOf(std::int32_t id) const { return boxes[static_cast<std::size_t>(id)]; }

		// Makes the changes here that `next` has made to `base`, which both came from. False where this one has changed one of
		// the same ids since.
		bool takeOver(const SharedGrid& base, const SharedGrid& next) {
			std::vector<std::int32_t> changed;
			bool					  isAlone = true;
			next.boxes.eachChangedSince(base.boxes, isSameBox, [&](std::size_t id) {
				changed.push_back(static_cast<std::int32_t>(id));
				isAlone = isAlone && isSameBox(boxes.valueAt(id), base.boxes.valueAt(id));
			});
			if (!isAlone) {
				return false;
			}
			for (const std::int32_t id : changed) {
				if (!isSameBox(base.boxes.valueAt(static_cast<std::size_t>(id)), kNowhere)) {
					erase(id);
				}
			}
			for (const std::int32_t id : changed) {
				if (const SpaceBox& box = next.boxes.valueAt(static_cast<std::size_t>(id)); !isSameBox(box, kNowhere)) {
					insert(id, box);
				}
			}
			return true;
		}

		// Calls `visit(id)` for every id whose box meets this one until it returns true, and returns whether it did. An id comes
		// once for each face that both boxes reach, so near an edge of the cube it can come again.
		template <typename Visit>
		bool any(const SpaceBox& box, const Visit& visit) const {
			double cellCount = 0.0;
			for (int level = 0; level < kLevels; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] > 0) {
					forEachFace(box, [&](int face) {
						const FaceBox flat = flatOn(face, box);
						cellCount += static_cast<double>(cellAt(level, flat.high[0]) - cellAt(level, flat.low[0]) + 1) *
									 static_cast<double>(cellAt(level, flat.high[1]) - cellAt(level, flat.low[1]) + 1);
						return false;
					});
				}
			}
			if (cellCount > static_cast<double>(boxes.size())) {
				for (std::int32_t id = 0; id < static_cast<std::int32_t>(boxes.size()); ++id) {
					if (boxes[static_cast<std::size_t>(id)].meets(box) && visit(id)) {
						return true;
					}
				}
				return false;
			}
			return forEachFace(box, [&](int face) {
				const FaceBox flat = flatOn(face, box);
				for (int level = 0; level < kLevels; ++level) {
					if (idsAt[static_cast<std::size_t>(level)] == 0) {
						continue;
					}
					const std::array first{cellAt(level, flat.low[0]), cellAt(level, flat.low[1])};
					const bool		 found = forEachCell(level, face, flat, [&](const Cell& cell) {
						  const Part asked = partIn(cell, level, flat);
						  for (std::int32_t at = cells.find(cell.key); at != kNone;) {
							  const Entries& entries = lists[static_cast<std::size_t>(at)];
							  for (std::int32_t slot = 0; slot < entries.count; ++slot) {
								  const Entry& entry = entries.held[static_cast<std::size_t>(slot)];
								  if (!entry.part.meets(asked)) {
									  continue;
								  }
								  // From the first cell the two boxes share, and no other.
								  const SpaceBox& other = boxes[static_cast<std::size_t>(entry.id)];
								  const FaceBox	  otherFlat = flatOn(face, other);
								  if (other.meets(box) && cell.at[0] == std::max(first[0], cellAt(level, otherFlat.low[0])) &&
									  cell.at[1] == std::max(first[1], cellAt(level, otherFlat.low[1])) && visit(entry.id)) {
									  return true;
								  }
							  }
							  at = entries.next;
						  }
						  return false;
					  });
					if (found) {
						return true;
					}
				}
				return false;
			});
		}

		// The same for the boxes that hold one spot, in a fraction of the time: whatever holds the spot is in the
		// one cell of each size that the spot is in, on a face it is over. An id can come again where two of its cells share a hash.
		template <typename Visit>
		bool anyAt(const glm::i64vec3& spot, const Visit& visit) const {
			const SpaceBox box{spot, spot};
			int			   face = 0;
			forEachFace(box, [&face](int over) {
				face = over;
				return true;
			});
			const FaceBox flat = flatOn(face, box);
			for (int level = 0; level < kLevels; ++level) {
				if (idsAt[static_cast<std::size_t>(level)] == 0) {
					continue;
				}
				const Cell cell = cellOf(level, face, cellAt(level, flat.low[0]), cellAt(level, flat.low[1]));
				const Part asked = partIn(cell, level, flat);
				for (std::int32_t at = cells.find(cell.key); at != kNone;) {
					const Entries& entries = lists[static_cast<std::size_t>(at)];
					for (std::int32_t slot = 0; slot < entries.count; ++slot) {
						const Entry& entry = entries.held[static_cast<std::size_t>(slot)];
						if (entry.part.meets(asked) && boxes[static_cast<std::size_t>(entry.id)].meets(box) && visit(entry.id)) {
							return true;
						}
					}
					at = entries.next;
				}
			}
			return false;
		}

		// Adds every id whose box meets this one to `out`, one near an edge of the cube more than once.
		void find(const SpaceBox& box, std::vector<std::int32_t>& out) const {
			any(box, [&out](std::int32_t id) {
				out.push_back(id);
				return false;
			});
		}

		// The ids whose boxes meet this one, ascending, each once.
		std::vector<std::int32_t> idsIn(const SpaceBox& box) const {
			std::vector<std::int32_t> ids;
			find(box, ids);
			std::ranges::sort(ids);
			ids.erase(std::ranges::unique(ids).begin(), ids.end());
			return ids;
		}

	  private:
		static constexpr std::int32_t kNone = -1;
		static constexpr int		  kLevels = 15;
		static constexpr int		  kPartBits = 8;
		static constexpr int		  kLeastPartBits = 3; // of the smallest cells, which are 2 m
		static constexpr int		  partShift(int level) { return kLeastPartBits + 2 * level; }
		static constexpr int		  cellShift(int level) { return kPartBits + partShift(level); }
		static constexpr std::int64_t sideAt(int level) { return std::int64_t{1} << cellShift(level); }

		// Meets nothing.
		static constexpr SpaceBox kNowhere{
			glm::i64vec3(std::numeric_limits<std::int64_t>::max()),
			glm::i64vec3(std::numeric_limits<std::int64_t>::min())
		};
		static bool isSameBox(const SpaceBox& one, const SpaceBox& other) { return one.low == other.low && one.high == other.high; }

		// A box on a face, by the two axes the face runs along.
		struct FaceBox {
			std::array<std::int64_t, 2> low;
			std::array<std::int64_t, 2> high;
		};

		// The part of one in a cell, in 256ths of the cell.
		struct Part {
			std::array<std::uint8_t, 2> low;
			std::array<std::uint8_t, 2> high;

			bool meets(const Part& other) const {
				return low[0] <= other.high[0] && other.low[0] <= high[0] && low[1] <= other.high[1] && other.low[1] <= high[1];
			}
		};

		struct Entry {
			std::int32_t id = kNone;
			Part		 part{};
		};

		// Some of a cell's ids. Only a cell's first can have room left.
		struct Entries {
			static constexpr std::int32_t kMost = 3;

			std::array<Entry, kMost> held;
			std::int32_t			 count = 0;
			std::int32_t			 next = kNone;
		};

		struct Cell {
			std::array<std::int64_t, 2> at;
			std::uint32_t				key;
		};

		static int levelFor(const SpaceBox& box) {
			const glm::i64vec3 across = box.high - box.low;
			const std::int64_t side = std::max({across.x, across.y, across.z});
			int				   level = 0;
			while (level < kLevels - 1 && sideAt(level) < side) {
				++level;
			}
			return level;
		}

		static std::int64_t cellAt(int level, std::int64_t number) { return number >> cellShift(level); }

		static FaceBox flatOn(int face, const SpaceBox& box) {
			const int first = face / 2 == 0 ? 1 : 0;
			const int second = face / 2 == 2 ? 1 : 2;
			return {{box.low[first], box.low[second]}, {box.high[first], box.high[second]}};
		}

		// Calls `visit(face)` for each face some spot of the box is over, until it returns true, and returns whether it did.
		template <typename Visit>
		static bool forEachFace(const SpaceBox& box, const Visit& visit) {
			// How near nothing a number of the box comes on each axis.
			std::array<std::int64_t, 3> least{};
			for (int axis = 0; axis < 3; ++axis) {
				least[static_cast<std::size_t>(axis)] = std::max({box.low[axis], std::int64_t{0}, -box.high[axis]});
			}
			for (int axis = 0; axis < 3; ++axis) {
				const std::int64_t others =
					std::max(least[static_cast<std::size_t>((axis + 1) % 3)], least[static_cast<std::size_t>((axis + 2) % 3)]);
				if ((box.high[axis] >= others && visit(2 * axis)) || (-box.low[axis] >= others && visit(2 * axis + 1))) {
					return true;
				}
			}
			return false;
		}

		// Sixteen cells to a run of 64 slots, 4 by 4, each with room round it.
		static Cell cellOf(int level, int face, std::int64_t first, std::int64_t second) {
			const std::uint32_t coarse = mixedKey(
				static_cast<std::uint64_t>(first >> 2),
				static_cast<std::uint64_t>(second >> 2),
				static_cast<std::uint64_t>(level * 6 + face)
			);
			const auto within = static_cast<std::uint32_t>(((second & 3) << 2) | (first & 3));
			return {{first, second}, nearbyKey(coarse, (within << 2U) | (coarse >> 30U))};
		}

		template <typename Visit>
		static bool forEachCell(int level, int face, const FaceBox& box, const Visit& visit) {
			const std::int64_t endFirst = cellAt(level, box.high[0]);
			const std::int64_t endSecond = cellAt(level, box.high[1]);
			for (std::int64_t second = cellAt(level, box.low[1]); second <= endSecond; ++second) {
				for (std::int64_t first = cellAt(level, box.low[0]); first <= endFirst; ++first) {
					if (visit(cellOf(level, face, first, second))) {
						return true;
					}
				}
			}
			return false;
		}

		static Part partIn(const Cell& cell, int level, const FaceBox& box) {
			Part part{};
			for (std::size_t axis = 0; axis < 2; ++axis) {
				const std::int64_t start = cell.at[axis] << cellShift(level);
				part.low[axis] = static_cast<std::uint8_t>(std::max<std::int64_t>(box.low[axis] - start, 0) >> partShift(level));
				part.high[axis] = static_cast<std::uint8_t>(std::min<std::int64_t>((box.high[axis] - start) >> partShift(level), 255));
			}
			return part;
		}

		void add(std::uint32_t key, const Entry& entry) {
			std::int32_t first = cells.find(key);
			if (first == kNone || lists[static_cast<std::size_t>(first)].count == Entries::kMost) {
				const std::int32_t at = listIds.take();
				Entries&		   fresh = lists.make(static_cast<std::size_t>(at));
				fresh.count = 0;
				fresh.next = first;
				if (first == kNone) {
					cells.insert(key, at);
				} else {
					cells.change(key, at);
				}
				first = at;
			}
			Entries& entries = lists.write(static_cast<std::size_t>(first));
			entries.held[static_cast<std::size_t>(entries.count++)] = entry;
		}

		void take(std::uint32_t key, std::int32_t id) {
			const std::int32_t first = cells.find(key);
			assert(first != kNone);
			for (std::int32_t at = first; at != kNone; at = lists[static_cast<std::size_t>(at)].next) {
				const Entries& entries = lists[static_cast<std::size_t>(at)];
				for (std::int32_t slot = 0; slot < entries.count; ++slot) {
					if (entries.held[static_cast<std::size_t>(slot)].id != id) {
						continue;
					}
					Entries&	front = lists.write(static_cast<std::size_t>(first));
					const Entry last = front.held[static_cast<std::size_t>(--front.count)];
					lists.write(static_cast<std::size_t>(at)).held[static_cast<std::size_t>(slot)] = last;
					if (front.count == 0) {
						if (front.next == kNone) {
							cells.erase(key);
						} else {
							cells.change(key, front.next);
						}
						listIds.giveBack(first);
					}
					return;
				}
			}
			assert(false && "SharedGrid: an id that isn't in it");
		}

		SharedVector<SpaceBox, 32>		  boxes; // by id
		SharedVector<Entries, 32>		  lists;
		SharedFreeIds					  listIds;
		SharedKeyMap					  cells; // the first list of each cell that has any
		std::array<std::int32_t, kLevels> idsAt{};
	};

} // namespace geometry::globe
