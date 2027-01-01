#pragma once

// Query evaluation: for one creature and one query entry, the target the query picks from what the creature
// remembers (and the storage containers the colony knows), or why there is none. The chain runner asks it when a step that
// names a query starts, and the decision when it offers a chain, keeping the ranked alternates for a need's
// nearest-of route request and the claim the target takes. See /docs/technical/queries-and-chains.md
// (Queries).

#include "Facts.h"
#include "SupplyTrip.h"

#include <conditions/RowConditions.h>

#include <construction/WallStand.h>
#include <polygon/Polygon.h>
#include <ecs/ClaimIndex.h>
#include <ecs/EntityID.h>
#include <ecs/OpenStrip.h>
#include <ecs/PlaceKey.h>
#include <ecs/StorageLevels.h>
#include <ecs/TargetIdentity.h>

#include <assets/ConditionConfig.h>
#include <assets/Entries.h>

#include <world/coordinates/WorldPoint.h>

#include <nav/MeshComponents.h>

#include <random/Pcg32.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace world {
	namespace globe {
		class GroundKeeper;
	}
}

namespace construction {
	class ConstructionWorld;
}

namespace ecs {
	class CutWork;
	class LoosePileIndex;
	class MarkRegistry;
	class NavigationSystem;
	class PlacedItemIndex;
	class World;
	struct FootprintBounds;
	struct Inventory;
	struct Memory;
	struct SourceReachMemo;
} // namespace ecs

namespace queries {

	/// A storage container the colony knows and one item it holds: each pair is a candidate of a `<from container>` row. The
	/// shared units of an item are one row, and each item somebody owns is a row of its own.
	struct KnownStorageContainer {
		ecs::EntityID storageContainer = ecs::kInvalidEntity;
		ecs::PlaceKey	  key; // the storage container's place key, as Memory files it
		world::WorldPoint position;
		uint32_t	  item = 0;
		uint32_t	  quantity = 0;
		/// The one item of an owned row, and whose it is; kInvalidEntity on a shared one.
		ecs::EntityID uniqueItem = ecs::kInvalidEntity;
		ecs::EntityID owner = ecs::kInvalidEntity;
		/// The storage container's storage priority for the item (ecs::StoragePriority), which `below_destination` reads
		/// (ecs::mayPull).
		uint8_t priority = 0;
		/// A packaged storage container is no source.
		bool packaged = false;
		/// A storage container with nowhere to stand (rotatable-placed-items 12) is no source either, but what it holds still counts as
		/// the colony's stock (`colony_stock`).
		bool nowhereToStand = false;
	};

	/// The goal a work option serves, for `<from goal>` rows, the `goal` item argument, `below_destination`,
	/// `destination_distance`, and `trip_seconds`.
	struct QueryGoal {
		uint64_t				   goalId = 0;
		ecs::EntityID			   destination = ecs::kInvalidEntity;
		world::WorldPoint		   destinationPosition;
		uint32_t				   item = 0;
		/// A storage container destination's rank for the item (ecs::destinationRank); none for any other destination.
		std::optional<uint8_t> destinationRank;
		/// A foundation's builder spots, each a numbered slot on the destination.
		std::span<const world::WorldPoint> builderSpots;
		/// The foundation's outline, which a lone spot's stand point is judged against; none when it is not known.
		const world::PointRing* outline = nullptr;
		/// The holes in it.
		std::span<const world::PointRing> outlineHoles;
		/// The sides of a wall its builders may stand on, when it has no builder spots.
		std::span<const construction::WallStand> wallStands;
		/// The thing or creature a Marked goal works (`<from goal="marked"/>`); none for any other goal.
		std::optional<ecs::MarkTarget> marked;
		/// A region owns the mark: its work removes the thing whatever it gives and whoever owns it, so it is never passed over
		/// for regrowing, nor as somebody's own.
		bool markedClears = false;
		/// A Till goal's open strips in key order, and what moves whenever they do; none for any other goal.
		std::span<const ecs::OpenStrip> strips;
		uint64_t						stripsVersion = 0;
		/// The goal, or its root, is ecs::GoalStatus::NowhereToStand: its destination is no candidate.
		bool nowhereToStand = false;
	};

	/// Where builders stand to work a goal's spots and a wall's sides. The stand point depends on the place and the
	/// builder's radius, not on who asks, so the mesh is asked once per goal, spot or side, and radius while it is kept
	/// (one update), the first time a creature needs it. A spot's is the mesh's nearest point its disc fits, whether it
	/// serves the spot being the query's (construction::standServesBuilderSpot); a side's is ecs::wallStandPoint. None when
	/// the mesh has none.
	class BuilderStands {
	  public:
		void clear() { asked.clear(); }
		[[nodiscard]] std::optional<world::WorldPoint>
		spot(const QueryGoal& goal, std::size_t index, float agentRadius, const ecs::NavigationSystem& navigation);
		[[nodiscard]] std::optional<world::WorldPoint>
		side(const QueryGoal& goal, std::size_t index, float agentRadius, const ecs::NavigationSystem& navigation);

	  private:
		struct Place {
			uint64_t	goalId = 0;
			bool		side = false;
			std::size_t index = 0;
			float		agentRadius = 0.0F;
			bool		operator==(const Place&) const = default;
		};
		struct PlaceHash {
			std::size_t operator()(const Place& place) const;
		};
		std::unordered_map<Place, std::optional<world::WorldPoint>, PlaceHash> asked;
	};

	/// How the claims of the step a query runs for are read. A holder of a candidate either takes it from this
	/// creature (the candidate is passed over) or only holds it (`held` reads 1). Any other holder takes a candidate,
	/// except food read for an option that serves a need: only an eater takes that, a holder serving one of the same
	/// needs (ecs::ClaimHolder::needs) on a rung no lower than this creature's option, or a holder on a higher rung that
	/// bumps, and anything else only holds it. On a rung that bumps, a holder it may bump (ecs::bumpable) only holds a use
	/// or a source share.
	struct ClaimReading {
		/// The claim kinds the step names, as bits of assets::ClaimKind; none passes nothing over for claims.
		uint8_t kinds = 0;
		/// The needs this creature's option serves, a bit per slot of its need list; none reads every holder as taking.
		ecs::NeedMask needs = 0;
		/// This creature's option's rung, as a position in the loaded ladder (assets::DecisionRungs): the caller's to
		/// give whenever its option serves a need or its rung bumps.
		uint8_t tier = ecs::kUnrankedTier;
		/// The rung `tier` names bumps (assets::PriorityConfig::bumps): set wherever a reading is made, from `tier` alone.
		bool bumps = false;
		/// Units the step wants of any item, when it is not a meal.
		uint32_t wanted = 1;
		/// For a meal, or a take to full: the need points the take makes up (short of the need's seek level for a meal,
		/// of its eating's bound for a take to full). The units wanted of an item are then those that make them up at
		/// its nutrition (ecs::mealUnits).
		std::optional<float> mealShortfall;
		/// For a take of what his pack has room for: his inventory, whose room for an item is the units wanted of it
		/// (ecs::pickupUnitsThatFit).
		const ecs::Inventory* packOf = nullptr;
		ecs::ClaimExclusion	 self{};
	};

	/// Whether `holder` takes a candidate from the creature whose claims `reading` reads; `food` says the candidate is
	/// food, the one kind of thing the eater rule above reads by holder. `world` is where a bumping reading reads whether
	/// the holder has reached his target; with none, no holder is bumpable.
	[[nodiscard]] bool takes(const ClaimReading& reading, const ecs::ClaimHolder& holder, bool food, const ecs::World* world);

	/// Whether a thing of `defNameId` that is a source of `item` is food: an edible item, or a harvestable whose yield is
	/// edible.
	[[nodiscard]] bool isFood(const assets::AssetRegistry& registry, uint32_t defNameId, uint32_t item);

	struct QueryCandidate;

	/// Where the creature goes before it walks to a candidate (the tool its cut takes), and how far that is from it.
	struct WayPoint {
		world::WorldPoint position;
		float			  meters = 0.0F;
	};

	/// What a gate says of a definition: whether it serves, and the way point its things are walked to through, which the
	/// caller keeps alive for the evaluation. Every distance to such a thing is the whole walk.
	struct GateAnswer {
		bool			admits = false;
		const WayPoint* through = nullptr;

		GateAnswer(bool newAdmits, const WayPoint* newThrough = nullptr) : admits(newAdmits), through(newThrough) {}
	};

	/// Whether a remembered definition can serve the request at all (a tool to cut it, room to carry its yield,
	/// a storage container's room for it): asked once per definition per evaluation, before any of its things is visited, and
	/// never cached, since the answer follows the creature's inventory. It refers to a callable the caller keeps
	/// alive for the evaluation and owns nothing, so making one never allocates. An empty gate lets everything.
	class DefinitionGate {
	  public:
		DefinitionGate() = default;

		template <typename Callable>
		[[nodiscard]] static DefinitionGate of(const Callable& callable) {
			DefinitionGate gate;
			gate.context = &callable;
			gate.ask = [](const void* context, uint32_t defNameId) {
				return GateAnswer((*static_cast<const Callable*>(context))(defNameId));
			};
			return gate;
		}

		/// A temporary would be gone by the time the gate is asked, so a gate cannot be made from one.
		template <typename Callable>
		static DefinitionGate of(const Callable&&) = delete;

		[[nodiscard]] GateAnswer answerFor(uint32_t defNameId) const { return ask == nullptr ? GateAnswer(true) : ask(context, defNameId); }

	  private:
		const void* context = nullptr;
		GateAnswer (*ask)(const void*, uint32_t) = nullptr;
	};

	/// What the asker alone can say of a candidate. It refers to a callable the caller keeps alive for the evaluation, as
	/// DefinitionGate does.
	template <typename Answer>
	class CandidateQuestion {
	  public:
		CandidateQuestion() = default;

		template <typename Callable>
		[[nodiscard]] static CandidateQuestion of(const Callable& callable) {
			CandidateQuestion question;
			question.context = &callable;
			question.ask = [](const void* context, const QueryCandidate& candidate) -> Answer {
				return (*static_cast<const Callable*>(context))(candidate);
			};
			return question;
		}

		template <typename Callable>
		static CandidateQuestion of(const Callable&&) = delete;

		[[nodiscard]] bool	 asked() const { return ask != nullptr; }
		[[nodiscard]] Answer operator()(const QueryCandidate& candidate) const { return ask(context, candidate); }

	  private:
		const void* context = nullptr;
		Answer (*ask)(const void*, const QueryCandidate&) = nullptr;
	};

	/// Whether the asker refuses a candidate nothing else passes over: asked of each once its claims are read and it is scored.
	using CandidateRefusal = CandidateQuestion<bool>;
	/// What a candidate costs the asker by each of two measures, infinity for one that is no good to him. It is asked of the
	/// trip alone, and never costs more for a source that holds more.
	using CandidateCosts = CandidateQuestion<std::array<float, 2>>;

	/// What one evaluation is for: the creature, where it stands, what it remembers, and the step's claims.
	struct QueryRequest {
		assets::EntryHandle<assets::QueryEntry> query;
		ecs::EntityID							creature = ecs::kInvalidEntity;
		world::WorldPoint						position;
		float									agentRadius = 0.3F;
		const ecs::Memory*						memory = nullptr;
		/// Its route verdicts; none reads every target as having none.
		const ecs::SourceReachMemo* reach = nullptr;
		/// Its trait ids, for `<scale trait>` rows.
		std::span<const std::string> traits;
		ClaimReading				 claims{};
		/// How many ranked survivors to keep after the pick, in the pick's prefer class: a need's nearest-of
		/// round asks a route for them all at once.
		std::size_t		 alternates = 0;
		const QueryGoal* goal = nullptr;
		/// Only shared goods will do, the creature's own left out too: the colony's work, and a low-mood behavior. A request
		/// naming a tool type takes what `ownToolOnly` says.
		bool sharedOnly = false;
		/// The tool type a row asking for a tool looks for; with none those rows find nothing.
		std::string_view toolType;
		/// Of the tools of that type, the creature's own alone: where it lies, or where he last knew it to and nothing lies now.
		/// Else the shared ones alone. Any in its laid-by pack will do for either.
		bool ownToolOnly = false;
		/// The memory key (or storage container key) of the target the creature is heading for: asked first, among the rows that
		/// are not fallback rows, and taken alone when it still survives in the upper prefer class, or in the
		/// lower class when nothing of the upper class survives.
		std::optional<ecs::PlaceKey> keepKey;
		/// With a margin, a kept remembered thing is not taken alone: it is asked first with the score of this many metres of
		/// distance added, and the walk goes on, so another wins only by beating it by more than that.
		float keepMarginMeters = 0.0F;
		/// The same with a worth of its own: this many seconds of trip off its score, once, however many such sources would fill
		/// the trip. Nothing where the query costs no trip.
		float keepWorthSeconds = 0.0F;
		/// What the creature brings to each source of the goal's item, which `trip_seconds` costs it with; none reads 0.
		std::optional<SupplyReading> supply;
		/// No remembered thing or storage container farther than this is a candidate, the kept one included.
		float withinMeters = kUnbounded;
		/// The goal's builder spot the creature holds, by its index: asked first and taken alone when it survives, as the
		/// kept target is.
		std::optional<uint16_t> keepSpot;
		/// The strip of the goal's field the creature holds, asked first and kept the same way.
		std::optional<fields::StripKey> keepStrip;
		DefinitionGate			gate{};
		/// What the asker refuses gives way to the next it does not refuse, of the prefer class of the best it refused or a
		/// better one: with none there, there is no pick (QueryResult::refused).
		CandidateRefusal refusal{};
		/// With `refusal` and `supply`: what coming back for a source later costs (QueryResult::cheapestBack).
		CandidateCosts comingBack{};
		/// The room and the way points `gate` goes by, so that a wait recorded with one is never replayed for another; 0 for
		/// none.
		uint64_t gateStamp = 0;
		/// Asked in a decision: a `place="around"` row draws its points once a decision for this creature, query, and spot,
		/// and the query asked again in the decision answers from the same points, so sibling chains asking one query tie.
		bool decisionDraws = false;
		/// A point is drawn short of the first built wall that way the creature knows: for one found shut in, as its ground is
		/// labelled as if every wall were open.
		bool drawsInsideWalls = false;
	};

	/// When a remembered harvestable of a definition at a position is ready to give again, at a simulation
	/// time; none when it is ready.
	using RegrowthQuery = std::function<std::optional<double>(uint32_t defNameId, world::WorldPoint position, double now)>;

	/// Where a route from one deciding creature to each target asked about in its decision ends (none: no known way),
	/// so a target's reach is answered once per decision, whichever query or reach test asks.
	using RouteEnds = std::vector<std::pair<world::WorldPoint, std::optional<world::WorldPoint>>>;

	/// The world a query reads beyond the creature's memory, shared by every creature deciding in one update.
	/// Anything left null is read as absent: no nav system reaches everything, no ground knows no water, no
	/// claim index holds nothing.
	struct QueryWorld {
		const ecs::NavigationSystem* navigation = nullptr;
		const world::globe::GroundKeeper* ground = nullptr;
		const ecs::ClaimIndex*		 claims = nullptr;
		/// The world a row's condition is asked in (none leaves every condition Unknown, so its row does not apply),
		/// and with `piles`, a remembered pile's live count.
		const ecs::World*		   world = nullptr;
		const ecs::LoosePileIndex* piles = nullptr;
		/// The work done on part-cut things, which makes one cheaper to finish; none reads every thing as uncut.
		const ecs::CutWork* cutWork = nullptr;
		/// The placed items: a target that is one is reached at its stand point in its use areas.
		const ecs::PlacedItemIndex* placedItems = nullptr;
		std::span<const KnownStorageContainer> storageContainers;
		/// Moves whenever `storageContainers` or what they hold changes; a recorded wait and colony_stock read it.
		uint64_t storageContainersStamp = 0;
		/// What is in the pack the creature laid by to sleep, one row an item as in a storage container (ecs::listOwnPack).
		/// Theirs alone: colony_stock leaves it out, and so does a request for shared goods only, but one for a tool.
		std::span<const KnownStorageContainer> ownPack;
		/// Moves whenever `ownPack` does; a recorded wait reads it.
		uint64_t ownPackStamp = 0;
		/// The creature's tools on others (ecs::listGivenTools), which only a request for its own tools reads.
		std::span<const KnownStorageContainer> givenTools;
		uint64_t							   givenToolsStamp = 0;
		const RegrowthQuery* regrowth = nullptr;
		/// TimeSystem::simulationSeconds, the clock regrowth and sightings are stamped on.
		double now = 0.0;
		/// assets::MemoryConfig::recentSightingGameMinutes, for `<from kind>` rows naming a mover.
		double recentSightingGameMinutes = 0.0;
		/// What `place="around"` and `pick="weighted"` draw from: the asking creature's own (ecs::World::drawsFor), its queries
		/// of one decision or one turn of its chain drawing on from each other. None draws no point and picks the best.
		foundation::Pcg32* generator = nullptr;
		/// The deciding creature's route ends, read and filled by every query of one decision; none asks each
		/// evaluation afresh. Valid only while every request it serves stands at one position with one radius.
		RouteEnds* routeEnds = nullptr;
		/// The stand points of the goals' spots and sides, kept for every creature asking in one update; a request asking a
		/// goal's spots on a mesh must have them (the game stops with a logged error otherwise).
		BuilderStands* builderStands = nullptr;
		/// The colony's marks, which `marked` reads; none reads every thing unmarked.
		const ecs::MarkRegistry* marks = nullptr;
		/// What is drawn, built and planned: where a place is on a blueprint, and where the doorways are.
		const construction::ConstructionWorld* construction = nullptr;
	};

	enum class CandidateKind : uint8_t { Thing, StorageContainer, Mover, Place, Destination, Spot, Strip };

	/// Why a candidate that survived the rows was passed over.
	enum class PassOverReason : uint8_t { None, Owned, Verdict, Packaged, Exhausted, Unreachable, Regrowing, Claimed };

	struct QueryCandidate {
		/// Which one it is, and so its kind: a thing's place key as Memory files it, a storage container's, a mover, a
		/// destination, a builder spot or the goal's stand, a strip of a field, an `around` point or a point alone. The
		/// evaluator never makes one with none.
		ecs::TargetIdentity identity;
		/// The first `<from>` row that names it, by its position among the query's rows.
		uint16_t sourceRow = 0;
		bool	 fallback = false;
		/// The thing a region's mark clears: removed whatever it would give, so never passed over for regrowing.
		bool cleared = false;
		/// 0 when every prefer row keeps it, 1 when one would exclude it.
		uint8_t	 preferClass = 0;
		uint32_t defNameId = 0;
		/// What it is a source of: a pile's or a storage container's item, a harvestable's yield.
		uint32_t	  item = 0;
		/// The creature's own item there, which a take lifts by its id; kInvalidEntity for shared goods, taken by name.
		ecs::EntityID uniqueItem = ecs::kInvalidEntity;
		world::WorldPoint position;
		/// Where a route to it ends: itself, or the stand point beside the obstacle it lies in.
		world::WorldPoint goal;
		/// Where it lies from the creature, and how far the creature walks to it: by its gate's way point, when it has one,
		/// whose `wayMeters` are the first of them.
		glm::vec2 offset{0.0F, 0.0F};
		float	  distance = 0.0F;
		float	  wayMeters = 0.0F;
		float	  score = 0.0F;
		/// The score less its distance-measuring terms (FactSpec::measuresDistance) and any kept margin: how good it is wherever it lies.
		float apartFromDistance = 0.0F;
		float	  held = 0.0F;
		/// Units the step wants of its item (a meal at its nutrition, or the request's units).
		uint32_t wanted = 1;
		/// What a pile or a storage container has left for this creature once the holders that take it are counted.
		uint32_t left = 0;
		/// The claim the target takes when its step names it: use for a thing taken whole or an item of his own, source quantity for
		/// a pile or a storage container (the smaller of what is wanted and what is left), a slot for a builder spot. A
		/// thing cut for a meal carries the meal as its quantity.
		std::optional<ecs::ClaimTarget> claimTarget;
		assets::ClaimKind claimKind = assets::ClaimKind::Use;
		uint32_t		  claimQuantity = 1;
		/// The trip for it, as its request's supply costs it once its claims are read; none without one.
		std::optional<SupplyTrip> trip;
		/// Units a pile or a storage container has but for those claimed by their ids: what it would give were nobody else to
		/// take from it.
		uint32_t unclaimedById = 0;

		[[nodiscard]] CandidateKind kind() const {
			return std::visit(
				[]<typename Alternative>(const Alternative&) {
					if constexpr (std::is_same_v<Alternative, ecs::PlaceKey>) {
						return CandidateKind::Thing;
					} else if constexpr (std::is_same_v<Alternative, ecs::StorageContainerKey>) {
						return CandidateKind::StorageContainer;
					} else if constexpr (std::is_same_v<Alternative, ecs::MoverKey>) {
						return CandidateKind::Mover;
					} else if constexpr (std::is_same_v<Alternative, ecs::EntityKey>) {
						return CandidateKind::Destination;
					} else if constexpr (std::is_same_v<Alternative, ecs::SpotIndex> || std::is_same_v<Alternative, ecs::GoalStand>) {
						return CandidateKind::Spot;
					} else if constexpr (std::is_same_v<Alternative, fields::StripKey>) {
						return CandidateKind::Strip;
					} else {
						return CandidateKind::Place;
					}
				},
				identity
			);
		}
		/// The remembered thing's place key; none for any other kind.
		[[nodiscard]] const ecs::PlaceKey* thing() const { return std::get_if<ecs::PlaceKey>(&identity); }
		/// A storage container, a mover, or a destination; kInvalidEntity otherwise.
		[[nodiscard]] ecs::EntityID entity() const { return ecs::entityOf(identity); }
	};

	enum class QueryOutcome : uint8_t {
		Found,
		/// No candidate at all.
		NothingKnown,
		/// Every candidate was removed by an exclusion or a definition gate.
		AllExcluded,
		/// Every candidate that survived the exclusions was passed over (a route verdict, regrowing, not
		/// joined, a packaged storage container, nothing left, taken by a claim, somebody else's), which is the spec's wait, or
		/// refused by the asker (QueryRequest::refusal), which is never kept as one.
		AllPassedOver,
		/// An `exclude` or `prefer` row reads a fact nothing answers, so its line would decide on a value the
		/// sim does not have; nothing was walked. A row's condition does not change this.
		FactNotAnswered
	};

	struct QueryResult {
		QueryOutcome outcome = QueryOutcome::NothingKnown;
		/// The pick first, then up to the request's alternates of its prefer class in rank order. Valid until
		/// the evaluator's next call.
		std::span<const QueryCandidate> ranked;
		/// The best candidate passed over because a claim takes it, when it ranks ahead of the pick (or there
		/// is none): the option's Reserved row, and who holds it.
		std::optional<QueryCandidate> reserved;
		ecs::EntityID				  reservedBy = ecs::kInvalidEntity;
		/// The best candidate the request refused, when it ranks ahead of the pick or there is none.
		std::optional<QueryCandidate> refused;
		/// With `refused`: of every source of its prefer class he could take from, refused or not and however poor a pick, the
		/// one that costs least by each measure of QueryRequest::comingBack.
		std::array<std::optional<QueryCandidate>, 2> cheapestBack;
		/// With AllPassedOver, for the trace: of the candidates passed over, the best ranked with the most
		/// telling reason (taken by a claim, then regrowing, then nothing left, a packaged storage container, a verdict, not
		/// joined, somebody else's), and that reason.
		std::optional<QueryCandidate> waitingOn;
		PassOverReason				  waitingOnReason = PassOverReason::None;
		/// With FactNotAnswered: the row, by its position among the query's rows.
		uint16_t row = 0;
		/// Candidates whose pass-overs were asked (verdicts, regrowth, reach, claims).
		uint32_t visits = 0;
		/// Memory cells this evaluation opened or looked for while walking outward in circles. A walk is shared by the
		/// decision's queries, so this depends on what was asked before in the decision: cells another query opened
		/// are not counted again, and the circles it looked in count toward when the walk opens every occupied cell left.
		uint32_t cellsTouched = 0;
		/// The answer is the creature's recorded wait: nothing it read has changed, so nothing was walked.
		bool fromWait = false;

		[[nodiscard]] const QueryCandidate* target() const { return ranked.empty() ? nullptr : &ranked.front(); }
	};

	/// What `count_of` reads: Found with the survivors, or why the count cannot be made.
	struct QueryCount {
		QueryOutcome outcome = QueryOutcome::Found;
		uint32_t	 survivors = 0;
		/// With FactNotAnswered: the row, by its position among the query's rows.
		uint16_t row = 0;
	};

	/// Runs queries. One evaluator serves every creature: it owns the scratch every evaluation reuses, so none
	/// allocates once warm, per creature and query the definition cache and the recorded wait, and for the deciding
	/// creature the candidate memo: each remembered definition its queries read is walked once a decision, however many
	/// queries and goals read it.
	class QueryEvaluator {
	  public:
		/// `kinds` are the condition vocabulary's `<Kind>` declarations, which `<from kind>` rows name.
		/// `rowConditions` are `library`'s compiled row conditions, which must outlive the evaluator: a `<weigh>`,
		/// `<exclude>`, or `<prefer>` row with a `when` applies to an evaluation only while its condition is true of
		/// the request's creature in QueryWorld::world. They must be the ones compiled from `library`
		/// (RowConditions::compiledFrom); any others stop the game with a logged error.
		QueryEvaluator(
			const assets::EntryLibrary&				  library,
			const assets::AssetRegistry&			  registry,
			std::span<const assets::ConditionKindDef> kinds,
			const conditions::RowConditions&		  rowConditions
		);

		[[nodiscard]] QueryResult evaluate(const QueryRequest& request, const QueryWorld& world);

		/// The library's compiled row conditions it was given, which the chain runner asks a step's `when` of.
		[[nodiscard]] const conditions::RowConditions& compiledConditions() const { return rowConditions; }

		/// How many candidates survive the query's exclusions, scoring and passing over none: `count_of`. A
		/// fallback row's candidates count only when no other row's survives; `place="around"` rows draw
		/// nothing here (the loader refuses them in a counted query).
		[[nodiscard]] QueryCount count(const QueryRequest& request, const QueryWorld& world);

		/// Fact `fact` (its index in kFactSpecs) of `candidate`, which `request`'s query drew, as the query weighs it: what a
		/// condition reads as a term on the drawn target (`distance(target)`). None for a fact nothing answers, one that does
		/// not describe the candidate's kind (FactSpec::describes), one that reads a goal when the request has none, and the
		/// mood of a human with none. `world` must list the storage containers for a fact that reads them. Costs one
		/// evaluation's setup and the fact; nothing is walked, and the scratch a result's span reads is cleared.
		[[nodiscard]] std::optional<double>
		factOf(const QueryRequest& request, const QueryWorld& world, const QueryCandidate& candidate, uint16_t fact);

		/// Whether `query` reads the colony's storage containers (a `<from container>` row, or `colony_stock`), so a caller lists them only
		/// for a query that does.
		[[nodiscard]] bool readsStorageContainers(assets::EntryHandle<assets::QueryEntry> query) const;

#ifdef DEVELOPMENT_BUILD
		/// Evaluations run since construction, and the records kept: tests read them to show a decision asks a fixed
		/// number of queries and the cache stays sized to the creatures, queries, and goals asked.
		uint64_t						  evaluations = 0;
		[[nodiscard]] std::size_t		  recordCount() const { return records.size(); }
		[[nodiscard]] std::size_t		  recordCount(uint64_t goal) const {
			return static_cast<std::size_t>(std::ranges::count(records, goal, &Record::goal));
		}
		/// Whether a query `creature` asked holds a wait, so it is not walked again until what it read changes.
		[[nodiscard]] bool waits(ecs::EntityID creature) const {
			return std::ranges::any_of(records, [creature](const Record& record) { return record.creature == creature && record.wait.has_value(); });
		}
		/// Walks of one remembered definition begun since construction: tests read them to show the queries of one
		/// decision that read a definition walk it once.
		uint64_t memoryWalks = 0;
#endif

		/// Start a decision: no walk of memory and no draw of points made before it is read again. The decision calls it
		/// as it starts, beside its other per-decision caches.
		void beginDecision();

		/// Drop what is kept for `creature` (its definition caches and waits) once it is gone; the owner of the
		/// evaluator calls it whenever an entity is destroyed, and an entity that kept nothing costs one search.
		void forget(ecs::EntityID creature);

		/// Drop what is kept for every goal `gone(goalId)` answers true for; the decision calls it once a goal is removed.
		template <typename Gone>
		void forgetGoals(const Gone& gone) {
			std::erase_if(records, [&gone](const Record& record) { return record.goal != 0 && gone(record.goal); });
			std::erase_if(stripEnds, [&gone](const StripEnds& kept) { return gone(kept.goal); });
			std::erase_if(stripBlocks, [&gone](const StripBlocks& kept) { return gone(kept.goal); });
		}

	  private:
		struct SourcePlan {
			assets::CandidateSource source = assets::CandidateSource::Capability;
			uint16_t				row = 0;
			bool					fallback = false;
			/// The capability a remembered thing of the row must carry; none for `<from item>`.
			std::optional<assets::CapabilityType> required;
			/// `<from kind>` naming a mover: its definition, and whether only colony members of it are candidates.
			uint32_t mover = 0;
			bool	 members = false;
			/// The definitions a row's remembered things are of, sorted; empty when they come from the
			/// capability (Capability, Kind) or from the goal.
			std::vector<uint32_t> definitions;
			/// A `<from container>` row's items, sorted; empty when the item is the goal's.
			std::vector<uint32_t> items;
			bool				  itemIsGoal = false;
			/// A row asking for a tool: its definitions and items are every tool there is, of which the request's type serves.
			bool  asksForTool = false;
			float				  radius = 0.0F;
			float				  minRadius = 0.0F;
			int					  count = 0;
			float				  within = 0.0F;
			float				  weight = 1.0F;
		};

		struct FactRowPlan {
			assets::FactRowKind	 kind = assets::FactRowKind::Weigh;
			uint16_t			 fact = 0;
			float				 by = 0.0F;
			std::optional<float> above;
			std::optional<float> below;
			/// The row's `when`, in the evaluator's row conditions; none for a row that always applies.
			std::optional<uint32_t> condition;
		};

		struct Plan {
			std::vector<SourcePlan>	 sources;
			std::vector<FactRowPlan> rows;
			std::optional<uint16_t>	 unansweredRow;
			/// Some row has a condition, so the rows that apply are found at every evaluation.
			bool hasConditions = false;
			/// An `<exclude fact="distance">` row, above or below, applying or not, so where the creature stands may
			/// decide it.
			bool excludesDistance = false;
			bool usesColonyStock = false;
			bool hasPlaceRows = false;
			bool hasStorageContainerRows = false;
			/// A `<from kind>` row naming a mover, whose sightings move no memory version.
			bool hasMoverRows = false;
			/// Some row looks for beds, so where the creature stands is ground to sleep on.
			bool seeksBeds = false;
			/// A weighted pick of alike candidates drawn from one `place="around"` row: with no alternates asked, the first
			/// that survives is the pick.
			bool drawsToFirstSurvivor = false;
		};

		/// A remembered definition's terms for one creature and query: its definition-scoped facts weighed,
		/// and whether an exclusion removes all of it or a prefer row ranks all of it below.
		struct DefinitionTerms {
			float score = 0.0F;
			bool  excluded = false;
			bool  preferredBelow = false;
		};

		/// What a recorded wait read, so it is walked again the moment any of it changes.
		struct Wait {
			uint64_t memoryVersion = 0;
			double	 readyAt = 0.0;
			uint64_t rulingsVersion = 0;
			uint64_t storageContainersStamp = 0;
			uint64_t ownPackStamp = 0;
			uint64_t givenToolsStamp = 0;
			/// The goal, the claim reading's kinds, tiers, and exclusion, the traits, and the keep key it was asked
			/// with.
			uint64_t requestStamp = 0;
			/// Stamped only when a candidate was passed over as taken by a claim: the fingerprint is colony-wide.
			std::optional<uint64_t> claimsFingerprint;
			/// Stamped only when a candidate was passed over as not joined.
			std::optional<uint64_t> connectivityEpoch;
			/// Where the creature stood, when the query has place rows or a distance bound; otherwise the nav
			/// component it stood on.
			std::optional<world::WorldPoint> position;
			int64_t					 component = 0;
		};

		/// What is kept for one creature, query, and goal between evaluations: a source query asked for several goals
		/// keeps a wait for each.
		struct Record {
			ecs::EntityID								  creature = ecs::kInvalidEntity;
			uint32_t									  query = 0;
			uint64_t									  goal = 0;
			uint64_t									  definitionStamp = 0;
			std::unordered_map<uint32_t, DefinitionTerms> definitions;
			std::optional<Wait>							  wait;
			std::optional<QueryCandidate>				  waitingOn;
			PassOverReason								  waitingOnReason = PassOverReason::None;
			std::optional<QueryCandidate>				  reserved;
			ecs::EntityID								  reservedBy = ecs::kInvalidEntity;
		};

		/// One remembered definition a walk opens, and the rows that name it.
		struct Seed {
			uint32_t			   definition = 0;
			uint32_t			   rows = 0; // bits by index in Plan::sources
			float				   bound = 0.0F;
			/// The bound but for what a trip costs.
			float apartFromTrip = 0.0F;
			/// The most a metre of distance adds to the score of a thing of it: what its bound falls by on the way out.
			float				   meterWeight = 0.0F;
			const DefinitionTerms* terms = nullptr;
			/// The way point its things are walked to through; none when he walks to them from where he stands.
			const WayPoint* through = nullptr;
			/// Its definition's walk in the candidate memo, and how far along that walk's ordered things this evaluation is.
			uint32_t	walk = 0;
			std::size_t next = 0;
			bool		walked = false;
		};

		/// A remembered source, by the least coming back for it could cost.
		struct SourceToComeBackFor {
			std::array<float, 2> atLeast{};
			uint32_t			 seed = 0;
			ecs::PlaceKey		 key;
		};

		/// An occupied cell of a definition, or the next circle round the walk's origin to look for them in (`circleMeters`
		/// above 0), keyed by the nearest any of it not looked in yet can be.
		struct CellStep {
			float	 distanceSquared = 0.0F;
			uint32_t cell = 0;
			float	 circleMeters = 0.0F;
		};

		struct ThingStep {
			float		   distanceSquared = 0.0F;
			ecs::PlaceKey key;
			glm::vec2	   offset{0.0F, 0.0F}; // from its walk's origin
			uint32_t	   defNameId = 0;
			bool		   pile = false; // remembered as carryable
			/// The most units a pile there holds, once a query costing trips has read it.
			std::optional<uint32_t> mostUnits;
		};

		/// What one seed offers the evaluation next: its next thing (`ordered`), or the nearest its next cell can hold. The
		/// distance is the whole walk, by the seed's way point.
		struct SeedStep {
			float		  distanceSquared = 0.0F;
			ecs::PlaceKey key;
			glm::vec2	  offset{0.0F, 0.0F}; // a thing's, from its walk's origin
			uint32_t	  definition = 0;
			uint32_t	  seed = 0;
			bool		  ordered = false;
		};

		/// The remembered things of one definition nearest first from `origin`, where the deciding creature stands or the way
		/// point he walks to them through (by distance, then key), ordered only as far as some query of the decision has
		/// asked: what every query reading the definition shares. Which of them a query takes (its rows, gate, claims, horizon, and goal) is its own.
		struct DefinitionWalk {
			uint32_t			   definition = 0;
			world::WorldPoint	   origin;
			std::vector<CellStep>  cells;	// heap: occupied cells and circles not yet opened
			std::vector<ThingStep> opened;	// heap: things of opened cells not yet ordered
			std::vector<ThingStep> ordered; // nearest first
			/// Cells looked for while walking outward in circles, which stops once it would cost more than opening every
			/// occupied cell.
			std::size_t lookups = 0;
			/// Which occupied cells the circles have found, and how many.
			std::vector<bool> found;
			std::size_t		  foundCount = 0;
		};

		/// The walks of one decision: one per remembered definition its queries read and origin they read it from, valid while
		/// the same creature asks from the same place over the same remembered things. The walks are kept and cleared, never freed, so a warm
		/// decision allocates nothing.
		struct CandidateMemo {
			ecs::EntityID	   creature = ecs::kInvalidEntity;
			const ecs::Memory* memory = nullptr;
			uint64_t		   memoryVersion = 0;
			world::WorldPoint  position;
			std::vector<DefinitionWalk> walks; // the first `used` are this decision's
			std::size_t					used = 0;
			/// (definition, walk), sorted by definition.
			std::vector<std::pair<uint32_t, uint32_t>> byDefinition;
		};

		/// The points one `place="around"` row drew in this decision for one creature standing at one spot, none for a try
		/// whose way was too short. The points are kept and cleared, never freed, so a warm decision allocates nothing.
		struct DrawnPoints {
			ecs::EntityID		   creature = ecs::kInvalidEntity;
			std::size_t			   query = 0;
			uint16_t			   row = 0;
			bool				   insideWalls = false;
			world::WorldPoint	   position;
			std::vector<std::optional<world::WorldPoint>> points;
		};

		/// A strip by the best it could score, which the way to its nearer end gives, or a block by no less than any of its
		/// strips could.
		struct StripStep {
			float	 score = 0.0F;
			uint32_t index = 0; // in QueryGoal::strips, or in StripBlocks::blocks
			bool	 isBlock = false;
		};

		/// Strips of one goal near each other.
		struct StripBlock {
			/// What no strip of the block is better than: the most ground, the least way to storage, and both ends in its middle.
			ecs::OpenStrip atBest;
			double		   radiusMeters = 0.0; // from its middle, round both ends of every strip
			uint32_t	   first = 0;		   // in StripBlocks::strips, its own up to `end`
			uint32_t	   end = 0;
		};

		/// One goal's strips by block, kept for everybody until the strips change.
		struct StripBlocks {
			uint64_t				goal = 0;
			uint64_t				stripsVersion = 0;
			std::vector<StripBlock> blocks;
			std::vector<uint32_t>	strips; // indices in QueryGoal::strips, block by block
		};

		/// What the mesh has at the ends of one goal's strips, each asked when somebody first needs it and kept for everybody
		/// until the strips or what ground is joined up changes.
		struct StripEnds {
			struct Ground {
				geometry::nav::ComponentLabel label = geometry::nav::kNoComponent;
				bool						  isOnMesh = false;
			};
			using OfStrip = std::array<std::optional<Ground>, 2>; // at its first end and its last

			uint64_t			 goal = 0;
			uint64_t			 stripsVersion = 0;
			uint64_t			 connectivityEpoch = 0;
			std::vector<OfStrip> strips; // as QueryGoal::strips are
		};

		class Evaluation;

		/// Begin the memo's walks afresh, keeping the decision's draws.
		void clearWalks();

		[[nodiscard]] Plan	  planFor(std::size_t query) const;
		[[nodiscard]] Record& recordFor(ecs::EntityID creature, uint32_t query, uint64_t goal);

		const assets::EntryLibrary&		 library;
		const assets::AssetRegistry&	 registry;
		const conditions::RowConditions& rowConditions;
		/// Each `<Kind>`: its capability, or its mover's definition id; the colonist kind the files map to nothing is
		/// the human movers who are colony members (ecs::kColonistKind).
		struct ResolvedKind {
			std::string							  name;
			std::optional<assets::CapabilityType> capability;
			uint32_t							  mover = 0;
			bool								  members = false;
		};
		std::vector<ResolvedKind> kinds;
		std::vector<Plan>		  plans;
		std::vector<Record>		  records; // sorted by (creature, query, goal)
		std::vector<StripEnds>	  stripEnds; // one a goal
		std::vector<StripBlocks>  stripBlocks; // one a goal

		// Scratch, reused by every evaluation.
		std::vector<Seed>			seeds;
		std::vector<SeedStep>		seedSteps;
		std::vector<SourceToComeBackFor> toComeBackFor;
		std::vector<StripStep>		stripSteps;
		CandidateMemo				memo;
		std::vector<DrawnPoints>	drawn; // the first `drawnUsed` are this decision's
		std::size_t					drawnUsed = 0;
		std::vector<world::WorldCell> nearCells;
		std::vector<QueryCandidate> upperClass;
		std::vector<QueryCandidate> lowerClass;
		std::vector<QueryCandidate> fallbackClass;
		std::vector<QueryCandidate> ranked;
		std::vector<float>			rowWeights;
		/// The rows that apply to the evaluation, of a query some row of which has a condition.
		std::vector<FactRowPlan> appliedRows;

		/// What each storage container holds of its categories, empty until counted, for as long as
		/// QueryWorld::storageContainersStamp stands still.
		[[nodiscard]] std::optional<ecs::CategoryTotals>& totalsOf(ecs::EntityID container, uint64_t stamp) {
			if (stamp != categoryTotalsStamp) {
				categoryTotals.clear();
				categoryTotalsStamp = stamp;
			}
			return categoryTotals[container];
		}
		std::unordered_map<ecs::EntityID, std::optional<ecs::CategoryTotals>> categoryTotals;
		uint64_t															  categoryTotalsStamp = 0;
	};

} // namespace queries
