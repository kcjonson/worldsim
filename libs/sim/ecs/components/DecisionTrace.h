#pragma once

// Decision Trace Component for Task Queue Display
// Captures why a colonist chose their current task and what alternatives exist.
// See /docs/design/game-systems/colonists/decision-trace.md for design details.

#include "../EntityID.h"
#include "Needs.h"
#include "Task.h"

#include <glm/vec2.hpp>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ecs {

	/// Status of an evaluated task option
	enum class OptionStatus : uint8_t {
		Selected,  // This is the current task
		Available, // Could do this, but lower priority
		NoSource,  // Need exists but no known entity in memory
		Regrowing, // The known source is regrowing: skipped now, chosen again once it is ready
		NoRoom,	   // The colonist can't lift any of the item now (pack full, or hands busy with another load)
		Reserved,  // Another colonist's claim holds the source, station, or item (reservedBy names it)
		NoRowApplies, // A need below its seek level whose every <satisfiedBy> row has a condition that does not hold
		Satisfied  // Need above threshold, no action needed
	};

	class World;

	/// A single evaluated task option in the decision trace
	struct EvaluatedOption {
		TaskType taskType = TaskType::None;
		NeedType needType = NeedType::Count; // A need option's need, the one it is shown by

		// Need state at evaluation time
		float needValue = 100.0F; // Current value (0-100%)
		float threshold = 50.0F;  // Seek threshold for this need
		bool  critical = false;   // Below this need's critical threshold

		// Fulfillment status
		OptionStatus status = OptionStatus::Satisfied;

		// Target information (if Available or Selected)
		std::optional<glm::vec2> targetPosition;
		std::optional<uint32_t>	 targetDefNameId; // For display name lookup
		float					 distanceToTarget = 0.0F;
		// The builder already proved the target reachable (need sources), so selection skips its probe
		bool					 targetReachable = false;
		// Memory key of the remembered source a need option targets; 0 for none (ground, pack, work)
		std::uint64_t			 sourceKey = 0;
		// A chain option's first target is a place (`here`, `around`, `grid`), not a thing: the ground
		bool					 targetIsPlace = false;

		// Crafting-specific fields (for Craft tasks)
		std::string craftRecipeDefName;
		uint64_t	stationEntityId = 0;

		// Hauling-specific fields (for Haul tasks)
		uint32_t				 haulItemDefNameId = 0;	  // Item to haul
		uint32_t				 haulQuantity = 1;		  // Quantity to haul
		std::optional<glm::vec2> haulSourcePosition;	  // Where to pick up from
		uint64_t				 haulSourceStorageId = 0; // Source storage container entity ID for a storage->storage pull (0 = loose/inventory source)
		uint64_t				 haulSourceKey = 0;		  // Memory key of a loose pile source, 0 for any other
		uint64_t				 haulDestinationId = 0; // Entity the goods go to: a storage container, a build site, or a station
		std::optional<glm::vec2> haulTargetPosition;	  // Where to deposit
		uint64_t				 haulGoalId = 0;		  // Goal being fulfilled
		bool					 haulFromInventory = false; // Source is colonist inventory (craft-material haul)

		// Harvest-specific fields (for Harvest tasks)
		uint64_t harvestTargetKey = 0;	 // Memory key of the harvestable (tree, bush), not an ECS id
		uint64_t harvestGoalId = 0;			 // Goal being fulfilled
		uint32_t harvestYieldDefNameId = 0;	 // What item will be yielded

		// True when this Haul/Harvest provisions an active work order (a child of a Craft goal with a
		// queued job, or a construction material delivery). This is committed work, not a loose chore:
		// classifyTier() promotes it to committed_work (active work orders), above opportunistic work and
		// idle, so a far material source can't make the colonist abandon started work.
		bool servesActiveWorkOrder = false;

		// True when this Haul/Harvest exists only to top up a storage container toward its
		// configured minimum (a Task B "stocking" goal owned by StorageGoalSystem). Stocking is real
		// work but ranks below work orders: it stays on opportunistic_work, so a colonist
		// always prefers building/crafting (and provisioning those) over filling a storage container.
		// Mutually exclusive with servesActiveWorkOrder: a stocking goal is not a work order.
		bool servesStorageStocking = false;

		// Where the option stands in a gathering trip (task-claims.md, Batching), compared within a tier
		// before the score, higher first. A loose pile toward a root the colonist gathers for (2) comes
		// before a further cut toward it (1), and both before any option that is no leg of a trip (0), the
		// carry-in of the goods included, so a colonist gathers a full trip before walking. A fresh cut
		// toward a root and item a known pile also serves (-1) comes after everything else in its tier,
		// so a pile is taken up before another plant is cut. A source that is regrowing, unreachable, or
		// reserved is passed over at selection, so the carry-in wins as soon as none is left.
		int8_t gatheringRank = 0;

		// The needs below their seek level the option serves. Within a tier an option serving any ranks first; how many
		// breaks a tie of score, so a chain several needs name wins over its sibling chains only where they are otherwise
		// equal. A need's own option serves its one need; work and idle serve none.
		uint8_t needsServed = 0;

		// Within a tier, after serving a need: an idle row's place in its creature's order, earlier rows higher, so a
		// creature's idle rows rank in its order ahead of any score. 0 for everything else.
		uint8_t orderRank = 0;

		// A chain option's offer, by its index in the deciding colonist's chain offers (AIDecisionSystem::chainOffers),
		// valid only during that decision; kNoChainOffer for every other option.
		static constexpr uint16_t kNoChainOffer = 0xFFFF;
		uint16_t				  chainOffer = kNoChainOffer;
		// A chain option's chain; none for every other option.
		assets::EntryHandle<assets::ChainEntry> chain;
		// The goal a chain option of work serves, for the task panel; 0 for every other option.
		uint64_t chainGoalId = 0;
		// The item a chain option of work serves its goal with, which its entry's `{item}` names; 0 for every other option.
		uint32_t chainItem = 0;

		// --- (tier, score) arbitration key ---
		// tier: the position of the option's rung in the ladder, compared FIRST. Lower number = higher
		// priority. Set by AIDecisionSystem's classifyTier() before the option is ranked; an option still at
		// kUnrankedTier is never compared (higherPriority asserts it), and would rank below every rung.
		// score: orders options WITHIN one tier only; never crosses a tier boundary.
		uint8_t tier = kUnrankedTier;
		float	score = 0.0F; // = distanceFactor + skillBonus + taskAgeBonus + hysteresisBonus

		// Skill-related fields (for work tasks with skill requirements)
		float	skillLevel = 0.0F; // Colonist's skill level for this work
		int16_t skillBonus = 0;	   // Calculated skill bonus (a within-tier score term)

		// Within-tier score breakdown (kept as separate fields for the UI bonus display).
		// distanceFactor is stored as a float because it dominates the within-tier score (0..~300).
		float	distanceFactor = 0.0F; // Strong nearest-reachable term (decreases with distance)
		int16_t taskAgeBonus = 0;	   // Old unclaimed tasks rise within their tier (0 to +100)
		int16_t hysteresisBonus = 0;   // Stickiness margin, applied only to the in-progress option

		// Storage-stocking only (servesStorageStocking): destination storage container priority rank (0..3) * weight.
		// Orders stocking hauls WITHIN opportunistic_work so a higher-priority destination storage container wins even when
		// farther. Weighted to dominate distanceFactor; 0 for every non-stocking option. Never crosses
		// a tier (tier is compared first).
		int16_t storagePriorityBias = 0;

		// Stable tiebreak key for deterministic option ordering. When two options have the same
		// (tier, score) (e.g. two equidistant, equal-skill build sites), the sort must not fall back
		// to container iteration order: the goal registry is backed by unordered containers, so that
		// order is hash-bucket-dependent and would route colonists differently across machines,
		// desyncing a fixed-step multiplayer simulation. Each evaluator fills this with the most
		// stable id it has (goal id, station/entity id, etc.); higherPriority() breaks ties on it.
		uint64_t tiebreakId = 0;

		// What the option is, as a fixed literal: a std::format string whose {} take the option's own
		// names (the item, the source and its yield, the recipe), which describeOption fills when the
		// trace is drawn, so evaluating an option builds no string. Need options give a qualifier only.
		const char* reason = "";
		// A need's option: where what it uses comes from ("from inventory", "harvest", "from a pile", "from storage"),
		// shown after the need while it can be done.
		const char* fromWhere = "";
		// The reason is the option's whole text, an idle row's own for its status or a work entry's own, with nothing added
		// but a holder; a work entry's `{}` names the thing its goal works on, `{source}` its source, and `{item}` its item.
		bool wholeReason = false;
		// A work entry's `{}` names the option's source (its target), as the entry's source query picked it (a blocker it
		// clears), and not the thing its goal works on.
		bool namesSource = false;

		// Reserved: the highest-ranked other colonist whose claim holds the target.
		EntityID reservedBy = kInvalidEntity;

		/// Compose the within-tier score from its breakdown fields. Score orders options WITHIN one
		/// tier only (tier is compared first), so it never needs to encode categorical priority.
		/// distanceFactor dominates; skill and age refine; hysteresis sticks the in-progress option.
		[[nodiscard]] float computeScore() const {
			return scoreOf(distanceFactor, skillBonus, taskAgeBonus, hysteresisBonus, storagePriorityBias);
		}

		/// The within-tier score of those five terms. A work group ranks its sources by it before any of
		/// them is an option, so the rank and the option's own score agree to the bit.
		[[nodiscard]] static float scoreOf(
			float distanceFactor, int16_t skillBonus, int16_t taskAgeBonus, int16_t hysteresisBonus, int16_t storagePriorityBias
		) {
			return distanceFactor + static_cast<float>(skillBonus) + static_cast<float>(taskAgeBonus) + static_cast<float>(hysteresisBonus) +
				   static_cast<float>(storagePriorityBias);
		}

		/// Lexicographic (tier, score) ordering: returns true if `a` is HIGHER priority than `b`.
		/// Lower tier wins; within a tier, an option serving a need before one serving none, then the earlier idle row, then
		/// the higher gathering rank, then higher score; then more needs served, so a chain several needs name wins only a tie
		/// with its sibling chains (the arrival re-check ranks it ahead of score: AIDecisionSystem::reconsiderOnArrival);
		/// then, between two options serving needs, the one shown by the earlier NeedType (Thirst drinks before a tied wash
		/// whatever the two chains' places in the library); then a hand-written option before a chain option (the two kinds
		/// make their ids apart, so their ids do not order one against the other); then tiebreakId ascending (a
		/// multiplayer-determinism guard, since the goal registry iterates hash-bucket order). This is THE arbitration: tier
		/// is inviolable, score can never cross a tier boundary.
		[[nodiscard]] static bool higherPriority(const EvaluatedOption& a, const EvaluatedOption& b) {
			assert(a.tier != kUnrankedTier && b.tier != kUnrankedTier && "an option is classified before it is ranked");
			if (a.tier != b.tier) {
				return a.tier < b.tier;
			}
			if ((a.needsServed > 0) != (b.needsServed > 0)) {
				return a.needsServed > 0;
			}
			if (a.orderRank != b.orderRank) {
				return a.orderRank > b.orderRank;
			}
			if (a.gatheringRank != b.gatheringRank) {
				return a.gatheringRank > b.gatheringRank;
			}
			if (a.score != b.score) {
				return a.score > b.score;
			}
			if (a.needsServed != b.needsServed) {
				return a.needsServed > b.needsServed;
			}
			if (a.needsServed > 0 && a.needType != b.needType) {
				return a.needType < b.needType;
			}
			const bool aChain = a.taskType == TaskType::Chain;
			if (aChain != (b.taskType == TaskType::Chain)) {
				return !aChain;
			}
			return a.tiebreakId < b.tiebreakId;
		}
	};

	/// Decision trace component - captures the full decision context
	struct DecisionTrace {
		/// All evaluated options, sorted by the (tier, score) key (highest priority first)
		std::vector<EvaluatedOption> options;

		/// Timestamp of last evaluation (game time in seconds)
		float lastEvaluationTime = 0.0F;

		/// Clear the trace for re-evaluation (lastEvaluationTime is set by the system after building)
		void clear() { options.clear(); }

		/// Get the currently selected option (first with Selected status)
		[[nodiscard]] const EvaluatedOption* getSelected() const {
			for (const auto& option : options) {
				if (option.status == OptionStatus::Selected) {
					return &option;
				}
			}
			return nullptr;
		}
	};

	/// The option as the player reads it ("Cutting Oak Tree for Wood", "Hunger at 40% (12m away)"),
	/// composed from its fixed reason and ids, naming the holder when it is Reserved. Built when drawn or when the option is accepted, never
	/// while options are evaluated.
	[[nodiscard]] std::string describeOption(const World& world, const EvaluatedOption& option);

	/// What a work entry's text names: its source and item by definition id, the goal it works for, and whether its `{}`
	/// names the source (an entry with a source query).
	struct WorkTextNames {
		uint32_t source = 0;
		uint32_t item = 0;
		uint64_t goalId = 0;
		bool	 namesSource = false;
	};

	/// A work entry's text as the player reads it: `{source}` names the source by its label, `{item}` the item by its
	/// label, and `{}` the source for an entry with a source query, else the thing the goal works on (a packaged thing, by
	/// its label), or "item" when that thing has no appearance.
	[[nodiscard]] std::string workEntryText(const World& world, std::string_view written, const WorkTextNames& names);

} // namespace ecs
