#include "ClaimIndex.h"

#include "PointText.h"
#include "World.h"
#include "systems/ChainClaims.h"

#include <assets/PriorityConfig.h>

#include <algorithm>
#include <cassert>
#include <tuple>

namespace ecs {

	namespace {
		constexpr size_t kMinBuckets = 64;

		uint64_t mix(uint64_t value) {
			value += 0x9E3779B97F4A7C15ULL;
			value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
			value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
			return value ^ (value >> 31);
		}

		uint64_t mixTarget(const ClaimTarget& target) {
			const uint64_t value = target.match(
				[](const PlaceKey& place) -> uint64_t { return std::hash<PlaceKey>{}(place); },
				[](EntityID entity) -> uint64_t { return mix(entity); },
				[](const GoalId& goal) -> uint64_t { return mix(goal.value); },
				[](const AnimalKey& animal) -> uint64_t { return std::hash<AnimalKey>{}(animal); },
				[](const fields::StripKey& strip) -> uint64_t { return std::hash<fields::StripKey>{}(strip); }
			);
			return mix(value ^ target.index());
		}

		uint8_t tierOf(const Task& task) {
			return task.rankedTier(assets::PriorityConfig::Get().decisionRungs().idle);
		}
	} // namespace

	uint64_t ClaimIndex::fingerprintOf(const Entry& entry) {
		const Claim&	   claim = entry.claim;
		const ClaimHolder& holder = entry.holder;
		uint64_t		   value = mixTarget(claim.target());
		value = mix(value ^ ((uint64_t{claim.itemDefNameId()} << 32) | claim.quantity()));
		value = mix(value ^ ((uint64_t{claim.slotIndex()} << 24) | (uint64_t{static_cast<uint8_t>(claim.kind())} << 16) | holder.tier));
		value = mix(value ^ holder.instanceId);
		value = mix(value ^ holder.claimSeq);
		value = mix(value ^ holder.colonist);
		return mix(value ^ ((uint64_t{holder.needs} << 1) | (holder.suspended ? 1U : 0U)));
	}

	uint64_t ClaimIndex::bucketOf(const Key& key) {
		return mix(mixTarget(key.target) ^ mix((uint64_t{key.sub} << 16) | (uint64_t{static_cast<uint8_t>(key.tag)} << 8)));
	}

	bool outranks(const ClaimHolder& a, const ClaimHolder& b) {
		assert(a.tier != kUnrankedTier && b.tier != kUnrankedTier && "a holder is ranked from its task before it is compared");
		return std::tie(a.tier, a.claimSeq, a.instanceId) < std::tie(b.tier, b.claimSeq, b.instanceId);
	}

	bool bumpable(const World& world, const ClaimHolder& holder, uint8_t rung) {
		if (holder.tier <= rung) {
			return false;
		}
		const Task* task = world.getComponent<Task>(holder.colonist);
		return task != nullptr && task->instanceId == holder.instanceId && task->state != TaskState::Arrived;
	}

	void ClaimIndex::clearAll() {
		entries.clear();
		groups.clear();
		usedBuckets = 0;
		contentFingerprint = 0;
		if (++generation == 0) {
			for (auto& bucket : table) {
				bucket.generation = 0;
			}
			generation = 1;
		}
	}

	void ClaimIndex::rebuild(World& world) {
		clearAll();
		for (auto [colonist, task] : world.view<Task>()) {
			addCurrent(colonist, task);
			addLoad(colonist, task);
		}
	}

	void ClaimIndex::append(EntityID colonist, const Task& task) {
		retire(task.instanceId);
		addCurrent(colonist, task);
	}

	void ClaimIndex::suspend(EntityID colonist, const Task& task) {
		for (const SuspendedWork& record : task.load) {
			retire(record.instanceId);
		}
		addLoad(colonist, task);
	}

	void ClaimIndex::retire(uint64_t instanceId) {
		if (instanceId == 0) {
			return;
		}
		for (uint32_t index = find(keyOf(KeyTag::Instance, ClaimTarget::entity(instanceId), 0)); index != kNone;
			 index = entries[index].nextOfInstance) {
			if (!entries[index].retired) {
				entries[index].retired = true;
				contentFingerprint -= fingerprintOf(entries[index]);
			}
		}
	}

	void ClaimIndex::addCurrent(EntityID colonist, const Task& task) {
		const ClaimHolder holder{
			.colonist = colonist,
			.instanceId = task.instanceId,
			.claimSeq = task.claimSeq,
			.tier = tierOf(task),
			.needs = task.chain.active() ? task.chain.needs : NeedMask{0},
		};
		// A colonist whose route to its target failed may re-select the same stranded work at each decision,
		// so while it stays failed it holds only the goods it carries (Inbound and InFlight up to its
		// cargo): what it has not reached (a source, a Use, a slot, the uncut part of an in-flight) is
		// left for others, and what it carries is still on its way, so nobody fetches it again.
		const bool failed = task.navState == NavState::CantFindWayTo;
		for (const Claim& claim : task.claims) {
			if (!failed) {
				add(claim, holder);
				continue;
			}
			if (claim.kind() != ClaimKind::Inbound && claim.kind() != ClaimKind::InFlight) {
				continue;
			}
			uint32_t cargo = 0;
			for (const Claim& root : task.claims) {
				if (root.kind() == ClaimKind::InFlight && root.itemDefNameId() == claim.itemDefNameId()) {
					cargo = cargoOnClaims(task.claims, root.target().goalId(), claim.itemDefNameId());
					break;
				}
			}
			if (cargo > 0) {
				Claim carried = claim;
				carried.setQuantity(std::min(claim.quantity(), cargo));
				add(carried, holder);
			}
		}
	}

	void ClaimIndex::addLoad(EntityID colonist, const Task& task) {
		for (const SuspendedWork& record : task.load) {
			// Sleep is long, and so may a search for food or water be: meanwhile the record keeps the goods but
			// holds nothing, so another colonist may bring what the record would have.
			if (!task.holdsGoodsOf(record)) {
				continue;
			}
			// A record has no tier of its own; it ranks with the task holding it, and possessed goods are
			// never bumped anyway.
			const ClaimHolder holder{
				.colonist = colonist,
				.instanceId = record.instanceId,
				.claimSeq = record.claimSeq,
				.tier = tierOf(task),
				.suspended = true,
			};
			for (const Claim& claim : record.claims) {
				add(claim, holder);
			}
		}
	}

	ClaimIndex::Key ClaimIndex::keyFor(const Claim& claim) {
		switch (claim.kind()) {
			case ClaimKind::Use:
				return keyOf(KeyTag::Use, claim.target(), 0);
			case ClaimKind::SourceQuantity:
				return keyOf(KeyTag::Source, claim.target(), claim.itemDefNameId());
			case ClaimKind::Slot:
				// Every slot of a target shares one key, so the unnumbered slot sees the numbered ones.
				return keyOf(KeyTag::Slot, claim.target(), 0);
			case ClaimKind::InFlight:
				return keyOf(KeyTag::InFlight, claim.target(), claim.itemDefNameId());
			case ClaimKind::Inbound:
				return keyOf(KeyTag::InboundItem, claim.target(), claim.itemDefNameId());
		}
		return keyOf(KeyTag::Use, claim.target(), 0);
	}

	void ClaimIndex::add(const Claim& claim, const ClaimHolder& holder) {
		const auto entryIndex = static_cast<uint32_t>(entries.size());
		entries.push_back({.claim = claim, .holder = holder});
		contentFingerprint += fingerprintOf(entries.back());

		// Each findOrInsert may grow the table, so no bucket reference outlives the next insert.
		if (holder.instanceId != 0) {
			uint32_t& instanceHead = findOrInsert(keyOf(KeyTag::Instance, ClaimTarget::entity(holder.instanceId), 0));
			entries[entryIndex].nextOfInstance = instanceHead;
			instanceHead = entryIndex;
		}

		if (claim.kind() == ClaimKind::SourceQuantity || claim.kind() == ClaimKind::InFlight) {
			const KeyTag tag = claim.kind() == ClaimKind::InFlight ? KeyTag::InFlightOfAny : KeyTag::SourceOfAny;
			uint32_t&	 anyHead = findOrInsert(keyOf(tag, claim.target(), 0));
			entries[entryIndex].nextOfAny = anyHead;
			anyHead = entryIndex;
		}

		const Key key = keyFor(claim);
		if (claim.kind() == ClaimKind::Inbound) {
			uint32_t groupIndex = find(key);
			if (groupIndex == kNone) {
				groupIndex = static_cast<uint32_t>(groups.size());
				uint32_t& firstGroup = findOrInsert(keyOf(KeyTag::InboundDestination, claim.target(), 0));
				groups.push_back({.itemDefNameId = claim.itemDefNameId(), .nextGroup = firstGroup});
				firstGroup = groupIndex;
				findOrInsert(key) = groupIndex;
			}
			InboundGroup& group = groups[groupIndex];
			entries[entryIndex].next = group.firstEntry;
			group.firstEntry = entryIndex;
			return;
		}
		uint32_t& head = findOrInsert(key);
		entries[entryIndex].next = head;
		head = entryIndex;
	}

	uint32_t ClaimIndex::find(const Key& key) const {
		if (table.empty()) {
			return kNone;
		}
		const size_t mask = table.size() - 1;
		for (size_t slot = bucketOf(key) & mask; table[slot].generation == generation; slot = (slot + 1) & mask) {
			if (table[slot].key == key) {
				return table[slot].value;
			}
		}
		return kNone;
	}

	uint32_t& ClaimIndex::findOrInsert(const Key& key) {
		if ((usedBuckets + 1) * 2 > table.size()) {
			grow();
		}
		const size_t mask = table.size() - 1;
		size_t		 slot = bucketOf(key) & mask;
		while (table[slot].generation == generation) {
			if (table[slot].key == key) {
				return table[slot].value;
			}
			slot = (slot + 1) & mask;
		}
		table[slot] = {.key = key, .value = kNone, .generation = generation};
		++usedBuckets;
		return table[slot].value;
	}

	void ClaimIndex::grow() {
		std::vector<Bucket> old;
		old.swap(table);
		table.assign(std::max(kMinBuckets, old.size() * 2), Bucket{});
		usedBuckets = 0;
		for (const Bucket& bucket : old) {
			if (bucket.generation == generation) {
				findOrInsert(*bucket.key) = bucket.value;
			}
		}
	}

	uint32_t ClaimIndex::sourceClaimed(ClaimTarget source, uint32_t itemDefNameId, ClaimExclusion exclude) const {
		uint64_t total = 0;
		forEachUnder(keyOf(KeyTag::Source, source, itemDefNameId), exclude, [&](const Entry& entry) { total += entry.claim.quantity(); });
		return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
	}

	std::optional<ClaimHolder> ClaimIndex::sourceHolder(ClaimTarget source, uint32_t itemDefNameId, ClaimExclusion exclude) const {
		return topHolder(keyOf(KeyTag::Source, source, itemDefNameId), exclude, [](const Claim&) { return true; });
	}

	uint32_t ClaimIndex::inboundItems(EntityID destination, uint32_t itemDefNameId, ClaimExclusion exclude) const {
		const uint32_t group = find(keyOf(KeyTag::InboundItem, ClaimTarget::entity(destination), itemDefNameId));
		if (group == kNone) {
			return 0;
		}
		uint64_t total = 0;
		for (uint32_t index = groups[group].firstEntry; index != kNone; index = entries[index].next) {
			if (!entries[index].retired && !exclude.excludes(entries[index].holder.colonist)) {
				total += entries[index].claim.quantity();
			}
		}
		return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
	}

	uint32_t ClaimIndex::inFlight(uint64_t rootGoalId, uint32_t itemDefNameId, ClaimExclusion exclude) const {
		uint64_t total = 0;
		forEachUnder(keyOf(KeyTag::InFlight, ClaimTarget::goal(rootGoalId), itemDefNameId), exclude, [&](const Entry& entry) {
			total += entry.claim.quantity();
		});
		return total > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(total);
	}

	std::optional<ClaimHolder> ClaimIndex::useHolder(ClaimTarget target, ClaimExclusion exclude) const {
		return topHolder(keyOf(KeyTag::Use, target, 0), exclude, [](const Claim&) { return true; });
	}

	std::optional<ClaimHolder> ClaimIndex::slotHolder(ClaimTarget target, uint16_t slotIndex, ClaimExclusion exclude) const {
		return topHolder(keyOf(KeyTag::Slot, target, 0), exclude, [slotIndex](const Claim& claim) {
			return slotIndex == kAnySlot || claim.slotIndex() == kAnySlot || claim.slotIndex() == slotIndex;
		});
	}

#ifdef DEVELOPMENT_BUILD
	namespace {
		std::string describeTarget(const ClaimTarget& target) {
			return target.match(
				[](const PlaceKey& place) { return "place " + pointText(placeKeyCentre(place)) + " def " + std::to_string(place.defNameId); },
				[](EntityID entity) { return "entity " + std::to_string(entity); },
				[](const GoalId& goal) { return "goal " + std::to_string(goal.value); },
				[](const AnimalKey& animal) {
					return "animal " + std::to_string(animal.number) + " of group " + std::to_string(animal.group) + " in chunk " +
						   world::chunkText(animal.chunk);
				},
				[](const fields::StripKey& strip) {
					const std::string patch = strip.work == fields::StripWork::Reap ? " on patch " + std::to_string(strip.patch) : std::string();
					return "strip " + std::to_string(strip.segment) + " of band " + std::to_string(strip.band) + " in rows at " +
						   std::to_string(strip.rowMillidegrees) + patch + " of field " + std::to_string(strip.field);
				}
			);
		}

		auto order(const auto& claim) {
			return std::tie(claim.instanceId, claim.kind, claim.target, claim.itemDefNameId, claim.slotIndex);
		}

		std::string describe(const auto& claim) {
			return "instance " + std::to_string(claim.instanceId) + " kind " + std::to_string(static_cast<int>(claim.kind)) + " target " +
				   describeTarget(claim.target) + " item " + std::to_string(claim.itemDefNameId) + " slot " +
				   std::to_string(claim.slotIndex);
		}
	} // namespace

	void ClaimIndex::collectIdentities(std::vector<ClaimIdentity>& out) const {
		out.clear();
		for (const Entry& entry : entries) {
			if (!entry.retired) {
				out.push_back({entry.holder.instanceId, entry.claim.target(), entry.claim.itemDefNameId(), entry.claim.slotIndex(),
					 entry.claim.kind(),
					 entry.claim.quantity()}
				);
			}
		}
		std::sort(out.begin(), out.end(), [](const ClaimIdentity& a, const ClaimIdentity& b) { return order(a) < order(b); });
		size_t merged = 0;
		for (size_t i = 0; i < out.size(); ++i) {
			if (merged > 0 && order(out[merged - 1]) == order(out[i])) {
				out[merged - 1].quantity += out[i].quantity;
			} else {
				out[merged++] = out[i];
			}
		}
		out.erase(out.begin() + static_cast<std::ptrdiff_t>(merged), out.end());
	}

	std::optional<std::string> ClaimIndex::findViolation(World& world, ClaimIndex& scratch) const {
		std::vector<uint64_t>& live = scratch.checkLive;
		live.clear();
		for (auto [colonist, task] : world.view<Task>()) {
			if (!task.isActive() && !task.claims.empty()) {
				return "inactive task on colonist " + std::to_string(colonist) + " holds claims";
			}
			if (!task.claims.empty() && task.instanceId == 0) {
				return "task on colonist " + std::to_string(colonist) + " holds claims without an instance id";
			}
			if (task.instanceId != 0) {
				live.push_back(task.instanceId);
			}
			for (const SuspendedWork& record : task.load) {
				live.push_back(record.instanceId);
				if (task.recordOf(record.itemDefNameId) != &record) {
					return "two records of item " + std::to_string(record.itemDefNameId) + " on colonist " + std::to_string(colonist);
				}
			}
			const auto unpairedInbound = [](const auto& claims) {
				return std::any_of(claims.begin(), claims.end(), [&](const Claim& inbound) {
					return inbound.kind() == ClaimKind::Inbound && std::none_of(claims.begin(), claims.end(), [&](const Claim& other) {
							   return other.kind() == ClaimKind::InFlight && other.itemDefNameId() == inbound.itemDefNameId();
						   });
				});
			};
			if (unpairedInbound(task.claims) || std::ranges::any_of(task.load, unpairedInbound, &SuspendedWork::claims)) {
				return "Inbound without a matching InFlight on colonist " + std::to_string(colonist);
			}
		}
		std::sort(live.begin(), live.end());

		scratch.rebuild(world);
		std::vector<ClaimIdentity>& fresh = scratch.checkFresh;
		std::vector<ClaimIdentity>& appended = scratch.checkAppended;
		scratch.collectIdentities(fresh);
		collectIdentities(appended);

		size_t a = 0;
		for (const ClaimIdentity& claim : fresh) {
			while (a < appended.size() && order(appended[a]) < order(claim)) {
				if (std::binary_search(live.begin(), live.end(), appended[a].instanceId)) {
					return "surplus claim of a live task: " + describe(appended[a]);
				}
				++a;
			}
			if (a == appended.size() || order(appended[a]) != order(claim) || appended[a].quantity < claim.quantity) {
				return "claim missing from the index: " + describe(claim);
			}
			if (appended[a].quantity > claim.quantity && std::binary_search(live.begin(), live.end(), claim.instanceId)) {
				return "surplus quantity on a live task: " + describe(claim);
			}
			++a;
		}
		for (; a < appended.size(); ++a) {
			if (std::binary_search(live.begin(), live.end(), appended[a].instanceId)) {
				return "surplus claim of a live task: " + describe(appended[a]);
			}
		}
		return std::nullopt;
	}
#endif

} // namespace ecs
