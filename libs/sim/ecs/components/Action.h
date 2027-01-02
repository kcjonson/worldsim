#pragma once

// Action Component for Colonist Activities
//
// An action is what a colonist is doing at a location: a chain's `do` step running an action entry. The entry's rows
// are applied in the order written; the one row that acts on a target (take, put, work, craft, install, till) reads that
// target from `Action::rowTarget`, which the `do` fills when the action starts.
//
// Related docs:
// - /docs/technical/queries-and-chains.md (Actions)
// - /docs/design/game-systems/colonists/ai-behavior.md
// - /docs/design/game-systems/world/entity-capabilities.md

#include "../ActionEntries.h"
#include "../EntityID.h"
#include "Needs.h"

#include <fields/StripKey.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ecs {

	/// Action state machine
	enum class ActionState : uint8_t {
		Starting,	// Action just began, initialization update
		InProgress, // Action is ongoing
		Complete	// Action finished, ready for cleanup
	};

	// ============================================================================
	// Construction work rate
	// ============================================================================

	/// Construction work units produced per game second at a given Construction skill level.
	///
	/// Pure function (no state, easily unit-tested) used by the `build` and `deconstruct` actions
	/// to advance StructureBlueprint.workDone: workDone += constructionWorkRate(skill) x dt.
	///
	/// Linear in skill: a level-0 (untrained) builder still works at the base rate, and the
	/// rate scales up to roughly base x (1 + 20 x perLevel) at master. The same multiplier
	/// shape as the AI-priority skill bonus (level x multiplier), expressed as a work
	/// multiplier on a base rate so untrained colonists are not stuck at zero.
	/// @param skillLevel Construction skill in [0, 20]; clamped if out of range.
	[[nodiscard]] inline float constructionWorkRate(float skillLevel) {
		// Base work units a game second for an untrained builder, 10 a game minute. workTotal is in the same
		// units (area/length x material factor), so base x typical workTotal gives a sane build time.
		constexpr float kBaseWorkRate = 10.0F / 60.0F;

		// Per-skill-level fractional speedup. At level 20 the builder is 1 + 20*0.08 = 2.6x
		// the base rate; tuned so skill matters without dwarfing the untrained baseline.
		constexpr float kPerLevelBonus = 0.08F;

		constexpr float kMaxSkillLevel = 20.0F;
		float			clamped = skillLevel < 0.0F ? 0.0F : (skillLevel > kMaxSkillLevel ? kMaxSkillLevel : skillLevel);
		return kBaseWorkRate * (1.0F + kPerLevelBonus * clamped);
	}

	/// Harvest work units produced per game second at a given Harvesting skill level.
	///
	/// Mirrors constructionWorkRate (same base rate and per-level shape, shared tuning) but is
	/// driven by the Harvesting skill and applied to a harvestable's `durability`: chop time =
	/// durability / harvestWorkRate(skill). An untrained forager works at the base rate; a master
	/// is ~2.6x faster. Kept separate from construction so the two activities can tune apart.
	/// @param skillLevel Harvesting skill in [0, 20]; clamped if out of range.
	[[nodiscard]] inline float harvestWorkRate(float skillLevel) {
		// An untrained forager: 10 work units a game minute.
		constexpr float kBaseWorkRate = 10.0F / 60.0F;
		constexpr float kPerLevelBonus = 0.08F; // +8% per skill level (master = 1 + 20*0.08 = 2.6x)
		constexpr float kMaxSkillLevel = 20.0F;
		float			clamped = skillLevel < 0.0F ? 0.0F : (skillLevel > kMaxSkillLevel ? kMaxSkillLevel : skillLevel);
		return kBaseWorkRate * (1.0F + kPerLevelBonus * clamped);
	}

	// ============================================================================
	// Effect context (what an action's effect rows read from where it runs)
	// ============================================================================

	/// What an action's effect rows name and do not carry: set when it starts, and by its `<consume>` each time it
	/// uses up a unit.
	struct EffectContext {
		/// The definition of the unit the last `<consume>` used up, or the one the action set out to eat; 0 for none.
		uint32_t consumedDefNameId = 0;
		/// The definition of the best unit, by its quality in the consumed capability, any `<consume>` of the action has used
		/// up; 0 for none. An open-ended eating's finished event names it, so a meal with good food in it was a good meal.
		uint32_t bestConsumedDefNameId = 0;
		/// The nutrition of the unit the last `<consume>` used up, which a `<restore from="nutrition">` scales.
		float nutrition = 0.0F;
		/// The target's sleep quality, which a `<restore scaleBy="sleep_quality">` scales.
		float sleepQuality = 1.0F;
		/// The step's target creature, whose need a `<restore who="target">` moves.
		EntityID targetCreature = kInvalidEntity;
	};

	/// The whole signed amount a `<restore>` row moves its need by: per its `seconds` for an open-ended row.
	[[nodiscard]] inline float restoredAmount(const RestoreRow& row, const EffectContext& context) {
		const float amount = row.fromNutrition ? context.nutrition * row.amount : row.amount;
		return row.bySleepQuality ? amount * context.sleepQuality : amount;
	}

	/// The share of an action's total an action paying along earns from `fromFraction` to `toFraction` of it done: by a
	/// fraction f it has earned f^curve of the whole.
	[[nodiscard]] inline float earnedShare(float fromFraction, float toFraction, float curve) {
		if (curve == 1.0F) {
			return toFraction - fromFraction;
		}
		return std::pow(toFraction, curve) - std::pow(fromFraction, curve);
	}

	// ============================================================================
	// Action targets: one struct per kind of thing the action's target-acting row acts on
	// ============================================================================

	/// The source a `<take>` takes from (a harvestable, a loose pile, a storage container): adds items to inventory and
	/// optionally affects the source entity.
	struct TakeSource {
		/// Item definition name to add to inventory
		std::string itemDefName;

		/// Quantity of items to collect
		uint32_t quantity = 1;

		/// Position of the source entity (for removal/cooldown)
		world::WorldPoint sourcePosition;

		/// DefName of the source entity (for removal/cooldown)
		std::string sourceDefName;

		/// If true, source entity is destroyed after collection
		bool destroySource = true;

		/// If destroySource is false and this > 0, entity enters cooldown (regrowth)
		float regrowthTime = 0.0F;

		/// The cut is for a region's mark (MarkedThing::region): the source is removed whatever it gives, ripe or
		/// regrowing, and its whole pool is drawn.
		bool clears = false;

		/// The take moves `uniqueItem` for its owner, off the ground a region clears or to storage: it is lifted though it is
		/// somebody else's, still theirs.
		bool setsAside = false;

		/// Where the yield the colonist can't carry drops: beside the source when unset, and where the source
		/// stood when a region marks it.
		std::optional<world::WorldPoint> dropAt;

		/// The cut's goods are left where they are cut (AIDecisionSystem::leavesItsGoods): its whole yield drops at `dropAt`,
		/// none of it through his hands or pack, whatever they hold.
		bool leavesGoods = false;

		/// The storage container whose minimum the cut is for, which what drops of it remembers (ResourceStack::boundFor).
		EntityID boundFor = kInvalidEntity;

		/// The cut is of what the player marked or ordered, which its goods remember (Goods::askedFor).
		bool askedFor = false;

		/// A take from a storage container: the SOURCE storage container entity to take items FROM. When non-zero the
		/// collection removes `quantity` of `itemDefName` from that storage container's Inventory (clamped to the live
		/// quantity) instead of touching a ground entity; the pile/pool/single-shot ground paths are bypassed. 0 for a
		/// take from the ground.
		uint64_t sourceStorageId = 0;

		/// The one item to take, by its id: that item or nothing. kInvalidEntity takes shared units by name.
		EntityID uniqueItem = kInvalidEntity;

		/// The take leaves the storage container the minimum its own rules set for the item, as they stand when it lands:
		/// one bound for another storage container (ecs::leavesMinimum).
		bool leavesMinimum = false;

		/// The item is a tool he takes for himself: it goes where a tool is kept (ecs::seatOneHandItem), whatever he carries
		/// weighs, and is none of the task's goods.
		bool asEquipment = false;

		/// The durability a cut goes through in a game second, sampled as it starts; 0 for a take that cuts nothing.
		float workPerSecond = 0.0F;
	};

	/// The blueprint a `<work>` row works on (Build, Deconstruct).
	///
	/// Unlike fixed-duration effects (applied once on completion), construction work is
	/// continuous: ActionSystem advances the blueprint's workDone every
	/// tick by rate(skill) x dt, so multiple colonists and multiple work sessions accumulate
	/// onto the same StructureBlueprint. The action ends when the blueprint reaches its work
	/// bound (workTotal for Build, 0 for Deconstruct), at which point ActionSystem fires the
	/// structure-completion callback. See building-construction-architecture.md D7.
	struct WorkedBlueprint {
		/// Target blueprint entity whose StructureBlueprint.workDone is advanced.
		uint64_t targetEntityId = 0;

		/// Builder's level in the work row's skill (0-20), captured when the action starts.
		/// Scales the work rate (work units a game second); see constructionWorkRate().
		float skillLevel = 0.0F;
	};

	/// The strip of a field a `<till>`, a `<sow>`, or a `<reap>` works. How far it has come is the strip's Stretch.
	struct WorkedStrip {
		fields::StripKey strip;
		double			 millimetersPerSecond = 0.0; // along the row, of game time
		double			 millimetersPerSeed = 0.0;	 // that a unit of seed sows; 0 when tilling
		glm::vec2		 ahead{0.0F};				 // the way work goes, in metres from where it began
		/// Where he stands for the ground work has come to, found when it had come `standMm` of its way.
		world::WorldPoint stand;
		double			  standMm = 0.0;
		std::int32_t	  halfMetre = -1; // the last looked at
		/// Work begins once he is at his first stand, or within reach of it and no nearer than he was.
		bool   isAtStart = false;
		double metersToStart = std::numeric_limits<double>::max();
	};

	/// Units of a thing a craft makes, and for a garment the material each is made of.
	struct CraftOutput {
		std::string defName;
		uint32_t	count = 0;
		std::string material;
	};

	/// The craft at a station a `<craft>` row makes: the station's current job, its inputs spent from the station's store
	/// and its outputs made, as read when the craft starts.
	struct CraftAtStation {
		/// Recipe being crafted
		std::string recipeDefName;

		/// What the unit is made of where its recipe has a choice (CraftingJob::material); 0 where it hasn't
		uint32_t material = 0;

		/// Station entity ID (for updating WorkQueue)
		uint64_t stationEntityId = 0;

		/// Input items to consume (defName -> count)
		std::vector<std::pair<std::string, uint32_t>> inputs;

		/// Output items to produce
		std::vector<CraftOutput> outputs;
	};

	/// The receiver a `<put>` puts into (a storage container, a crafting station's store, a blueprint's manifest): moves
	/// the item from the colonist's inventory into it.
	struct PutReceiver {
		/// Item definition name to put
		std::string itemDefName;

		/// Quantity to put
		uint32_t quantity = 1;

		/// The receiving entity: a storage container, a crafting station, or a blueprint
		uint64_t receiverEntityId = 0;

		/// Craft-material delivery: the receiver is a crafting station. The items are MOVED from
		/// the colonist's inventory into the station's own Inventory store (the Craft action
		/// later consumes them from the station), and the put credits the parent Craft goal
		/// so the goal hierarchy advances. When true, receiverEntityId is the station, which
		/// carries both a WorkQueue and an Inventory store.
		bool deliverToCraftStation = false;

		/// The one item to put, by its id, whoever's it is; kInvalidEntity puts shared units by name.
		EntityID uniqueItem = kInvalidEntity;
	};

	/// A packaged thing lifted (`<take>`), or installed at its placement (`<install>`): moved to the placement and no
	/// longer packaged.
	struct PackagedThing {
		/// Entity ID of the packaged item being placed
		uint64_t packagedEntityId = 0;

		/// The placement the chain took for it (Packaged.targetPosition when the option was chosen)
		world::WorldPoint targetPosition;

		/// The turn it is installed at, taken with the position (Packaged.targetRotation); unset keeps its own.
		std::optional<float> targetRotation;
	};

	/// The creature a `<kill>` kills, and what its huntable leaves where it falls.
	struct KilledCreature {
		EntityID	creature = kInvalidEntity;
		std::string yieldDefName;
	};

	/// The garment a `<wear>` puts on or an `<undress>` takes off.
	struct ChangedGarment {
		EntityID item = kInvalidEntity;
	};

	/// The target of the action's one target-acting row (`take`, `put`, `work`, `craft`, `install`, `kill`, `wear`,
	/// `undress`, `till`, `sow`, or `reap`), by its kind. A row names no target; the chain's `do` supplies it when the action starts.
	using ActionRowTarget =
		std::variant<std::monostate, TakeSource, WorkedBlueprint, CraftAtStation, PutReceiver, PackagedThing, KilledCreature, ChangedGarment, WorkedStrip>;

	// ============================================================================
	// Action Component
	// ============================================================================

	/// A colonist's current action: the entry a chain's `do` runs, its progress, and its target
	struct Action {
		ActionState state = ActionState::Starting;

		/// The action entry the action runs, its effect rows applied in the order written; null while no action runs.
		/// Points into the ActionEntries the ActionSystem was given, which outlives every action.
		const ActionValues* values = nullptr;

		/// What the effect rows read from where the action runs.
		EffectContext context;

		/// Duration of the action in seconds
		float duration = 0.0F;

		/// Elapsed time in this action (seconds)
		float elapsed = 0.0F;

		/// The fraction of an action paying along already paid out.
		float paidFraction = 0.0F;

		/// The times an open-ended action has paid as it went: each round of its `<consume>`, each tick its `<restore>`
		/// moved its need. One that reached its bound before paying anything finishes nothing.
		uint32_t rounds = 0;

		/// What the action has paid to the need it serves (its values' primary row), which the completion log reports for
		/// an open-ended action.
		float restored = 0.0F;

		/// Target position (the point the action works at)
		world::WorldPoint targetPosition;

		/// Where the creature stood when the action started, which a `<spawn>` puts its thing at.
		world::WorldPoint startPosition;

		/// Whether this action can be interrupted by higher-priority tasks, as its entry says.
		bool interruptable = true;

		/// Its work is done and it waits for others, a wall for whoever stands in it, so he looks for something else to do.
		bool waiting = false;

		/// The target of the one row of the action that acts on one, by its kind.
		ActionRowTarget rowTarget;

		/// The creature this action holds still while it runs, for an entry with `holds="target"` done to a creature;
		/// kInvalidEntity otherwise.
		EntityID heldTarget = kInvalidEntity;

		/// The creature has decided since the action began (DecisionCause::ActionStarted).
		bool decidedDuring = false;

		// --- Query methods ---

		/// Check if an action is currently in progress
		[[nodiscard]] bool isActive() const { return values != nullptr; }

		/// Check if action is complete
		[[nodiscard]] bool isComplete() const { return state == ActionState::Complete; }

		/// The creature is asleep while the action he is doing is an asleep one (a sleep); doing nothing, he is awake.
		[[nodiscard]] bool asleep() const { return values != nullptr && values->asleep; }

		/// Get progress as 0.0 - 1.0
		[[nodiscard]] float progress() const {
			if (duration <= 0.0F) {
				return 1.0F;
			}
			return elapsed / duration;
		}

		/// The action's target is a source a take takes from
		[[nodiscard]] bool hasTakeSource() const { return std::holds_alternative<TakeSource>(rowTarget); }

		/// The source a take takes from (call hasTakeSource() first)
		[[nodiscard]] const TakeSource& takeSource() const { return std::get<TakeSource>(rowTarget); }
		[[nodiscard]] TakeSource&		takeSource() { return std::get<TakeSource>(rowTarget); }

		/// The action's target is a craft at a station
		[[nodiscard]] bool hasCraftAtStation() const { return std::holds_alternative<CraftAtStation>(rowTarget); }

		/// The craft at a station (call hasCraftAtStation() first)
		[[nodiscard]] const CraftAtStation& craftAtStation() const { return std::get<CraftAtStation>(rowTarget); }
		[[nodiscard]] CraftAtStation&		craftAtStation() { return std::get<CraftAtStation>(rowTarget); }

		/// The action's target is a receiver a put puts into
		[[nodiscard]] bool hasPutReceiver() const { return std::holds_alternative<PutReceiver>(rowTarget); }

		/// The receiver a put puts into (call hasPutReceiver() first)
		[[nodiscard]] const PutReceiver& putReceiver() const { return std::get<PutReceiver>(rowTarget); }
		[[nodiscard]] PutReceiver&		 putReceiver() { return std::get<PutReceiver>(rowTarget); }

		/// The action's target is a blueprint worked (Build, Deconstruct)
		[[nodiscard]] bool hasWorkedBlueprint() const { return std::holds_alternative<WorkedBlueprint>(rowTarget); }

		/// The blueprint worked (call hasWorkedBlueprint() first)
		[[nodiscard]] const WorkedBlueprint& workedBlueprint() const { return std::get<WorkedBlueprint>(rowTarget); }
		[[nodiscard]] WorkedBlueprint&		 workedBlueprint() { return std::get<WorkedBlueprint>(rowTarget); }

		/// The action's target is a packaged thing, lifted or installed
		[[nodiscard]] bool hasPackagedThing() const { return std::holds_alternative<PackagedThing>(rowTarget); }

		/// The packaged thing (call hasPackagedThing() first)
		[[nodiscard]] const PackagedThing& packagedThing() const { return std::get<PackagedThing>(rowTarget); }
		[[nodiscard]] PackagedThing&	   packagedThing() { return std::get<PackagedThing>(rowTarget); }

		/// The creature a kill kills; none for any other action.
		[[nodiscard]] const KilledCreature* killedCreature() const { return std::get_if<KilledCreature>(&rowTarget); }

		/// The garment put on or taken off; none for any other action.
		[[nodiscard]] const ChangedGarment* changedGarment() const { return std::get_if<ChangedGarment>(&rowTarget); }

		/// The strip worked; none for any other action.
		[[nodiscard]] const WorkedStrip* workedStrip() const { return std::get_if<WorkedStrip>(&rowTarget); }
		[[nodiscard]] WorkedStrip*		 workedStrip() { return std::get_if<WorkedStrip>(&rowTarget); }

		// --- Mutation methods ---

		/// Reset action to default state
		void clear() {
			state = ActionState::Starting;
			values = nullptr;
			context = EffectContext{};
			duration = 0.0F;
			elapsed = 0.0F;
			paidFraction = 0.0F;
			rounds = 0;
			restored = 0.0F;
			targetPosition = {};
			startPosition = {};
			interruptable = true;
			waiting = false;
			rowTarget = std::monostate{};
			decidedDuring = false;
			heldTarget = kInvalidEntity;
		}

		/// An action starting, running the entry `values` (which must outlive it), with its fixed duration and
		/// interruptability; the chain's `do` sets the context and targets its rows act on.
		static Action fromEntry(const ActionValues& values) {
			Action action;
			action.state = ActionState::Starting;
			action.values = &values;
			action.duration = values.seconds;
			action.interruptable = values.interruptable;
			return action;
		}
	};

	/// The name the logs and the dev tools give an action: its entry's id, or "None" when no action runs.
	[[nodiscard]] inline const char* actionName(const Action& action) {
		return action.values != nullptr ? action.values->id.c_str() : "None";
	}

} // namespace ecs
