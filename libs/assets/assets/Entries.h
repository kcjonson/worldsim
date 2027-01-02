#pragma once

// The behavior library's entries (behaviors, needs, chains, queries, actions, colony work, orders, fact
// tuning) and the creatures built from them, as loadEntries reads them from assets/config and the creature
// folders. Every reference between entries is resolved at load to a handle, an index into the library's
// list of that type, so nothing reads an id string at decision time. See
// /docs/technical/queries-and-chains.md.

#include "assets/AssetDefinition.h"
#include "assets/ToastLevel.h"

#include <world/Biome.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace assets {

	inline constexpr uint32_t kNoEntry = std::numeric_limits<uint32_t>::max();

	/// An index into the library's list of `Entry`.
	template <typename Entry>
	struct EntryHandle {
		uint32_t					 index = kNoEntry;
		[[nodiscard]] constexpr bool valid() const { return index != kNoEntry; }
		friend constexpr bool		 operator==(EntryHandle, EntryHandle) = default;
	};

	/// A reference to an entry as the file writes it, and the entry it resolves to.
	template <typename Entry>
	struct EntryReference {
		std::string		   written;
		EntryHandle<Entry> handle;
	};

	/// A need id, interned: an index into EntryLibrary::needIds. Need ids are plain names, the same for every
	/// creature that has the need.
	struct NeedId {
		uint16_t			  index = std::numeric_limits<uint16_t>::max();
		friend constexpr bool operator==(NeedId, NeedId) = default;
	};

	// --- Facts -------------------------------------------------------------------------------------------

	/// A fact the sim provides: its name, whether it takes one argument (`contains(tag)`), and the one tuning
	/// value it reads from assets/config/facts/, if any.
	struct FactDeclaration {
		std::string_view name;
		bool			 takesArgument;
		std::string_view tuning;
	};

	inline constexpr std::array<FactDeclaration, 38> kFacts = {{
		{.name = "distance", .takesArgument = false, .tuning = {}},
		{.name = "held", .takesArgument = false, .tuning = {}},
		{.name = "on_shore", .takesArgument = false, .tuning = "within"},
		{.name = "waste_nearby", .takesArgument = false, .tuning = "within"},
		{.name = "food_nearby", .takesArgument = false, .tuning = "within"},
		{.name = "is_place", .takesArgument = false, .tuning = {}},
		{.name = "sleep_quality", .takesArgument = false, .tuning = "ground"},
		{.name = "below_destination", .takesArgument = false, .tuning = {}},
		{.name = "quality", .takesArgument = false, .tuning = {}},
		{.name = "liking", .takesArgument = false, .tuning = {}},
		{.name = "against_diet", .takesArgument = false, .tuning = {}},
		{.name = "contains", .takesArgument = true, .tuning = {}},
		{.name = "eaten_recently", .takesArgument = false, .tuning = {}},
		{.name = "freshness", .takesArgument = false, .tuning = {}},
		{.name = "maker_opinion", .takesArgument = false, .tuning = {}},
		{.name = "fits_meal_time", .takesArgument = false, .tuning = {}},
		{.name = "comfort", .takesArgument = false, .tuning = {}},
		{.name = "opinion", .takesArgument = false, .tuning = {}},
		{.name = "mood_source", .takesArgument = false, .tuning = {}},
		{.name = "human_mood", .takesArgument = false, .tuning = {}},
		{.name = "owner_opinion", .takesArgument = false, .tuning = {}},
		{.name = "has_owner", .takesArgument = false, .tuning = {}},
		{.name = "owned_by_self", .takesArgument = false, .tuning = {}},
		{.name = "owner_present", .takesArgument = false, .tuning = {}},
		{.name = "built_by_self", .takesArgument = false, .tuning = {}},
		{.name = "flammable", .takesArgument = false, .tuning = {}},
		{.name = "colony_stock", .takesArgument = false, .tuning = {}},
		{.name = "destination_distance", .takesArgument = false, .tuning = {}},
		{.name = "sleeping", .takesArgument = false, .tuning = {}},
		{.name = "went_to", .takesArgument = false, .tuning = {}},
		{.name = "latest_target", .takesArgument = false, .tuning = {}},
		{.name = "gave_up_on", .takesArgument = false, .tuning = {}},
		{.name = "marked", .takesArgument = false, .tuning = {}},
		{.name = "trip_seconds", .takesArgument = false, .tuning = {}},
		{.name = "idle_place_distance", .takesArgument = false, .tuning = {}},
		{.name = "storage_distance", .takesArgument = false, .tuning = {}},
		{.name = "on_blueprint", .takesArgument = false, .tuning = "within"},
		{.name = "past_ripe", .takesArgument = false, .tuning = {}},
	}};

	/// The providers the sim implements that set a need's level each tick (`<setBy provider>`).
	inline constexpr std::array<std::string_view, 1> kNeedProviders = {"thermal_comfort"};

	/// One use of a fact: its index in kFacts, and its argument when it takes one.
	struct FactUse {
		uint16_t	fact = 0;
		std::string argument;
	};

	// --- Queries -----------------------------------------------------------------------------------------

	/// An item argument of a query row or a `have` step: one asset definition, any item with a capability, the item the
	/// work option is for (`goal`, in a work entry's queries), any tool of the type the option's source takes to cut
	/// (`tool`, in the query of a `have` step's tool fetch), or the seed of the crop its goal's field grows, as much as the strip
	/// it holds takes (`seed`, in a `have` step of a chain in work/).
	struct ItemArgument {
		enum class Kind : uint8_t { Definition, Capability, Goal, Tool, Seed };
		Kind		   kind = Kind::Definition;
		uint32_t	   defNameId = 0;
		CapabilityType capability = CapabilityType::Edible;
		std::string	   written;
	};

	enum class CandidateSource : uint8_t {
		Capability,
		Kind,
		Item,
		Yields,
		Pile,
		StorageContainer,
		PlaceHere,
		PlaceAround,
		PlaceSlept,
		PlaceAte,
		PlaceWorked,
		GoalDestination,
		GoalSpots,
		GoalMarked,
		GoalStrips
	};

	/// A place he remembers doing something at: where he last slept, ate, or worked.
	[[nodiscard]] constexpr bool isLastPlace(CandidateSource source) {
		return source == CandidateSource::PlaceSlept || source == CandidateSource::PlaceAte || source == CandidateSource::PlaceWorked;
	}

	/// A `place="..."` row.
	[[nodiscard]] constexpr bool isPlace(CandidateSource source) {
		return source == CandidateSource::PlaceHere || source == CandidateSource::PlaceAround || isLastPlace(source);
	}

	struct FromRow {
		CandidateSource source = CandidateSource::Capability;
		CapabilityType	capability = CapabilityType::Edible;
		ItemArgument	item;
		/// A `<Kind>` of the condition vocabulary, by name.
		std::string kind;
		float		radius = 0.0F;
		float		minRadius = 0.0F;
		int			count = 0;
		/// A last place further off than this many metres is no candidate; infinity when the row gives no `within`.
		float within = std::numeric_limits<float>::infinity();
		/// What a weighted pick multiplies the chance of each of the row's candidates by.
		float weight = 1.0F;
		bool  fallback = false;
		/// The row's position among the query's rows, for messages.
		uint16_t row = 0;

		/// `pile="tool"` or `container="tool"`: it asks for a tool of the type the source takes to cut.
		[[nodiscard]] bool asksForTool() const { return item.kind == ItemArgument::Kind::Tool; }
	};

	enum class FactRowKind : uint8_t { Weigh, Exclude, Prefer };

	struct FactRow {
		FactRowKind			 kind = FactRowKind::Weigh;
		FactUse				 fact;
		float				 by = 0.0F;
		std::optional<float> above;
		std::optional<float> below;
		/// The row's one condition, as written; empty when it has none.
		std::string when;
		/// The row's position among the query's rows, for messages.
		uint16_t row = 0;
	};

	struct ScaleRow {
		std::string trait;
		FactUse		fact;
		float		by = 0.0F;
		/// The row's position among the query's rows, for messages.
		uint16_t row = 0;
	};

	enum class QueryPick : uint8_t { Best, Weighted };

	struct QueryEntry {
		std::string			  id;
		std::string			  file;
		QueryPick			  pick = QueryPick::Best;
		std::vector<FromRow>  from;
		std::vector<FactRow>  rows;
		std::vector<ScaleRow> scales;

		/// Every `<from>` row draws points around the creature (`place="around"`): the rows' radius bounds every candidate's
		/// distance, and every candidate is a drawn point.
		[[nodiscard]] bool drawsOnlyAround() const {
			return !from.empty() && std::ranges::all_of(from, [](const FromRow& row) { return row.source == CandidateSource::PlaceAround; });
		}

		/// Every `<from>` row draws points around the creature or names a place it remembers, so the rows bound the draw.
		[[nodiscard]] bool boundsItself() const {
			return !from.empty() && std::ranges::all_of(from, [](const FromRow& row) {
				return row.source == CandidateSource::PlaceAround || isLastPlace(row.source);
			});
		}
	};

	// --- Actions -----------------------------------------------------------------------------------------

	enum class ConsumedProperty : uint8_t { Nutrition };

	struct RestoreEffect {
		NeedId							need;
		bool							onTarget = false;
		std::optional<float>			amount;
		std::optional<ConsumedProperty> from;
		float							scale = 1.0F;
		std::optional<FactUse>			scaleBy;
		std::optional<float>			seconds;
		std::optional<float>			upTo;
	};

	struct ConsumeEffect {
		CapabilityType		  capability = CapabilityType::Edible;
		int					  count = 1;
		std::optional<float>  seconds;
		std::optional<float>  upTo;
		std::optional<NeedId> need;
	};

	struct TakeEffect {};

	struct PutEffect {};

	enum class WorkDirection : uint8_t { Up, Down };

	struct WorkEffect {
		/// The skill whose work rate advances the work.
		std::string	  rate;
		WorkDirection direction = WorkDirection::Up;
	};

	struct CraftEffect {};

	struct SpawnEffect {
		uint32_t	defNameId = 0;
		std::string def;
		bool		intoHands = false;
		/// Nothing is spawned when the thing the chain last walked to has this capability.
		std::optional<CapabilityType> unlessAt;
	};

	struct InstallEffect {};

	struct DamageEffect {
		float amount = 0.0F;
	};

	/// A hunt's end: the target creature dies, and what its huntable yields is left where it fell.
	struct KillEffect {};

	/// The step's garment goes on the creature.
	struct WearEffect {};

	/// The step's garment comes off the creature; or, with `what="gear"`, the packs and armour it has on, laid down where it
	/// stands until it wakes.
	struct UndressEffect {
		bool gear = false;
	};

	/// The step's strip of a field is tilled, along its rows.
	struct TillEffect {
		/// By somebody of level 10 in `skill`.
		float		squareMetersPerHour = 0.0F;
		float		stubbleSquareMetersPerHour = 0.0F; // of ground a crop stood on since it was tilled last
		std::string skill;
	};

	/// The step's strip of a field is sown, along its rows, with the seed he holds for it.
	struct SowEffect {
		/// By somebody of level 10 in `skill`.
		float		squareMetersPerHour = 0.0F;
		std::string skill;
	};

	/// The step's strip of a field is reaped, along its rows, and what it gives is set down where the work ends.
	struct ReapEffect {
		/// By somebody of level 10 in `skill`.
		float		squareMetersPerHour = 0.0F;
		std::string skill;
	};

	using EffectRow = std::variant<
		RestoreEffect,
		ConsumeEffect,
		TakeEffect,
		PutEffect,
		WorkEffect,
		CraftEffect,
		SpawnEffect,
		InstallEffect,
		DamageEffect,
		KillEffect,
		WearEffect,
		UndressEffect,
		TillEffect,
		SowEffect,
		ReapEffect>;

	/// What an action works on, for matching an action group's member to its step's target.
	struct ActionTarget {
		/// Clothes and Armour are a garment by what its definition says it is (GarmentDef::armour).
		enum class Kind : uint8_t { Capability, LooseItem, Packaged, Clothes, Armour };
		Kind		   kind = Kind::Capability;
		CapabilityType capability = CapabilityType::Edible;
	};

	enum class ActionDuration : uint8_t { Seconds, FromDurability, FromJob, OpenEnded };

	/// `workFrom="job"`: the station's current job's work amount, worked at this fixed rate whatever the crafter.
	inline constexpr float kJobWorkTicksPerGameMinute = 100.0F;

	/// The game seconds a job of `workAmount` work ticks takes at that rate: a craft action's duration, and the work
	/// time the crafting dialog shows for a recipe.
	[[nodiscard]] constexpr float jobWorkSeconds(float workAmount) {
		constexpr float kGameSecondsPerMinute = 60.0F;
		return workAmount / kJobWorkTicksPerGameMinute * kGameSecondsPerMinute;
	}

	enum class Hands : uint8_t { Any, Free };
	enum class Pays : uint8_t { End, Along };

	/// An action, or an action group (`members` set, every other field unused). Actions and groups share one id
	/// space.
	struct ActionEntry {
		std::string id;
		std::string file;
		/// What the player sees a running action called (`label`); empty when left out.
		std::string	   label;
		ActionDuration duration = ActionDuration::Seconds;
		float		   seconds = 0.0F;
		/// The skill whose work rate a duration from the target's durability uses.
		std::string								 skill;
		Hands									 hands = Hands::Any;
		bool									 interruptable = false;
		Pays									 pays = Pays::End;
		float									 curve = 1.0F;
		bool									 asleep = false;
		/// The creature the action is done to stands still while it runs (`holds="target"`): a kill holds its quarry.
		bool holdsTarget = false;
		/// The motion clip the creature plays while the action runs (`motion`); empty for none.
		std::string								 motion;
		std::optional<ActionTarget>				 on;
		std::vector<EffectRow>					 effects;
		bool									 group = false;
		std::vector<EntryReference<ActionEntry>> members;
	};

	// --- Chains ------------------------------------------------------------------------------------------

	struct ChainEntry;

	enum class StepTarget : uint8_t { Target, Source, Destination };
	/// `full`: what takes the need the open-ended consume after the take eats toward to its bound, at the item's
	/// nutrition, at least one unit; `pack`: what his pack has room for.
	enum class StepAmount : uint8_t { ForGoal, Meal, Carried, Full, Pack };
	enum class ThoughtRecipient : uint8_t { Self, Target, Witnesses };

	/// The claim kinds a `do` step names, as bits.
	enum class ClaimKind : uint8_t { Use, SourceQuantity, Slot, Inbound, InFlight };
	inline constexpr std::array<std::string_view, 5> kClaimKindNames = {"use", "source_quantity", "slot", "inbound", "in_flight"};

	/// The events a step ends on (`<ends on>`), as bits.
	enum class EndEvent : uint8_t { HeldGone, TargetGone, TargetLeft, TargetAsleep };
	inline constexpr std::array<std::string_view, 4> kEndEventNames = {"held_gone", "target_gone", "target_left", "target_asleep"};

	struct GoStep {
		std::optional<EntryReference<QueryEntry>> query;
		std::optional<StepTarget>				  to;
		/// `follow`: a walk to a creature follows it and ends beside it; `follow="false"` ends beside where it stood as the
		/// walk set off.
		bool follow = true;
	};

	struct DoStep {
		EntryReference<ActionEntry> action;
		std::optional<StepTarget>	on;
		uint8_t						claims = 0;
		std::optional<StepAmount>	amount;
		/// `every`: a packful taken from a storage container goes on to each other item of this capability it holds, best
		/// first, while his pack has room for it; only with amount `pack`.
		std::optional<CapabilityType> every;
		/// `when`: a condition asked of the creature as the step is reached, once; false or Unknown skips the step (no
		/// claims taken, no action started) and the chain goes on. Empty for a step that always runs.
		std::string when;
	};

	struct HaveStep {
		std::optional<ItemArgument>	  item;
		std::optional<CapabilityType> capability;
		/// `tool="source"`: the tool the option's source takes to cut, had on his belt, in a hand, or in his pack, and had
		/// by anyone for a source that takes none.
		bool						  sourceTool = false;
		EntryReference<ChainEntry>	  fetch;

		/// What it fetches is for the work's own action to use: getting it is on the way to the work, and not what the work is.
		[[nodiscard]] bool isForTheWork() const { return sourceTool || (item.has_value() && item->kind == ItemArgument::Kind::Seed); }
	};

	struct ThinkStep {
		/// A thought type, by id.
		std::string		 thought;
		ThoughtRecipient to = ThoughtRecipient::Self;
	};

	struct NeedStep {
		NeedId need;
		float  change = 0.0F;
	};

	/// Sets down what the chain took: into a storage container within reach that takes it, else as a pile where he stands;
	/// `to="ground"` passes the storage container over and always leaves a pile.
	struct DropStep {
		bool toGround = false;
	};

	struct RunStep {
		EntryReference<ChainEntry> chain;
	};

	struct LeaveColonyStep {};

	struct ChainStep {
		std::variant<GoStep, DoStep, HaveStep, ThinkStep, NeedStep, DropStep, RunStep, LeaveColonyStep> step;
		uint8_t																							ends = 0;
		/// `<ends on="target_left" beyond>`: the creature target has left once it is more than this many metres from him
		/// (out of earshot), rather than once it moves from where it stood as the step began.
		std::optional<float> leftBeyond;
	};

	struct ChainEntry {
		std::string			   id;
		std::string			   file;
		std::vector<ChainStep> steps;
	};

	// --- Needs, behaviors ----------------------------------------------------------------------------------

	struct WorkEntry;

	/// The most a drain's `<rate>` row multiplies by, so that rows multiplied together stay finite and a 0 among them
	/// still holds the need.
	inline constexpr float kMostRateMultiply = 100.0F;

	struct RateRow {
		std::string when;
		float		multiply = 1.0F;
	};

	/// How a need's level moves: it drains at a rate, or a provider the sim implements sets it.
	struct NeedMove {
		enum class Kind : uint8_t { Drains, SetBy };
		Kind				 kind = Kind::Drains;
		float				 perGameMinute = 0.0F;
		std::vector<RateRow> rates;
		std::string			 provider;
	};

	struct SatisfiedBy {
		std::optional<EntryReference<ChainEntry>> chain;
		std::optional<EntryReference<WorkEntry>>  work;
		std::string								  when;
	};

	struct BehaviorEntry;

	struct NeedEntry {
		NeedId					   id;
		std::string				   file;
		std::string				   label;
		float					   seek = 0.0F;
		float					   urgent = 0.0F;
		float					   critical = 0.0F;
		NeedMove				   move;
		std::vector<SatisfiedBy>   satisfiedBy;
		EntryHandle<BehaviorEntry> behavior;
	};

	struct IdleRow {
		EntryReference<ChainEntry> chain;
		std::string				   when;
		/// What the player reads the row's option as while it can be done; empty reads as the behavior's label and its
		/// target.
		std::string label;
		/// What the player reads it as when it cannot be done: no room to carry what it takes, its target held by another
		/// (the holder is named after it), its target regrowing, and no target known. Each one left out reads as the
		/// behavior's label with the reason after it.
		std::string noRoom;
		std::string reserved;
		std::string regrowing;
		std::string noSource;
		/// The short text a colonist's card reads while its chain runs; left out, the card reads as any idle chain.
		std::string card;
		/// The query that draws the place he idles about, which `idle_place_distance` measures from, and the game hours he
		/// keeps to the one it drew.
		std::optional<EntryReference<QueryEntry>> about;
		float									  keepHours = 0.0F;
		/// The needs the row's chain goes looking for a source of; empty for a row that looks for nothing. Such a row is offered
		/// only while one of them is urgent with no source known, on that need's rung instead of the idle one.
		std::vector<NeedId> searchesFor;
	};

	/// A `<changeClothes>` row: the chains a creature runs through the changes of clothes it has been given
	/// (ecs::changeClothes), one garment at a time and in the order given.
	struct ChangeClothesRow {
		EntryReference<ChainEntry> putOn;
		EntryReference<ChainEntry> takeOff;
		/// Carries what came off, and has no place on the creature, to the storage container it goes in.
		EntryReference<ChainEntry> putAway;
		/// Picks up again what the creature set down to have a hand for a garment.
		EntryReference<ChainEntry> takeBack;
		/// The row's rung, as its position in the arbitration ladder.
		uint8_t rung = 0;
		/// How far the creature takes what came off to a storage container, metres.
		float putAwayWithin = 0.0F;
		/// Work is worth dressing for from this many game hours of it, at an untrained pace, within so many metres of where
		/// it is. One dressed for it stops being so after this many game hours with nothing to do.
		float stretchHours = 0.0F;
		float stretchWithin = 0.0F;
		float idleHours = 0.0F;
		/// A garment replaces one like it when each of their effects is within this share of the larger.
		float replacesWithin = 0.0F;
		/// One short of a garment looks every so many game hours for one that has come within reach.
		float lookAgainHours = 0.0F;
	};

	/// The one placeholder a low-mood behavior's label may name, in a behavior whose `<lowMood>` draws a `<target>`: the
	/// target, a colonist by his name, a storage container by the item it holds, any other thing by its label.
	inline constexpr std::array<std::string_view, 1> kLowMoodLabelPlaceholders = {"{target}"};

	/// The most a `<lowMood>` `<weight>` row multiplies by.
	inline constexpr float kMostLowMoodMultiply = 100.0F;

	struct WeightRow {
		std::string when;
		/// A number term the multiplier is raised to.
		std::string per;
		float		multiply = 1.0F;
	};

	enum class Relief : uint8_t { None, Small, Medium, Large };

	/// An `<affinity>` row: a shift of a colonist's baseline affinity for the behavior, which lasts as long as the
	/// attribute or trait it reads does, since the baseline is worked out from them whenever the affinity is read (mood.md,
	/// Affinity). An attribute row (`attribute` given) shifts by none at `from` and on its far side, by `add` at `to` and
	/// beyond, and linearly between; a trait row (`trait` given) by the tuning's fixed trait shift while he has the trait
	/// (`<Episodes>` `<Affinity traitShift>`), so `add` is the attribute row's alone.
	struct AffinityShift {
		std::string attribute;
		std::string trait;
		float		from = 0.0F;
		float		to = 0.0F;
		float		add = 0.0F;
	};

	/// A low-mood behavior's ramp: 0 above `start`, full at or below `full`, linear between.
	struct LowMoodRamp {
		float start = 0.0F;
		float full = 0.0F;
	};

	/// The most bursts a behavior may count, ten times Mood's most (Snipe's and Argue's ten).
	inline constexpr int kMostBursts = 100;

	struct LowMoodEntry {
		/// None, both ramp attributes left out: full at every mood (mood.md's "Ramp: any").
		std::optional<LowMoodRamp>				  ramp;
		float									  base = 0.0F;
		/// `cooldownHours`: game hours from the end of one of its episodes, by any path, to his next roll.
		float									  cooldownHours = 0.0F;
		std::optional<EntryReference<QueryEntry>> target;
		std::vector<WeightRow>					  weights;
		/// The `<requires when>` rows, each a condition as written.
		std::vector<std::string>   requirements;
		EntryReference<ChainEntry> effect;
		/// `<ends after="task">`: the run ends with its chain.
		bool endsAfterTask = false;
		/// `<ends hours>`: the run ends this many game hours after its chain starts.
		std::optional<float> endsHours;
		/// `<bursts count>`: its effect chain is one burst, run again while fewer than this many have landed (a thought given
		/// to its target or its witnesses); 0 for a behavior not in bursts, at most kMostBursts.
		uint32_t bursts = 0;
		/// The `<ends when>` rows, each a condition as written, asked at each of the colonist's decisions.
		std::vector<std::string> endsWhen;
		Relief relief = Relief::None;
		/// The thought type a finished run's relief is given as, its size and hours the relief table's; empty for none.
		std::string reliefThought;
		/// `<relief wanted>`: the thought type a finished run gives each colonist whose claim on its target, for a need,
		/// its chain took (who wanted what he took), about him; empty for none.
		std::string reliefWanted;
		std::vector<AffinityShift> affinities;
		/// `announce`: the thought type the colonist is given when the behavior is picked, about its target, with the mood
		/// cause of the moment; it is the episode's entry in the Log.
		std::string announce;
		/// `toast`: the toast its act raises as it starts (mood.md, Toasts and alerts).
		ToastLevel toast = ToastLevel::None;
		/// `tendency`: what the player reads the behavior as once it is a tendency of his ("Hoards").
		std::string tendency;
		/// `card`: what the roster card's meter reads during the episode ("Venting"), short and naming no target; the
		/// info panel, the toast, and the Log read the whole label.
		std::string card;
	};

	struct BehaviorEntry {
		std::string							id;
		std::string							file;
		std::string							label;
		std::vector<EntryHandle<NeedEntry>> needs;
		std::vector<IdleRow>				idle;
		std::optional<LowMoodEntry>			lowMood;
		std::optional<ChangeClothesRow>		changeClothes;
	};

	// --- Colony work and orders ------------------------------------------------------------------------

	enum class WorkGoal : uint8_t { Haul, Harvest, Craft, Build, Deconstruct, PlacePackaged, Marked, Care, Root, Till, Seed, Sow, Reap };

	/// Whether goals of that kind are worked strip by strip on a field.
	[[nodiscard]] constexpr bool isWorkedInStrips(WorkGoal goal) {
		return goal == WorkGoal::Till || goal == WorkGoal::Sow || goal == WorkGoal::Reap;
	}

	/// The kind of root goal a work option serves, which a `<text root>` row names: a build site, a crafting station, a
	/// storage container, or a field.
	enum class WorkRoot : uint8_t { Build, Craft, Storage, Field };
	inline constexpr std::size_t kWorkRootKinds = 4;

	/// The placeholders a work entry's text may name: the thing its goal works on, the source its query picked, and the
	/// item the goal wants. Any other `{...}` in a work or idle text is a load error.
	inline constexpr std::array<std::string_view, 3> kWorkTextPlaceholders = {"{}", "{source}", "{item}"};

	/// The placeholders the texts of a load of several kinds may name: the kind he is putting in first, the other of two, and
	/// how many more there are.
	inline constexpr std::array<std::string_view, 3> kLoadTextPlaceholders = {"{item}", "{other}", "{count}"};

	/// A `<text root>` row: the option's text for goals whose root is of its kind. Each one left out reads as the entry's.
	struct WorkRootText {
		WorkRoot	root = WorkRoot::Build;
		std::string label;
		std::string noRoom;
		/// What a task bringing a load of two kinds of goods into storage reads, whichever work gathered them, and one of
		/// more; left out, the task reads as for the one kind. Only on the storage row of the work that carries goods in.
		std::string twoKinds;
		std::string moreKinds;
	};

	/// A kind of mark put on a thing (assets/config/orders/marks.xml): the capability it takes and how its
	/// badge looks. A harvestable names its kind (`order`), which is also the kind of cut the work table's rows match; the
	/// work entry that does it (`mark`) holds its text and its chain.
	struct MarkEntry {
		std::string	   id;
		std::string	   file;
		std::string	   label;
		std::string	   icon;
		std::string	   colour;
		CapabilityType on = CapabilityType::Harvestable;
		/// Only a region clearing its ground places it: the player is never offered it.
		bool regionOnly = false;
	};

	/// A row of the player's work table (work-priorities.md). EntryLibrary::workRows holds them in display order, each
	/// directly before the rows under it, so a row's branch is the range from its own index up to `branchEnd`. An index is
	/// good for one load of the config.
	struct WorkRow {
		std::string			 id;
		std::string			 file;
		std::string			 label;
		std::string			 doing; ///< after "Colonist is": "felling trees"
		/// The row it is under; none for a top-level row.
		EntryHandle<WorkRow> parent;
		uint32_t			 depth = 0;
		/// One past the last row of its branch: its own index plus one for a row with none under it.
		uint32_t			 branchEnd = 0;
	};

	/// A `<match work>` as one work entry holds it: what a task must be to fall under `row`. A field left empty is not
	/// asked. Declared narrowest first, which is the order that decides between two that fit (WorkRows.h).
	struct WorkRowMatch {
		EntryHandle<WorkRow>		row;
		std::string					recipe;
		std::optional<uint32_t>		station;
		std::optional<uint32_t>		item;
		std::string					skill;
		std::optional<WorkRoot>		root;
		std::optional<ItemCategory> itemCategory;
		EntryHandle<MarkEntry>		cut;
	};

	/// A `<match chain need>`: the need options that fall under `row`.
	struct NeedRowMatch {
		EntryHandle<WorkRow>	row;
		EntryHandle<ChainEntry> chain;
		std::optional<NeedId>	need;
	};

	struct WorkEntry {
		std::string			  id;
		std::string			  file;
		WorkGoal			  goal = WorkGoal::Haul;
		std::optional<NeedId> need;
		/// The work table's row its tasks fall under when no `<match>` fits them.
		EntryReference<WorkRow> category;
		/// The entry's base rung, as its position in the arbitration ladder.
		uint8_t									  rung = 0;
		bool									  gathers = false;
		std::optional<EntryReference<QueryEntry>> source;
		bool									  sourceCarried = false;
		EntryReference<ChainEntry>				  chain;
		/// The chain a cut runs in place of `chain` for a colonist forbidden to carry its goods (`withoutHauling`): it sets
		/// them down where he cut. Left out, he runs `chain`.
		std::optional<EntryReference<ChainEntry>> chainWithoutHauling;
		/// What the player reads the entry's option as, whatever its status but those below; `{}` names the thing the goal
		/// works on, `{source}` the source its query picked, and `{item}` the item the goal wants. Left out, the option reads
		/// as the label of its category's row and its target.
		std::string label;
		/// What the player reads it as while the creature carries the goal's packaged thing; left out, `label`.
		std::string carrying;
		/// What the player reads it as when it cannot be done for want of room: no room to carry what its take lifts, a
		/// cut too big for the room left in his carry while he gathers, and a cut too big for the storage container's room.
		/// `noRoom` left out reads as `label`, and each cut's left out as `noRoom`.
		std::string noRoom;
		std::string noRoomForCut;
		std::string noContainerRoomForCut;
		/// What the player reads it as while every source it knows is regrowing; left out, `label`.
		std::string regrowing;
		/// What the player reads a craft's option as while its station's store lacks an input of the job, and while the
		/// room to stand at the station is on ground nobody has seen; each left out, `label`.
		std::string awaiting;
		std::string unexplored;
		/// The option's text for goals whose root is of a kind, at most one row a kind.
		std::vector<WorkRootText> rootTexts;
		/// The short text a colonist's card reads while its chain runs; left out, the card reads as any work chain.
		std::string card;
		/// What the task reads once a take has lifted the goal's goods, on the way in with them (`{item}` and `{source}` as
		/// in `label`); left out, it keeps the text it was started with.
		std::string delivering;
		/// The card's text once a take has lifted the goal's goods; left out, `card`.
		std::string deliveringCard;
		/// Its option goes before the other work of its rung, whatever the scores, except work the player ranks above it
		/// (`goesFirst`, false when left out).
		bool goesFirst = false;
		/// Its uninterruptable action stops once its own goal or its root goal is gone (`stopsWhenWithdrawn`, false when left
		/// out): the job was taken back. Left out, work under way finishes as any uninterruptable action does.
		bool stopsWhenWithdrawn = false;
		/// The skill its option scores with, as the sim names it; left out, the skill of the first action its chain performs.
		std::string skill;
		/// The kind of mark a `marked` entry works; set exactly when its goal is `marked`.
		std::optional<EntryReference<MarkEntry>> mark;
		/// The rows its tasks fall under, narrowest match first; a task none fits falls under `category`.
		std::vector<WorkRowMatch> rowMatches;
	};

	struct OrderTarget {
		enum class Kind : uint8_t { Capability, Ground };
		Kind		   kind = Kind::Ground;
		CapabilityType capability = CapabilityType::Edible;
	};

	struct OrderEntry {
		std::string				   id;
		std::string				   file;
		std::string				   label;
		OrderTarget				   on;
		EntryReference<ChainEntry> chain;
	};

	// --- Creatures -----------------------------------------------------------------------------------------

	/// One need of a creature, with every value settled from its behavior and the creature's own rows.
	struct CreatureNeed {
		NeedId					 id;
		std::string				 label;
		float					 seek = 0.0F;
		float					 urgent = 0.0F;
		float					 critical = 0.0F;
		NeedMove				 move;
		std::vector<SatisfiedBy> satisfiedBy;
		/// The most mood the need takes off at its worst; set exactly when the creature has a mood.
		std::optional<float> moodCost;
		/// The behavior that brings it; none for the creature's own need.
		EntryHandle<BehaviorEntry> behavior;
	};

	/// The most animals one herd holds.
	inline constexpr uint32_t kMostInHerd = 12;
	/// The fastest walk and the farthest sight a <creature> may give, in metres a second and metres.
	inline constexpr float kMostWalkSpeed = 20.0F;
	inline constexpr float kMostSightRadius = 200.0F;

	/// A `<herd>` row: where the creature lives wild. Each herd square of the world (ecs::kHerdSquareMeters on a side)
	/// whose middle lies in `biome` holds a herd with this chance, of `fewest` to `most` animals.
	struct HerdRow {
		world::Biome biome = world::Biome::TemperateGrassland;
		float		 chance = 0.0F;
		uint32_t	 fewest = 1;
		uint32_t	 most = 1;
	};

	struct CreatureEntry {
		/// The creature's definition name, its folder's name.
		std::string name;
		/// The folder's primary file, as the creature loader's messages name it.
		std::string file;
		bool		mood = false;
		/// How fast it walks, metres a second, and how far it sees, metres; none leaves the spawner's default.
		std::optional<float> walkSpeed;
		std::optional<float> sightRadius;
		/// The behaviors it includes, in the creature's order.
		std::vector<EntryHandle<BehaviorEntry>> behaviors;
		std::vector<CreatureNeed>				needs;
		/// Where it lives wild, in the order written; none for a creature the world never places.
		std::vector<HerdRow> herds;
	};

	// --- The library ---------------------------------------------------------------------------------------

	namespace entry_loading {
		class Loader;
	}

	/// Everything loadEntries read, with every reference resolved. Empty when the load had any error.
	struct EntryLibrary {
		std::vector<std::string>   needIds;
		std::vector<BehaviorEntry> behaviors;
		std::vector<NeedEntry>	   needs;
		std::vector<ChainEntry>	   chains;
		std::vector<QueryEntry>	   queries;
		std::vector<ActionEntry>   actions;
		std::vector<WorkEntry>	   work;
		std::vector<WorkRow>	   workRows;
		/// Narrowest match first.
		std::vector<NeedRowMatch>  needRowMatches;
		std::vector<OrderEntry>	   orders;
		std::vector<MarkEntry>	   marks;
		std::vector<CreatureEntry> creatures;
		/// Each fact's tuning value by its index in kFacts; NaN for a fact that reads none.
		std::array<float, kFacts.size()> factTuning{};

		[[nodiscard]] EntryHandle<BehaviorEntry> findBehavior(std::string_view id) const { return find<BehaviorEntry>(behaviorIds, id); }
		[[nodiscard]] EntryHandle<ChainEntry>	 findChain(std::string_view id) const { return find<ChainEntry>(chainIds, id); }
		[[nodiscard]] EntryHandle<QueryEntry>	 findQuery(std::string_view id) const { return find<QueryEntry>(queryIds, id); }
		[[nodiscard]] EntryHandle<ActionEntry>	 findAction(std::string_view id) const { return find<ActionEntry>(actionIds, id); }
		[[nodiscard]] EntryHandle<WorkEntry>	 findWork(std::string_view id) const { return find<WorkEntry>(workIds, id); }
		[[nodiscard]] EntryHandle<WorkRow>		 findWorkRow(std::string_view id) const { return find<WorkRow>(workRowIds, id); }
		[[nodiscard]] EntryHandle<OrderEntry>	 findOrder(std::string_view id) const { return find<OrderEntry>(orderIds, id); }
		[[nodiscard]] EntryHandle<MarkEntry>	 findMark(std::string_view id) const { return find<MarkEntry>(markIds, id); }
		[[nodiscard]] const CreatureEntry*		 findCreature(std::string_view name) const;
		/// The interned need id, or none when no behavior or creature has a need of that name.
		[[nodiscard]] std::optional<NeedId> findNeed(std::string_view id) const;

		using IdIndex = std::map<std::string, uint32_t, std::less<>>;

	  private:
		/// The loader fills the indexes; everything else reads them through the find functions.
		friend class entry_loading::Loader;

		IdIndex behaviorIds;
		IdIndex chainIds;
		IdIndex queryIds;
		IdIndex actionIds;
		IdIndex workIds;
		IdIndex workRowIds;
		IdIndex orderIds;
		IdIndex markIds;
		IdIndex needIndex;

		template <typename Entry>
		static EntryHandle<Entry> find(const IdIndex& index, std::string_view id) {
			const auto found = index.find(id);
			return found == index.end() ? EntryHandle<Entry>{} : EntryHandle<Entry>{found->second};
		}
	};

	/// What a take of amount `full` fills: the need, and the bound, its eating eats toward.
	struct StepFill {
		NeedId need;
		float  upTo = 0.0F;
	};

	/// The `<changeClothes>` row of the one behavior of `creature` that has one; null for a creature that never changes.
	[[nodiscard]] const ChangeClothesRow* changeClothesOf(const EntryLibrary& library, const CreatureEntry& creature);

	/// The fill of the take at `step` of `chain`: the first open-ended `<consume>` of a later `do` in the chain (an action
	/// it names, not a group's member); none when no later step eats one.
	[[nodiscard]] std::optional<StepFill> fillAfter(const EntryLibrary& library, const ChainEntry& chain, std::size_t step);

	/// The fill of a `meal` take in the need chain `chain`: the first open-ended `<consume>` of a `do` in it or a chain it
	/// runs or fetches with (an action it names, not a group's member); none when it eats none.
	[[nodiscard]] std::optional<StepFill> mealFill(const EntryLibrary& library, EntryHandle<ChainEntry> chain);

	/// A `do` of `chain`, or of a chain it runs or fetches with, takes a `meal`.
	[[nodiscard]] bool takesMeal(const EntryLibrary& library, EntryHandle<ChainEntry> chain);

	/// The `have tool="source"` step `chain` begins with, the only place a chain has one; null for a chain with none.
	[[nodiscard]] inline const HaveStep* toolStepOf(const EntryLibrary& library, EntryHandle<ChainEntry> chain) {
		if (!chain.valid() || library.chains[chain.index].steps.empty()) {
			return nullptr;
		}
		const auto* have = std::get_if<HaveStep>(&library.chains[chain.index].steps.front().step);
		return have != nullptr && have->sourceTool ? have : nullptr;
	}

	/// The chain a step runs as part of its own: a `run`'s chain, or a `have`'s fetch; none for any other step.
	[[nodiscard]] inline EntryHandle<ChainEntry> nestedChain(const ChainStep& step) {
		if (const auto* run = std::get_if<RunStep>(&step.step)) {
			return run->chain.handle;
		}
		if (const auto* have = std::get_if<HaveStep>(&step.step)) {
			return have->fetch.handle;
		}
		return {};
	}

} // namespace assets
