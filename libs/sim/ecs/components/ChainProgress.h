#pragma once

// A running chain's progress, held on its Task: which chain and step, the targets resolved so far, when the step
// began, and what its takes lifted. Engine state, so the UI can show it; nothing of it survives Task::clear(), so an
// interrupted chain never resumes from its step. See /docs/technical/queries-and-chains.md (Chains, The runner).

#include "../ClaimTarget.h"
#include "../EntityID.h"
#include "../PlaceKey.h"
#include "../TargetIdentity.h"
#include "Needs.h"

#include <assets/Entries.h>

#include <world/coordinates/WorldPoint.h>

#include <array>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <variant>
#include <vector>

namespace ecs {

	/// One target of a chain: a thing it remembers, a storage container the colony knows (with one item), a creature, a place, an
	/// entity the option names (a goal's destination, a station, a blueprint, a packaged thing), or a strip of a field.
	struct ChainTarget {
		enum class Kind : uint8_t { None, Thing, StorageContainer, Mover, Place, Entity, Strip };
		/// Which one it is (QueryCandidate::identity), and so its kind.
		TargetIdentity identity;
		uint32_t	   defNameId = 0;
		/// What it is a source of: a pile's or a storage container's item, a harvestable's yield.
		uint32_t item = 0;
		/// The one item a take lifts, by its id: at a pile or in a storage container, somebody's own or one asked for as
		/// itself. kInvalidEntity takes shared goods by name.
		EntityID uniqueItem = kInvalidEntity;
		world::WorldPoint position;
		/// Where a route to it ends: itself, or the stand point beside the obstacle it lies in.
		world::WorldPoint goal;
		/// The claim a step naming one takes on it (QueryCandidate's claim): use for a thing taken whole, source quantity
		/// for a pile or a storage container with the units it takes.
		assets::ClaimKind claimKind = assets::ClaimKind::Use;
		/// What the claim is on, when the query named it, as it always does for a creature; none for the target itself
		/// (claimedTarget()).
		std::optional<ClaimTarget> claimTarget;
		uint32_t				   claimQuantity = 0;
		/// A placement's turn (ecs::Rotation's meaning), taken with its position; unset keeps the thing's own.
		std::optional<float> turn;

		[[nodiscard]] Kind kind() const {
			return std::visit(
				[]<typename Alternative>(const Alternative&) {
					if constexpr (std::is_same_v<Alternative, std::monostate>) {
						return Kind::None;
					} else if constexpr (std::is_same_v<Alternative, PlaceKey>) {
						return Kind::Thing;
					} else if constexpr (std::is_same_v<Alternative, StorageContainerKey>) {
						return Kind::StorageContainer;
					} else if constexpr (std::is_same_v<Alternative, MoverKey>) {
						return Kind::Mover;
					} else if constexpr (std::is_same_v<Alternative, EntityKey>) {
						return Kind::Entity;
					} else if constexpr (std::is_same_v<Alternative, fields::StripKey>) {
						return Kind::Strip;
					} else {
						return Kind::Place;
					}
				},
				identity
			);
		}
		[[nodiscard]] bool resolved() const { return !std::holds_alternative<std::monostate>(identity); }
		/// The remembered thing's place key; none for any other kind.
		[[nodiscard]] const PlaceKey* thing() const { return std::get_if<PlaceKey>(&identity); }
		/// A storage container, a creature, or an entity target; kInvalidEntity for a thing or a place.
		[[nodiscard]] EntityID entity() const { return entityOf(identity); }

		/// What a use or source claim on it is on: the query's claim target, else a thing or a strip by its key, else its entity;
		/// none for a place or a creature the query named no claim on (a wild animal's entity is no name for it), or an
		/// unresolved target.
		[[nodiscard]] std::optional<ClaimTarget> claimedTarget() const {
			if (claimTarget.has_value()) {
				return claimTarget;
			}
			if (thing() != nullptr) {
				return ClaimTarget::worldKey(*thing());
			}
			if (const auto* strip = std::get_if<fields::StripKey>(&identity)) {
				return ClaimTarget::strip(*strip);
			}
			return entity() != kInvalidEntity && kind() != Kind::Mover ? std::optional(ClaimTarget::entity(entity())) : std::nullopt;
		}
	};

	/// One chain being run: the outermost is the task's chain, each `run` or unmet `have` adds the chain it runs.
	struct ChainFrame {
		assets::EntryHandle<assets::ChainEntry> chain;
		uint8_t									step = 0;
	};

	/// The goal a work chain serves, which sizes its inbound and in-flight claims and the item a `have` names as
	/// `goal`; none for a need's, an idle, or an order's chain.
	struct ChainGoal {
		/// The goal the chain works for (a mark's goal, a haul or harvest child), which may be the root.
		uint64_t goalId = 0;
		uint64_t rootGoalId = 0;
		uint32_t item = 0;
		/// The chain's planned amount: what a take asks for, and what a `have` is met by.
		uint32_t quantity = 0;
		/// The cargo handed to the chain with its option (goods earlier legs of a gathering carry toward the root).
		uint32_t cargo = 0;
		/// A cut's expected yield, set for a chain whose take cuts: its in-flight is the cargo plus this, its inbound the
		/// cargo alone. A haul (none) claims the cargo plus the planned amount for both.
		uint32_t expectedYield = 0;
		/// The units of the item the creature held when the work was offered, his own and other work's goods with any
		/// handed cargo: a `have` of the goal's item is met only by goods beyond them, so a fetch goes for its whole plan.
		uint32_t heldAtOffer = 0;
		/// The planned amount is goods the creature already carries (a `source="carried"` entry's option), so the
		/// chain holds them from its start and not from a take.
		bool carried = false;
		/// The work fills a storage container up to its minimum: it was short of it, counting what others were bringing, when
		/// the option was offered. Kept for as long as he is at it (AIDecisionSystem::offerWork). It adds to
		/// the work's score, and what it brings may come from any storage container (ecs::destinationRank).
		bool refills = false;
		/// The goods go into storage, not to a craft or a build site.
		bool stocks = false;
		/// He left other work to bring the goods in, as they leave no room for a refill (AIDecisionSystem::weighRefillsAgainstWork).
		bool makesRoom = false;
		/// The one thing the chain brings to storage by its id, a garment put away or what a hauler moves for its owner; none
		/// for goods by name. A hauler claims the use of it until it is put (cargoOnClaims), and the room it takes as any goods.
		EntityID uniqueItem = kInvalidEntity;
		/// Whose a hauled `uniqueItem` was when the work was offered, or a thing carried off a site when it was lifted.
		EntityID owner = kInvalidEntity;
	};

	/// What the player sees a running chain as until whoever started it names it.
	inline constexpr const char* kRunningChainLabel = "Busy";

	/// The kind of entry a chain's option came from, which the decision's identity rule compares. None for a chain no
	/// entry offers.
	/// Change is a step of a colonist's change of clothes (ClothesChange).
	enum class ChainEntryKind : uint8_t { None, Need, Work, Idle, Order, LowMood, Change };

	/// Whether a chain of this kind handles only shared goods: work is the colony's, and an episode leaves what is
	/// somebody's alone, his own included.
	[[nodiscard]] constexpr bool sharedGoodsOnly(ChainEntryKind kind) {
		return kind == ChainEntryKind::Work || kind == ChainEntryKind::LowMood;
	}

	struct ChainProgress {
		/// How deep `run` and unmet `have` steps may nest; deeper is a load error (resolveChainEntries).
		static constexpr uint8_t kMaxDepth = 4;

		std::array<ChainFrame, kMaxDepth> frames{};
		/// Frames in use; 0 while no chain runs.
		uint8_t depth = 0;
		/// The entry the chain's option came from: its kind, for work the work entry, for an order the order entry, and for an
		/// episode the low-mood behavior.
		ChainEntryKind							   entryKind = ChainEntryKind::None;
		assets::EntryHandle<assets::WorkEntry>	   work;
		assets::EntryHandle<assets::OrderEntry>	   order;
		assets::EntryHandle<assets::BehaviorEntry> lowMood;
		/// The work table's row the option fell under when it was picked (EvaluatedOption::row).
		assets::EntryHandle<assets::WorkRow> row;
		/// For an idle row's chain, the row as the wired library holds it (its card text); none for every other entry.
		const assets::IdleRow* idleRow = nullptr;
		/// The needs the option serves, or searches for a source of, a bit per slot of the colonist's need list; none for work,
		/// idle, and orders.
		NeedMask needs = 0;
		/// It looks for a source of `needs` rather than meeting them.
		[[nodiscard]] bool searches() const { return idleRow != nullptr && needs != 0; }
		/// The option's targets, which `<go to>` and `<do on>` name.
		ChainTarget target;
		ChainTarget source;
		ChainTarget destination;
		/// The target the last `go` walked to, which a `do` with no `on` acts on.
		ChainTarget stepTarget;
		ChainGoal	goal;
		/// TimeSystem::simulationSeconds when the step began.
		double stepStartedAt = 0.0;
		/// What the chain's takes lifted, which `drop` sets down and a `have` counts as handed over.
		uint32_t takenItem = 0;
		/// The item itself, when the last take lifted one by its id.
		EntityID takenUniqueItem = kInvalidEntity;
		/// He is after a shared tool, or keeps one he carries, though he may own one.
		bool afterSharedTool = false;
		/// The tools of his own he has given up on for the one he is after: he lets go of them as he has it, and of none given to
		/// him since (ownToolEquipped).
		std::vector<EntityID> givenUpOnTools;
		/// What it took is being moved for its owner, off a site or to storage (AIDecisionSystem::carriesOff): his
		/// cargo, though no claim carries it.
		bool carriesOff = false;
		uint32_t takenQuantity = 0;
		/// A take of the goal's item has completed and nothing since dropped it: the goods' claims follow what was lifted
		/// and are not sized from the plan again.
		bool goodsTaken = false;
		/// What the last take's rewrite left on the goods' claims, capped at the root's need: what a later step re-takes.
		uint32_t goodsClaimed = 0;
		/// The item `held_gone` watches and the units of it held when the step began; 0 for none.
		uint32_t heldItem = 0;
		uint32_t heldAtStart = 0;
		/// An `asleep` action has begun where the last `go` ended: he lies there until the next `go`, whatever becomes of the
		/// bed's owner meanwhile.
		bool liesDown = false;
		/// Where the step's target stood when the step began, which `target_gone` and `target_left` measure from.
		world::WorldPoint targetAtStepStart;

		[[nodiscard]] bool				active() const { return depth > 0; }
		[[nodiscard]] const ChainFrame& frame() const { return frames[depth - 1]; }
		[[nodiscard]] ChainFrame&		frame() { return frames[depth - 1]; }
	};

} // namespace ecs
