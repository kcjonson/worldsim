#pragma once

// Memory Component for Colonist Knowledge System
// Optimized for millions of entities with:
// - String interning (uint32_t defNameId instead of std::string)
// - Capability-indexed storage for O(1) capability queries
// - Fixed capacity with LRU eviction
// See /docs/design/game-systems/colonists/memory.md for design details.

#include "../AnimalKey.h"
#include "../EntityID.h"
#include "../PlaceKey.h"
#include "../PlaceKeyChangeLog.h"
#include "../systems/TimeSystem.h"
#include "IdlePlace.h"

#include "assets/AssetRegistry.h"

#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ecs {

	/// Default sight radius for colonists in meters.
	/// Centralized constant - change this value to adjust all colonist sight ranges.
	inline constexpr float kDefaultSightRadius = 30.0F;

	/// A known world entity (static PlacedEntity from SpatialIndex)
	/// Optimized: uses defNameId instead of string (~28 bytes saved per entity)
	struct KnownWorldEntity {
		uint32_t  defNameId;		  // Asset definition ID from AssetRegistry::getDefNameId()
		world::WorldPoint position;
		uint32_t  defSlot = 0;		  // Index of this entity's key in its RememberedOfDefinition::keys
		uint32_t  cellSlot = 0;		  // Index of this entity's key in its MemoryCell::keys
		uint16_t  capabilityMask = 0; // The capabilities it was remembered with (its capability-index sets)
	};

	/// The side of a square cell of the grid remembered things are filed under, per definition.
	inline constexpr float			 kMemoryCellMeters = 16.0F;
	inline constexpr world::CellSize kMemoryCellSize = *world::CellSize::fromMillimeters(16'000);

	/// One cell of a definition's grid: the keys of its remembered things that lie in it, in no order.
	struct MemoryCell {
		world::WorldCell	  cell;
		std::vector<PlaceKey> keys; // swap-removed: KnownWorldEntity::cellSlot is each key's index
	};

	/// The cell of the grid remembered things are filed under that a point lies in.
	[[nodiscard]] inline world::WorldCell memoryCellOf(world::WorldPoint point) {
		return world::WorldGrid::active().cell(point, kMemoryCellSize);
	}

	/// What a creature remembers of one definition: every key in no order, and the same keys by the grid
	/// cell they lie in, so a walk nearest first opens only the cells near enough to matter
	/// (/docs/technical/queries-and-chains.md, Evaluation).
	struct RememberedOfDefinition {
		std::vector<PlaceKey>						   keys;	  // swap-removed: KnownWorldEntity::defSlot is each key's index
		std::vector<MemoryCell>						   cells;	  // only cells holding a key; swap-removed when emptied
		std::unordered_map<world::WorldCell, uint32_t> cellIndex; // cell -> index in cells
		/// How many of its things carry each capability, and while one does, the definition's index in
		/// Memory::definitionsWithCapability for it.
		std::array<uint32_t, assets::kCapabilityNames.size()> capabilityCounts{};
		std::array<uint32_t, assets::kCapabilityNames.size()> capabilitySlots{};

		[[nodiscard]] const MemoryCell* cellAt(world::WorldCell cell) const {
			const auto found = cellIndex.find(cell);
			return found == cellIndex.end() ? nullptr : &cells[found->second];
		}
	};

	/// A mover the colonist has seen (another colonist, a wild animal), as it was at the last sighting.
	/// The entry is a snapshot: the mover may have walked on or no longer be there, and nothing here reaches
	/// into the world. An entity carries its generation, so a mover born into a reused index is another entry.
	struct KnownDynamicEntity {
		MoverName who = kInvalidEntity;
		uint32_t  defNameId = 0;				 // what kind of mover: the asset def it appears as ("Human")
		world::WorldPoint lastKnownPosition;	 // where it was at the last sighting
		double	  lastSeenAt = 0.0;				 // TimeSystem::simulationSeconds of the last sighting
	};

	/// What a thing is to him when he knows all he can and something has to go: the lowest goes first, and of those alike the
	/// one seen longest ago.
	enum class Keeping : uint8_t {
		None,
		InSight,
		Always, // KeptPlaces
	};

	/// Memory component - stores a colonist's knowledge of the world.
	/// Colonists can only interact with entities they know about.
	///
	/// Performance optimizations:
	/// - String interning: stores uint32_t defNameId instead of std::string
	/// - Capability indexing: separate sets per capability for O(1) queries
	/// - LRU eviction: bounded memory with oldest-first eviction
	struct Memory {
		/// Maximum number of world entities a colonist can remember
		static constexpr size_t kMaxWorldEntities = 10000;

		/// Maximum number of movers a colonist can remember; past it the one seen longest ago is forgotten
		static constexpr size_t kMaxDynamicEntities = 512;

		/// Number of capability types, one per assets::kCapabilityNames entry
		static constexpr size_t kCapabilityTypeCount = 12;
		static_assert(kCapabilityTypeCount == assets::kCapabilityNames.size(), "a capability index for every capability");
		static_assert(kCapabilityTypeCount <= 16, "a capability mask holds every capability in 16 bits");
		static constexpr uint16_t kStorageBit = 1U << static_cast<unsigned>(assets::CapabilityType::Storage);

		// --- Owner ---

		/// Entity ID of the colonist that owns this memory
		EntityID owner = 0;

		// --- Primary Storage ---

		/// Known static world entities (from SpatialIndex), by place key: the 0.1 m cell and the definition.
		std::unordered_map<PlaceKey, KnownWorldEntity> knownWorldEntities;

		/// Moves whenever a world entity is remembered for the first time or forgotten, or a crate is seen in a new place, so a
		/// decision can tell by one compare that the set of remembered sources hasn't changed since it last looked; a reader
		/// that keeps its log (MarkSystem) is told which keys changed.
		PlaceKeyChangeLog worldEntityChanges;

		/// Moves whenever a mover is remembered for the first time or forgotten (a new sighting of one already known
		/// doesn't move it), so a reader of knowsDynamicEntity knows by one compare that no answer changed.
		std::uint64_t dynamicEntityVersion = 0;

		/// Moves whenever any Memory remembers a storage container (a world entity with the Storage capability) for the
		/// first time or forgets one, or is cleared. One count for every Memory, so the storage container list tells by one
		/// compare that no member's memory of storage containers has changed; a change in another world's memory costs it
		/// only a rebuild.
		[[nodiscard]] static std::uint64_t storageChanges() { return storageChangeCount.load(std::memory_order_relaxed); }

		/// Where he last slept, ate, and worked (`<from place="slept">` and the like), and the place he idles about.
		LastPlaces lastPlaces;

		/// Movers seen, by who each is: a colonist by the entity, a wild animal by its key, which outlasts its entity.
		std::unordered_map<MoverName, KnownDynamicEntity> knownDynamicEntities;

		/// Crates seen, each by where it lay at the last sighting, or where he knew the item to stand as it was packed
		/// (ecs::package): a packaged thing is none of what it holds, so it is no world entity, and one moved since is not known
		/// where it lies now. Vision drops one that is no longer a crate.
		std::unordered_map<EntityID, PlaceKey> knownCrates;

		/// Places he knows to be bare, having taken the last of what lay there or seen it gone, while somebody else in the
		/// colony still remembers it there (ecs::forgetGone); oldest first, at most kMaxKnownGone. No other colonist learns of it.
		std::vector<PlaceKey>	knownGone;
		static constexpr size_t kMaxKnownGone = 64;

		// --- Capability Index (for O(1) capability queries) ---

		/// Per-capability sets of entity keys
		/// capabilityIndex[capabilityType] contains all entity keys with that capability
		std::array<std::unordered_set<PlaceKey>, kCapabilityTypeCount> capabilityIndex;

		/// Every remembered world entity by def: its keys and its grid. Kept beside the capability index
		/// (same remember/forget points) so a question about one item visits only that item's entries, and a
		/// query walks them nearest first.
		std::unordered_map<uint32_t, RememberedOfDefinition> worldEntitiesByDef;

		/// The defs at least one remembered thing of which carries each capability, in no order.
		std::array<std::vector<uint32_t>, kCapabilityTypeCount> definitionsWithCapability;

		// --- LRU Eviction ---
		//
		// Index-linked LRU in flat vectors. Components live by value in the ECS
		// ComponentPool's dense vector, which relocates them on growth (adding a
		// second colonist) and move-assigns them on swap-remove — so a component
		// must survive being copied or moved wholesale. The previous std::list +
		// map-of-list-iterators scheme did not: a copy's iterators still pointed
		// into the SOURCE component's list nodes, and the first touch after a
		// pool reallocation erased a freed node (heap corruption, crashed the game
		// whenever a second colonist spawned). Indices stay meaningful in a copy;
		// no pointers, nothing to dangle.

		static constexpr uint32_t kLruNull = 0xFFFFFFFFU;
		struct LruNode {
			PlaceKey key;
			uint32_t prev = kLruNull;
			uint32_t next = kLruNull;
		};

		/// The LRU bookkeeping as one unit so its move operations can uphold the
		/// invariant that head/tail always index into THIS instance's nodes. A
		/// member-wise move would empty the containers but copy the indices,
		/// leaving the moved-from side pointing past an empty node pool — an
		/// out-of-bounds write on reuse, the same corruption family the
		/// index-linked rewrite exists to prevent. Moves reset the source to
		/// empty, so a moved-from Memory stays safely reusable.
		struct Lru {
			std::vector<LruNode>				   nodes; // unlinked slots recycled via freeSlots
			std::vector<uint32_t>				   freeSlots;
			uint32_t							   head = kLruNull; // oldest (evict first)
			uint32_t							   tail = kLruNull; // newest
			std::unordered_map<PlaceKey, uint32_t> map;				// key -> nodes index

			Lru() = default;
			Lru(const Lru&) = default;
			Lru& operator=(const Lru&) = default;
			Lru(Lru&& other)
				: nodes(std::move(other.nodes)),
				  freeSlots(std::move(other.freeSlots)),
				  head(other.head),
				  tail(other.tail),
				  map(std::move(other.map)) {
				other.reset();
			}
			Lru& operator=(Lru&& other) {
				if (this != &other) {
					nodes = std::move(other.nodes);
					freeSlots = std::move(other.freeSlots);
					head = other.head;
					tail = other.tail;
					map = std::move(other.map);
					other.reset();
				}
				return *this;
			}

			/// Back to the empty state. clear() on the (possibly moved-from)
			/// containers guarantees empty rather than "valid but unspecified".
			void reset() {
				nodes.clear();
				freeSlots.clear();
				head = kLruNull;
				tail = kLruNull;
				map.clear();
			}
		};
		Lru lru;

		// --- Configuration ---

		/// Sight radius in meters (MVP: simple circle, sees through walls)
		float sightRadius = kDefaultSightRadius;

		// --- Query Methods ---

		/// Check if a world entity at position with defNameId is known
		[[nodiscard]] bool knowsWorldEntity(world::WorldPoint position, uint32_t defNameId) const {
			return knownWorldEntities.find(placeKey(position, defNameId)) != knownWorldEntities.end();
		}

		/// Check if a dynamic entity is known
		[[nodiscard]] bool knowsDynamicEntity(const MoverName& who) const {
			return knownDynamicEntities.find(who) != knownDynamicEntities.end();
		}
		/// A bare entity may be a wild animal's, which goes by its key: name it with moverNameOf, or as MoverName(entity) where it
		/// can be none. So with the two below.
		bool knowsDynamicEntity(EntityID) const = delete;

		/// Check if `crate` was seen lying at `place`, where it is
		[[nodiscard]] bool knowsCrate(EntityID crate, const PlaceKey& place) const {
			const auto found = knownCrates.find(crate);
			return found != knownCrates.end() && found->second == place;
		}

		// --- Mutation Methods ---

		/// Add a world entity to memory with capability indexing and LRU tracking
		/// @param position World position of the entity
		/// @param defNameId Asset definition ID from AssetRegistry::getDefNameId()
		/// @param capabilityMask Bitmask of capabilities from AssetRegistry::getCapabilityMask()
		/// @return true if this was a NEW discovery; false if already known (just touched LRU), or refused for no
		/// capabilities
		bool rememberWorldEntity(world::WorldPoint position, uint32_t defNameId, uint16_t capabilityMask) {
			return rememberWorldEntity(position, defNameId, capabilityMask, [](const PlaceKey&, const KnownWorldEntity&) {
				return Keeping::None;
			});
		}

		/// The same, with `keepingOf(key, known)` for what goes when he knows all he can. Nobody asks it before.
		template <typename KeepingOf>
		bool rememberWorldEntity(world::WorldPoint position, uint32_t defNameId, uint16_t capabilityMask, KeepingOf&& keepingOf) {
			// Skip entities with no capabilities - they're purely decorative (grass, etc.)
			// and have no gameplay relevance for colonist decision-making
			if (capabilityMask == 0) {
				return false;
			}

			const PlaceKey key = placeKey(position, defNameId);

			if (touch(key)) {
				return false; // Already known
			}

			std::erase(knownGone, key);

			// Evict oldest entries if at capacity
			while (knownWorldEntities.size() >= kMaxWorldEntities && lru.head != kLruNull) {
				evictOldest(keepingOf);
			}

			// Add to primary storage
			RememberedOfDefinition& ofDef = worldEntitiesByDef[defNameId];
			const world::WorldCell	filedIn = memoryCellOf(position);
			const auto [cellAt, newCell] = ofDef.cellIndex.try_emplace(filedIn, static_cast<uint32_t>(ofDef.cells.size()));
			if (newCell) {
				ofDef.cells.push_back(MemoryCell{.cell = filedIn, .keys = {}});
			}
			MemoryCell& cell = ofDef.cells[cellAt->second];
			knownWorldEntities[key] = KnownWorldEntity{
				.defNameId = defNameId,
				.position = position,
				.defSlot = static_cast<uint32_t>(ofDef.keys.size()),
				.cellSlot = static_cast<uint32_t>(cell.keys.size()),
				.capabilityMask = capabilityMask
			};
			ofDef.keys.push_back(key);
			cell.keys.push_back(key);
			for (size_t cap = 0; cap < kCapabilityTypeCount; ++cap) {
				if ((capabilityMask & (1 << cap)) != 0 && ofDef.capabilityCounts[cap]++ == 0) {
					ofDef.capabilitySlots[cap] = static_cast<uint32_t>(definitionsWithCapability[cap].size());
					definitionsWithCapability[cap].push_back(defNameId);
				}
			}
			worldEntityChanges.record(key);
			if ((capabilityMask & kStorageBit) != 0) {
				storageChanged();
			}

			// Add to capability indices
			for (size_t cap = 0; cap < kCapabilityTypeCount; ++cap) {
				if ((capabilityMask & (1 << cap)) != 0) {
					capabilityIndex[cap].insert(key);
				}
			}

			// Add to LRU list (tail = newest)
			lru.map[key] = lruLinkTail(key);
			return true; // New discovery
		}

		/// Record a sighting of a mover: a new entry, or its entry moved to where and when it was seen. A new
		/// mover past kMaxDynamicEntities forgets the one seen longest ago (ties: the lowest name).
		void rememberDynamicEntity(const MoverName& who, uint32_t defNameId, world::WorldPoint position, double seenAt) {
			const KnownDynamicEntity sighting{.who = who, .defNameId = defNameId, .lastKnownPosition = position, .lastSeenAt = seenAt};
			if (auto found = knownDynamicEntities.find(who); found != knownDynamicEntities.end()) {
				found->second = sighting;
				return;
			}
			if (knownDynamicEntities.size() >= kMaxDynamicEntities) {
				auto oldest = knownDynamicEntities.begin();
				for (auto it = knownDynamicEntities.begin(); it != knownDynamicEntities.end(); ++it) {
					const KnownDynamicEntity& known = it->second;
					const KnownDynamicEntity& current = oldest->second;
					if (known.lastSeenAt < current.lastSeenAt || (known.lastSeenAt == current.lastSeenAt && known.who < current.who)) {
						oldest = it;
					}
				}
				knownDynamicEntities.erase(oldest);
			}
			knownDynamicEntities.emplace(who, sighting);
			++dynamicEntityVersion;
		}
		void rememberDynamicEntity(EntityID, uint32_t, world::WorldPoint, double) = delete;

		/// Hand `visit` each remembered mover of kind `defNameId` last seen within `windowGameMinutes` before
		/// `now` (both on TimeSystem::simulationSeconds), in no order, until it returns false. An older
		/// sighting is where someone was, not company. The usual window is
		/// assets::MemoryConfig::recentSightingGameMinutes().
		template <typename Visit>
		void forEachDynamicEntitySeenWithin(uint32_t defNameId, double now, double windowGameMinutes, Visit&& visit) const {
			const double since = now - (windowGameMinutes * kSimulationSecondsPerGameMinute);
			for (const auto& [who, known] : knownDynamicEntities) {
				if (known.defNameId == defNameId && known.lastSeenAt >= since && !visit(known)) {
					return;
				}
			}
		}

		/// Forget a mover: it is dead, or he looked where he last saw it and it was gone.
		void forgetDynamicEntity(const MoverName& who) {
			if (knownDynamicEntities.erase(who) > 0) {
				++dynamicEntityVersion;
			}
		}
		void forgetDynamicEntity(EntityID) = delete;

		/// Record a sighting of a crate lying at `place`. A new one, or one that has moved, goes in worldEntityChanges.
		void rememberCrate(EntityID crate, const PlaceKey& place) {
			const auto [known, isNew] = knownCrates.try_emplace(crate, place);
			if (isNew || known->second != place) {
				known->second = place;
				worldEntityChanges.record(place);
			}
		}

		/// Seen again: whatever he saw before it is now forgotten sooner. False when he doesn't know it.
		bool touch(const PlaceKey& key) {
			const auto found = lru.map.find(key);
			if (found == lru.map.end()) {
				return false;
			}
			if (found->second != lru.tail) {
				const uint32_t idx = found->second;
				lruUnlink(idx);
				lru.nodes[idx].prev = lru.tail;
				lru.nodes[lru.tail].next = idx;
				lru.tail = idx;
			}
			return true;
		}

		/// Forget a world entity (e.g., when it's destroyed or proven stale)
		void forgetWorldEntity(world::WorldPoint position, uint32_t defNameId) { removeEntity(placeKey(position, defNameId)); }

		/// Where he last knew a tool of his to be: the pile it lay in, or the storage container it was in.
		struct OwnToolPlace {
			EntityID tool = kInvalidEntity;
			PlaceKey place;
		};
		/// One for each tool, gone once he forgets the place. One may have been let go of since.
		std::vector<OwnToolPlace> ownToolPlaces;

		/// `tool`, his own, is at `place`, which he remembers.
		void rememberOwnTool(EntityID tool, PlaceKey place) {
			forgetOwnTool(tool);
			if (knownWorldEntities.contains(place)) {
				ownToolPlaces.push_back({.tool = tool, .place = place});
			}
		}

		/// `tool` is no longer where he knew it to be.
		void forgetOwnTool(EntityID tool) {
			std::erase_if(ownToolPlaces, [tool](const OwnToolPlace& each) { return each.tool == tool; });
		}

		/// Know the place `key` names to be bare; past kMaxKnownGone the place noted longest ago is dropped.
		void noteGone(PlaceKey key) {
			std::erase(knownGone, key);
			if (knownGone.size() == kMaxKnownGone) {
				knownGone.erase(knownGone.begin());
			}
			knownGone.push_back(key);
		}

		/// Clear all memory
		void clear() {
			knownGone.clear();
			knownWorldEntities.clear();
			ownToolPlaces.clear();
			worldEntityChanges.recordAll();
			storageChanged();
			knownDynamicEntities.clear();
			++dynamicEntityVersion;
			knownCrates.clear();
			for (auto& index : capabilityIndex) {
				index.clear();
			}
			worldEntitiesByDef.clear();
			for (auto& definitions : definitionsWithCapability) {
				definitions.clear();
			}
			lru.reset();
			knownSegments.clear();
			knownOpenings.clear();
			// Clearing structural belief is a belief change: bump so any path planned
			// against the old belief is detected as stale. Bump (not reset to 0) keeps
			// the stamp monotonic, so an old NavPath stamp can never accidentally match.
			++beliefVersion;
			lastPlaces = {};
		}

		// --- Capability Query Methods ---

		/// Get all known entity keys with a specific capability
		/// @param capability The capability type to query
		/// @return Reference to set of entity keys (do not modify)
		[[nodiscard]] const std::unordered_set<PlaceKey>& getEntitiesWithCapability(assets::CapabilityType capability) const {
			size_t idx = static_cast<size_t>(capability);
			if (idx >= kCapabilityTypeCount) {
				static const std::unordered_set<PlaceKey> empty;
				return empty;
			}
			return capabilityIndex[idx];
		}

		/// The keys of the remembered world entities of one def, in no order.
		[[nodiscard]] std::span<const PlaceKey> worldEntitiesOfDef(uint32_t defNameId) const {
			const auto found = worldEntitiesByDef.find(defNameId);
			return found != worldEntitiesByDef.end() ? std::span<const PlaceKey>(found->second.keys) : std::span<const PlaceKey>();
		}

		/// What is remembered of one def, keys and grid; nullptr when nothing of it ever was.
		[[nodiscard]] const RememberedOfDefinition* rememberedOfDefinition(uint32_t defNameId) const {
			const auto found = worldEntitiesByDef.find(defNameId);
			return found != worldEntitiesByDef.end() ? &found->second : nullptr;
		}

		/// The defs at least one remembered thing of which carries `capability`, in no order.
		[[nodiscard]] std::span<const uint32_t> definitionsWith(assets::CapabilityType capability) const {
			const auto index = static_cast<size_t>(capability);
			return index < kCapabilityTypeCount ? std::span<const uint32_t>(definitionsWithCapability[index]) : std::span<const uint32_t>();
		}

		/// Get the KnownWorldEntity for a given key
		/// @param key The entity key from capability index
		/// @return Pointer to entity, or nullptr if not found
		[[nodiscard]] const KnownWorldEntity* getWorldEntity(PlaceKey key) const {
			auto it = knownWorldEntities.find(key);
			if (it != knownWorldEntities.end()) {
				return &it->second;
			}
			return nullptr;
		}

		// --- Statistics ---

		/// Get total count of known entities
		[[nodiscard]] size_t totalKnown() const { return knownWorldEntities.size() + knownDynamicEntities.size(); }

		/// Get count of known world entities
		[[nodiscard]] size_t worldEntityCount() const { return knownWorldEntities.size(); }

		// --- Known Structures (walls / openings) ---
		//
		// Structures are observables, not just occluders (vision-architecture D4): a
		// wall segment or opening the colonist has seen is recorded here by its stable
		// construction id. Discovery granularity = segment/opening id, matching belief
		// filtering. Keyed by plain uint64 because construction SegmentId/OpeningId are
		// uint64 typedefs; using the raw type here avoids pulling a heavy construction
		// header in. The ids are stable, never reused, and bounded (hundreds), so a
		// plain set suffices -- no LRU/eviction like the world entities above.

		std::unordered_set<std::uint64_t> knownSegments;
		std::unordered_set<std::uint64_t> knownOpenings;

		// Monotonic "my structural belief changed" stamp. Bumped whenever a segment or
		// opening is actually discovered or forgotten (not on a no-op re-remember). A
		// stored NavPath records the beliefVersion it was planned against, so the AI can
		// detect that the route is stale by a cheap integer compare instead of re-querying
		// the mesh every tick (see AIDecisionSystem's replan-on-discovery loop).
		std::uint64_t beliefVersion = 0;

		/// Record a seen wall segment. Returns true on first discovery (like
		/// rememberWorldEntity), false if already known. Bumps beliefVersion on discovery.
		bool rememberSegment(std::uint64_t id) {
			if (knownSegments.insert(id).second) {
				++beliefVersion;
				return true;
			}
			return false;
		}

		/// Record a seen opening. Returns true on first discovery, false if known.
		/// Bumps beliefVersion on discovery.
		bool rememberOpening(std::uint64_t id) {
			if (knownOpenings.insert(id).second) {
				++beliefVersion;
				return true;
			}
			return false;
		}

		[[nodiscard]] bool knowsSegment(std::uint64_t id) const { return knownSegments.count(id) != 0; }

		[[nodiscard]] bool knowsOpening(std::uint64_t id) const { return knownOpenings.count(id) != 0; }

		// Wired for future demolish-reconciliation (a removed structure leaves memory).
		// Bump beliefVersion only when something was actually erased, so a repath is
		// triggered just like a discovery.
		void forgetSegment(std::uint64_t id) {
			if (knownSegments.erase(id) != 0) {
				++beliefVersion;
			}
		}

		[[nodiscard]] size_t knownSegmentCount() const { return knownSegments.size(); }

	  private:
		inline static std::atomic<std::uint64_t> storageChangeCount{0};
		static void storageChanged() { storageChangeCount.fetch_add(1, std::memory_order_relaxed); }

		/// Detach node `idx` from the linked order (slot stays allocated).
		void lruUnlink(uint32_t idx) {
			LruNode& n = lru.nodes[idx];
			if (n.prev != kLruNull) {
				lru.nodes[n.prev].next = n.next;
			} else {
				lru.head = n.next;
			}
			if (n.next != kLruNull) {
				lru.nodes[n.next].prev = n.prev;
			} else {
				lru.tail = n.prev;
			}
			n.prev = kLruNull;
			n.next = kLruNull;
		}

		/// Allocate (or recycle) a node for `key` and link it at the tail (newest).
		/// Returns the node index.
		uint32_t lruLinkTail(PlaceKey key) {
			uint32_t idx = kLruNull;
			if (!lru.freeSlots.empty()) {
				idx = lru.freeSlots.back();
				lru.freeSlots.pop_back();
				lru.nodes[idx] = LruNode{key, kLruNull, kLruNull};
			} else {
				idx = static_cast<uint32_t>(lru.nodes.size());
				lru.nodes.push_back(LruNode{key, kLruNull, kLruNull});
			}
			lru.nodes[idx].prev = lru.tail;
			if (lru.tail != kLruNull) {
				lru.nodes[lru.tail].next = idx;
			} else {
				lru.head = idx;
			}
			lru.tail = idx;
			return idx;
		}

		/// Forget the oldest of the least kept. What it passes over on the way counts as seen
		/// again, so the next search doesn't pass over it first. With nothing left that is Keeping::None, each search asks
		/// about all he knows.
		template <typename KeepingOf>
		void evictOldest(KeepingOf&& keepingOf) {
			std::vector<PlaceKey>	passedOver;
			std::optional<PlaceKey> going;
			Keeping					least = Keeping::None;
			for (uint32_t node = lru.head; node != kLruNull; node = lru.nodes[node].next) {
				const PlaceKey& key = lru.nodes[node].key;
				const Keeping	keeping = keepingOf(key, knownWorldEntities.at(key));
				if (!going.has_value() || keeping < least) {
					going = key;
					least = keeping;
				}
				if (keeping == Keeping::None) {
					break;
				}
				passedOver.push_back(key);
			}
			if (!going.has_value()) {
				return;
			}
			removeEntity(*going);
			for (const PlaceKey& key : passedOver) {
				touch(key);
			}
		}

		/// Remove an entity from all data structures
		void removeEntity(PlaceKey key) {
			// Remove from primary storage
			const auto found = knownWorldEntities.find(key);
			if (found != knownWorldEntities.end()) {
				std::erase_if(ownToolPlaces, [&key](const OwnToolPlace& each) { return each.place == key; });
				const KnownWorldEntity& known = found->second;
				// Remove from the capability indices it was filed under
				for (size_t cap = 0; cap < kCapabilityTypeCount; ++cap) {
					if ((known.capabilityMask & (1 << cap)) != 0) {
						capabilityIndex[cap].erase(key);
					}
				}
				RememberedOfDefinition& ofDef = worldEntitiesByDef.find(known.defNameId)->second;
				const uint32_t			slot = known.defSlot;
				const PlaceKey			moved = ofDef.keys.back();
				ofDef.keys[slot] = moved;
				ofDef.keys.pop_back();
				if (moved != key) {
					knownWorldEntities.find(moved)->second.defSlot = slot;
				}

				const auto	   cellAt = ofDef.cellIndex.find(memoryCellOf(known.position));
				const uint32_t cellIndex = cellAt->second;
				MemoryCell&	   cell = ofDef.cells[cellIndex];
				const PlaceKey movedInCell = cell.keys.back();
				cell.keys[known.cellSlot] = movedInCell;
				cell.keys.pop_back();
				if (movedInCell != key) {
					knownWorldEntities.find(movedInCell)->second.cellSlot = known.cellSlot;
				}
				if (cell.keys.empty()) {
					ofDef.cellIndex.erase(cellAt);
					if (cellIndex + 1 != ofDef.cells.size()) {
						ofDef.cells[cellIndex] = std::move(ofDef.cells.back());
						ofDef.cellIndex[ofDef.cells[cellIndex].cell] = cellIndex;
					}
					ofDef.cells.pop_back();
				}

				for (size_t cap = 0; cap < kCapabilityTypeCount; ++cap) {
					if ((known.capabilityMask & (1 << cap)) == 0 || --ofDef.capabilityCounts[cap] != 0) {
						continue;
					}
					std::vector<uint32_t>& definitions = definitionsWithCapability[cap];
					const uint32_t		   capabilitySlot = ofDef.capabilitySlots[cap];
					const uint32_t		   movedDefinition = definitions.back();
					definitions[capabilitySlot] = movedDefinition;
					definitions.pop_back();
					if (movedDefinition != known.defNameId) {
						worldEntitiesByDef.find(movedDefinition)->second.capabilitySlots[cap] = capabilitySlot;
					}
				}
				if ((found->second.capabilityMask & kStorageBit) != 0) {
					storageChanged();
				}
				knownWorldEntities.erase(found);
				worldEntityChanges.record(key);
			}

			// Remove from LRU tracking (recycle the node slot)
			auto lruIt = lru.map.find(key);
			if (lruIt != lru.map.end()) {
				lruUnlink(lruIt->second);
				lru.freeSlots.push_back(lruIt->second);
				lru.map.erase(lruIt);
			}
		}
	};

} // namespace ecs
