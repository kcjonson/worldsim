#pragma once

// Lookup over the claims every colonist's Task holds (current and suspended). Derived data: rebuilt
// from the tasks, never saved, never timed out. See /docs/technical/task-claims.md.
//
// Layout: one flat entry array, plus an open-addressed table from a claim key to the head of an
// intrusive chain of the entries under that key. Keys are (Use, target), (SourceQuantity, target,
// item), (Slot, target), (InFlight, root, item), and for inbound (destination, item) to a group whose
// chain holds that item's entries, with the destination's groups chained off (destination) so the
// slot query walks one group per item. A second chain links each instance's entries, so a rewrite
// within an update retires exactly that instance's entries, and a third every item taken from one
// source or in flight toward one root, which the total of a category is read from. Every query is one probe plus a walk of
// the entries under one key. Table slots carry a generation, so a rebuild empties the table without
// touching it; entries, groups, and table keep their storage across rebuilds.

#include "ClaimTarget.h"
#include "EntityID.h"
#include "components/Task.h"

#include <cassert>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ecs {

	class World;


	/// Whose claims a query leaves out: a colonist's own, on his task, on the records in his load, and on the job held for him
	/// while he dresses, so the work he is doing does not read as taken. kInvalidEntity leaves out nobody's.
	struct ClaimExclusion {
		EntityID colonist = kInvalidEntity;

		[[nodiscard]] bool excludes(EntityID holder) const { return holder != kInvalidEntity && holder == colonist; }
	};

	struct ClaimHolder {
		EntityID colonist = kInvalidEntity;
		uint64_t instanceId = 0;
		uint64_t claimSeq = 0;
		uint8_t	 tier = kUnrankedTier; // the holding task's rankedTier at index time, a ladder position; lower is higher rank
		/// The needs the holding task serves, a bit per slot of the holder's need list: what the eater rule reads. None for
		/// work, idle (gathering food included), and a record.
		NeedMask needs = 0;
		bool	suspended = false;
	};

	/// Rank order: lower tier first, then earlier claimSeq, then lower instance id (total and
	/// deterministic). True when `a` ranks above `b`.
	[[nodiscard]] bool outranks(const ClaimHolder& a, const ClaimHolder& b);

	/// Whether a chain on the bumping rung at position `rung` may take what `holder` claims of a use or a source
	/// (task-claims.md, Bumping): the holder's task is on a lower rung, is still the task that filed the claim, and has not
	/// reached its target (TaskState::Arrived), read live from `world`, since work begun is never broken off and a task
	/// reaches its target between index builds. A suspended record's claims are under an instance id its colonist's task
	/// does not hold, so they are never bumped.
	[[nodiscard]] bool bumpable(const World& world, const ClaimHolder& holder, uint8_t rung);

	/// What a destination storage container offers one inbound item before it needs whole slots: the headroom in
	/// that item's existing partial stacks, and its stack size (0 or UINT32_MAX: unbounded).
	struct InboundStackRoom {
		uint32_t partialRoom = 0;
		uint32_t stackSize = 0;

		[[nodiscard]] uint64_t unitsPerSlot() const { return stackSize == 0 ? UINT32_MAX : stackSize; }
		/// Whole slots `quantity` takes once the partial stacks are full.
		[[nodiscard]] uint64_t slotsFor(uint64_t quantity) const {
			return quantity > partialRoom ? (quantity - partialRoom + unitsPerSlot() - 1) / unitsPerSlot() : 0;
		}
	};

	class ClaimIndex {
	  public:
		/// Rebuild from every Task in `world`, current claims and suspended records, in view order. A
		/// current task whose route has failed (NavState::CantFindWayTo) contributes only the Inbound and
		/// InFlight of the goods it carries (cargoOnClaims).
		void rebuild(World& world);

		/// Add `task`'s current claims, for a selection made after the last rebuild, or again when its
		/// route fails (then only its carried goods) or a failed route succeeds. Its suspended
		/// records are not appended: a record's claims were indexed when they were the current task's,
		/// and suspend() rewrites them. An instance already in the index is retired first, so an
		/// adopted record's instance is never counted twice.
		void append(EntityID colonist, const Task& task);

		/// The current task of `colonist` has just become a suspended record, with smaller or equal
		/// claims under the same instance id: replace that instance's entries with the record's. Every
		/// record is filed again, so this also follows a change of the task holding them, since a sleeping
		/// colonist's records hold nothing.
		void suspend(EntityID colonist, const Task& task);

		/// Drop every entry of `instanceId` (a discarded record, or a task released outside an AI
		/// update) until the next rebuild. Unknown ids are ignored.
		void retire(uint64_t instanceId);

		/// Units of `item` other tasks will take from `source`.
		[[nodiscard]] uint32_t sourceClaimed(ClaimTarget source, uint32_t itemDefNameId, ClaimExclusion exclude) const;

		/// The highest-ranked other task taking `item` from `source`, if any.
		[[nodiscard]] std::optional<ClaimHolder> sourceHolder(ClaimTarget source, uint32_t itemDefNameId, ClaimExclusion exclude) const;

		/// Units of `item` the other tasks that accept(holder) admits will take from `source`, and the
		/// highest-ranked of them.
		struct SourceShare {
			uint32_t				   quantity = 0;
			std::optional<ClaimHolder> holder;
		};
		template <typename Accept>
		[[nodiscard]] SourceShare sourceClaimedWhere(ClaimTarget source, uint32_t itemDefNameId, ClaimExclusion exclude, Accept&& accept) const {
			uint64_t	total = 0;
			SourceShare share;
			forEachUnder(keyOf(KeyTag::Source, source, itemDefNameId), exclude, [&](const Entry& entry) {
				if (accept(entry.holder)) {
					total += entry.claim.quantity();
					if (!share.holder || outranks(entry.holder, *share.holder)) {
						share.holder = entry.holder;
					}
				}
			});
			share.quantity = total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
			return share;
		}

		/// The same over every item `counts(itemDefNameId)` admits, whoever takes it.
		template <typename Counts>
		[[nodiscard]] SourceShare sourceClaimedOf(ClaimTarget source, ClaimExclusion exclude, Counts&& counts) const {
			uint64_t	total = 0;
			SourceShare share;
			forEachItemOf(keyOf(KeyTag::SourceOfAny, source, 0), exclude, [&](const Entry& entry) {
				if (counts(entry.claim.itemDefNameId())) {
					total += entry.claim.quantity();
					if (!share.holder || outranks(entry.holder, *share.holder)) {
						share.holder = entry.holder;
					}
				}
			});
			share.quantity = total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
			return share;
		}

		/// Units of `item` other tasks will deposit at `destination`.
		[[nodiscard]] uint32_t inboundItems(EntityID destination, uint32_t itemDefNameId, ClaimExclusion exclude) const;

		/// Slots other tasks' inbound goods will take at a storage container: per item, what overflows its partial
		/// stacks, in whole stacks. `stackRoom(itemDefNameId)` returns an InboundStackRoom.
		template <typename StackRoomFn>
		[[nodiscard]] uint32_t inboundSlots(EntityID destination, ClaimExclusion exclude, StackRoomFn&& stackRoom) const;

		/// Units of `item` other tasks are bringing toward `rootGoalId`.
		[[nodiscard]] uint32_t inFlight(uint64_t rootGoalId, uint32_t itemDefNameId, ClaimExclusion exclude) const;

		/// The same over every item `counts(itemDefNameId)` admits.
		template <typename Counts>
		[[nodiscard]] uint32_t inFlightOf(uint64_t rootGoalId, ClaimExclusion exclude, Counts&& counts) const {
			uint64_t total = 0;
			forEachItemOf(keyOf(KeyTag::InFlightOfAny, ClaimTarget::goal(rootGoalId), 0), exclude, [&](const Entry& entry) {
				total += counts(entry.claim.itemDefNameId()) ? entry.claim.quantity() : 0U;
			});
			return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
		}

		/// Calls `visit(itemDefNameId)` for each claim on goods in flight to the goal, so an item several bring comes up again.
		template <typename Visit>
		void forEachItemInFlight(uint64_t rootGoalId, ClaimExclusion exclude, Visit&& visit) const {
			forEachItemOf(keyOf(KeyTag::InFlightOfAny, ClaimTarget::goal(rootGoalId), 0), exclude, [&](const Entry& entry) {
				visit(entry.claim.itemDefNameId());
			});
		}

		/// The highest-ranked other holder of a Use target, if any.
		[[nodiscard]] std::optional<ClaimHolder> useHolder(ClaimTarget target, ClaimExclusion exclude) const;

		/// The highest-ranked other holder of a Use target that accept(holder) admits, if any.
		template <typename Accept>
		[[nodiscard]] std::optional<ClaimHolder> useHolderWhere(ClaimTarget target, ClaimExclusion exclude, Accept&& accept) const {
			std::optional<ClaimHolder> best;
			forEachUnder(keyOf(KeyTag::Use, target, 0), exclude, [&](const Entry& entry) {
				if (accept(entry.holder) && (!best || outranks(entry.holder, *best))) {
					best = entry.holder;
				}
			});
			return best;
		}

		/// The highest-ranked other holder of slot `slotIndex` on `target`, if any. kAnySlot, the
		/// target's one unnumbered slot, conflicts with every slot on the target, numbered or not.
		[[nodiscard]] std::optional<ClaimHolder> slotHolder(ClaimTarget target, uint16_t slotIndex, ClaimExclusion exclude) const;

		/// Every other task's claim of `claim`'s kind on its target (and item, for a source), with its holder: the claimants a
		/// bumper reads. Use and SourceQuantity only.
		template <typename Fn>
		void forEachClaimant(const Claim& claim, ClaimExclusion exclude, Fn&& fn) const {
			assert((claim.kind() == ClaimKind::Use || claim.kind() == ClaimKind::SourceQuantity) && "a bumper reads the claimants of a use or a source");
			forEachUnder(keyFor(claim), exclude, [&](const Entry& entry) { fn(entry.claim, entry.holder); });
		}

		/// Every claim still in the index (retired ones left out), with its holder.
		template <typename Fn>
		void forEachClaim(Fn&& fn) const {
			for (const Entry& entry : entries) {
				if (!entry.retired) {
					fn(entry.claim, entry.holder);
				}
			}
		}

		/// Entries held, retired ones included.
		[[nodiscard]] size_t size() const { return entries.size(); }

		/// What the index holds, as one number: every unretired claim with its holder, in no order, so equal
		/// contents give equal numbers however they were added. A query's recorded wait compares it to tell a
		/// claim released or changed.
		[[nodiscard]] uint64_t fingerprint() const { return contentFingerprint; }

#ifdef DEVELOPMENT_BUILD
		/// The subset rule: a fresh rebuild from `world` (into `scratch`) is a subset of this index,
		/// and every surplus entry belongs to an instance id no live task or suspended record holds.
		/// Also no claims on an inactive task, none without an instance id, no two records of one item on a
		/// colonist, and every Inbound paired with an InFlight of the same item on the same holder. Returns
		/// the first violation.
		[[nodiscard]] std::optional<std::string> findViolation(World& world, ClaimIndex& scratch) const;
#endif

	  private:
		static constexpr uint32_t kNone = 0xFFFFFFFF;

		enum class KeyTag : uint8_t { Use, Source, SourceOfAny, Slot, InboundItem, InboundDestination, InFlight, InFlightOfAny, Instance };

		struct Entry {
			Claim		claim;
			ClaimHolder holder;
			uint32_t	next = kNone;
			uint32_t	nextOfInstance = kNone;
			uint32_t	nextOfAny = kNone; // under SourceOfAny or InFlightOfAny
			bool		retired = false;
		};

		struct InboundGroup {
			uint32_t itemDefNameId = 0;
			uint32_t firstEntry = kNone;
			uint32_t nextGroup = kNone;
		};

		// Built only through keyOf, which names every field, so no key falls back to a default key space.
		struct Key {
			ClaimTarget target;
			uint32_t	sub = 0; // item, or 0
			KeyTag		tag = KeyTag::Use;

			bool operator==(const Key&) const = default;
		};
		[[nodiscard]] static Key keyOf(KeyTag tag, ClaimTarget target, uint32_t sub) { return {.target = target, .sub = sub, .tag = tag}; }

		struct Bucket {
			std::optional<Key> key; // none in a slot never filled
			uint32_t		   value = kNone;
			uint32_t		   generation = 0;
		};

		[[nodiscard]] static uint64_t bucketOf(const Key& key);
		[[nodiscard]] static uint64_t fingerprintOf(const Entry& entry);
		void						  add(const Claim& claim, const ClaimHolder& holder);
		void						  addCurrent(EntityID colonist, const Task& task);
		void						  addLoad(EntityID colonist, const Task& task);
		[[nodiscard]] static Key	  keyFor(const Claim& claim);
		void clearAll();

		/// The value under `key`, or kNone.
		[[nodiscard]] uint32_t find(const Key& key) const;
		/// The value slot under `key`, inserted as kNone when absent.
		uint32_t& findOrInsert(const Key& key);
		void	  grow();

		template <typename Fn>
		void forEachUnder(const Key& key, ClaimExclusion exclude, Fn&& fn) const {
			for (uint32_t index = find(key); index != kNone; index = entries[index].next) {
				if (!entries[index].retired && !exclude.excludes(entries[index].holder.colonist)) {
					fn(entries[index]);
				}
			}
		}

		template <typename Fn>
		void forEachItemOf(const Key& key, ClaimExclusion exclude, Fn&& fn) const {
			for (uint32_t index = find(key); index != kNone; index = entries[index].nextOfAny) {
				if (!entries[index].retired && !exclude.excludes(entries[index].holder.colonist)) {
					fn(entries[index]);
				}
			}
		}

		template <typename Accept>
		[[nodiscard]] std::optional<ClaimHolder> topHolder(const Key& key, ClaimExclusion exclude, Accept&& accept) const {
			std::optional<ClaimHolder> best;
			forEachUnder(key, exclude, [&](const Entry& entry) {
				if (accept(entry.claim) && (!best || outranks(entry.holder, *best))) {
					best = entry.holder;
				}
			});
			return best;
		}

#ifdef DEVELOPMENT_BUILD
		// One claim's identity for the validator's subset comparison. Tier is left out: isSameTask may
		// re-tier a live task between the rebuild and the check without changing what it claims.
		struct ClaimIdentity {
			uint64_t	instanceId;
			ClaimTarget target;
			uint32_t	itemDefNameId;
			uint16_t	slotIndex;
			ClaimKind	kind;
			uint32_t	quantity;
		};
		/// Every unretired entry's identity into `out`, sorted, equal identities merged into one summed
		/// quantity.
		void collectIdentities(std::vector<ClaimIdentity>& out) const;

		// The validator's working storage, kept on the scratch index it is handed, so a warm check
		// allocates nothing.
		std::vector<uint64_t>	   checkLive;
		std::vector<ClaimIdentity> checkFresh;
		std::vector<ClaimIdentity> checkAppended;
#endif

		std::vector<Entry>		  entries;
		std::vector<InboundGroup> groups;
		std::vector<Bucket>		  table;
		uint32_t				  generation = 1;
		uint32_t				  usedBuckets = 0;
		/// The wrapping sum of fingerprintOf over the unretired entries.
		uint64_t contentFingerprint = 0;
	};

	template <typename StackRoomFn>
	uint32_t ClaimIndex::inboundSlots(EntityID destination, ClaimExclusion exclude, StackRoomFn&& stackRoom) const {
		uint64_t slots = 0;
		for (uint32_t group = find(keyOf(KeyTag::InboundDestination, ClaimTarget::entity(destination), 0)); group != kNone;
			 group = groups[group].nextGroup) {
			uint64_t quantity = 0;
			for (uint32_t index = groups[group].firstEntry; index != kNone; index = entries[index].next) {
				if (!entries[index].retired && !exclude.excludes(entries[index].holder.colonist)) {
					quantity += entries[index].claim.quantity();
				}
			}
			slots += stackRoom(groups[group].itemDefNameId).slotsFor(quantity);
		}
		return slots > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(slots);
	}

} // namespace ecs
