#pragma once

// Decision Trace Component for Task Queue Display
// Captures why a colonist chose their current task and what alternatives exist.
// See /docs/design/game-systems/colonists/decision-trace.md for design details.

#include "../EntityID.h"
#include "Needs.h"
#include "Task.h"

#include <assets/Entries.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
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
		NoRowApplies, // A need below the level he goes for it, whose every <satisfiedBy> row there has a condition that does not hold
		Satisfied  // Need above threshold, no action needed
	};

	class World;

	/// What a low-mood behavior's label names its drawn target with `{target}`: a colonist by his name, a storage container
	/// by the item it holds, any other thing by its definition's label. Read once, at the pick.
	[[nodiscard]] std::string lowMoodTargetName(const World& world, const ChainTarget& target);

	/// A low-mood behavior's label as the player reads it, `{target}` naming `targetName` (none for a behavior with no
	/// target, whose label names none).
	[[nodiscard]] std::string lowMoodLabelText(std::string_view label, const std::string* targetName);

	/// A single evaluated chain option in the decision trace
	struct EvaluatedOption {
		// A need option's need, the one it is shown by: its slot in the deciding creature's need list; kNoNeedSlot for every
		// other option.
		uint8_t needSlot = kNoNeedSlot;

		// Need state at evaluation time
		float needValue = 100.0F; // Current value (0-100%)
		float threshold = 50.0F;  // The level he goes for it below: its seek level, as his work table moves it
		bool  critical = false;   // Below this need's critical threshold

		// Fulfillment status
		OptionStatus status = OptionStatus::Satisfied;

		// Target information (if Available or Selected)
		std::optional<world::WorldPoint> targetPosition;
		std::optional<uint32_t>	 targetDefNameId; // For display name lookup
		float					 distanceToTarget = 0.0F;
		// The builder already proved the target reachable (need sources), so selection skips its probe
		bool					 targetReachable = false;
		// The key of the route verdict on what the option walks to first: a remembered source's Memory key, a creature's
		// own key; none for ground, pack, or work
		std::optional<PlaceKey> sourceKey;
		// A chain option's first target is a place (`here`, `around`), not a thing: the ground
		bool					 targetIsPlace = false;

		// Where the option stands in a gathering trip (task-claims.md, Batching), compared within a tier before the score,
		// higher first. The carry-in the colonist has chosen to walk (2) comes before the source he adds to the goods he
		// carries from, or the carry-in in its place once he adds no more (1), and both before any option that is no leg of a
		// trip (0), the cheapest source of a fresh trip and a carry-in not chosen yet included. Toward storage a source keeps
		// its 1 only while its score beats all other work he could do (AIDecisionSystem::weighTopUps). Of a cut, a loose pile,
		// and stored goods for one root and item, or for a category short of its minimum, those that cost more of his time (-1)
		// come after everything else in the tier (AIDecisionSystem::rankGatheringLegs; a cut whose row he puts before the
		// cheaper ones' stays at 0), but for a haul into storage of the tool one of his cuts would fetch
		// (-2, AIDecisionSystem::rankToolHauls).
		int8_t gatheringRank = 0;

		// While work that goes first (a work entry's `goesFirst`) is offered on the tier: 3 for the thing already in his hands,
		// else 1; 2 for what still comes before one not lifted yet (work the player ranks above it that also outscores it, and a
		// carry-in of goods he holds); and 0 for everything else, and for everything while there is none.
		// See rankWhatGoesFirst in AIDecisionSystem.cpp.
		uint8_t leadRank = 0;

		// The needs below their seek level the option serves. Within a tier an option serving any ranks first; how many
		// breaks a tie of score, so a chain several needs name wins over its sibling chains only where they are otherwise
		// equal. A need's own option serves its one need; work and idle serve none.
		uint8_t needsServed = 0;

		// Changing for bed, on the rung of the sleep it is for: it ranks first in the tier, or they would lie down as they are.
		bool beforeSleep = false;

		// Within a tier, after serving a need: an idle row's place in its creature's order, earlier rows higher, so a
		// creature's idle rows rank in its order ahead of any score, one that searches for a need's source on that need's
		// rung included. 1 for an option serving the need he has set out to meet, so he finishes it before another on its
		// rung. 0 for everything else.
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
		// The row of the player's work table the option falls under (work-priorities.md, Rows): always one for work
		// (goalWorkRow), one for a need the table lists, and none for every other option.
		assets::EntryHandle<assets::WorkRow> row;

		// --- (tier, score) arbitration key ---
		// tier: the position of the option's rung in the ladder, compared FIRST. Lower number = higher
		// priority. Set when the option is offered, its rung's position; an option still at
		// kUnrankedTier is never compared (higherPriority asserts it), and would rank below every rung.
		// score: orders options WITHIN one tier only; never crosses a tier boundary.
		uint8_t tier = kUnrankedTier;
		float	score = 0.0F; // the sum of the terms below (computeScore)

		// Skill-related fields (for work tasks with skill requirements)
		float	skillLevel = 0.0F; // Colonist's skill level for this work
		int16_t skillBonus = 0;	   // Calculated skill bonus (a within-tier score term)

		// Within-tier score breakdown (kept as separate fields for the UI bonus display).
		float	distanceFactor = 0.0F; // 0 at his feet, and falling for good with distance; a little above 0 for a part-cut thing worth more than its walk
		int16_t hysteresisBonus = 0;   // Stickiness margin, applied only to the in-progress option

		// Work stocking a storage container only (ChainGoal::stocks): destination storage container's level (0..3) *
		// weight. Orders stocking work WITHIN its rung; 0 for every non-stocking option. Never crosses a tier (tier is
		// compared first).
		int16_t storagePriorityBias = 0;

		// Stocking work only (hauling-priority.md): what filling a storage container short of its minimum is worth
		// (ChainGoal::refills), more the more of it is missing; what the pile he lifts gains for having been cut for that
		// minimum (ResourceStack::boundFor); what the source he tops his load up from gains, for being more
		// of the same; and what the pile it lifts gains for the time it has lain there.
		float	belowMinimumBonus = 0.0F;
		int16_t boundGoodsBonus = 0;
		int16_t sameGoodsBonus = 0;
		float	waitingBonus = 0.0F;

		// Work on a player's mark only (ChainOffer::marked; a region's mark ranks as the region's work): the mark bonus, about one priority
		// step, so a marked job wins over other work of its rung at a similar distance and loses to work right beside him. 0 for everything
		// else.
		int16_t markBonus = 0;

		// What the player's priority for its row is worth (WorkPriorities.h), 0 for a row nobody has set. Set as the row is,
		// beside skillBonus. Of a need's options it is how much less a row is worth than the best of that need's, so 0 for
		// the best. 0 for everything else.
		float workPriorityBonus = 0.0F;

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
		// A need's option to eat, food being all that a need's shipped chains take or use up: where it comes from ("from inventory",
		// "harvest", "from a pile", "from storage", "from the pack" he laid down). Empty for every other option. While it can
		// be done the option reads as the eating and not as its need.
		const char* fromWhere = "";
		// The reason is the option's whole text, an idle row's own for its status or a work entry's own, with nothing added
		// but a holder; a work entry's `{}` names the thing its goal works on, `{source}` its source, and `{item}` its item.
		bool wholeReason = false;
		// A work entry's `{}` names the option's source (its target), as the entry's source query picked it (a thing it
		// cuts), and not the thing its goal works on.
		bool namesSource = false;
		// An episode's option: the reason is its behavior's label, read whole, its `{target}` naming labelTarget, the name
		// its episode drew (AIDecisionSystem keeps it for as long as the system lives).
		bool			   lowMoodLabel = false;
		const std::string* labelTarget = nullptr;

		// Reserved: the highest-ranked other colonist whose claim holds the target.
		EntityID reservedBy = kInvalidEntity;
		// Reserved by the holder of a station's one slot, who reads as using the station.
		bool stationInUse = false;

		/// Compose the within-tier score from its breakdown fields. Score orders options WITHIN one
		/// tier only (tier is compared first), so it never needs to encode categorical priority.
		[[nodiscard]] float computeScore() const {
			return distanceFactor + static_cast<float>(skillBonus) + static_cast<float>(hysteresisBonus) + static_cast<float>(storagePriorityBias) +
				   belowMinimumBonus + static_cast<float>(boundGoodsBonus) + static_cast<float>(sameGoodsBonus) + waitingBonus +
				   static_cast<float>(markBonus) + workPriorityBonus;
		}

		/// Lexicographic (tier, score) ordering: returns true if `a` is HIGHER priority than `b`.
		/// Lower tier wins; within a tier, an option serving a need before one serving none, then the earlier idle row, then
		/// the higher gathering rank, then the higher lead rank, then higher score; then more needs served, so a chain several needs name wins only a tie
		/// with its sibling chains (the arrival re-check ranks it ahead of score: AIDecisionSystem::reconsiderOnArrival);
		/// then, between two options serving needs, the one shown by the need earlier in the creature's need list (the human
		/// drinks before a tied wash, whatever the two chains' places in the library); then tiebreakId ascending (a
		/// multiplayer-determinism guard, since the goal registry iterates hash-bucket order). This is THE arbitration: tier
		/// is inviolable, score can never cross a tier boundary.
		[[nodiscard]] static bool higherPriority(const EvaluatedOption& a, const EvaluatedOption& b) { return wouldRankAbove(a, a.score, b); }

		/// higherPriority were `a` to score `scoreOfA`.
		[[nodiscard]] static bool wouldRankAbove(const EvaluatedOption& a, float scoreOfA, const EvaluatedOption& b) {
			assert(a.tier != kUnrankedTier && b.tier != kUnrankedTier && "an option is classified before it is ranked");
			if (a.tier != b.tier) {
				return a.tier < b.tier;
			}
			if (a.beforeSleep != b.beforeSleep) {
				return a.beforeSleep;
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
			if (a.leadRank != b.leadRank) {
				return a.leadRank > b.leadRank;
			}
			if (scoreOfA != b.score) {
				return scoreOfA > b.score;
			}
			if (a.needsServed != b.needsServed) {
				return a.needsServed > b.needsServed;
			}
			if (a.needsServed > 0 && a.needSlot != b.needSlot) {
				return a.needSlot < b.needSlot;
			}
			return a.tiebreakId < b.tiebreakId;
		}
	};

	/// Decision trace component - captures the full decision context
	struct DecisionTrace {
		/// All evaluated options, sorted by the (tier, score) key (highest priority first)
		std::vector<EvaluatedOption> options;

		/// The rows of the work table that were off for him as he decided, by index: he was offered no work of theirs, so
		/// having no option for some says nothing of it. None while this holds no decision.
		std::optional<std::vector<uint32_t>> rowsOff;

		/// The needs he is forbidden every way of meeting, a bit per slot, and the work table's revision they were worked out
		/// at. Read through needsForbiddenTo, which leaves out one worked out before the table last changed.
		struct ForbiddenNeeds {
			NeedMask needs = 0;
			uint64_t tableRevision = 0;
		};
		ForbiddenNeeds needsOff;

		/// The needs that are urgent with no source of them that he knows and can get to, a bit per slot of his need list, of
		/// those an idle row of his searches for (`searchesFor`: hunger and thirst for a human). A source he knows but can't
		/// use now, regrowing or held by another, is a source known.
		/// It is about the need, not about what he is doing: every decision sets it whatever it selects, so it holds while he
		/// searches, and as well while he sleeps, delivers an armful, or does an order that ranks first.
		/// 0 while the player controls him, whatever his needs: he decides nothing then, and taking him clears it. One who
		/// left the colony goes on deciding, so his is kept as anyone's: a reader that speaks for the colony asks
		/// isColonyMember first.
		NeedMask needsWithNoSource = 0;

		/// The work he goes for once the goods he is bringing in to storage are down: its root goal, its item, the units he would
		/// bring, and what he would take them from. None while he is on no such delivery. No claim holds it, so anybody free may
		/// take it first, but nobody else ends a trip for it.
		struct NextWork {
			uint64_t	rootGoalId = 0;
			uint32_t	item = 0;
			uint32_t	units = 0;
			ChainTarget source;
		};
		std::optional<NextWork> next;

		/// The AI update it was last built in, so a reader can tell it has changed. 0 before the first.
		std::uint64_t evaluatedAt = 0;

		/// Clear the trace for re-evaluation (rowsOff and evaluatedAt are set by the system after building, needsOff
		/// before it)
		void clear() {
			options.clear();
			rowsOff.reset();
			needsWithNoSource = 0;
			next.reset();
		}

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

	/// The needs the player forbids `colonist` every way of meeting (a drained Recreation he may not see to), a bit per
	/// slot of his need list. None when the work table, or who is in the colony, changed since they were last worked out for
	/// him: his next decision, or roll for a low mood, works them out again. Allocates nothing.
	[[nodiscard]] NeedMask needsForbiddenTo(const World& world, EntityID colonist);

	/// The option as the player reads it ("Cutting Oak Tree for Wood", "Thirst at 40% (12m away)"),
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
	/// label, and `{}` the source for an entry with a source query, else the thing the goal works on (a packaged thing by
	/// its label, a craft's station's current job by its recipe's label), or "item" when there is none.
	[[nodiscard]] std::string workEntryText(const World& world, std::string_view written, const WorkTextNames& names);

	/// What `task` is, as the player reads it: its reason, but bringing a load of several kinds of goods into storage, the
	/// kinds, by the carry-in's `twoKinds` and `moreKinds`. While he fetches, the reason names what he is fetching.
	[[nodiscard]] std::string taskReason(const assets::EntryLibrary& library, const Task& task);

} // namespace ecs
