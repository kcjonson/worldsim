#include "QueryEvaluator.h"

#include <ecs/ColonyMembership.h>
#include <ecs/CutWork.h>
#include <ecs/EntityPosition.h>
#include <ecs/FoodServices.h>
#include <ecs/InventoryMass.h>
#include <ecs/GoalTaskRegistry.h>
#include <ecs/LoosePileIndex.h>
#include <ecs/MarkRegistry.h>
#include <ecs/MoverNames.h>
#include <ecs/Ownership.h>
#include <ecs/PlacedItemIndex.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Action.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Memory.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Owner.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/SourceReachMemo.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Task.h>
#include <ecs/components/Thoughts.h>
#include <ecs/components/Location.h>
#include <ecs/systems/ActionSystem.h>
#include <ecs/systems/ColonyStock.h>
#include <ecs/systems/Doorway.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/UseRoom.h>
#include <ecs/systems/WallStandPoint.h>

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PriorityConfig.h>

#include <construction/BuilderSpots.h>
#include <construction/PlannedGround.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/globe/GroundKeeper.h>

#include <core/Vec2i64.h>

#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_set>

namespace queries {

	namespace {

		constexpr float kInfinity = std::numeric_limits<float>::infinity();

		/// A candidate this far past its horizon may still tie the score it would have to beat, so it is visited;
		/// covers the rounding of the horizon's division.
		constexpr float kHorizonSlackMeters = 1.0e-4F;

		/// How far a sleeper on the ground reaches from where he stood, to his head and to his feet.
		constexpr float kSleeperReachMeters = 0.95F;
		/// How far from a thing a spot has to be for him to lie clear of it: a walk is over within reach of its end.
		constexpr float kLies = kSleeperReachMeters + ecs::ActionSystem::kActionReachMeters;
		/// Ground beside a bed or a blueprint is looked for along this many directions, a step at a time: straight
		/// out from where he stands first, then anywhere he can walk to.
		constexpr std::size_t kBesideBedDirections = 16;
		constexpr float		  kBesideBedStepMeters = 0.25F;
		constexpr float		  kBesideBedMeters = 4.0F;
		constexpr float		  kAwayFromBedStepMeters = 1.0F;
		constexpr float		  kAwayFromBedMeters = 20.0F;
		/// Ground clear of furniture is looked for no farther than this, in the room he is in.
		constexpr float kBesideFurnitureMeters = 2.0F;

		/// The most tries a `place="around"` row draws for a creature shut in, where a way may be too short for a point; its
		/// `count` when that is more.
		constexpr int kInsideWallsTries = 16;

		/// The most candidates a weighted pick draws from.
		constexpr std::size_t kWeightedPool = 16;

		/// A definition with at most this many occupied cells has them all opened at once; one with more is
		/// walked outward from the creature, circle by circle.
		constexpr std::size_t kCellsOpenedAtOnce = 32;

		/// The first circle's radius: within one cell, since where things stand thick the nearest is in the creature's own.
		constexpr float kFirstCircleMeters = ecs::kMemoryCellMeters / 4.0F;

		[[nodiscard]] uint16_t capabilityBit(assets::CapabilityType capability) {
			return static_cast<uint16_t>(1U << static_cast<unsigned>(capability));
		}

		[[nodiscard]] bool namesClaim(uint8_t kinds, assets::ClaimKind kind) {
			return (kinds & (1U << static_cast<unsigned>(kind))) != 0;
		}

		/// 64-bit mixing for the stamps (splitmix64's finalizer).
		[[nodiscard]] uint64_t mixed(uint64_t value) {
			value += 0x9E3779B97F4A7C15ULL;
			value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
			value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
			return value ^ (value >> 31);
		}

		[[nodiscard]] uint64_t combined(uint64_t stamp, uint64_t value) {
			return mixed(stamp ^ mixed(value));
		}

		/// The facts that describe a place; a thing reads 0 for each.
		[[nodiscard]] bool isPlaceFact(uint16_t factIndex) {
			return factIndex == fact::kOnShore || factIndex == fact::kWasteNearby || factIndex == fact::kFoodNearby ||
				   factIndex == fact::kIsPlace || factIndex == fact::kOnBlueprint;
		}

		/// The kind of candidate as FactSpec::describes names it; a goal's destination may be any.
		[[nodiscard]] uint8_t describedKind(CandidateKind kind) {
			switch (kind) {
				case CandidateKind::Thing:
					return describes::kThing;
				case CandidateKind::StorageContainer:
					return describes::kStorageContainer;
				case CandidateKind::Mover:
					return describes::kMover;
				case CandidateKind::Place:
				case CandidateKind::Spot:
				case CandidateKind::Strip:
					return describes::kPlace;
				case CandidateKind::Destination:
					break;
			}
			return describes::kAny;
		}

		/// The total rank order: no fallback first, then the prefer class, the score, the distance, and the keys.
		[[nodiscard]] bool ranksAhead(const QueryCandidate& first, const QueryCandidate& second) {
			if (first.fallback != second.fallback) {
				return !first.fallback;
			}
			if (first.preferClass != second.preferClass) {
				return first.preferClass < second.preferClass;
			}
			if (first.score != second.score) {
				return first.score > second.score;
			}
			if (first.distance != second.distance) {
				return first.distance < second.distance;
			}
			// Where it lies from the creature, before the key: a place key names a place absolutely, and two things as near
			// as each other rank the same wherever the world is.
			if (first.offset.x != second.offset.x) {
				return first.offset.x < second.offset.x;
			}
			if (first.offset.y != second.offset.y) {
				return first.offset.y < second.offset.y;
			}
			// Then what it is: one place may hold things of two definitions. Its identity last, by TargetIdentity's order:
			// the alternative's index, then its value.
			if (first.defNameId != second.defNameId) {
				return first.defNameId < second.defNameId;
			}
			if (first.item != second.item) {
				return first.item < second.item;
			}
			if (first.sourceRow != second.sourceRow) {
				return first.sourceRow < second.sourceRow;
			}
			if (first.kind() != second.kind()) {
				return static_cast<uint8_t>(first.kind()) < static_cast<uint8_t>(second.kind());
			}
			return first.identity < second.identity;
		}

		/// How telling a pass-over reason is for the trace: higher shows first.
		[[nodiscard]] int tellingness(PassOverReason reason) {
			switch (reason) {
				case PassOverReason::Claimed:
					return 7;
				case PassOverReason::Regrowing:
					return 6;
				case PassOverReason::Exhausted:
					return 5;
				case PassOverReason::Packaged:
					return 4;
				case PassOverReason::Verdict:
					return 3;
				case PassOverReason::Unreachable:
					return 2;
				case PassOverReason::Owned:
					return 1;
				case PassOverReason::None:
					break;
			}
			return 0;
		}

		/// Whether a row's line takes a candidate with `value`: above 0 by default, or above `above`, or below
		/// `below`.
		template <typename Row>
		[[nodiscard]] bool beyondLine(float value, const Row& row) {
			if (row.below.has_value()) {
				return value < *row.below;
			}
			return value > row.above.value_or(0.0F);
		}

		/// The value a fact has at every place, when it is the same at all of them; none when it depends on
		/// where the place is.
		[[nodiscard]] std::optional<float> placeConstant(uint16_t factIndex, const assets::EntryLibrary& library) {
			if (factIndex == fact::kDistance || factIndex == fact::kDestinationDistance || factIndex == fact::kOnShore ||
				factIndex == fact::kWasteNearby || factIndex == fact::kFoodNearby || factIndex == fact::kTripSeconds ||
				factIndex == fact::kIdlePlaceDistance || factIndex == fact::kStorageDistance || factIndex == fact::kOnBlueprint ||
				factIndex == fact::kPastRipe) {
				return std::nullopt;
			}
			if (factIndex == fact::kIsPlace) {
				return 1.0F;
			}
			if (factIndex == fact::kSleepQuality) {
				return library.factTuning[factIndex];
			}
			return 0.0F;
		}

	} // namespace

	// --- Plans ---------------------------------------------------------------------------------------------------

	QueryEvaluator::QueryEvaluator(
		const assets::EntryLibrary&				  newLibrary,
		const assets::AssetRegistry&			  newRegistry,
		std::span<const assets::ConditionKindDef> declaredKinds,
		const conditions::RowConditions&		  newRowConditions
	)
		: library(newLibrary),
		  registry(newRegistry),
		  rowConditions(newRowConditions) {
		// Conditions of another library would leave rows with a `when` applying always, or ask the wrong ones.
		if (!rowConditions.compiledFrom(library)) {
			LOG_ERROR(Engine, "[Queries] The row conditions were not compiled from the behavior library they are wired with");
			std::abort();
		}
		for (const assets::ConditionKindDef& kind : declaredKinds) {
			ResolvedKind resolved{.name = kind.name, .capability = kind.capability};
			if (!kind.mover.empty()) {
				resolved.mover = registry.getDefNameId(kind.mover);
			} else if (!kind.capability.has_value() && kind.name == ecs::kColonistKind) {
				resolved.mover = registry.getDefNameId(std::string(ecs::kHumanDefinition));
				resolved.members = true;
			}
			kinds.push_back(std::move(resolved));
		}
		plans.reserve(library.queries.size());
		for (std::size_t query = 0; query < library.queries.size(); ++query) {
			plans.push_back(planFor(query));
		}
	}

	QueryEvaluator::Plan QueryEvaluator::planFor(std::size_t query) const {
		const assets::QueryEntry& entry = library.queries[query];
		Plan					  plan;
		const auto itemsWith = [&](assets::CapabilityType capability) {
			if (capability == assets::CapabilityType::Edible) {
				return registry.edibleItemIds();
			}
			std::vector<uint32_t> items;
			for (const std::string& name : registry.getDefinitionNames()) {
				const uint32_t definition = registry.getDefNameId(name);
				if (registry.hasCapability(definition, capability)) {
					items.push_back(definition);
				}
			}
			std::ranges::sort(items);
			return items;
		};
		const auto itemsOf = [&](const assets::ItemArgument& argument) {
			if (argument.kind == assets::ItemArgument::Kind::Tool) {
				std::vector<uint32_t> tools;
				for (const std::string& name : registry.getDefinitionNames()) {
					const uint32_t definition = registry.getDefNameId(name);
					if (!registry.getToolType(definition).empty()) {
						tools.push_back(definition);
					}
				}
				std::ranges::sort(tools);
				return tools;
			}
			return argument.kind == assets::ItemArgument::Kind::Definition ? std::vector<uint32_t>{argument.defNameId}
																		   : itemsWith(argument.capability);
		};
		for (std::size_t index = 0; index < entry.rows.size(); ++index) {
			const assets::FactRow&		  row = entry.rows[index];
			const std::optional<uint32_t> condition = rowConditions.ofQueryRow(query, index);
			assert(condition.has_value() == !row.when.empty() && "the row conditions compiled from this library");
			plan.rows.push_back(
				{.kind = row.kind, .fact = row.fact.fact, .by = row.by, .above = row.above, .below = row.below, .condition = condition}
			);
			plan.hasConditions = plan.hasConditions || condition.has_value();
			if (row.kind != assets::FactRowKind::Weigh && !kFactSpecs[row.fact.fact].answered && !plan.unansweredRow.has_value()) {
				plan.unansweredRow = row.row;
			}
			plan.excludesDistance = plan.excludesDistance || (row.kind == assets::FactRowKind::Exclude && row.fact.fact == fact::kDistance);
			plan.usesColonyStock = plan.usesColonyStock || row.fact.fact == fact::kColonyStock;
		}

		for (const assets::FromRow& from : entry.from) {
			SourcePlan source{.source = from.source, .row = from.row, .fallback = from.fallback};
			source.weight = from.weight;
			source.asksForTool = from.asksForTool();
			const bool goalItem = from.item.kind == assets::ItemArgument::Kind::Goal;
			switch (from.source) {
				case assets::CandidateSource::Capability:
					source.required = from.capability;
					break;
				case assets::CandidateSource::Kind:
					for (const ResolvedKind& kind : kinds) {
						if (kind.name == from.kind) {
							source.required = kind.capability;
							source.mover = kind.mover;
							source.members = kind.members;
						}
					}
					plan.hasMoverRows = plan.hasMoverRows || source.mover != 0;
					break;
				case assets::CandidateSource::Item:
					source.itemIsGoal = goalItem;
					if (!goalItem) {
						source.definitions = itemsOf(from.item);
					}
					break;
				case assets::CandidateSource::Yields:
					source.required = assets::CapabilityType::Harvestable;
					source.itemIsGoal = goalItem;
					if (!goalItem) {
						for (const uint32_t item : itemsOf(from.item)) {
							const std::vector<uint32_t>& yielding = registry.harvestablesYielding(item);
							source.definitions.insert(source.definitions.end(), yielding.begin(), yielding.end());
						}
						std::ranges::sort(source.definitions);
						source.definitions.erase(
							std::unique(source.definitions.begin(), source.definitions.end()), source.definitions.end()
						);
					}
					break;
				case assets::CandidateSource::Pile:
					source.required = assets::CapabilityType::Carryable;
					source.itemIsGoal = goalItem;
					if (!goalItem) {
						source.definitions = itemsOf(from.item);
					}
					break;
				case assets::CandidateSource::StorageContainer:
					plan.hasStorageContainerRows = true;
					source.itemIsGoal = goalItem;
					if (!goalItem) {
						source.items = itemsOf(from.item);
					}
					break;
				case assets::CandidateSource::PlaceHere:
				case assets::CandidateSource::PlaceAround:
				case assets::CandidateSource::PlaceSlept:
				case assets::CandidateSource::PlaceAte:
				case assets::CandidateSource::PlaceWorked:
					plan.hasPlaceRows = true;
					source.within = from.within;
					source.radius = from.radius;
					source.minRadius = from.minRadius;
					source.count = from.count;
					break;
				case assets::CandidateSource::GoalMarked:
					source.required = assets::CapabilityType::Harvestable;
					break;
				case assets::CandidateSource::GoalDestination:
				case assets::CandidateSource::GoalSpots:
				case assets::CandidateSource::GoalStrips:
					break;
			}
			plan.seeksBeds = plan.seeksBeds || source.required == assets::CapabilityType::Sleepable;
			plan.sources.push_back(std::move(source));
		}
		assert(plan.sources.size() <= 32 && "a seed names its rows in 32 bits");
		// With no weigh or prefer row every candidate of a weighted pick is as likely as another, so a query drawing them
		// from one `around` row takes the first point that survives and draws no more.
		plan.drawsToFirstSurvivor =
			entry.pick == assets::QueryPick::Weighted && entry.drawsOnlyAround() && entry.from.size() == 1 && !entry.from.front().fallback &&
			std::ranges::none_of(plan.rows, [](const FactRowPlan& row) { return row.kind != assets::FactRowKind::Exclude; });
		return plan;
	}

	QueryEvaluator::Record& QueryEvaluator::recordFor(ecs::EntityID creature, uint32_t query, uint64_t goal) {
		const auto key = std::tuple{creature, query, goal};
		const auto found = std::lower_bound(records.begin(), records.end(), key, [](const Record& record, const auto& wanted) {
			return std::tuple{record.creature, record.query, record.goal} < wanted;
		});
		if (found != records.end() && found->creature == creature && found->query == query && found->goal == goal) {
			return *found;
		}
		return *records.insert(found, Record{.creature = creature, .query = query, .goal = goal});
	}

	std::size_t BuilderStands::PlaceHash::operator()(const Place& place) const {
		std::size_t hash = std::hash<uint64_t>{}(place.goalId);
		const auto	mix = [&hash](std::size_t value) {
			 hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6U) + (hash >> 2U);
		};
		mix(std::hash<std::size_t>{}(place.index));
		mix(std::hash<float>{}(place.agentRadius));
		mix(static_cast<std::size_t>(place.side));
		return hash;
	}

	std::optional<world::WorldPoint>
	BuilderStands::spot(const QueryGoal& goal, std::size_t index, float agentRadius, const ecs::NavigationSystem& navigation) {
		const auto [found, added] = asked.try_emplace(Place{.goalId = goal.goalId, .index = index, .agentRadius = agentRadius});
		if (added) {
			found->second = navigation.nearestPathablePoint(goal.builderSpots[index], agentRadius);
		}
		return found->second;
	}

	std::optional<world::WorldPoint>
	BuilderStands::side(const QueryGoal& goal, std::size_t index, float agentRadius, const ecs::NavigationSystem& navigation) {
		const auto [found, added] = asked.try_emplace(Place{.goalId = goal.goalId, .side = true, .index = index, .agentRadius = agentRadius});
		if (added) {
			found->second = ecs::wallStandPoint(goal.wallStands[index], agentRadius, navigation);
		}
		return found->second;
	}

	bool takes(const ClaimReading& reading, const ecs::ClaimHolder& holder, bool food, const ecs::World* world) {
		// Every reading made on a bumping rung reads a world (the decision's, the roll's, and the chain runner's queries
		// all give theirs); without one it would read every holder as taking.
		assert((!reading.bumps || world != nullptr) && "a bumping reading reads whether each holder has reached his target");
		if (reading.bumps && world != nullptr && ecs::bumpable(*world, holder, reading.tier)) {
			return false;
		}
		if (!food || reading.needs == 0) {
			return true;
		}
		assert(reading.tier != ecs::kUnrankedTier && "the eater rule reads the option's ladder position");
		// What a bumping rung took, every lower rung passes over, food included: otherwise the eater it bumped would walk
		// back to the same food.
		if (holder.tier < reading.tier && assets::PriorityConfig::Get().bumps(holder.tier)) {
			return true;
		}
		return (holder.needs & reading.needs) != 0 && holder.tier <= reading.tier;
	}

	bool QueryEvaluator::readsStorageContainers(assets::EntryHandle<assets::QueryEntry> query) const {
		const Plan& plan = plans[query.index];
		return plan.hasStorageContainerRows || plan.usesColonyStock;
	}

	bool isFood(const assets::AssetRegistry& registry, uint32_t defNameId, uint32_t item) {
		const auto* itemDef = item != 0 ? registry.getDefinitionById(item) : nullptr;
		const auto* def = registry.getDefinitionById(defNameId);
		return (itemDef != nullptr && itemDef->isEdible()) || (def != nullptr && def->isEdible()) || registry.yieldsEdible(defNameId);
	}

	void QueryEvaluator::forget(ecs::EntityID creature) {
		const auto first = std::ranges::lower_bound(records, creature, {}, &Record::creature);
		records.erase(first, std::ranges::upper_bound(first, records.end(), creature, {}, &Record::creature));
		// A recycled id could stand where the gone creature stood over a memory with an equal version.
		if (memo.creature == creature) {
			beginDecision();
		}
	}

	void QueryEvaluator::beginDecision() {
		clearWalks();
		drawnUsed = 0;
	}

	void QueryEvaluator::clearWalks() {
		memo.creature = ecs::kInvalidEntity;
		memo.memory = nullptr;
		memo.used = 0;
		memo.byDefinition.clear();
	}

	// --- One evaluation ------------------------------------------------------------------------------------------

	class QueryEvaluator::Evaluation {
	  public:
		Evaluation(QueryEvaluator& newEvaluator, const QueryRequest& newRequest, const QueryWorld& newWorld)
			: evaluator(newEvaluator),
			  request(newRequest),
			  world(newWorld),
			  entry(newEvaluator.library.queries[newRequest.query.index]),
			  plan(newEvaluator.plans[newRequest.query.index]),
			  memory(*newRequest.memory) {
			haveMesh = world.navigation != nullptr && world.navigation->hasMesh();
			hisLabel = haveMesh ? world.navigation->componentAt(request.position) : geometry::nav::kNoComponent;
			applyConditions();
			weighRows();
			if (tripWeight != 0.0F && request.supply->carriesSome && request.goal != nullptr) {
				straightInSeconds = ecs::metersApart(request.position, request.goal->destinationPosition) * request.supply->secondsPerMeter;
			}
			capacity = std::max<std::size_t>(request.alternates + 1, entry.pick == assets::QueryPick::Weighted ? kWeightedPool : 1);
			itemPreferRows = std::ranges::any_of(rows, [](const FactRowPlan& row) {
				return row.kind == assets::FactRowKind::Prefer && kFactSpecs[row.fact].scope == FactScope::Item;
			});
			for (std::vector<QueryCandidate>* list : {&evaluator.upperClass, &evaluator.lowerClass, &evaluator.fallbackClass}) {
				list->clear();
				list->reserve(capacity + 1);
			}
		}

		QueryResult run() {
			QueryResult result;
			if (plan.unansweredRow.has_value()) {
				result.outcome = QueryOutcome::FactNotAnswered;
				result.row = *plan.unansweredRow;
				return result;
			}
			adoptRecord();
			// A replayed wait gives only the trace row it recorded, no target to route to, so where a stand point
			// beside a target lies (which follows the creature's position) does not matter to it.
			if (record->wait.has_value() && waitHolds(*record->wait)) {
				result.outcome = QueryOutcome::AllPassedOver;
				result.waitingOn = record->waitingOn;
				result.waitingOnReason = record->waitingOnReason;
				result.reserved = record->reserved;
				result.reservedBy = record->reservedBy;
				result.fromWait = true;
				return result;
			}

			bool keptAlone = considerKept();
			// A kept target in the lower class waits on the walk: anything of the upper class wins over it.
			const std::optional<QueryCandidate> keptBelow = !keptAlone && keptConsidered.has_value() && !evaluator.lowerClass.empty()
																? std::optional(evaluator.lowerClass.front())
																: std::nullopt;
			if (!keptAlone) {
				walkPhase(false);
				if (evaluator.upperClass.empty() && evaluator.lowerClass.empty() && !bestRefused.has_value()) {
					walkPhase(true);
				}
			}
			// Nothing of the upper class survived: the kept target, met first, stays the pick among the lower. What is held or
			// refused is still told of only ahead of the best free one, which is where the walk may have ended.
			std::optional<QueryCandidate> bestFree;
			if (keptBelow.has_value() && evaluator.upperClass.empty()) {
				bestFree = evaluator.lowerClass.front();
				evaluator.lowerClass.assign(1, *keptBelow);
				keptAlone = true;
			}

			// What the asker refused of the upper class keeps the lower from being taken.
			if (bestRefused.has_value() && bestRefused->preferClass == 0) {
				evaluator.lowerClass.clear();
			}

			const std::vector<QueryCandidate>& chosen = !evaluator.upperClass.empty()	? evaluator.upperClass
														: !evaluator.lowerClass.empty() ? evaluator.lowerClass
																						: evaluator.fallbackClass;
			result.visits = visits;
			result.cellsTouched = cellsTouched;
			evaluator.ranked.clear();
			if (chosen.empty()) {
				result.outcome = !anyCandidate	 ? QueryOutcome::NothingKnown
								 : passedOverAny ? QueryOutcome::AllPassedOver
												 : QueryOutcome::AllExcluded;
			} else {
				result.outcome = QueryOutcome::Found;
				const std::size_t pick = !keptAlone && entry.pick == assets::QueryPick::Weighted ? weightedPick(chosen) : 0;
				evaluator.ranked.push_back(chosen[pick]);
				const std::size_t kept = keptAlone ? 1 : request.alternates + 1;
				for (std::size_t index = 0; index < chosen.size() && evaluator.ranked.size() < kept; ++index) {
					if (index != pick) {
						evaluator.ranked.push_back(chosen[index]);
					}
				}
			}
			result.ranked = evaluator.ranked;
			const QueryCandidate* const free = chosen.empty() ? nullptr : bestFree.has_value() ? &*bestFree : &chosen.front();
			if (bestRefused.has_value() && (free == nullptr || ranksAhead(*bestRefused, *free))) {
				result.refused = bestRefused;
			}
			// A goal's builder spots read reserved only while others hold every one of them: with one free that does not
			// serve him, there is no source.
			const QueryCandidate* const best = free != nullptr ? free : result.refused.has_value() ? &*result.refused : nullptr;
			if (bestClaimed.has_value() && (best == nullptr ? !spotFreeButPassedOver : ranksAhead(*bestClaimed, *best))) {
				result.reserved = bestClaimed;
				result.reservedBy = bestClaimedHolder;
			}
			if (result.outcome == QueryOutcome::AllPassedOver) {
				result.waitingOn = waitingOn;
				result.waitingOnReason = waitingOnReason;
			}

			record->wait.reset();
			// A gate's answer follows the creature's inventory, and a sighting moves no memory version: no stamp
			// covers either.
			if (result.outcome == QueryOutcome::AllPassedOver && waitable && !gated && !plan.hasMoverRows) {
				record->wait = stampNow();
				record->waitingOn = result.waitingOn;
				record->waitingOnReason = result.waitingOnReason;
				record->reserved = result.reserved;
				record->reservedBy = result.reservedBy;
			}
			// More than he can lift ranks below what fits, and is no less what he could come back for.
			const QueryCandidate* const target = result.target();
			const QueryCandidate* const ahead = result.refused.has_value() ? &*result.refused : target;
			const bool belowToo = ahead != nullptr && ahead->preferClass == 0 && !ahead->fallback && limitsAdded() &&
								  request.supply->mostLifted < std::numeric_limits<uint32_t>::max();
			if (request.comingBack.asked() && (result.refused.has_value() || belowToo)) {
				findCheapestBack(ahead->fallback, ahead->preferClass);
				result.cheapestBack = cheapestBack[ahead->preferClass];
				if (belowToo) {
					findCheapestBack(false, 1, request.supply->mostLifted);
					for (std::size_t measure = 0; measure < result.cheapestBack.size(); ++measure) {
						if (cheapestBackCost[1][measure] < cheapestBackCost[0][measure]) {
							result.cheapestBack[measure] = cheapestBack[1][measure];
						}
					}
				}
				result.visits = visits;
			}
			return result;
		}

		QueryCount count() {
			QueryCount counted;
			if (plan.unansweredRow.has_value()) {
				counted.outcome = QueryOutcome::FactNotAnswered;
				counted.row = *plan.unansweredRow;
				return counted;
			}
			adoptRecord();
			counting = true;
			counted.survivors = countPhase(false);
			if (counted.survivors == 0) {
				counted.survivors = countPhase(true);
			}
			return counted;
		}

		/// Fact `factIndex` of `candidate` as the query weighs it; none for a fact nothing answers, one that does not describe
		/// the candidate's kind, one that reads a goal with none asked, and a human's mood when he has none.
		[[nodiscard]] std::optional<double> factOf(uint16_t factIndex, const QueryCandidate& candidate) {
			const FactSpec& spec = kFactSpecs[factIndex];
			if (!spec.answered || (spec.describes & describedKind(candidate.kind())) == 0 || (spec.readsGoal && request.goal == nullptr)) {
				return std::nullopt;
			}
			if (factIndex == fact::kHumanMood) {
				return humanMood(candidate);
			}
			return spec.scope == FactScope::Definition ? definitionFact(factIndex, candidate.defNameId) : itemFact(factIndex, candidate);
		}

	  private:
		// --- Weights, stamps, and the definition cache ---

		/// The rows that apply to this evaluation: every row without a condition, and each row whose condition is
		/// true of the creature now. Which conditional rows apply is stamped, so the definition cache and a
		/// recorded wait are kept only while the same rows apply.
		void applyConditions() {
			rows = plan.rows;
			if (!plan.hasConditions) {
				return;
			}
			// Every condition is asked before the shared scratch is touched: a term that asks a query of its own would
			// run a whole evaluation on this evaluator, scratch and all.
			uint64_t	holding = 0;
			std::size_t conditional = 0;
			for (const FactRowPlan& row : plan.rows) {
				if (!row.condition.has_value()) {
					continue;
				}
				const bool applies = world.world != nullptr &&
									 evaluator.rowConditions.holds(*row.condition, {.world = *world.world, .colonist = request.creature});
				holding |= uint64_t{applies} << conditional++;
			}
			evaluator.appliedRows.clear();
			conditional = 0;
			for (const FactRowPlan& row : plan.rows) {
				if (!row.condition.has_value() || ((holding >> conditional++) & 1U) != 0) {
					evaluator.appliedRows.push_back(row);
				}
			}
			conditionStamp = holding == 0 ? 0 : combined(0, holding);
			rows = evaluator.appliedRows;
		}

		void weighRows() {
			evaluator.rowWeights.assign(rows.size(), 0.0F);
			// What lies farther from him than the far side of `sourcesNear` is off it.
			if (request.sourcesNear.has_value()) {
				const float toMiddle = ecs::metersApart(request.position, request.sourcesNear->at);
				sourceReach = toMiddle + request.sourcesNear->meters;
				const auto reachTo = [&](const ecs::PlaceKey& key) {
					const float meters = ecs::metersApart(request.position, ecs::placeKeyCentre(key));
					sourceReach = std::max(sourceReach, meters + ecs::kPlaceKeyCentreReachMeters);
				};
				std::ranges::for_each(request.neededFromAfar, reachTo);
				if (request.setOutFor.has_value()) {
					reachTo(*request.setOutFor);
				}
				sourceReach = std::min(sourceReach, request.withinMeters);
			} else {
				sourceReach = request.withinMeters;
			}
			distanceAbove = sourceReach;
			uint64_t traits = conditionStamp;
			for (const std::string& trait : request.traits) {
				traits = combined(traits, std::hash<std::string_view>{}(trait));
			}
			definitionStamp = plan.usesColonyStock ? combined(traits, world.storageContainersStamp) : traits;
			// A place row whose every prefer row reads a fact that is the same at every place has one class
			// wherever the place is; when that is the lower class, the row is walked only while nothing above
			// survives.
			bool placeClassKnown = true;
			bool placeBeyondSomeLine = false;
			for (std::size_t index = 0; index < rows.size(); ++index) {
				const FactRowPlan& row = rows[index];
				if (row.kind == assets::FactRowKind::Exclude && row.fact == fact::kDistance && row.above.has_value()) {
					distanceAbove = std::min(distanceAbove, *row.above);
				}
				if (row.kind == assets::FactRowKind::Prefer) {
					const std::optional<float> value = placeConstant(row.fact, evaluator.library);
					placeClassKnown = placeClassKnown && value.has_value();
					placeBeyondSomeLine = placeBeyondSomeLine || (value.has_value() && beyondLine(*value, row));
				}
				if (row.kind != assets::FactRowKind::Weigh) {
					continue;
				}
				float weight = row.by;
				for (const assets::ScaleRow& scale : entry.scales) {
					if (scale.fact.fact == row.fact && std::ranges::find(request.traits, scale.trait) != request.traits.end()) {
						weight *= scale.by;
					}
				}
				evaluator.rowWeights[index] = weight;
				if (row.fact == fact::kDistance) {
					distanceWeight += weight;
				} else if (row.fact == fact::kTripSeconds) {
					tripWeight += request.supply.has_value() ? weight : 0.0F;
				} else if (kFactSpecs[row.fact].scope == FactScope::Item && kFactSpecs[row.fact].answered && !isPlaceFact(row.fact) &&
						   weight != 0.0F) {
					// The best a remembered thing could add apart from distance: place facts read 0 on a thing, and so
					// does a fact nothing answers. `marked` reaches only the definitions the colony has marks on, and an owner only
					// what can have one (boundOf).
					const FactSpec& spec = kFactSpecs[row.fact];
					float& bound = row.fact == fact::kMarked ? markedBound
								   : row.fact == fact::kHasOwner || row.fact == fact::kOwnedBySelf ? ownedBound
																								  : itemBound;
					bound += std::max(weight * spec.low, weight * spec.high);
				}
			}
			placesRankBelow = placeClassKnown && placeBeyondSomeLine;
			// What the wait must be asked with again: the goal, the claim reading's kinds, tiers, and bumping, the traits, and
			// the gate's stamp. Not the units wanted: a candidate is passed over for claims only when nothing is left once the
			// takers' claims are counted, which reads quantities, never the units. Not the kept target: a wait holds only a
			// walk that passed everything over, the kept one included. The exclusion is read with the claims, so the wait
			// stamps it with them (claimsNow), only when a candidate was passed over as taken.
			const ClaimReading& reading = request.claims;
			uint64_t			stamp = combined(combined(traits, reading.kinds), request.gateStamp);
			stamp = combined(stamp, uint64_t{reading.needs} | (uint64_t{reading.tier} << 16) | (uint64_t{reading.bumps} << 24));
			if (request.sourcesNear.has_value()) {
				stamp = combined(stamp, std::hash<world::WorldPoint>{}(request.sourcesNear->at));
				stamp = combined(stamp, std::bit_cast<std::uint32_t>(request.sourcesNear->meters));
				for (const ecs::PlaceKey& key : request.neededFromAfar) {
					stamp = combined(stamp, std::hash<ecs::PlaceKey>{}(key));
				}
				stamp = combined(stamp, request.setOutFor.has_value() ? std::hash<ecs::PlaceKey>{}(*request.setOutFor) : 0U);
			}
			if (request.goal != nullptr) {
				const QueryGoal& goal = *request.goal;
				stamp = combined(stamp, goal.goalId);
				stamp = combined(stamp, goal.destination);
				stamp = combined(stamp, std::hash<world::WorldPoint>{}(goal.destinationPosition));
				stamp = combined(stamp, (uint64_t{goal.item} << 8) | goal.destinationRank.value_or(0xFFU));
				// Whether the destination seeks the item, which `below_destination` reads (ecs::mayPull) and its rank does not tell.
				stamp = combined(stamp, uint64_t{world.world != nullptr && ecs::isNamedByRule(*world.world, evaluator.registry, goal.destination, goal.item)});
				if (goal.marked.has_value()) {
					const auto* creature = std::get_if<ecs::AnimalKey>(&*goal.marked);
					stamp = combined(
						stamp,
						creature != nullptr ? std::hash<ecs::AnimalKey>{}(*creature)
											: std::hash<ecs::PlaceKey>{}(std::get<ecs::PlaceKey>(*goal.marked))
					);
				}
				const auto point = [](const world::WorldPoint& at) { return std::hash<world::WorldPoint>{}(at); };
				for (const world::WorldPoint& spot : goal.builderSpots) {
					stamp = combined(stamp, point(spot));
				}
				if (goal.strips != nullptr) {
					stamp = combined(stamp, goal.strips->version());
				}
			}
			if (!request.toolType.empty()) {
				stamp = combined(stamp, std::hash<std::string_view>{}(request.toolType));
				stamp = combined(stamp, request.ownToolOnly ? 1U : 0U);
			}
			// A thing given or taken back moves what the owner facts read, and a mark placed or taken off what `marked` does.
			// Whose a storage container is moves `below_destination`, and no row of what it holds.
			const bool readsOwner = std::ranges::any_of(rows, [](const FactRowPlan& row) {
				return row.fact == fact::kHasOwner || row.fact == fact::kOwnedBySelf || row.fact == fact::kBelowDestination;
			});
			stamp = combined(stamp, (readsOwner || !request.toolType.empty()) && world.world != nullptr ? world.world->revisionOf<ecs::Owner>() : 0U);
			requestStamp = combined(stamp, world.marks != nullptr ? world.marks->version() : 0U);
		}

		/// The record kept for this creature and query, made only for an evaluation that walks, its definition
		/// terms dropped when what they read has moved.
		void adoptRecord() {
			record = &evaluator.recordFor(request.creature, request.query.index, request.goal != nullptr ? request.goal->goalId : 0U);
			if (record->definitionStamp != definitionStamp) {
				record->definitions.clear();
				record->definitionStamp = definitionStamp;
			}
		}

		/// The definition-scoped fact `factIndex` of definition `definition`; a harvestable reads its yield's.
		[[nodiscard]] float definitionFact(uint16_t factIndex, uint32_t definition) const {
			const uint32_t yield = evaluator.registry.harvestYieldId(definition);
			const uint32_t subject = yield != 0 ? yield : definition;
			if (factIndex == fact::kQuality) {
				const assets::AssetDefinition* def = evaluator.registry.getDefinitionById(subject);
				if (def == nullptr || !def->itemProperties.has_value() || !def->itemProperties->edible.has_value()) {
					return 0.0F;
				}
				// Facts weigh on 0 to 1; the asset's quality is on the 0 to 100 scale designers write.
				return def->itemProperties->edible->quality / assets::kQualityHighest;
			}
			if (factIndex == fact::kColonyStock) {
				float stock = 0.0F;
				for (const KnownStorageContainer& container : world.storageContainers) {
					stock += container.item == subject && container.owner == ecs::kInvalidEntity ? static_cast<float>(container.quantity) : 0.0F;
				}
				return stock;
			}
			if (factIndex == fact::kComfort) {
				const assets::AssetDefinition* def = evaluator.registry.getDefinitionById(definition);
				return def != nullptr ? def->capabilities.sitComfort() : 0.0F;
			}
			return 0.0F;
		}

		const DefinitionTerms& termsOf(uint32_t definition) {
			const auto found = record->definitions.find(definition);
			if (found != record->definitions.end()) {
				return found->second;
			}
			DefinitionTerms terms;
			for (std::size_t index = 0; index < rows.size(); ++index) {
				const FactRowPlan& row = rows[index];
				if (kFactSpecs[row.fact].scope != FactScope::Definition) {
					continue;
				}
				const float value = definitionFact(row.fact, definition);
				if (row.kind == assets::FactRowKind::Weigh) {
					terms.score += evaluator.rowWeights[index] * value;
				} else if (row.kind == assets::FactRowKind::Exclude) {
					terms.excluded = terms.excluded || beyondLine(value, row);
				} else {
					terms.preferredBelow = terms.preferredBelow || beyondLine(value, row);
				}
			}
			return record->definitions.emplace(definition, terms).first->second;
		}

		/// What the request's gate (tool, carry room, storage container room) says of `definition`; asked every evaluation,
		/// never cached.
		[[nodiscard]] GateAnswer askGate(uint32_t definition) {
			const GateAnswer answer = request.gate.answerFor(definition);
			gated = gated || !answer.admits;
			return answer;
		}

		/// The walk to `candidate` by way of `through`, when it has one.
		static void walkThrough(QueryCandidate& candidate, const WayPoint* through) {
			if (through != nullptr) {
				candidate.wayMeters = through->meters;
				candidate.distance = through->meters + ecs::metersApart(through->position, candidate.position);
			}
		}

		/// Units the step wants of `item`: a meal's size at the item's nutrition, his pack's room for it, or the request's
		/// units.
		[[nodiscard]] uint32_t wantedOf(uint32_t item) const {
			const ClaimReading& reading = request.claims;
			if (reading.packOf != nullptr) {
				return ecs::pickupUnitsThatFit(*reading.packOf, evaluator.registry, item, ecs::carriedCargoMassKg(*reading.packOf, evaluator.registry));
			}
			if (!reading.mealShortfall.has_value()) {
				return reading.wanted;
			}
			return ecs::mealUnits(evaluator.registry, item, *reading.mealShortfall);
		}

		// --- Item facts ---

		[[nodiscard]] bool onShore(world::WorldPoint at) const {
			if (world.ground == nullptr) {
				return false;
			}
			const float within = evaluator.library.factTuning[fact::kOnShore];
			return onShoreAtDistance(
				world.ground->metersToWater(at.place(), static_cast<double>(within), world::globe::GroundScope::Simulation) * 1000.0, within
			);
		}

		/// How close the nearest remembered thing with `capability` is to `point`: 1 - d / r for the nearest at distance d
		/// within the tuned distance r, strictly, and 0 with none that near.
		[[nodiscard]] float nearness(assets::CapabilityType capability, uint16_t factIndex, world::WorldPoint point) {
			const float							radius = evaluator.library.factTuning[factIndex];
			const uint16_t						bit = capabilityBit(capability);
			std::vector<world::WorldCell>&		cells = evaluator.nearCells;
			world::WorldGrid::active().cellsNear(point, radius, ecs::kMemoryCellSize, cells);
			float nearest = radius;
			for (const uint32_t definition : memory.definitionsWith(capability)) {
				const ecs::RememberedOfDefinition& remembered = *memory.rememberedOfDefinition(definition);
				for (const world::WorldCell& at : cells) {
					const ecs::MemoryCell* cell = remembered.cellAt(at);
					if (cell == nullptr) {
						continue;
					}
					for (const ecs::PlaceKey& key : cell->keys) {
						const ecs::KnownWorldEntity& known = *memory.getWorldEntity(key);
						if ((known.capabilityMask & bit) != 0) {
							nearest = std::min(nearest, ecs::metersApart(point, known.position));
						}
					}
				}
			}
			return 1.0F - (nearest / radius);
		}

		/// What cutting a thing of `definition` gives and takes, as nobody has to be asked: its mean pool and mean cut. A
		/// colonist knows what a plant of its kind holds, not what is left on this one.
		[[nodiscard]] SupplySource cutSource(uint32_t definition) const {
			const assets::AssetDefinition* def = evaluator.registry.getDefinitionById(definition);
			if (def == nullptr || !def->capabilities.harvestable.has_value()) {
				return {.takeSeconds = request.supply->takeSeconds};
			}
			const assets::HarvestableCapability& harvestable = *def->capabilities.harvestable;
			const auto mean = [](uint32_t least, uint32_t most) { return std::max(0.5F * static_cast<float>(least + most), 0.5F); };
			const float aCut = mean(harvestable.amountMin, harvestable.amountMax);
			const bool	pool = harvestable.totalResourceMin > 0 && harvestable.totalResourceMax > 0;
			return {
				.holds = pool ? mean(harvestable.totalResourceMin, harvestable.totalResourceMax) : aCut,
				.perTake = aCut,
				.takeSeconds = harvestable.durability / request.supply->cutRate,
				.harvested = false,
			};
		}

		/// Of `wanted`, what one pickup of a loose thing of `definition` lifts when nobody has counted it; all of it for a
		/// thing with no carryable, which the take sets no limit on.
		[[nodiscard]] uint32_t uncountedUnits(uint32_t definition, uint32_t wanted) const {
			const assets::AssetDefinition* def = evaluator.registry.getDefinitionById(definition);
			return def != nullptr && def->capabilities.carryable.has_value() ? std::min(wanted, std::max(def->capabilities.carryable->quantity, 1U))
																			  : wanted;
		}

		/// The trip for `candidate` as request.supply makes it. The walk to the source is worked out here alone.
		[[nodiscard]] SupplyTrip tripTo(const QueryCandidate& candidate) const {
			const SupplyReading& supply = *request.supply;
			if (const ecs::OpenStrip* strip = stripOf(candidate)) {
				return tripToStrip(*strip, candidate.distance);
			}
			const auto			 walk = [&](world::WorldPoint from, world::WorldPoint to) {
				return ecs::metersApart(from, to) * supply.secondsPerMeter;
			};
			const auto wanted = static_cast<float>(std::max(supply.wanted, 1U));
			const bool harvested = candidate.kind() == CandidateKind::StorageContainer || isPile(candidate);
			SupplyTrip trip{
				.source = harvested ? SupplySource{.takeSeconds = supply.takeSeconds} : cutSource(candidate.defNameId),
				.walkToToolSeconds = candidate.wayMeters * supply.secondsPerMeter,
				.walkToSourceSeconds = (candidate.distance - candidate.wayMeters) * supply.secondsPerMeter,
				.wanted = wanted,
				.harvestedLean = supply.harvestedLean,
				.mostAddedSeconds = supply.mostAddedSeconds,
			};
			// With nothing left of it for him it is only shown, at what it would cost were the holder not there.
			if (harvested) {
				const uint32_t gives = candidate.claimQuantity > 0 ? candidate.claimQuantity : std::min(candidate.wanted, candidate.unclaimedById);
				trip.source.holds = static_cast<float>(std::max(gives, 1U));
			}
			if (!harvested && world.cutWork != nullptr && candidate.thing() != nullptr) {
				trip.source.secondsDone = world.cutWork->doneOn(*candidate.thing()) / supply.cutRate;
			}
			if (request.goal != nullptr) {
				trip.walkInSeconds = walk(candidate.position, request.goal->destinationPosition);
				trip.straightInSeconds = supply.carriesSome ? walk(request.position, request.goal->destinationPosition) : 0.0F;
			}
			return trip;
		}

		/// What a strip gives is ground worked, and nothing is walked in from it. A square metre takes as long on one strip as
		/// on another, so its work would add the same to every trip and is left out.
		[[nodiscard]] SupplyTrip tripToStrip(const ecs::OpenStrip& strip, float meters) const {
			return {
				.source = {.holds = strip.squareMeters, .harvested = false},
				.walkToSourceSeconds = meters * request.supply->secondsPerMeter,
				.wanted = static_cast<float>(std::max(request.supply->wanted, 1U)),
			};
		}

		/// The open strip a candidate is; none for any other kind.
		[[nodiscard]] const ecs::OpenStrip* stripOf(const QueryCandidate& candidate) const {
			const auto* key = std::get_if<fields::StripKey>(&candidate.identity);
			if (key == nullptr) {
				return nullptr;
			}
			return consideredStrip != nullptr && consideredStrip->key == *key ? consideredStrip : openStrip(*key);
		}

		[[nodiscard]] const ecs::OpenStrip* openStrip(const fields::StripKey& key) const {
			if (stripAtWork.has_value() && stripAtWork->key == key) {
				return &*stripAtWork;
			}
			return request.goal != nullptr && request.goal->strips != nullptr ? request.goal->strips->find(key) : nullptr;
		}

		[[nodiscard]] float itemFact(uint16_t factIndex, const QueryCandidate& candidate) {
			if (factIndex == fact::kDistance) {
				return candidate.distance;
			}
			if (factIndex == fact::kHeld) {
				return candidate.held;
			}
			if (factIndex == fact::kDestinationDistance) {
				return request.goal != nullptr ? ecs::metersApart(request.goal->destinationPosition, candidate.position) : 0.0F;
			}
			if (factIndex == fact::kIdlePlaceDistance) {
				// The place he idles about moves with no stamp a wait keeps.
				waitable = false;
				const std::optional<ecs::IdlePlace>& idle = memory.lastPlaces.idle;
				return idle.has_value() ? ecs::metersApart(idle->position, candidate.position) : 0.0F;
			}
			if (factIndex == fact::kTripSeconds) {
				return request.supply.has_value() ? tripCostSeconds(tripTo(candidate)) : 0.0F;
			}
			if (factIndex == fact::kStorageDistance) {
				const ecs::OpenStrip* strip = stripOf(candidate);
				return strip != nullptr ? strip->storageMeters : 0.0F;
			}
			if (factIndex == fact::kPastRipe) {
				const ecs::OpenStrip* strip = stripOf(candidate);
				return strip != nullptr && strip->isPastRipe ? 1.0F : 0.0F;
			}
			if (factIndex == fact::kMarked) {
				return candidate.thing() != nullptr && world.marks != nullptr && world.marks->marked(*candidate.thing()) ? 1.0F : 0.0F;
			}
			if (isPlaceFact(factIndex) && candidate.kind() != CandidateKind::Place) {
				return 0.0F;
			}
			if (factIndex == fact::kOnShore) {
				return onShore(candidate.position) ? 1.0F : 0.0F;
			}
			if (factIndex == fact::kOnBlueprint) {
				// What is planned is stamped nowhere.
				waitable = false;
				const float within = evaluator.library.factTuning[factIndex];
				return construction::PlannedGround(world.construction, world.placedItems, candidate.position, within).metersFrom(candidate.position) < within
						   ? 1.0F
						   : 0.0F;
			}
			if (factIndex == fact::kWasteNearby) {
				return nearness(assets::CapabilityType::Waste, factIndex, candidate.position);
			}
			if (factIndex == fact::kFoodNearby) {
				return nearness(assets::CapabilityType::Edible, factIndex, candidate.position);
			}
			if (factIndex == fact::kIsPlace) {
				return 1.0F;
			}
			if (factIndex == fact::kSleepQuality) {
				if (candidate.kind() == CandidateKind::Place) {
					return evaluator.library.factTuning[factIndex];
				}
				const ecs::KnownWorldEntity*   known = candidate.thing() != nullptr ? memory.getWorldEntity(*candidate.thing()) : nullptr;
				const assets::AssetDefinition* def = known != nullptr ? evaluator.registry.getDefinitionById(known->defNameId) : nullptr;
				return def != nullptr ? def->capabilities.sleepQuality() : 0.0F;
			}
			if (factIndex == fact::kBelowDestination) {
				const KnownStorageContainer* container = storageContainerOf(candidate);
				// Goods in storage are for use, so anything that is no storage container takes from one of any priority. The
				// destination's rank may stand above its own priority, and it is no source for itself.
				if (container == nullptr || request.goal == nullptr || container->storageContainer == request.goal->destination) {
					return 0.0F;
				}
				const QueryGoal& goal = *request.goal;
				if (!goal.destinationRank.has_value()) {
					return 1.0F;
				}
				const bool below = world.world != nullptr
									   ? ecs::mayPull(
											 *world.world, evaluator.registry, container->storageContainer, container->priority, goal.destination,
											 *goal.destinationRank, container->item
										 )
									   : container->priority < *goal.destinationRank;
				return below ? 1.0F : 0.0F;
			}
			if (factIndex == fact::kHasOwner || factIndex == fact::kOwnedBySelf) {
				const ecs::EntityID owner = ownerOf(candidate);
				return owner != ecs::kInvalidEntity && (factIndex == fact::kHasOwner || owner == request.creature) ? 1.0F : 0.0F;
			}
			if (factIndex == fact::kMoodSource) {
				return moodSource(candidate);
			}
			if (factIndex == fact::kHumanMood) {
				return humanMood(candidate).value_or(0.0F);
			}
			if (factIndex == fact::kSleeping) {
				const ecs::Action* action = candidate.kind() == CandidateKind::Mover && world.world != nullptr
												? world.world->getComponent<ecs::Action>(candidate.entity())
												: nullptr;
				return action != nullptr && action->asleep() ? 1.0F : 0.0F;
			}
			if (factIndex == fact::kWentTo || factIndex == fact::kLatestTarget || factIndex == fact::kGaveUpOn) {
				const ecs::LowMoodEpisode* episode = candidate.kind() == CandidateKind::Mover && world.world != nullptr
														 ? world.world->getComponent<ecs::LowMoodEpisode>(request.creature)
														 : nullptr;
				if (episode == nullptr || episode->bursts == 0) {
					return 0.0F;
				}
				if (factIndex == fact::kWentTo) {
					return static_cast<float>(episode->visitsTo(candidate.entity()));
				}
				const bool holds = factIndex == fact::kLatestTarget ? episode->latestVisited == candidate.entity()
																	: episode->gaveUpOnColonist(candidate.entity());
				return holds ? 1.0F : 0.0F;
			}
			return 0.0F;
		}

		[[nodiscard]] bool canHaveOwner(uint32_t definition) const {
			return ecs::canHaveOwner(evaluator.registry.getDefinitionById(definition));
		}

		[[nodiscard]] ecs::ItemsClaimed claimedByOthers() const { return {.index = world.claims, .self = request.claims.self}; }

		/// Whose own things the request may take beside shared ones; kInvalidEntity for shared ones alone. A tool is for the
		/// creature himself, whatever the work it is for.
		[[nodiscard]] ecs::EntityID taker() const { return request.sharedOnly && request.toolType.empty() ? ecs::kInvalidEntity : request.creature; }

		/// The pile a remembered carryable thing is, as the creature may take it: his own before a shared one, then one another
		/// has claimed by its id, or somebody else's when nothing there is his to take. kInvalidEntity when none stands there.
		[[nodiscard]] ecs::EntityID pileOf(const QueryCandidate& candidate) const {
			if (candidate.kind() != CandidateKind::Thing || world.piles == nullptr || world.world == nullptr) {
				return ecs::kInvalidEntity;
			}
			for (const ecs::ItemsClaimed& claimed : {claimedByOthers(), ecs::ItemsClaimed{}}) {
				const ecs::EntityID pile = world.piles->find(*world.world, candidate.item, candidate.position, taker(), claimed);
				if (pile != ecs::kInvalidEntity) {
					return pile;
				}
			}
			return world.piles->any(*world.world, candidate.item, candidate.position);
		}

		/// Whose the item at a pile or in a storage container's row is, or a placed thing; kInvalidEntity when it is shared.
		[[nodiscard]] ecs::EntityID ownerOf(const QueryCandidate& candidate) const {
			if (const KnownStorageContainer* container = storageContainerOf(candidate)) {
				return container->owner;
			}
			if (candidate.kind() != CandidateKind::Thing || world.world == nullptr || !canHaveOwner(candidate.defNameId)) {
				return ecs::kInvalidEntity;
			}
			if (isPile(candidate)) {
				const ecs::EntityID pile = pileOf(candidate);
				return pile != ecs::kInvalidEntity ? ecs::ownerOf(*world.world, pile) : ecs::kInvalidEntity;
			}
			const ecs::PlacedItemIndex::Entry* placed = world.placedItems != nullptr ? world.placedItems->installedAt(candidate.position) : nullptr;
			return placed != nullptr ? ecs::ownerOf(*world.world, placed->entity) : ecs::kInvalidEntity;
		}

		/// A human candidate's mood over its 100 points; none for any other candidate, or one with no mood.
		[[nodiscard]] std::optional<float> humanMood(const QueryCandidate& candidate) const {
			const ecs::Mood* mood = candidate.kind() == CandidateKind::Mover && world.world != nullptr
										? world.world->getComponent<ecs::Mood>(candidate.entity())
										: nullptr;
			return mood != nullptr ? std::optional<float>(mood->value / 100.0F) : std::nullopt;
		}

		/// How much of what the creature feels is about a human candidate, and which way: the held mood effects of thoughts
		/// whose subject is that human, signed, over the sizes of every held mood effect. A source of a feeling, not blame
		/// for it, so a lift reads above 0 as a slight reads below.
		[[nodiscard]] float moodSource(const QueryCandidate& candidate) const {
			if (candidate.kind() != CandidateKind::Mover || world.world == nullptr) {
				return 0.0F;
			}
			const ecs::Thoughts* thoughts = world.world->getComponent<ecs::Thoughts>(request.creature);
			if (thoughts == nullptr) {
				return 0.0F;
			}
			float aboutThem = 0.0F;
			float everything = 0.0F;
			ecs::forEachHeldThought(*thoughts, [&](const ecs::Thought& thought) {
				const float amount = ecs::heldMoodAmount(thought);
				everything += std::abs(amount);
				const bool aboutHuman =
					thought.subject.kind == ecs::ThoughtSubjectKind::Colonist || thought.subject.kind == ecs::ThoughtSubjectKind::Entity;
				if (aboutHuman && thought.subject.entity == candidate.entity()) {
					aboutThem += amount;
				}
			});
			return everything > 0.0F ? aboutThem / everything : 0.0F;
		}

		[[nodiscard]] const KnownStorageContainer* storageContainerOf(const QueryCandidate& candidate) const {
			if (candidate.kind() != CandidateKind::StorageContainer) {
				return nullptr;
			}
			const auto isOf = [&candidate](const KnownStorageContainer& container) {
				return container.storageContainer == candidate.entity() && container.item == candidate.item &&
					   container.uniqueItem == candidate.uniqueItem;
			};
			if (consideredStorage != nullptr && isOf(*consideredStorage)) {
				return consideredStorage;
			}
			for (const std::span<const KnownStorageContainer> rows : {world.storageContainers, ownPack(), givenTools()}) {
				if (const auto row = std::ranges::find_if(rows, isOf); row != rows.end()) {
					return &*row;
				}
			}
			return nullptr;
		}

		/// Whether `candidate` is his own tool when a shared one is asked for, or the other way round (ownToolOnly). What is in
		/// his laid-by pack he has already.
		[[nodiscard]] bool otherwiseOwned(const QueryCandidate& candidate) {
			if (request.toolType.empty()) {
				return false;
			}
			const auto* place = std::get_if<ecs::PlaceKey>(&candidate.identity);
			const bool	his = ownerOf(candidate) == request.creature ||
							 (candidate.kind() == CandidateKind::Thing && place != nullptr && world.world != nullptr &&
							  ecs::looksForOwnToolAt(*world.world, world.piles, request.creature, memory, *place));
			if (his == request.ownToolOnly) {
				return false;
			}
			if (const KnownStorageContainer* container = storageContainerOf(candidate)) {
				return std::ranges::none_of(ownPack(), [container](const KnownStorageContainer& row) { return &row == container; });
			}
			// What lies at a remembered pile now moves no stamp.
			waitable = false;
			return true;
		}

		/// The rows of the creature's laid-by pack this request may take from: their own tools are theirs to work with, but
		/// nothing else in it is the colony's.
		[[nodiscard]] std::span<const KnownStorageContainer> ownPack() const {
			return taker() != ecs::kInvalidEntity ? world.ownPack : std::span<const KnownStorageContainer>{};
		}

		[[nodiscard]] std::span<const KnownStorageContainer> givenTools() const {
			return request.ownToolOnly ? world.givenTools : std::span<const KnownStorageContainer>{};
		}

		/// Each row a `<from container>` row reads.
		template <typename Visit>
		void eachStorageContainer(const Visit& visit) const {
			std::ranges::for_each(world.storageContainers, visit);
			std::ranges::for_each(ownPack(), visit);
			std::ranges::for_each(givenTools(), visit);
		}

		// --- Pass-overs ---

		[[nodiscard]] bool joined(world::WorldPoint point) const {
			if (world.navigation == nullptr) {
				return true;
			}
			return hisLabel != geometry::nav::kNoComponent && world.navigation->componentAt(point) == hisLabel;
		}

		/// Where a route to `target` ends when the creature is joined to it (ecs::routeEndAt): the stand point beside
		/// it, the target itself on ground his disc fits. With no mesh nothing is known unreachable.
		[[nodiscard]] std::optional<world::WorldPoint> routeEnd(world::WorldPoint target) const {
			if (!haveMesh) {
				return target;
			}
			if (world.routeEnds == nullptr) {
				return askRouteEnd(target);
			}
			for (const auto& [asked, end] : *world.routeEnds) {
				if (asked == target) {
					return end;
				}
			}
			const std::optional<world::WorldPoint> end = askRouteEnd(target);
			world.routeEnds->emplace_back(target, end);
			return end;
		}

		[[nodiscard]] std::optional<world::WorldPoint> askRouteEnd(world::WorldPoint target) const {
			// An item used from its use areas is reached at its stand point on his own component (rotatable-placed-items 12).
			const ecs::PlacedItemIndex::Entry* item = world.placedItems != nullptr ? world.placedItems->installedAt(target) : nullptr;
			const ecs::PlacedItemIndex::Entry* usedItem = item != nullptr && !item->world.useAreas.empty() ? item : nullptr;
			return ecs::routeEndAt(*world.navigation, usedItem, request.position, hisLabel, request.agentRadius, target);
		}

		/// A thing's or a storage container's verdict is under its place key, a creature's under its own, anything else's under
		/// its point's. With no identity it is a point he would stand at himself, so past his ground is no way to it either.
		[[nodiscard]] bool knowsNoWay(const ecs::TargetIdentity& identity, world::WorldPoint target) const {
			if (!haveMesh || request.reach == nullptr) {
				return false;
			}
			return ecs::knowsNoWayTo(*request.reach, world.navigation, ecs::verdictKeyOf(identity, target)) ||
				   (std::holds_alternative<std::monostate>(identity) && request.reach->isPastHisGround(target));
		}

		[[nodiscard]] bool knowsNoWayToEnd(const ecs::OpenStrip& strip, world::WorldPoint end) const {
			return knowsNoWay({}, end) || (request.reach != nullptr && request.reach->hasNoWayToEnd(strip.key.field, end));
		}

		[[nodiscard]] bool takes(const ecs::ClaimHolder& holder, bool food) const {
			return queries::takes(request.claims, holder, food, world.world);
		}

		/// A remembered thing is a loose pile when it was remembered as carryable, whichever row found it.
		[[nodiscard]] bool isPile(const QueryCandidate& candidate) const {
			const ecs::PlaceKey* thing = candidate.thing();
			if (thing == nullptr) {
				return false;
			}
			const ecs::KnownWorldEntity* known = memory.getWorldEntity(*thing);
			return known != nullptr && (known->capabilityMask & capabilityBit(assets::CapabilityType::Carryable)) != 0;
		}

		/// Reads the claims on `candidate`: whether it is held, what a pile or a storage container has left, the claim it would
		/// take, and the holder that takes it from this creature when the step names the claim that fits it.
		[[nodiscard]] PassOverReason readClaims(QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) {
			const ClaimReading&	   reading = request.claims;
			const ecs::ClaimIndex* claims = world.claims;
			candidate.wanted = wantedOf(candidate.item);
			candidate.left = candidate.wanted;
			candidate.claimQuantity = 1;
			if (candidate.kind() == CandidateKind::Place) {
				return PassOverReason::None;
			}
			if (candidate.kind() == CandidateKind::Spot) {
				const ecs::SpotIndex* spot = std::get_if<ecs::SpotIndex>(&candidate.identity);
				if (candidate.claimKind != assets::ClaimKind::Slot || spot == nullptr) {
					return PassOverReason::None;
				}
				const auto slotHolder = claims != nullptr
											? claims->slotHolder(*candidate.claimTarget, static_cast<uint16_t>(spot->value), reading.self)
											: std::nullopt;
				candidate.held = slotHolder.has_value() ? 1.0F : 0.0F;
				if (slotHolder.has_value() && namesClaim(reading.kinds, assets::ClaimKind::Slot)) {
					holder = slotHolder;
					return PassOverReason::Claimed;
				}
				return PassOverReason::None;
			}
			if (candidate.kind() == CandidateKind::StorageContainer || isPile(candidate)) {
				candidate.claimKind = assets::ClaimKind::SourceQuantity;
				candidate.claimTarget = candidate.thing() != nullptr ? ecs::ClaimTarget::worldKey(*candidate.thing())
																	 : ecs::ClaimTarget::entity(candidate.entity());
				std::optional<uint32_t>			live;
				std::optional<ecs::ClaimHolder> byId;		 // of a shared item there, claimed as itself
				uint32_t						claimedById = 0; // units
				if (const KnownStorageContainer* container = storageContainerOf(candidate)) {
					live = container->quantity;
					if (candidate.uniqueItem == ecs::kInvalidEntity) {
						claimedById = unitsClaimedById(candidate, byId);
					}
				} else if (const ecs::EntityID pile = pileOf(candidate); pile != ecs::kInvalidEntity) {
					const auto* stack = world.world->getComponent<ecs::ResourceStack>(pile);
					liveCountRead = true;
					candidate.uniqueItem = ecs::ownerOf(*world.world, pile) != ecs::kInvalidEntity ? stack->uniqueItem : ecs::kInvalidEntity;
					byId = claimedByOthers().holderOf(stack->uniqueItem);
					live = stack->quantity;
					claimedById = byId.has_value() ? stack->quantity : 0U;
				}
				if (candidate.uniqueItem != ecs::kInvalidEntity) {
					return readOwned(candidate, holder);
				}
				if (byId.has_value() && *live > 0 && claimedById >= *live) {
					candidate.held = 1.0F;
					if (reading.kinds != 0) {
						holder = byId;
						return PassOverReason::Claimed;
					}
					return PassOverReason::None;
				}
				if (live.has_value()) {
					*live -= claimedById;
				}
				ecs::ClaimIndex::SourceShare taken;
				uint32_t					 claimed = 0;
				if (claims != nullptr) {
					const bool food = isFood(evaluator.registry, candidate.defNameId, candidate.item);
					taken = claims->sourceClaimedWhere(
						*candidate.claimTarget, candidate.item, reading.self, [this, food](const ecs::ClaimHolder& each) {
						return takes(each, food);
					});
					claimed = claims->sourceClaimed(*candidate.claimTarget, candidate.item, reading.self);
					// Toward another storage container a pull leaves the minimums, which others' takes of the category's other items,
					// and of somebody's own by its id, use up as well as the takes of this one by name. With nothing left for that,
					// the source is claimed and not exhausted, so a wait on it is asked again once they let go.
					if (world.world != nullptr && storageContainerOf(candidate) != nullptr && request.goal != nullptr &&
						request.goal->destinationRank.has_value() && ecs::ownerOf(*world.world, candidate.entity()) == ecs::kInvalidEntity) {
						const uint32_t		free = *live > taken.quantity ? *live - taken.quantity : 0U;
						const ecs::HeldBack others = ecs::heldBackByOthers(
							*world.world, evaluator.registry, *claims, candidate.entity(), candidate.item, free, taken.quantity, reading.self,
							&evaluator.totalsOf(candidate.entity(), world.storageContainersStamp)
						);
						taken.quantity += others.units;
						claimed += others.units;
						if (others.units > 0 && !taken.holder.has_value()) {
							taken.holder = others.holder;
						}
					}
				}
				// Claiming more of an uncounted thing than one pickup lifts would tell the others more is on its way than is.
				const uint32_t				  wanted = live.has_value() ? candidate.wanted : uncountedUnits(candidate.defNameId, candidate.wanted);
				candidate.unclaimedById = live.value_or(wanted);
				const ecs::SourceAvailability availability = ecs::sourceAvailability(live, taken.quantity, claimed, wanted);
				candidate.left = availability.left;
				candidate.held = availability.held ? 1.0F : 0.0F;
				candidate.claimQuantity = std::min(candidate.wanted, candidate.left);
				if (live.has_value() && *live == 0) {
					return PassOverReason::Exhausted;
				}
				if (candidate.left == 0 && namesClaim(reading.kinds, assets::ClaimKind::SourceQuantity)) {
					holder = taken.holder;
					return taken.holder.has_value() ? PassOverReason::Claimed : PassOverReason::Exhausted;
				}
				return PassOverReason::None;
			}
			candidate.claimKind = assets::ClaimKind::Use;
			// A thing cut for a meal carries the meal, which its take makes room for.
			if (reading.mealShortfall.has_value()) {
				candidate.claimQuantity = candidate.wanted;
			}
			// A mover's was named as it was found (moverCandidate).
			if (const auto* strip = std::get_if<fields::StripKey>(&candidate.identity)) {
				candidate.claimTarget = ecs::ClaimTarget::strip(*strip);
			} else if (candidate.kind() != CandidateKind::Mover) {
				candidate.claimTarget = candidate.thing() != nullptr ? ecs::ClaimTarget::worldKey(*candidate.thing())
																	 : ecs::ClaimTarget::entity(candidate.entity());
			}
			// A placed thing (a bed) is its owner's to use, whatever he is at; a step that uses nothing may still be about it.
			if (namesClaim(reading.kinds, assets::ClaimKind::Use)) {
				const ecs::EntityID owner = ownerOf(candidate);
				if (owner != ecs::kInvalidEntity && owner != request.creature) {
					return PassOverReason::Owned;
				}
			}
			if (claims == nullptr) {
				return PassOverReason::None;
			}
			const std::optional<ecs::ClaimHolder> anyHolder = claims->useHolder(*candidate.claimTarget, reading.self);
			// Only food, and anything read from a rung that bumps, is read by holder; any other holder of anything else takes it.
			const bool food = reading.needs != 0 && isFood(evaluator.registry, candidate.defNameId, candidate.item);
			const std::optional<ecs::ClaimHolder> taker =
				!food && !reading.bumps ? anyHolder
					: claims->useHolderWhere(*candidate.claimTarget, reading.self, [this, food](const ecs::ClaimHolder& each) {
											  return takes(each, food);
										  });
			if (taker.has_value() && namesClaim(reading.kinds, assets::ClaimKind::Use)) {
				holder = taker;
				return PassOverReason::Claimed;
			}
			candidate.held = anyHolder.has_value() ? 1.0F : 0.0F;
			return PassOverReason::None;
		}

		/// How many shared units of a storage container's row are claimed by their ids, and by whom.
		[[nodiscard]] uint32_t unitsClaimedById(const QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) const {
			const assets::AssetDefinition* definition = evaluator.registry.getDefinitionById(candidate.item);
			const auto* store = world.world != nullptr && world.claims != nullptr && definition != nullptr && definition->isUniqueItem()
									? ecs::goodsAt(*world.world, candidate.entity())
									: nullptr;
			uint32_t	units = 0;
			if (store == nullptr) {
				return units;
			}
			for (const ecs::ItemStack& stack : store->items) {
				if (stack.defName != definition->defName || !ecs::mayTake(*world.world, ecs::kInvalidEntity, stack.uniqueItem)) {
					continue;
				}
				if (const std::optional<ecs::ClaimHolder> found = claimedByOthers().holderOf(stack.uniqueItem)) {
					holder = found;
					++units;
				}
			}
			return units;
		}

		/// An item somebody owns is only its owner's to take (or a cleared region's to set aside), whole and by its id, so its claim is on the item and not on a
		/// share of what the pile or the storage container holds.
		[[nodiscard]] PassOverReason readOwned(QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) const {
			candidate.claimKind = assets::ClaimKind::Use;
			candidate.claimTarget = ecs::ClaimTarget::entity(candidate.uniqueItem);
			candidate.wanted = 1;
			candidate.left = 1;
			if (world.world == nullptr || (!candidate.cleared && !ecs::mayTake(*world.world, taker(), candidate.uniqueItem))) {
				return PassOverReason::Owned;
			}
			holder = world.claims != nullptr ? world.claims->useHolder(*candidate.claimTarget, request.claims.self) : std::nullopt;
			candidate.held = holder.has_value() ? 1.0F : 0.0F;
			return holder.has_value() && request.claims.kinds != 0 ? PassOverReason::Claimed : PassOverReason::None;
		}

		[[nodiscard]] const SourcePlan& sourceOf(const QueryCandidate& candidate) const {
			for (const SourcePlan& source : plan.sources) {
				if (source.row == candidate.sourceRow) {
					return source;
				}
			}
			return plan.sources.front();
		}

		/// The stand points of the goals' spots and sides, which a request asking them on a mesh must be given.
		[[nodiscard]] BuilderStands& standsOf() const {
			if (world.builderStands == nullptr) {
				LOG_ERROR(Engine, "[Queries] A goal's spots were asked on a mesh with no BuilderStands to keep their stand points");
				std::abort();
			}
			return *world.builderStands;
		}

		/// A place a goal is worked from: a builder spot another holds is passed over before anything is asked of it; one
		/// whose stand point (the mesh's, else the spot itself) does not serve it (construction::standServesBuilderSpot:
		/// within its share of the ground, and a lone spot's on or just off the floor) is passed over, and the stand point
		/// is where it is walked to. Where he does not stand already, it is tested there: a route verdict, then whether he
		/// is joined to it.
		[[nodiscard]] PassOverReason passOverSpot(QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) {
			const PassOverReason claimed = readClaims(candidate, holder);
			if (claimed != PassOverReason::None) {
				return claimed;
			}
			const ecs::SpotIndex* numbered =
				candidate.claimKind == assets::ClaimKind::Slot ? std::get_if<ecs::SpotIndex>(&candidate.identity) : nullptr;
			if (numbered != nullptr) {
				const QueryGoal&			   goal = *request.goal;
				const std::size_t					   index = numbered->value;
				const std::optional<world::WorldPoint> stand = haveMesh ? standsOf().spot(goal, index, request.agentRadius, *world.navigation)
																		: std::optional(goal.builderSpots[index]);
				const float minimumSpacing = assets::ConstructionRegistry::Get().constraints().builderSpotMinSpacingMeters;
				if (!stand.has_value() || !construction::standServesBuilderSpot(
											  goal.builderSpots, index, *stand, goal.outline, minimumSpacing, goal.outlineHoles
										  )) {
					spotFreeButPassedOver = true;
					return PassOverReason::Unreachable;
				}
				candidate.position = *stand;
			}
			candidate.goal = candidate.position;
			if (candidate.position != request.position) {
				const PassOverReason reach = knowsNoWay({}, candidate.position)			 ? PassOverReason::Verdict
											 : !routeEnd(candidate.position).has_value() ? PassOverReason::Unreachable
																						 : PassOverReason::None;
				if (reach != PassOverReason::None) {
					spotFreeButPassedOver = spotFreeButPassedOver || numbered != nullptr;
					return reach;
				}
			}
			return PassOverReason::None;
		}

		/// A strip another holds is passed over before anything is asked of the ground. He goes to the end work begins at, or to
		/// the other when he has no way to that one.
		[[nodiscard]] PassOverReason passOverStrip(QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) {
			if (const PassOverReason claimed = readClaims(candidate, holder); claimed != PassOverReason::None) {
				return claimed;
			}
			const ecs::OpenStrip& strip = *stripOf(candidate);
			if (stripAtWork.has_value() && &strip == &*stripAtWork) {
				candidate.goal = request.position;
				return PassOverReason::None;
			}
			const std::array<world::WorldPoint, 2> ends{
				candidate.position, candidate.position == strip.firstEnd ? strip.lastEnd : strip.firstEnd
			};
			PassOverReason reason = PassOverReason::Verdict;
			for (const world::WorldPoint& end : ends) {
				if (end != request.position && knowsNoWayToEnd(strip, end)) {
					continue;
				}
				const std::optional<world::WorldPoint> stand = end == request.position ? std::optional(end) : routeEnd(end);
				if (!stand.has_value()) {
					reason = PassOverReason::Unreachable;
					continue;
				}
				candidate.position = end;
				candidate.goal = *stand;
				candidate.offset = world::offset(request.position, end);
				candidate.distance = ecs::metersApart(request.position, end);
				return PassOverReason::None;
			}
			return reason;
		}

		/// The pass-overs in order: no known way (ecs::knowsNoWayTo), a packaged storage container, not joined, regrowing (so the
		/// regrowing source shown is the nearest the creature can reach), and the claims.
		[[nodiscard]] PassOverReason passOver(QueryCandidate& candidate, std::optional<ecs::ClaimHolder>& holder) {
			if (candidate.kind() == CandidateKind::Spot) {
				return passOverSpot(candidate, holder);
			}
			if (candidate.kind() == CandidateKind::Strip) {
				return passOverStrip(candidate, holder);
			}
			if (candidate.kind() == CandidateKind::Place) {
				if (sourceOf(candidate).source != assets::CandidateSource::PlaceHere && knowsNoWay({}, candidate.position)) {
					return PassOverReason::Verdict;
				}
				candidate.goal = candidate.position;
				return readClaims(candidate, holder);
			}
			if (knowsNoWay(candidate.identity, candidate.position)) {
				return PassOverReason::Verdict;
			}
			if (const KnownStorageContainer* container = storageContainerOf(candidate); container != nullptr && container->packaged) {
				return PassOverReason::Packaged;
			}
			const std::optional<world::WorldPoint> end = routeEnd(candidate.position);
			if (!end.has_value()) {
				return PassOverReason::Unreachable;
			}
			candidate.goal = *end;
			// A thing a region clears is removed whatever it would give, so one regrowing is no less in the way.
			if (const ecs::PlaceKey* thing = candidate.thing();
				thing != nullptr && !candidate.cleared && world.regrowth != nullptr && *world.regrowth) {
				const ecs::KnownWorldEntity* known = memory.getWorldEntity(*thing);
				if ((known->capabilityMask & capabilityBit(assets::CapabilityType::Harvestable)) != 0) {
					if (const std::optional<double> readyAt = (*world.regrowth)(candidate.defNameId, candidate.position, world.now)) {
						firstReadyAt = std::min(firstReadyAt, *readyAt);
						return PassOverReason::Regrowing;
					}
				}
			}
			return readClaims(candidate, holder);
		}

		// --- Considering one candidate ---

		void keepIn(std::vector<QueryCandidate>& list, const QueryCandidate& candidate) const {
			const auto place = std::upper_bound(list.begin(), list.end(), candidate, ranksAhead);
			if (static_cast<std::size_t>(place - list.begin()) >= capacity) {
				return;
			}
			list.insert(place, candidate);
			if (list.size() > capacity) {
				list.pop_back();
			}
		}

		/// `claimedRows` asks the rows whose facts are known only once the claims on the candidate are read.
		[[nodiscard]] bool excludedBy(const QueryCandidate& candidate, bool claimedRows) {
			for (const FactRowPlan& row : rows) {
				const bool readsClaims = row.fact == fact::kHeld || row.fact == fact::kTripSeconds;
				if (row.kind == assets::FactRowKind::Exclude && kFactSpecs[row.fact].scope == FactScope::Item &&
					readsClaims == claimedRows && beyondLine(itemFact(row.fact, candidate), row)) {
					return true;
				}
			}
			return false;
		}

		/// Exclusions, pass-overs, the score, and the prefer class; a survivor joins its class's ranking. True
		/// when it survived.
		bool consider(QueryCandidate candidate, const DefinitionTerms* terms) {
			anyCandidate = true;
			if (counting) {
				directSurvivors += survives(candidate, terms) ? 1U : 0U;
				return false;
			}
			// The kept target was asked first, in this phase, as this kind of candidate: it is not asked again.
			if (keptConsidered.has_value() && !candidate.fallback && keptConsidered->matches(candidate)) {
				return false;
			}
			if (tooFar(candidate) || otherwiseOwned(candidate) || (!candidate.fallback && excludedBy(candidate, false))) {
				return false;
			}
			++visits;
			std::optional<ecs::ClaimHolder> holder;
			liveCountRead = false;
			const PassOverReason reason = passOver(candidate, holder);
			if (reason == PassOverReason::None && !candidate.fallback && excludedBy(candidate, true)) {
				// `held` and `trip_seconds` read the units wanted and a live count, which no stamp covers.
				waitable = false;
				return false;
			}
			if (request.supply.has_value()) {
				candidate.trip = tripTo(candidate);
			}
			float score = terms != nullptr ? terms->score : 0.0F;
			float apartFromDistance = score;
			bool  below = !candidate.fallback && terms != nullptr && terms->preferredBelow;
			for (std::size_t index = 0; index < rows.size(); ++index) {
				const FactRowPlan& row = rows[index];
				if (kFactSpecs[row.fact].scope != FactScope::Item) {
					continue;
				}
				if (row.kind == assets::FactRowKind::Weigh) {
					const float weighed = evaluator.rowWeights[index] * itemFact(row.fact, candidate);
					score += weighed;
					apartFromDistance += kFactSpecs[row.fact].measuresDistance ? 0.0F : weighed;
				} else if (row.kind == assets::FactRowKind::Prefer && !candidate.fallback && !below) {
					below = beyondLine(itemFact(row.fact, candidate), row);
				}
			}
			if (limitsAdded() && !candidate.fallback) {
				const bool kept = request.keepKey.has_value() && candidate.identity == ecs::TargetIdentity{*request.keepKey};
				below = below || !joinsLoad(*candidate.trip, kept ? request.supply->keptMarginSeconds : 0.0F) ||
						(isPile(candidate) && candidate.trip->source.holds > static_cast<float>(request.supply->mostLifted));
			}
			// The kept thing's margin, in the score this query gives a metre of the walk to it.
			if (request.keepMarginMeters > 0.0F && request.keepKey.has_value() &&
				candidate.identity == ecs::TargetIdentity{*request.keepKey} && candidate.kind() == CandidateKind::Thing &&
				!candidate.fallback) {
				float margin = request.keepMarginMeters * -distanceWeight;
				if (candidate.trip.has_value()) {
					const float nearer = tripCostSeconds(*candidate.trip, request.keepMarginMeters * request.supply->secondsPerMeter);
					margin += (tripCostSeconds(*candidate.trip) - nearer) * -tripWeight;
				}
				score += std::max(margin, 0.0F);
			}
			if (request.keepWorthSeconds > 0.0F && request.keepKey.has_value() && candidate.trip.has_value() &&
				candidate.identity == ecs::TargetIdentity{*request.keepKey} && candidate.kind() == CandidateKind::Thing &&
				!candidate.fallback) {
				score += std::max(request.keepWorthSeconds * -tripWeight, 0.0F);
			}
			if (candidate.trip.has_value() && tripWeight < 0.0F) {
				candidate.trip->favoredSeconds = apartFromDistance / -tripWeight;
			}
			candidate.score = score;
			candidate.apartFromDistance = apartFromDistance;
			candidate.preferClass = below ? 1 : 0;

			if (reason != PassOverReason::None) {
				notePassedOver(candidate, reason, holder);
				return false;
			}
			noteComingBack(candidate);
			if (request.refusal.asked() && request.refusal(candidate)) {
				noteRefused(candidate);
				return false;
			}
			keepIn(candidate.fallback ? evaluator.fallbackClass : below ? evaluator.lowerClass : evaluator.upperClass, candidate);
			return true;
		}

		/// No stamp covers what the asker goes by.
		void noteRefused(const QueryCandidate& candidate) {
			passedOverAny = true;
			waitable = false;
			if (!bestRefused.has_value() || ranksAhead(candidate, *bestRefused)) {
				bestRefused = candidate;
			}
		}

		void noteComingBack(const QueryCandidate& candidate) {
			if (!request.comingBack.asked()) {
				return;
			}
			const std::array<float, 2> costs = request.comingBack(candidate);
			for (std::size_t measure = 0; measure < costs.size(); ++measure) {
				if (float& least = cheapestBackCost[candidate.preferClass][measure]; costs[measure] < least) {
					least = costs[measure];
					cheapestBack[candidate.preferClass][measure] = candidate;
				}
			}
		}

		void notePassedOver(const QueryCandidate& candidate, PassOverReason reason, const std::optional<ecs::ClaimHolder>& holder) {
			passedOverAny = true;
			// What no stamp covers: where a mover is now, a pile's live count, and whose a placed thing is.
			waitable = waitable && candidate.kind() != CandidateKind::Mover && !(isPile(candidate) && liveCountRead) &&
					   !(candidate.kind() == CandidateKind::Thing && reason == PassOverReason::Owned);
			passedOverUnreachable = passedOverUnreachable || reason == PassOverReason::Unreachable;
			passedOverClaimed = passedOverClaimed || reason == PassOverReason::Claimed;
			if (!waitingOn.has_value() || tellingness(reason) > tellingness(waitingOnReason) ||
				(reason == waitingOnReason && ranksAhead(candidate, *waitingOn))) {
				waitingOn = candidate;
				waitingOnReason = reason;
			}
			// A goal's builder spots name the holder of the first of them held.
			const auto shownAhead = [&candidate](const QueryCandidate& shown) {
				return candidate.kind() == CandidateKind::Spot && shown.kind() == CandidateKind::Spot ? candidate.identity < shown.identity
																									  : ranksAhead(candidate, shown);
			};
			if (reason == PassOverReason::Claimed && (!bestClaimed.has_value() || shownAhead(*bestClaimed))) {
				bestClaimed = candidate;
				bestClaimedHolder = holder.has_value() ? holder->colonist : ecs::kInvalidEntity;
			}
		}

		// --- The kept target ---

		/// The target the creature is heading for is asked first, among the rows that are not fallback rows: a
		/// remembered thing when one of those rows takes it, else a storage container the colony knows under that key. It is
		/// taken alone when it survives in the upper prefer class, the best a candidate can reach; otherwise the
		/// walk goes on and passes it by, so it is asked once, and a kept target in the lower class is still the
		/// pick when nothing of the upper class survives (run()).
		bool considerKept() {
			if (considerKeptStrip()) {
				return true;
			}
			// The builder spot he holds, while the goal still has it, so a builder never hops.
			if (request.keepSpot.has_value() && request.goal != nullptr && *request.keepSpot < request.goal->builderSpots.size()) {
				for (const SourcePlan& source : plan.sources) {
					if (source.source == assets::CandidateSource::GoalSpots && !source.fallback) {
						waitable = false;
						consider(builderSpot(source, false, *request.keepSpot), nullptr);
						keptConsidered =
							KeptTarget{.kind = CandidateKind::Spot, .identity = ecs::SpotIndex{static_cast<uint32_t>(*request.keepSpot)}};
						return !evaluator.upperClass.empty();
					}
				}
			}
			if (!request.keepKey.has_value()) {
				return false;
			}
			const ecs::PlaceKey			 keepKey = *request.keepKey;
			const ecs::KnownWorldEntity* keptThing = memory.getWorldEntity(keepKey);
			for (const SourcePlan& source : plan.sources) {
				if (source.source == assets::CandidateSource::GoalMarked && !source.fallback && keptThing != nullptr &&
					request.goal != nullptr && request.goal->marked.has_value()) {
					if (*request.goal->marked == ecs::MarkTarget{keepKey}) {
						considerMarked(source, false);
					}
					keptConsidered = KeptTarget{.kind = CandidateKind::Thing, .identity = keepKey};
					return !evaluator.upperClass.empty();
				}
			}
			if (const ecs::KnownWorldEntity* known = keptThing) {
				collectSeeds(false);
				const auto seed = std::ranges::lower_bound(evaluator.seeds, known->defNameId, {}, &Seed::definition);
				const std::optional<std::size_t> row = seed != evaluator.seeds.end() && seed->definition == known->defNameId
														   ? rowAccepting(seed->rows, known->capabilityMask)
														   : std::nullopt;
				if (row.has_value()) {
					const DefinitionTerms& terms = termsOf(known->defNameId);
					if (const GateAnswer gate = terms.excluded ? GateAnswer(false) : askGate(known->defNameId); gate.admits) {
						QueryCandidate candidate = thingCandidate(*known, keepKey, *row, false);
						walkThrough(candidate, gate.through);
						consider(candidate, &terms);
					}
					keptConsidered = KeptTarget{.kind = CandidateKind::Thing, .identity = keepKey};
					return request.keepMarginMeters <= 0.0F && request.keepWorthSeconds <= 0.0F && !evaluator.upperClass.empty();
				}
			}
			// Every item the storage container lists is asked, and the rank order picks among them as a fresh walk would.
			bool storageContainerAsked = false;
			for (const SourcePlan& source : plan.sources) {
				if (source.source != assets::CandidateSource::StorageContainer || source.fallback) {
					continue;
				}
				eachStorageContainer([&](const KnownStorageContainer& container) {
					if (container.key == keepKey && storageContainerWanted(source, container)) {
						considerStorageContainer(source, container, false);
						storageContainerAsked = true;
					}
				});
			}
			if (storageContainerAsked) {
				keptConsidered = KeptTarget{.kind = CandidateKind::StorageContainer, .identity = keepKey};
			}
			return !evaluator.upperClass.empty();
		}

		/// The strip he holds, while it is open, so he never leaves it for a nearer one.
		bool considerKeptStrip() {
			if (!request.keepStrip.has_value()) {
				return false;
			}
			const ecs::OpenStrip* strip = openStrip(*request.keepStrip);
			const auto			  source = std::ranges::find_if(plan.sources, [](const SourcePlan& each) {
				   return each.source == assets::CandidateSource::GoalStrips && !each.fallback;
			});
			if (strip == nullptr || source == plan.sources.end()) {
				return false;
			}
			if (request.keepStripAt.has_value()) {
				stripAtWork = *strip;
				stripAtWork->firstEnd = *request.keepStripAt;
				stripAtWork->lastEnd = *request.keepStripAt;
				strip = &*stripAtWork;
			}
			consider(stripCandidate(*source, false, *strip), nullptr);
			keptConsidered = KeptTarget{.kind = CandidateKind::Strip, .identity = strip->key};
			return !evaluator.upperClass.empty();
		}

		// --- Horizons ---

		/// The score the K-th survivor of a class has, below which nothing new matters; -infinity until K are
		/// known.
		[[nodiscard]] float thresholdOf(const std::vector<QueryCandidate>& list) const {
			return list.size() >= capacity ? list[capacity - 1].score : -kInfinity;
		}

		/// The score an item of a definition with `definitelyBelow` would have to beat to matter.
		[[nodiscard]] float thresholdFor(bool fallbackPhase, bool definitelyBelow) const {
			if (fallbackPhase) {
				return thresholdOf(evaluator.fallbackClass);
			}
			const bool haveUpper = !evaluator.upperClass.empty();
			if (definitelyBelow) {
				return haveUpper ? kInfinity : thresholdOf(evaluator.lowerClass);
			}
			if (itemPreferRows && !haveUpper) {
				return -kInfinity;
			}
			return thresholdOf(evaluator.upperClass);
		}

		/// A source may add only so much to walking in the goods in hand (SupplyReading::mostAddedSeconds).
		[[nodiscard]] bool limitsAdded() const { return request.supply.has_value() && request.supply->mostAddedSeconds < kInfinity; }

		/// How long the walk to a source within that limit may be, the first `wayMeters` of it to a way point: past the straight
		/// way in, each metre beyond the way point is at least one back.
		[[nodiscard]] float reachOfAdded(float wayMeters) const {
			const float straightIn = request.goal != nullptr ? ecs::metersApart(request.position, request.goal->destinationPosition) : 0.0F;
			return wayMeters + straightIn + (0.5F * request.supply->mostAddedSeconds / request.supply->secondsPerMeter);
		}

		/// How far from the creature an item whose best score apart from distance is `bound`, falling by `meterWeight` a
		/// metre, could still beat `threshold`.
		[[nodiscard]] float horizon(float bound, float meterWeight, float threshold) const {
			if (threshold == kInfinity) {
				return -kInfinity;
			}
			float byScore = kInfinity;
			if (meterWeight < 0.0F && threshold != -kInfinity && bound != kInfinity) {
				// Trips are scored in the thousands of seconds, where a score's own rounding outgrows kHorizonSlackMeters.
				constexpr float kRounding = 4.0F * std::numeric_limits<float>::epsilon();
				byScore = (bound - threshold + (kRounding * (std::abs(bound) + std::abs(threshold)))) / -meterWeight;
			}
			return std::min(byScore, distanceAbove);
		}

		/// The same against what is found so far. With a limit on added walk, one farther off that scores better must not end the
		/// search for a source within it, and once one is found nothing past its reach matters.
		[[nodiscard]] float horizonFor(float bound, float meterWeight, float wayMeters, bool fallbackPhase, bool definitelyBelow) const {
			if (fallbackPhase || definitelyBelow || !limitsAdded()) {
				return horizon(bound, meterWeight, thresholdFor(fallbackPhase, definitelyBelow));
			}
			const float reach = std::min(reachOfAdded(wayMeters), distanceAbove);
			return evaluator.upperClass.empty() ? std::max(horizon(bound, meterWeight, thresholdOf(evaluator.lowerClass)), reach)
												: std::min(horizon(bound, meterWeight, thresholdOf(evaluator.upperClass)), reach);
		}

		[[nodiscard]] float seedHorizon(const Seed& seed, bool fallbackPhase) const {
			const float wayMeters = seed.through != nullptr ? seed.through->meters : 0.0F;
			return horizonFor(seed.bound, seed.meterWeight, wayMeters, fallbackPhase, !fallbackPhase && seed.terms->preferredBelow);
		}

		[[nodiscard]] bool isNeededFromAfar(const QueryCandidate& candidate) const {
			const ecs::PlaceKey* key = candidate.thing();
			return key != nullptr && (*key == request.setOutFor || std::ranges::binary_search(request.neededFromAfar, *key));
		}

		/// Whether `candidate` is a source past the request's reach, or off its ground. Which of them is past its reach depends on
		/// where he stands, so a wait is good for that spot alone; which are off its ground doesn't.
		[[nodiscard]] bool tooFar(const QueryCandidate& candidate) {
			const bool source = candidate.kind() == CandidateKind::Thing || candidate.kind() == CandidateKind::StorageContainer;
			const bool past = source && candidate.distance > request.withinMeters;
			pastReach = pastReach || past;
			return past || (source && request.sourcesNear.has_value() &&
							ecs::metersApart(request.sourcesNear->at, candidate.position) > request.sourcesNear->meters && !isNeededFromAfar(candidate));
		}

		// --- Candidates from memory ---

		/// The first of `rows` (bits by source index) whose requirement a thing remembered with `mask` meets.
		[[nodiscard]] std::optional<std::size_t> rowAccepting(uint32_t rows, uint16_t mask) const {
			for (uint32_t remaining = rows; remaining != 0; remaining &= remaining - 1) {
				const auto		  index = static_cast<std::size_t>(std::countr_zero(remaining));
				const SourcePlan& source = plan.sources[index];
				if (!source.required.has_value() || (mask & capabilityBit(*source.required)) != 0) {
					return index;
				}
			}
			return std::nullopt;
		}

		/// Whether `definition` is what `source` looks for: for a row asking for a tool, one of the request's type.
		[[nodiscard]] bool serves(const SourcePlan& source, uint32_t definition) const {
			return !source.asksForTool || (!request.toolType.empty() && evaluator.registry.getToolType(definition) == request.toolType);
		}

		void seedDefinition(uint32_t definition, std::size_t sourceIndex) {
			evaluator.seeds.push_back(Seed{.definition = definition, .rows = 1U << sourceIndex});
		}

		/// The remembered definitions the phase's memory rows name, one seed each with every row naming it,
		/// sorted by definition.
		void collectSeeds(bool fallbackPhase) {
			std::vector<Seed>& seeds = evaluator.seeds;
			seeds.clear();
			for (std::size_t index = 0; index < plan.sources.size(); ++index) {
				const SourcePlan& source = plan.sources[index];
				if (source.fallback != fallbackPhase) {
					continue;
				}
				switch (source.source) {
					case assets::CandidateSource::Capability:
					case assets::CandidateSource::Kind:
						if (source.mover == 0 && source.required.has_value()) {
							for (const uint32_t definition : memory.definitionsWith(*source.required)) {
								seedDefinition(definition, index);
							}
						}
						break;
					case assets::CandidateSource::Item:
					case assets::CandidateSource::Pile:
						if (source.itemIsGoal) {
							if (request.goal != nullptr) {
								seedDefinition(request.goal->item, index);
							}
						} else {
							for (const uint32_t definition : source.definitions) {
								if (serves(source, definition)) {
									seedDefinition(definition, index);
								}
							}
						}
						break;
					case assets::CandidateSource::Yields:
						if (source.itemIsGoal) {
							if (request.goal != nullptr) {
								for (const uint32_t definition : evaluator.registry.harvestablesYielding(request.goal->item)) {
									seedDefinition(definition, index);
								}
							}
						} else {
							for (const uint32_t definition : source.definitions) {
								seedDefinition(definition, index);
							}
						}
						break;
					default:
						break;
				}
			}
			std::ranges::sort(seeds, [](const Seed& first, const Seed& second) { return first.definition < second.definition; });
			std::size_t kept = 0;
			for (std::size_t index = 0; index < seeds.size(); ++index) {
				if (kept > 0 && seeds[kept - 1].definition == seeds[index].definition) {
					seeds[kept - 1].rows |= seeds[index].rows;
				} else {
					seeds[kept++] = seeds[index];
				}
			}
			seeds.resize(kept);
		}

		/// A remembered thing as a candidate. What it is a source of comes from how it was remembered, not from
		/// which row found it: a carryable thing is a pile of itself, a harvestable a source of its yield.
		[[nodiscard]] QueryCandidate
		thingCandidate(const ecs::KnownWorldEntity& known, ecs::PlaceKey key, std::size_t sourceIndex, bool fallbackPhase) const {
			QueryCandidate candidate{.identity = key, .sourceRow = plan.sources[sourceIndex].row, .fallback = fallbackPhase};
			candidate.defNameId = known.defNameId;
			if ((known.capabilityMask & capabilityBit(assets::CapabilityType::Carryable)) != 0) {
				candidate.item = known.defNameId;
			} else if ((known.capabilityMask & capabilityBit(assets::CapabilityType::Harvestable)) != 0) {
				candidate.item = evaluator.registry.harvestYieldId(known.defNameId);
			}
			candidate.position = known.position;
			candidate.goal = known.position;
			candidate.offset = world::offset(request.position, known.position);
			candidate.distance = ecs::metersApart(request.position, known.position);
			return candidate;
		}

		// --- The candidate memo ---

		[[nodiscard]] static bool cellFarther(const CellStep& first, const CellStep& second) {
			return first.distanceSquared > second.distanceSquared;
		}

		/// Nearest first, then by where it lies from the walk's origin, so that things as near as each other come in the same
		/// order wherever the world is, then by definition (one place, two definitions).
		[[nodiscard]] static bool thingNearer(const ThingStep& first, const ThingStep& second) {
			if (first.distanceSquared != second.distanceSquared) {
				return first.distanceSquared < second.distanceSquared;
			}
			if (first.offset.x != second.offset.x) {
				return first.offset.x < second.offset.x;
			}
			if (first.offset.y != second.offset.y) {
				return first.offset.y < second.offset.y;
			}
			return first.defNameId < second.defNameId;
		}

		[[nodiscard]] static bool thingFarther(const ThingStep& first, const ThingStep& second) { return thingNearer(second, first); }

		/// Nearest first; at one distance a cell opens before a thing is taken (a nearer thing may lie in it), then by
		/// where the thing lies from its walk's origin, then by definition.
		[[nodiscard]] static bool seedStepLater(const SeedStep& first, const SeedStep& second) {
			if (first.distanceSquared != second.distanceSquared) {
				return first.distanceSquared > second.distanceSquared;
			}
			if (first.ordered != second.ordered) {
				return first.ordered;
			}
			if (first.offset.x != second.offset.x) {
				return first.offset.x > second.offset.x;
			}
			if (first.offset.y != second.offset.y) {
				return first.offset.y > second.offset.y;
			}
			return first.definition > second.definition;
		}

		/// The memo, its walks begun afresh when another creature asks, from another place, or over other remembered
		/// things than they were made for: a walk's order follows where the creature stands and what it remembers alone.
		CandidateMemo& memoNow() {
			CandidateMemo& memo = evaluator.memo;
			if (memo.creature != request.creature || memo.memory != &memory || memo.memoryVersion != memory.worldEntityChanges.version() ||
				memo.position != request.position) {
				evaluator.clearWalks();
				memo.creature = request.creature;
				memo.memory = &memory;
				memo.memoryVersion = memory.worldEntityChanges.version();
				memo.position = request.position;
			}
			return memo;
		}

		/// The memo's walk of `definition` from `origin`, begun when no query of the decision has read it from there: every
		/// occupied cell queued when it has few, else the first circle round the origin.
		uint32_t walkOf(CandidateMemo& memo, uint32_t definition, const ecs::RememberedOfDefinition& remembered, world::WorldPoint origin) {
			auto found = std::ranges::lower_bound(memo.byDefinition, definition, {}, &std::pair<uint32_t, uint32_t>::first);
			for (; found != memo.byDefinition.end() && found->first == definition; ++found) {
				if (memo.walks[found->second].origin == origin) {
					return found->second;
				}
			}
			if (memo.used == memo.walks.size()) {
				memo.walks.emplace_back();
			}
			const auto index = static_cast<uint32_t>(memo.used++);
			memo.byDefinition.insert(found, {definition, index});
			DefinitionWalk& walk = memo.walks[index];
			walk.definition = definition;
			walk.origin = origin;
			walk.cells.clear();
			walk.opened.clear();
			walk.ordered.clear();
			walk.lookups = 0;
			walk.foundCount = 0;
			if (remembered.cells.size() <= kCellsOpenedAtOnce) {
				for (uint32_t cell = 0; cell < remembered.cells.size(); ++cell) {
					pushCell(walk, remembered, cell);
				}
				cellsTouched += static_cast<uint32_t>(remembered.cells.size());
			} else {
				walk.found.assign(remembered.cells.size(), false);
				walk.cells.push_back({.distanceSquared = 0.0F, .circleMeters = kFirstCircleMeters});
			}
#ifdef DEVELOPMENT_BUILD
			++evaluator.memoryWalks;
#endif
			return index;
		}

		/// Queue an occupied cell of the walk.
		void pushCell(DefinitionWalk& walk, const ecs::RememberedOfDefinition& remembered, uint32_t cell) {
			const float meters = world::WorldGrid::active().metersToCell(walk.origin, remembered.cells[cell].cell, ecs::kMemoryCellSize);
			walk.cells.push_back({.distanceSquared = meters * meters, .cell = cell});
			std::ranges::push_heap(walk.cells, cellFarther);
		}

		/// Open the walk's nearest cell: an occupied cell's things are queued to be ordered, a circle is looked in.
		void openNearestCell(DefinitionWalk& walk) {
			const ecs::RememberedOfDefinition& remembered = *memory.rememberedOfDefinition(walk.definition);
			std::ranges::pop_heap(walk.cells, cellFarther);
			const CellStep step = walk.cells.back();
			walk.cells.pop_back();
			if (step.circleMeters > 0.0F) {
				openCircle(walk, remembered, step);
				return;
			}
			for (const ecs::PlaceKey& key : remembered.cells[step.cell].keys) {
				const ecs::KnownWorldEntity& known = *memory.getWorldEntity(key);
				const float					 meters = ecs::metersApart(walk.origin, known.position);
				walk.opened.push_back(
					{.distanceSquared = meters * meters,
					 .key = key,
					 .offset = world::offset(walk.origin, known.position),
					 .defNameId = walk.definition,
					 .pile = (known.capabilityMask & capabilityBit(assets::CapabilityType::Carryable)) != 0}
				);
				std::ranges::push_heap(walk.opened, thingFarther);
			}
		}

		/// What seed `seedIndex` offers next: the next thing of its walk, ordered now when no cell left can hold a nearer
		/// one, or the nearest its next cell can hold; none once its walk is done.
		[[nodiscard]] std::optional<SeedStep> nextStepOf(uint32_t seedIndex) {
			const Seed&		seed = evaluator.seeds[seedIndex];
			const auto		wholeWalk = [&seed](float distanceSquared) {
				 if (seed.through == nullptr) {
					 return distanceSquared;
				 }
				 const float meters = seed.through->meters + std::sqrt(distanceSquared);
				 return meters * meters;
			};
			DefinitionWalk& walk = evaluator.memo.walks[seed.walk];
			if (seed.next == walk.ordered.size() && !walk.opened.empty() &&
				(walk.cells.empty() || walk.opened.front().distanceSquared < walk.cells.front().distanceSquared)) {
				std::ranges::pop_heap(walk.opened, thingFarther);
				walk.ordered.push_back(walk.opened.back());
				walk.opened.pop_back();
			}
			if (seed.next < walk.ordered.size()) {
				const ThingStep& thing = walk.ordered[seed.next];
				return SeedStep{
					.distanceSquared = wholeWalk(thing.distanceSquared),
					.key = thing.key,
					.offset = thing.offset,
					.definition = seed.definition,
					.seed = seedIndex,
					.ordered = true
				};
			}
			if (walk.cells.empty()) {
				return std::nullopt;
			}
			return SeedStep{.distanceSquared = wholeWalk(walk.cells.front().distanceSquared), .definition = seed.definition, .seed = seedIndex};
		}

		/// The occupied cells `step`'s circle round the walk's origin reaches that no narrower one did become cell steps, and
		/// a circle twice as wide is queued, until looking costs more than opening every occupied cell left, which are then
		/// opened at once.
		void openCircle(DefinitionWalk& walk, const ecs::RememberedOfDefinition& remembered, const CellStep& step) {
			const float					   meters = step.circleMeters;
			const world::WorldGrid&		   grid = world::WorldGrid::active();
			std::vector<world::WorldCell>& circle = evaluator.nearCells;
			const bool					   tooWide = static_cast<double>(meters) > grid.widestSearchMeters();
			circle.clear();
			if (!tooWide && step.distanceSquared > 0.0F) {
				grid.cellsBetween(walk.origin, std::sqrt(step.distanceSquared), meters, ecs::kMemoryCellSize, circle);
			} else if (!tooWide) {
				grid.cellsNear(walk.origin, meters, ecs::kMemoryCellSize, circle);
			}
			if (tooWide || walk.lookups + circle.size() > remembered.cells.size()) {
				for (uint32_t cell = 0; cell < remembered.cells.size(); ++cell) {
					if (!walk.found[cell]) {
						pushCell(walk, remembered, cell);
						++cellsTouched;
					}
				}
				return;
			}
			walk.lookups += circle.size();
			cellsTouched += static_cast<uint32_t>(circle.size());
			for (const world::WorldCell& at : circle) {
				const ecs::MemoryCell* occupied = remembered.cellAt(at);
				if (occupied == nullptr) {
					continue;
				}
				const auto cell = static_cast<uint32_t>(occupied - remembered.cells.data());
				walk.found[cell] = true;
				++walk.foundCount;
				pushCell(walk, remembered, cell);
			}
			if (walk.foundCount < remembered.cells.size()) {
				walk.cells.push_back({.distanceSquared = meters * meters, .circleMeters = 2.0F * meters});
				std::ranges::push_heap(walk.cells, cellFarther);
			}
		}

		/// The phase's remembered things nearest first, each definition only out to its horizon, ending when the
		/// next is beyond every horizon. Each definition's things come in its walk's order, which the decision's other
		/// queries share: a walk opens a cell only when some query needs what the cell can hold, so a walk shared is no
		/// longer than the longest any one query would walk alone.
		void walkMemory(bool fallbackPhase) {
			collectSeeds(fallbackPhase);
			CandidateMemo&		   memo = memoNow();
			std::vector<Seed>&	   seeds = evaluator.seeds;
			std::vector<SeedStep>& steps = evaluator.seedSteps;
			steps.clear();
			float maxBound = -kInfinity;
			float loosestMeterWeight = -kInfinity;
			float longestWayMeters = 0.0F;
			for (uint32_t index = 0; index < seeds.size(); ++index) {
				Seed&							   seed = seeds[index];
				const ecs::RememberedOfDefinition* remembered = memory.rememberedOfDefinition(seed.definition);
				if (remembered == nullptr || remembered->keys.empty()) {
					continue;
				}
				anyCandidate = true;
				seed.terms = &termsOf(seed.definition);
				if (!fallbackPhase && seed.terms->excluded) {
					continue;
				}
				const GateAnswer gate = askGate(seed.definition);
				if (!gate.admits) {
					continue;
				}
				seed.through = gate.through;
				seed.bound = seed.terms->score + boundOf(seed.definition);
				seed.meterWeight = distanceWeight;
				seed.apartFromTrip = seed.bound;
				if (tripWeight != 0.0F) {
					addTripBound(seed);
				}
				considerPartCut(seed, fallbackPhase);
				maxBound = std::max(maxBound, seed.bound);
				loosestMeterWeight = std::max(loosestMeterWeight, seed.meterWeight);
				longestWayMeters = std::max(longestWayMeters, seed.through != nullptr ? seed.through->meters : 0.0F);
				seed.walk = walkOf(memo, seed.definition, *remembered, seed.through != nullptr ? seed.through->position : request.position);
				seed.next = 0;
				seed.walked = true;
				if (const std::optional<SeedStep> step = nextStepOf(index)) {
					steps.push_back(*step);
				}
			}
			std::ranges::make_heap(steps, seedStepLater);

			while (!steps.empty()) {
				const float everyHorizon = std::max(
					horizonFor(maxBound, loosestMeterWeight, longestWayMeters, fallbackPhase, false),
					horizonFor(maxBound, loosestMeterWeight, longestWayMeters, fallbackPhase, true)
				);
				const float nearest = std::sqrt(steps.front().distanceSquared);
				if (nearest > everyHorizon + kHorizonSlackMeters) {
					pastReach = pastReach || nearest > request.withinMeters;
					break;
				}
				std::ranges::pop_heap(steps, seedStepLater);
				const SeedStep step = steps.back();
				steps.pop_back();
				Seed& seed = seeds[step.seed];
				// Horizons only shrink as survivors are kept, and nothing a seed offers later is nearer than this step,
				// so a step past its seed's horizon ends the seed.
				if (nearest > seedHorizon(seed, fallbackPhase) + kHorizonSlackMeters) {
					pastReach = pastReach || nearest > request.withinMeters;
					continue;
				}
				if (step.ordered) {
					ThingStep& thing = memo.walks[seed.walk].ordered[seed.next++];
					if (!isAskedFirst(step.key) && !holdsTooLittle(thing, seed, nearest, fallbackPhase)) {
						considerRemembered(*memory.getWorldEntity(step.key), step.key, seed, fallbackPhase);
					}
				} else {
					openNearestCell(memo.walks[seed.walk]);
				}
				if (const std::optional<SeedStep> next = nextStepOf(step.seed)) {
					steps.push_back(*next);
					std::ranges::push_heap(steps, seedStepLater);
				}
			}
		}

		/// The search passes by what can't be the pick, and one of those may lie beside the destination and be the cheapest to
		/// come back for. Every remembered source within reach is costed as if all of it were his, and those that could cost
		/// less than the cheapest found are considered, the likeliest first, until none left could; so for each measure. With
		/// `moreThan`, only the piles that may hold more than that.
		void findCheapestBack(bool fallbackPhase, uint8_t preferClass, std::optional<uint32_t> moreThan = std::nullopt) {
			std::vector<SourceToComeBackFor>& sources = evaluator.toComeBackFor;
			const std::array<float, 2>&		  cheapest = cheapestBackCost[preferClass];
			sources.clear();
			for (uint32_t index = 0; index < evaluator.seeds.size(); ++index) {
				Seed& seed = evaluator.seeds[index];
				if (!seed.walked || (preferClass == 0 && !fallbackPhase && seed.terms->preferredBelow)) {
					continue;
				}
				const float reach = std::min(reachOfAdded(seed.through != nullptr ? seed.through->meters : 0.0F), sourceReach);
				seed.next = 0;
				while (const std::optional<SeedStep> step = nextStepOf(index)) {
					if (std::sqrt(step->distanceSquared) > reach + kHorizonSlackMeters) {
						break;
					}
					DefinitionWalk& walk = evaluator.memo.walks[seed.walk];
					if (!step->ordered) {
						openNearestCell(walk);
						continue;
					}
					ThingStep&						 thing = walk.ordered[seed.next++];
					const ecs::KnownWorldEntity&	 known = *memory.getWorldEntity(thing.key);
					const std::optional<std::size_t> row = rowAccepting(seed.rows, known.capabilityMask);
					if (!row.has_value() || isAskedFirst(thing.key)) {
						continue;
					}
					QueryCandidate candidate = thingCandidate(known, thing.key, *row, fallbackPhase);
					walkThrough(candidate, seed.through);
					candidate.claimQuantity = thing.pile ? mostUnitsOf(thing) : 1;
					if (moreThan.has_value() && (!thing.pile || candidate.claimQuantity <= *moreThan)) {
						continue;
					}
					candidate.trip = tripTo(candidate);
					candidate.trip->favoredSeconds = tripWeight < 0.0F ? seed.apartFromTrip / -tripWeight : 0.0F;
					if (const std::array<float, 2> atLeast = request.comingBack(candidate); atLeast[0] < cheapest[0] || atLeast[1] < cheapest[1]) {
						sources.push_back({.atLeast = atLeast, .seed = index, .key = thing.key});
					}
				}
			}
			for (std::size_t measure = 0; measure < cheapest.size(); ++measure) {
				std::ranges::sort(sources, {}, [measure](const SourceToComeBackFor& source) { return source.atLeast[measure]; });
				for (const SourceToComeBackFor& source : sources) {
					if (source.atLeast[measure] >= cheapest[measure]) {
						break;
					}
					considerRemembered(*memory.getWorldEntity(source.key), source.key, evaluator.seeds[source.seed], fallbackPhase);
				}
			}
		}

		// --- Candidates from elsewhere ---

		[[nodiscard]] QueryCandidate directCandidate(
			const ecs::TargetIdentity& identity,
			const SourcePlan&		   source,
			bool					   fallbackPhase,
			world::WorldPoint		   position
		) const {
			QueryCandidate candidate{.identity = identity, .sourceRow = source.row, .fallback = fallbackPhase};
			candidate.position = position;
			candidate.goal = position;
			candidate.offset = world::offset(request.position, position);
			candidate.distance = ecs::metersApart(request.position, position);
			return candidate;
		}

		/// The mover `known`, whose entity is `entity` now, as directCandidate makes one, with the claim on it.
		[[nodiscard]] QueryCandidate moverCandidate(
			const ecs::KnownDynamicEntity& known, ecs::EntityID entity, const SourcePlan& source, bool fallbackPhase, world::WorldPoint position
		) const {
			QueryCandidate candidate = directCandidate(ecs::MoverKey{entity}, source, fallbackPhase, position);
			candidate.claimTarget = ecs::claimOnMover(known.who);
			candidate.defNameId = known.defNameId;
			return candidate;
		}

		/// The entity of whom `who` names; kInvalidEntity for a wild animal not simulated now.
		[[nodiscard]] ecs::EntityID entityOf(const ecs::MoverName& who) const {
			if (world.world != nullptr) {
				return ecs::moverNamed(*world.world, who);
			}
			const auto* entity = std::get_if<ecs::EntityID>(&who);
			return entity != nullptr ? *entity : ecs::kInvalidEntity;
		}

		/// Ground joined to the creature where his disc stands as it is, clear of built walls too.
		[[nodiscard]] bool discFits(world::WorldPoint point) const {
			if (world.navigation == nullptr) {
				return true;
			}
			return joined(point) && world.navigation->discFitsAt(point, request.agentRadius);
		}

		/// The points `source` drew earlier in the decision for this creature at this spot, when the request is a decision's;
		/// otherwise, and for the first such ask, an empty list the draw fills.
		std::vector<std::optional<world::WorldPoint>>& drawnPointsFor(const SourcePlan& source) {
			std::vector<DrawnPoints>& drawn = evaluator.drawn;
			const std::size_t		  query = request.query.index;
			if (request.decisionDraws) {
				for (std::size_t index = 0; index < evaluator.drawnUsed; ++index) {
					DrawnPoints& kept = drawn[index];
					if (kept.creature == request.creature && kept.query == query && kept.row == source.row && kept.position == request.position &&
						kept.insideWalls == request.drawsInsideWalls) {
						return kept.points;
					}
				}
			}
			// An ask outside a decision keeps nothing: it draws into the slot past the decision's, which the next one reuses.
			if (evaluator.drawnUsed == drawn.size()) {
				drawn.emplace_back();
			}
			DrawnPoints& fresh = drawn[evaluator.drawnUsed];
			fresh.creature = request.creature;
			fresh.query = query;
			fresh.row = source.row;
			fresh.position = request.position;
			fresh.insideWalls = request.drawsInsideWalls;
			fresh.points.clear();
			if (request.decisionDraws) {
				++evaluator.drawnUsed;
			}
			return fresh.points;
		}

		/// An angle, then a distance: with `clearMetersToward` (NavigationSystem::clearWalkFrom), one no farther than is clear that
		/// way, and no point where that is nearer than the row's least.
		[[nodiscard]] std::optional<world::WorldPoint>
		drawPoint(const SourcePlan& source, const std::function<float(world::WorldPoint)>& clearMetersToward) const {
			const float		angle = world.generator->nextFloat() * 2.0F * std::numbers::pi_v<float>;
			const glm::vec2 heading{std::cos(angle), std::sin(angle)};
			float			farthest = source.radius;
			if (clearMetersToward) {
				farthest = std::min(farthest, clearMetersToward(request.position + heading * source.radius));
				if (farthest < source.minRadius) {
					return std::nullopt;
				}
			}
			return request.position + heading * (source.minRadius + world.generator->nextFloat() * (farthest - source.minRadius));
		}

		/// The beds, standing or to be set up, within `meters` of the creature.
		[[nodiscard]] std::vector<const ecs::PlacedItemIndex::Entry*> bedsWithin(float meters) const {
			std::vector<const ecs::PlacedItemIndex::Entry*> beds;
			const glm::vec2									reach{meters, meters};
			world.placedItems->query(world::Frame::at(request.position), -reach, reach, beds);
			std::erase_if(beds, [this](const ecs::PlacedItemIndex::Entry* item) {
				return !evaluator.registry.hasCapability(evaluator.registry.getDefNameId(item->defName), assets::CapabilityType::Sleepable);
			});
			return beds;
		}

		/// Where the others lie, or will once they get there.
		[[nodiscard]] std::vector<world::WorldPoint> otherSleepers() const {
			std::vector<world::WorldPoint> sleepers;
			world.world->visitEach<ecs::Colonist>([&](ecs::EntityID other, const ecs::Colonist&) {
				const auto* task = world.world->getComponent<ecs::Task>(other);
				const world::WorldPoint standing = ecs::placeOf(*world.world, other);
				if (other != request.creature && task != nullptr && standing.isSomewhere() && task->boundForSleep) {
					sleepers.push_back(task->state == ecs::TaskState::Moving ? task->targetPosition : standing);
				}
				return true;
			});
			return sleepers;
		}

		/// The nearest ground clear of every bed and sleeper: straight out from where he stands, with room for all of him, else
		/// room to stand; else wherever he can walk to. None when there is none. With `planned`, all of him is clear of that
		/// too, he is in no doorway, and no wall or locked door is between.
		[[nodiscard]] std::optional<world::WorldPoint> clearGround(const construction::PlannedGround* planned) const {
			const std::vector<const ecs::PlacedItemIndex::Entry*> beds = bedsWithin(kAwayFromBedMeters + kSleeperReachMeters);
			const std::vector<world::WorldPoint>				  sleepers = otherSleepers();
			const auto											  clearance = [&](world::WorldPoint point) {
				float nearest = kInfinity;
				for (const ecs::PlacedItemIndex::Entry* bed : beds) {
					nearest = std::min(nearest, ecs::metersFromItem(*bed, point));
				}
				for (const world::WorldPoint sleeper : sleepers) {
					nearest = std::min(nearest, ecs::metersApart(sleeper, point));
				}
				return nearest;
			};
			const auto standsAt = [&](world::WorldPoint point) { return (!haveMesh || discFits(point)) && !knowsNoWay({}, point); };
			const auto pointAt = [&](std::size_t direction, float meters) {
				const float angle = static_cast<float>(direction) * 2.0F * std::numbers::pi_v<float> / static_cast<float>(kBesideBedDirections);
				return request.position + glm::vec2{std::cos(angle) * meters, std::sin(angle) * meters};
			};
			const float						 stands = request.agentRadius + ecs::ActionSystem::kActionReachMeters;
			std::vector<ecs::Doorway>		 doorways;
			if (planned != nullptr && world.construction != nullptr) {
				constexpr double kNear = kAwayFromBedMeters + 2.0F * kLies;
				for (const construction::Opening& opening : world.construction->openings()) {
					const std::optional<ecs::Doorway> doorway = ecs::Doorway::of(*world.construction, opening);
					if (doorway.has_value() && doorway->holdsPartOf(request.position, kNear)) {
						doorways.push_back(*doorway);
					}
				}
			}
			const auto offPlans = [&](world::WorldPoint point) { return planned == nullptr || planned->metersFrom(point) >= kLies; };
			const auto walksThere = [&](world::WorldPoint point) {
				return planned == nullptr ||
					   (std::ranges::none_of(doorways, [&](const ecs::Doorway& doorway) { return doorway.holdsPartOf(point, kLies); }) &&
						(!haveMesh || !world.navigation->wallBlocksWalking(
										  request.position, point, {.knownSegments = &memory.knownSegments, .knownOpenings = &memory.knownOpenings}
									  )));
			};
			std::array<bool, kBesideBedDirections> blocked{};
			std::optional<world::WorldPoint>	   room;
			for (float meters = kBesideBedStepMeters; meters <= kBesideBedMeters; meters += kBesideBedStepMeters) {
				for (std::size_t direction = 0; direction < kBesideBedDirections; ++direction) {
					const world::WorldPoint point = pointAt(direction, meters);
					blocked[direction] = blocked[direction] || !standsAt(point);
					const float clear = blocked[direction] ? 0.0F : clearance(point);
					if (clear < stands || (clear < kLies && room.has_value()) || !offPlans(point) || !walksThere(point)) {
						continue;
					}
					if (clear >= kLies) {
						return point;
					}
					room = point;
				}
			}
			for (float meters = kAwayFromBedStepMeters; !room.has_value() && meters <= kAwayFromBedMeters; meters += kAwayFromBedStepMeters) {
				for (std::size_t direction = 0; direction < kBesideBedDirections && !room.has_value(); ++direction) {
					const world::WorldPoint point = pointAt(direction, meters);
					if (clearance(point) >= kLies && offPlans(point) && standsAt(point) && walksThere(point)) {
						room = point;
					}
				}
			}
			return room;
		}

		/// The nearest ground beside him with all of him clear of every item, sleeper, and wall, `planned` too, and no wall or door
		/// between. None while he lies clear of the items where he stands, nor with no such ground: then he lies there.
		[[nodiscard]] std::optional<world::WorldPoint> clearOfFurniture(const construction::PlannedGround& planned) const {
			constexpr float									kStep = kBesideBedStepMeters;
			constexpr float									kStopsShort = ecs::ActionSystem::kActionReachMeters;
			constexpr float									kRounding = 1.0e-3F; // a place is kept to the millimetre
			std::vector<const ecs::PlacedItemIndex::Entry*> items;
			const glm::vec2									reach = glm::vec2(kBesideFurnitureMeters + kSleeperReachMeters);
			world.placedItems->query(world::Frame::at(request.position), -reach, reach, items);
			const auto offItems = [&](world::WorldPoint point) {
				return std::ranges::all_of(items, [&](const ecs::PlacedItemIndex::Entry* item) {
					return ecs::metersFromBody(*item, point) >= kSleeperReachMeters;
				});
			};
			if (!haveMesh || offItems(request.position)) {
				return std::nullopt;
			}
			const std::vector<world::WorldPoint> sleepers = otherSleepers();
			const std::unordered_set<uint64_t>	 noDoors;
			const geometry::nav::BeliefFilter	 doorsAreWalls{.knownSegments = &memory.knownSegments, .knownOpenings = &noDoors};
			const auto							 directionOf = [](std::size_t direction) {
				 const float angle = static_cast<float>(direction) * 2.0F * std::numbers::pi_v<float> / static_cast<float>(kBesideBedDirections);
				 return glm::vec2{std::cos(angle), std::sin(angle)};
			};
			const auto liesClear = [&](world::WorldPoint point) {
				if (!discFits(point) || !offItems(point) || planned.metersFrom(point) < kSleeperReachMeters ||
					std::ranges::any_of(sleepers, [&](world::WorldPoint other) { return ecs::metersApart(other, point) < kSleeperReachMeters; })) {
					return false;
				}
				const auto metersToWall = world.navigation->clearWalkFrom(point, kSleeperReachMeters, 0.0F, doorsAreWalls);
				for (std::size_t direction = 0; direction < kBesideBedDirections; ++direction) {
					if (metersToWall(point + directionOf(direction) * kSleeperReachMeters) < kSleeperReachMeters - kRounding) {
						return false;
					}
				}
				return true;
			};
			for (float meters = kStopsShort + kStep; meters <= kBesideFurnitureMeters; meters += kStep) {
				for (std::size_t direction = 0; direction < kBesideBedDirections; ++direction) {
					const world::WorldPoint point = request.position + directionOf(direction) * meters;
					// The walk may end that much short, and he lies there.
					if (liesClear(point) && liesClear(request.position + directionOf(direction) * (meters - kStopsShort)) && !knowsNoWay({}, point) &&
						!world.navigation->wallBlocksWalking(request.position, point, doorsAreWalls)) {
						return point;
					}
				}
			}
			return std::nullopt;
		}

		/// A bed the creature stands in and may not use: why, and who holds it.
		struct RefusedBed {
			PassOverReason					reason = PassOverReason::None;
			std::optional<ecs::ClaimHolder> holder;
		};
		[[nodiscard]] std::optional<RefusedBed> refusedBedHere() {
			for (const ecs::PlacedItemIndex::Entry* bed : bedsWithin(request.agentRadius)) {
				if (bed->pending || ecs::metersFromItem(*bed, request.position) >= request.agentRadius) {
					continue;
				}
				const uint32_t defNameId = evaluator.registry.getDefNameId(bed->defName);
				QueryCandidate asked{.identity = ecs::placeKey(bed->position, defNameId), .defNameId = defNameId};
				asked.position = bed->position;
				RefusedBed refused;
				refused.reason = readClaims(asked, refused.holder);
				if (refused.reason != PassOverReason::None) {
					return refused;
				}
			}
			return std::nullopt;
		}

		/// Where the creature stands. For a step that would sleep there, a bed it stands in and may not use is not ground: it
		/// is the ground beside the beds. Nor does it lie on a blueprint, or across furniture, when there is clear ground to go to.
		void considerHere(const SourcePlan& source, bool fallbackPhase) {
			QueryCandidate here = directCandidate(ecs::PointPlace{}, source, fallbackPhase, request.position);
			if (plan.seeksBeds && !counting && world.placedItems != nullptr && world.world != nullptr &&
				namesClaim(request.claims.kinds, assets::ClaimKind::Use)) {
				const std::optional<RefusedBed> refused = refusedBedHere();
				const construction::PlannedGround plannedHere(
					world.construction, world.placedItems, request.position, kBesideFurnitureMeters + kSleeperReachMeters
				);
				const bool onBlueprint = plannedHere.metersFrom(request.position) < kSleeperReachMeters;
				if (refused.has_value() || onBlueprint) {
					// Whose the beds are, who sleeps where, and what is planned are stamped nowhere.
					waitable = false;
					const construction::PlannedGround planned(
						world.construction, world.placedItems, request.position, kAwayFromBedMeters + kLies
					);
					std::optional<world::WorldPoint> beside;
					if (refused.has_value()) {
						beside = clearGround(nullptr);
						if (!beside.has_value()) {
							anyCandidate = true;
							notePassedOver(here, refused->reason, refused->holder);
							return;
						}
					}
					if (!beside.has_value() || planned.metersFrom(*beside) < kLies) {
						if (const std::optional<world::WorldPoint> offPlan = clearGround(&planned)) {
							beside = offPlan;
						}
					}
					if (beside.has_value()) {
						here = directCandidate(ecs::PointPlace{}, source, fallbackPhase, *beside);
					}
				} else if (const std::optional<world::WorldPoint> beside = clearOfFurniture(plannedHere)) {
					// Who sleeps where is stamped nowhere.
					waitable = false;
					here = directCandidate(ecs::PointPlace{}, source, fallbackPhase, *beside);
				}
			}
			consider(here, nullptr);
		}

		void considerPlaces(const SourcePlan& source, bool fallbackPhase) {
			if (source.source == assets::CandidateSource::PlaceHere) {
				considerHere(source, fallbackPhase);
				return;
			}
			if (assets::isLastPlace(source.source)) {
				// None of the three is stamped, so a query that passed one over does not wait on it.
				waitable = false;
				const std::optional<world::WorldPoint>& last = memory.lastPlaces.of(source.source);
				if (!last.has_value() || ecs::metersApart(request.position, *last) > source.within) {
					return;
				}
				// What has since been built where he stood is stepped round, as at any target.
				if (const std::optional<world::WorldPoint> stand = routeEnd(*last)) {
					consider(directCandidate(ecs::DrawIndex{source.row}, source, fallbackPhase, *stand), nullptr);
				}
				return;
			}
			// A point whose disc does not fit is skipped. Counting draws nothing.
			if (world.generator == nullptr || counting) {
				return;
			}
			// Another draw is other points, so a batch passed over is no reason to wait: nothing it read stamps the next.
			waitable = false;
			std::vector<std::optional<world::WorldPoint>>& points = drawnPointsFor(source);
			const bool insideWalls = request.drawsInsideWalls && haveMesh;
			const int  tries = insideWalls ? std::max(kInsideWallsTries, source.count) : source.count;
			int		   fitting = 0;
			std::function<float(world::WorldPoint)> clearMetersToward;
			for (int index = 0; index < tries && fitting < source.count; ++index) {
				// A point the decision drew already for this ask is taken again, so the generator is not drawn for it.
				if (static_cast<std::size_t>(index) == points.size()) {
					if (insideWalls && !clearMetersToward) {
						clearMetersToward = world.navigation->clearWalkFrom(
							request.position,
							source.radius,
							request.agentRadius,
							{.knownSegments = &memory.knownSegments, .knownOpenings = &memory.knownOpenings}
						);
					}
					points.push_back(drawPoint(source, clearMetersToward));
				}
				const std::optional<world::WorldPoint> point = points[static_cast<std::size_t>(index)];
				if (!point.has_value() || !discFits(*point)) {
					continue;
				}
				++fitting;
				const QueryCandidate candidate =
					directCandidate(ecs::DrawIndex{static_cast<uint32_t>(index)}, source, fallbackPhase, *point);
				// A request for alternates wants every survivor; without one, alike candidates make the first the pick.
				if (consider(candidate, nullptr) && plan.drawsToFirstSurvivor && request.alternates == 0) {
					return;
				}
			}
		}

		[[nodiscard]] bool storageContainerWanted(const SourcePlan& source, const KnownStorageContainer& container) const {
			if (container.nowhereToStand) {
				return false;
			}
			return source.itemIsGoal ? request.goal != nullptr && container.item == request.goal->item
									 : std::ranges::binary_search(source.items, container.item) && serves(source, container.item);
		}

		void considerStorageContainer(const SourcePlan& source, const KnownStorageContainer& container, bool fallbackPhase) {
			QueryCandidate candidate = directCandidate(
				ecs::StorageContainerKey{.place = container.key, .container = container.storageContainer},
				source,
				fallbackPhase,
				container.position
			);
			candidate.item = container.item;
			candidate.defNameId = container.item;
			candidate.uniqueItem = container.uniqueItem;
			consideredStorage = &container;
			considerDefined(candidate, fallbackPhase);
			consideredStorage = nullptr;
		}

		/// A foundation's builder spot `index`, at the spot itself, which its distance is measured to: a numbered slot on
		/// the goal's destination.
		[[nodiscard]] QueryCandidate builderSpot(const SourcePlan& source, bool fallbackPhase, std::size_t index) const {
			QueryCandidate candidate =
				directCandidate(ecs::SpotIndex{static_cast<uint32_t>(index)}, source, fallbackPhase, request.goal->builderSpots[index]);
			candidate.claimKind = assets::ClaimKind::Slot;
			candidate.claimTarget = ecs::ClaimTarget::entity(request.goal->destination);
			return candidate;
		}

		/// The places the goal is worked from: a foundation's builder spots; else the sides of a wall its builders may
		/// stand on, each at its stand point; else the destination's nearest walkable point. Only a builder spot is a
		/// place another may hold.
		void considerSpots(const SourcePlan& source, bool fallbackPhase) {
			// Where the mesh lets a builder stand is asked afresh at each evaluation: no stamp covers it.
			waitable = false;
			const QueryGoal& goal = *request.goal;
			if (!goal.builderSpots.empty()) {
				for (std::size_t index = 0; index < goal.builderSpots.size(); ++index) {
					consider(builderSpot(source, fallbackPhase, index), nullptr);
				}
				return;
			}
			if (!goal.wallStands.empty()) {
				for (std::size_t index = 0; index < goal.wallStands.size(); ++index) {
					const std::optional<world::WorldPoint> stand =
						haveMesh ? standsOf().side(goal, index, request.agentRadius, *world.navigation)
								 : std::optional(goal.wallStands[index].standPoint(request.agentRadius));
					anyCandidate = true;
					if (stand.has_value()) {
						consider(directCandidate(ecs::SpotIndex{static_cast<uint32_t>(index)}, source, fallbackPhase, *stand), nullptr);
					}
				}
				return;
			}
			std::optional<world::WorldPoint> stand = goal.destinationPosition;
			if (haveMesh) {
				stand = world.navigation->nearestPathablePoint(goal.destinationPosition);
			}
			anyCandidate = true;
			if (stand.has_value()) {
				consider(directCandidate(ecs::GoalStand{}, source, fallbackPhase, *stand), nullptr);
			}
		}

		/// A strip of the goal's field, at the end of its open ground he would begin at.
		[[nodiscard]] QueryCandidate stripCandidate(const SourcePlan& source, bool fallbackPhase, const ecs::OpenStrip& strip) const {
			return directCandidate(strip.key, source, fallbackPhase, strip.startFor(request.position));
		}

		/// The goal's open strips, asked best first until none left could do better than what is found, so that is the best of
		/// them all. Which end of one he goes to is known only once it is asked, so until then it goes by the better of the two,
		/// and by the nearer for the limit. A block is scored first, and its strips only once it is the best left. One on ground
		/// he can't get to is passed by before its claim or a stand point is asked.
		void considerStrips(const SourcePlan& source, bool fallbackPhase) {
			if (request.goal->strips == nullptr || request.goal->strips->all().empty()) {
				return;
			}
			const std::span<const ecs::OpenStrip> strips = request.goal->strips->all();
			if (counting) {
				for (const ecs::OpenStrip& strip : strips) {
					consider(stripCandidate(source, fallbackPhase, strip), nullptr);
				}
				return;
			}
			anyCandidate = true;
			if (haveMesh && passesFieldBy(source, fallbackPhase)) {
				return;
			}
			std::vector<StripStep>& steps = evaluator.stripSteps;
			steps.clear();
			const float									  reach = fallbackPhase ? request.withinMeters : distanceAbove;
			const std::span<const ecs::OpenStrips::Block> blocks = request.goal->strips->blocks();
			const bool		   isBounded = fartherStripsScoreNoBetter();
			QueryCandidate	   asked = directCandidate(strips.front().key, source, fallbackPhase, strips.front().firstEnd);
			const auto		   scoreAt = [&](const ecs::OpenStrip& strip, world::WorldPoint end, float meters) {
				consideredStrip = &strip;
				asked.identity = strip.key;
				asked.position = end;
				asked.distance = meters;
				return itemScore(asked);
			};
			for (uint32_t index = 0; index < blocks.size(); ++index) {
				const ecs::OpenStrips::Block& block = blocks[index];
				const double				  toMiddle = world::distanceMeters(request.position, block.atBest.firstEnd);
				const auto					  nearest = static_cast<float>(std::max(toMiddle - block.radiusMeters, 0.0));
				if (nearest > reach) {
					pastReach = pastReach || toMiddle + block.radiusMeters > request.withinMeters;
					continue;
				}
				const float atMost = isBounded ? scoreAt(block.atBest, block.atBest.firstEnd, nearest) : kInfinity;
				steps.push_back({.score = atMost, .index = index, .isBlock = true});
			}
			// A block goes before a strip of the same score, as it may hold one of a lower index.
			const auto ranksLater = [](const StripStep& first, const StripStep& second) {
				if (first.score != second.score) {
					return first.score < second.score;
				}
				return first.isBlock != second.isBlock ? second.isBlock : first.index > second.index;
			};
			std::ranges::make_heap(steps, ranksLater);
			while (!steps.empty() && steps.front().score >= thresholdFor(fallbackPhase, false)) {
				const StripStep step = steps.front();
				std::ranges::pop_heap(steps, ranksLater);
				steps.pop_back();
				if (step.isBlock) {
					for (const uint32_t index : blocks[step.index].strips) {
						const ecs::OpenStrip& strip = strips[index];
						const float			  toFirst = ecs::metersApart(request.position, strip.firstEnd);
						const float			  toLast = ecs::metersApart(request.position, strip.lastEnd);
						const float			  nearer = std::min(toFirst, toLast);
						if (nearer > reach) {
							pastReach = pastReach || nearer > request.withinMeters;
							continue;
						}
						const float score = std::max(scoreAt(strip, strip.firstEnd, toFirst), scoreAt(strip, strip.lastEnd, toLast));
						steps.push_back({.score = score, .index = index});
						std::ranges::push_heap(steps, ranksLater);
					}
					continue;
				}
				const ecs::OpenStrip& strip = strips[step.index];
				consideredStrip = &strip;
				QueryCandidate candidate = stripCandidate(source, fallbackPhase, strip);
				if (const std::optional<PassOverReason> noWay = noWayToEitherEnd(strip, step.index); noWay != PassOverReason::None) {
					candidate.score = step.score;
					if (!noWay.has_value()) {
						passByUntilLookedOver(candidate);
						break;
					}
					notePassedOver(candidate, *noWay, std::nullopt);
					continue;
				}
				consider(candidate, nullptr);
			}
			consideredStrip = nullptr;
		}

		/// Whether a strip farther off, farther from storage, with less ground, or not past ripe never scores better, whatever else it
		/// is: only then is OpenStrips::Block::atBest the best of its block.
		[[nodiscard]] bool fartherStripsScoreNoBetter() const {
			for (std::size_t index = 0; index < rows.size(); ++index) {
				const uint16_t factIndex = rows[index].fact;
				if (rows[index].kind != assets::FactRowKind::Weigh || kFactSpecs[factIndex].scope != FactScope::Item) {
					continue;
				}
				const bool isOfStrips = factIndex == fact::kDistance || factIndex == fact::kTripSeconds || factIndex == fact::kStorageDistance;
				const float weight = evaluator.rowWeights[index];
				if (factIndex == fact::kPastRipe ? weight < 0.0F : !isOfStrips || weight > 0.0F) {
					return false;
				}
			}
			return true;
		}

		/// What the rows that weigh a fact of the one candidate add to its score.
		[[nodiscard]] float itemScore(const QueryCandidate& candidate) {
			float score = 0.0F;
			for (std::size_t index = 0; index < rows.size(); ++index) {
				if (rows[index].kind == assets::FactRowKind::Weigh && kFactSpecs[rows[index].fact].scope == FactScope::Item) {
					score += evaluator.rowWeights[index] * itemFact(rows[index].fact, candidate);
				}
			}
			return score;
		}

		/// Why he has no way to either end of the goal's strip `index`, as far as his verdicts and what ground is joined to his
		/// tell; None when he may have one. Nothing when that ground isn't known and this evaluation may ask about no more: it was
		/// the first to ask about kMostStripsShut strips not joined to his, or about one and this update's asks are spent. So the
		/// best strip is always asked about, whatever shut fields have cost, and a field with a way in never waits for them.
		[[nodiscard]] std::optional<PassOverReason> noWayToEitherEnd(const ecs::OpenStrip& strip, std::size_t index) {
			constexpr std::size_t kMostStripsShut = 16;
			if (!haveMesh) {
				return PassOverReason::None;
			}
			ecs::OpenStrips&					   open = *request.goal->strips;
			ecs::GroundAsks&					   asks = *request.goal->groundAsks;
			const std::array<world::WorldPoint, 2> ends{strip.firstEnd, strip.lastEnd};
			PassOverReason						   reason = PassOverReason::Verdict;
			bool								   isNew = false;
			for (std::size_t end = 0; end < ends.size(); ++end) {
				if (knowsNoWayToEnd(strip, ends[end])) {
					continue;
				}
				if (open.groundAt(index, end) == nullptr && !isNew) {
					if (stripsShut == kMostStripsShut || (stripsShut > 0 && asks.left <= 0)) {
						return std::nullopt;
					}
					isNew = true;
				}
				if (open.askGround(index, end, *world.navigation, asks).isJoinedTo(hisLabel)) {
					return PassOverReason::None;
				}
				reason = PassOverReason::Unreachable;
			}
			stripsShut += isNew ? 1 : 0;
			return reason;
		}

		/// Passes the whole field by, before any strip is scored, when what is known tells that none will do or none can be asked.
		[[nodiscard]] bool passesFieldBy(const SourcePlan& source, bool fallbackPhase) {
			ecs::OpenStrips&	  open = *request.goal->strips;
			const ecs::OpenStrip& first = open.all().front();
			const QueryCandidate  asWhole = stripCandidate(source, fallbackPhase, first);
			if (request.reach != nullptr && request.reach->isPutOff(first.key.field)) {
				notePassedOver(asWhole, PassOverReason::Verdict, std::nullopt);
				return true;
			}
			open.keepGrounds(*world.navigation);
			if (open.isAnyJoinedTo(hisLabel)) {
				return false;
			}
			if (open.isLookedOver()) {
				notePassedOver(asWhole, PassOverReason::Unreachable, std::nullopt);
				return true;
			}
			if (open.isAwaitedFrom(hisLabel) && request.goal->groundAsks->left <= 0) {
				passByUntilLookedOver(asWhole);
				return true;
			}
			return false;
		}

		/// The field is no source until StripSystem has asked about all its strips' ends, a few updates from now. A worse strip
		/// that happens to be known would be his to the end, so where he works would hang on who asked what before him. And this
		/// must not be a wait, since nothing a wait goes by moves when the look is done.
		void passByUntilLookedOver(const QueryCandidate& candidate) {
			request.goal->strips->awaitLook(hisLabel);
			notePassedOver(candidate, PassOverReason::Unreachable, std::nullopt);
			waitable = false;
		}

		/// The best a remembered thing of `definition` could add apart from distance: `marked` only while some thing of it is
		/// marked, so a query weighing marks searches no farther for a definition with none, and an owner only for what can
		/// have one.
		[[nodiscard]] float boundOf(uint32_t definition) const {
			const bool marked = markedBound != 0.0F && world.marks != nullptr && world.marks->markedOf(definition) > 0;
			return itemBound + (marked ? markedBound : 0.0F) + (ownedBound != 0.0F && canHaveOwner(definition) ? ownedBound : 0.0F);
		}

		struct TripBound {
			float bound = -kInfinity;
			float meterWeight = -kInfinity;
		};

		/// The best `trip_seconds` could score a source like `source`, `wayMeters` of the walk to it by way of a tool, as a
		/// bound and what a metre adds to it. The walk in may be nothing. A metre of the walk to its way point is charged once,
		/// not for each source that fills the trip, so the bound makes up the rest.
		[[nodiscard]] TripBound tripBoundOf(const SupplySource& source, float wayMeters) const {
			const SupplyReading& supply = *request.supply;
			const auto			 wanted = static_cast<float>(std::max(supply.wanted, 1U));
			const float			 leastAtSource = tripCostSeconds(
				{.source = source,
				 .walkToToolSeconds = wayMeters * supply.secondsPerMeter,
				 .straightInSeconds = straightInSeconds,
				 .wanted = wanted,
				 .harvestedLean = supply.harvestedLean}
			);
			const float meterWeight =
				tripWeight * supply.secondsPerMeter * sourcesToFill(source, wanted) * leanedShare(source, supply.harvestedLean);
			return {.bound = (tripWeight * leastAtSource) - (meterWeight * wayMeters), .meterWeight = meterWeight};
		}

		/// The most units a pile at `thing` could give, whoever asks: what lies there now, or the few a pile gone since he saw
		/// it is taken to hold. Read once a decision.
		[[nodiscard]] uint32_t mostUnitsOf(ThingStep& thing) const {
			if (!thing.mostUnits.has_value()) {
				const uint32_t lying = world.piles != nullptr && world.world != nullptr
										   ? world.piles->mostAt(*world.world, thing.defNameId, memory.getWorldEntity(thing.key)->position)
										   : 0U;
				thing.mostUnits = lying > 0 ? lying : uncountedUnits(thing.defNameId, std::numeric_limits<uint32_t>::max());
			}
			return *thing.mostUnits;
		}

		/// Whether `thing`, `meters` of walk away, is a pile with so little in it that its own trip can't beat what is found
		/// so far, whatever its claims leave him: passed by before anything else is asked of it.
		[[nodiscard]] bool holdsTooLittle(ThingStep& thing, const Seed& seed, float meters, bool fallbackPhase) const {
			if (!thing.pile || tripWeight >= 0.0F || request.supply->wanted <= 1) {
				return false;
			}
			const float		wayMeters = seed.through != nullptr ? seed.through->meters : 0.0F;
			const TripBound own = tripBoundOf(
				{.holds = static_cast<float>(mostUnitsOf(thing)), .takeSeconds = request.supply->takeSeconds}, wayMeters
			);
			const float horizonOfOwn = horizonFor(
				seed.apartFromTrip + own.bound, distanceWeight + own.meterWeight, wayMeters, fallbackPhase, !fallbackPhase && seed.terms->preferredBelow
			);
			return meters > horizonOfOwn + kHorizonSlackMeters;
		}

		/// The best `trip_seconds` could score a thing of the seed's definition. A cut's yield and time are its definition's, but
		/// for a part-cut thing (considerPartCut); a pile may hold all that is wanted. A definition remembered both ways takes the
		/// looser of each.
		void addTripBound(Seed& seed) const {
			if (tripWeight > 0.0F) {
				seed.bound = kInfinity;
				return;
			}
			const float wayMeters = seed.through != nullptr ? seed.through->meters : 0.0F;
			TripBound	loosest;
			const auto	take = [&](const SupplySource& source) {
				 const TripBound each = tripBoundOf(source, wayMeters);
				 loosest = {.bound = std::max(loosest.bound, each.bound), .meterWeight = std::max(loosest.meterWeight, each.meterWeight)};
			};
			const bool cut = evaluator.registry.harvestYieldId(seed.definition) != 0;
			if (cut) {
				take(cutSource(seed.definition));
			}
			if (!cut || evaluator.registry.hasCapability(seed.definition, assets::CapabilityType::Carryable)) {
				take({.takeSeconds = request.supply->takeSeconds});
			}
			seed.bound += loosest.bound;
			seed.meterWeight += loosest.meterWeight;
		}

		/// `key` costs less than its definition's bound allows, being part-cut, so it is asked before the walk and not again.
		[[nodiscard]] bool isAskedFirst(const ecs::PlaceKey& key) const {
			return tripWeight != 0.0F && world.cutWork != nullptr && world.cutWork->doneOn(key) > 0.0F;
		}

		/// The remembered part-cut things of the seed's definition, few at once, wherever they stand.
		void considerPartCut(const Seed& seed, bool fallbackPhase) {
			if (tripWeight == 0.0F || world.cutWork == nullptr) {
				return;
			}
			for (const auto& [key, done] : world.cutWork->all()) {
				const ecs::KnownWorldEntity* known = done > 0.0F && key.defNameId == seed.definition ? memory.getWorldEntity(key) : nullptr;
				if (known != nullptr) {
					considerRemembered(*known, key, seed, fallbackPhase);
				}
			}
		}

		void considerRemembered(const ecs::KnownWorldEntity& known, const ecs::PlaceKey& key, const Seed& seed, bool fallbackPhase) {
			if (const std::optional<std::size_t> row = rowAccepting(seed.rows, known.capabilityMask)) {
				QueryCandidate candidate = thingCandidate(known, key, *row, fallbackPhase);
				walkThrough(candidate, seed.through);
				consider(candidate, seed.terms);
			}
		}

		/// The thing a Marked goal works, when the creature remembers it, as a candidate of the goal's marked row `source`; a
		/// creature it saw lately (the recent-sighting window), where it saw it last. The walk to it follows it from there
		/// while it is in sight (ActionSystem::sightedAt).
		void considerMarked(const SourcePlan& source, bool fallbackPhase) {
			if (const auto* creature = std::get_if<ecs::AnimalKey>(&*request.goal->marked)) {
				const ecs::EntityID entity = entityOf(*creature);
				const auto			known = memory.knownDynamicEntities.find(*creature);
				const double since = world.now - (world.recentSightingGameMinutes * ecs::kSimulationSecondsPerGameMinute);
				if (entity == ecs::kInvalidEntity || known == memory.knownDynamicEntities.end() || known->second.lastSeenAt < since) {
					return;
				}
				QueryCandidate candidate =
					moverCandidate(known->second, entity, source, fallbackPhase, known->second.lastKnownPosition);
				considerDefined(candidate, fallbackPhase);
				return;
			}
			const ecs::PlaceKey			 key = std::get<ecs::PlaceKey>(*request.goal->marked);
			const ecs::KnownWorldEntity* known = memory.getWorldEntity(key);
			if (known == nullptr) {
				return;
			}
			const bool cut = (known->capabilityMask & capabilityBit(assets::CapabilityType::Harvestable)) != 0;
			if (!cut && (known->capabilityMask & capabilityBit(assets::CapabilityType::Carryable)) == 0) {
				return;
			}
			QueryCandidate candidate{.identity = key, .sourceRow = source.row, .fallback = fallbackPhase};
			candidate.defNameId = known->defNameId;
			candidate.item = cut ? evaluator.registry.harvestYieldId(known->defNameId) : known->defNameId;
			candidate.position = known->position;
			candidate.goal = known->position;
			candidate.offset = world::offset(request.position, known->position);
			candidate.distance = ecs::metersApart(request.position, known->position);
			candidate.cleared = request.goal->markedClears;
			considerDefined(candidate, fallbackPhase);
		}

		/// The phase's candidates that are not remembered things: storage containers, movers, the goal's, and places (only
		/// those of `placesBelow`).
		void considerDirect(bool fallbackPhase, bool placesBelow) {
			for (const SourcePlan& source : plan.sources) {
				if (source.fallback != fallbackPhase) {
					continue;
				}
				switch (source.source) {
					case assets::CandidateSource::StorageContainer:
						if (placesBelow) {
							break;
						}
						eachStorageContainer([&](const KnownStorageContainer& container) {
							if (storageContainerWanted(source, container)) {
								considerStorageContainer(source, container, fallbackPhase);
							}
						});
						break;
					case assets::CandidateSource::Kind:
						if (placesBelow || source.mover == 0) {
							break;
						}
						memory.forEachDynamicEntitySeenWithin(
							source.mover, world.now, world.recentSightingGameMinutes, [&](const ecs::KnownDynamicEntity& known) {
								const ecs::EntityID entity = entityOf(known.who);
								if (entity == ecs::kInvalidEntity ||
									(source.members && (world.world == nullptr || !ecs::isColonyMember(*world.world, entity)))) {
									return true;
								}
								// Memory says whom he knows is about; where one stands is where it is now, so a range or a
								// distance never reaches someone who has walked off since he saw them.
								const world::WorldPoint live = world.world != nullptr ? ecs::placeOf(*world.world, entity) : world::WorldPoint{};
								QueryCandidate			candidate = moverCandidate(
									known,
									entity,
									source,
									fallbackPhase,
									live.isSomewhere() ? live : known.lastKnownPosition
								  );
								considerDefined(candidate, fallbackPhase);
								return true;
							}
						);
						break;
					case assets::CandidateSource::GoalDestination:
						// An item with nowhere to stand is no destination (rotatable-placed-items 12).
						if (!placesBelow && request.goal != nullptr && !request.goal->nowhereToStand) {
							QueryCandidate candidate = directCandidate(
								ecs::EntityKey{request.goal->destination}, source, fallbackPhase, request.goal->destinationPosition
							);
							consider(candidate, nullptr);
						}
						break;
					case assets::CandidateSource::GoalSpots:
						if (!placesBelow && request.goal != nullptr) {
							considerSpots(source, fallbackPhase);
						}
						break;
					case assets::CandidateSource::GoalStrips:
						if (!placesBelow && request.goal != nullptr) {
							considerStrips(source, fallbackPhase);
						}
						break;
					case assets::CandidateSource::GoalMarked:
						if (!placesBelow && request.goal != nullptr && request.goal->marked.has_value()) {
							considerMarked(source, fallbackPhase);
						}
						break;
					case assets::CandidateSource::PlaceHere:
					case assets::CandidateSource::PlaceAround:
					case assets::CandidateSource::PlaceSlept:
					case assets::CandidateSource::PlaceAte:
					case assets::CandidateSource::PlaceWorked:
						if (fallbackPhase || placesRankBelow == placesBelow) {
							considerPlaces(source, fallbackPhase);
						}
						break;
					default:
						break;
				}
			}
		}

		bool considerDefined(QueryCandidate candidate, bool fallbackPhase) {
			const DefinitionTerms& terms = termsOf(candidate.defNameId);
			const GateAnswer	   gate = !fallbackPhase && terms.excluded ? GateAnswer(false) : askGate(candidate.defNameId);
			if (!gate.admits) {
				anyCandidate = true;
				return false;
			}
			walkThrough(candidate, gate.through);
			return consider(candidate, &terms);
		}

		void walkPhase(bool fallbackPhase) {
			considerDirect(fallbackPhase, false);
			walkMemory(fallbackPhase);
			if (!fallbackPhase && evaluator.upperClass.empty()) {
				considerDirect(false, true);
			}
		}

		// --- Counting ---

		[[nodiscard]] bool survives(QueryCandidate candidate, const DefinitionTerms* terms) {
			if (candidate.fallback) {
				return true;
			}
			if (terms != nullptr && terms->excluded) {
				return false;
			}
			if (tooFar(candidate) || excludedBy(candidate, false)) {
				return false;
			}
			std::optional<ecs::ClaimHolder> unused;
			return readClaims(candidate, unused) != PassOverReason::Owned && !excludedBy(candidate, true);
		}

		uint32_t countPhase(bool fallbackPhase) {
			uint32_t survivors = 0;
			collectSeeds(fallbackPhase);
			for (const Seed& seed : evaluator.seeds) {
				const ecs::RememberedOfDefinition* remembered = memory.rememberedOfDefinition(seed.definition);
				const GateAnswer				   gate = remembered != nullptr ? askGate(seed.definition) : GateAnswer(false);
				if (!gate.admits) {
					continue;
				}
				const DefinitionTerms& terms = termsOf(seed.definition);
				for (const ecs::PlaceKey& key : remembered->keys) {
					const ecs::KnownWorldEntity&	 known = *memory.getWorldEntity(key);
					const std::optional<std::size_t> row = rowAccepting(seed.rows, known.capabilityMask);
					if (!row.has_value()) {
						continue;
					}
					QueryCandidate candidate = thingCandidate(known, key, *row, fallbackPhase);
					walkThrough(candidate, gate.through);
					survivors += survives(candidate, &terms) ? 1U : 0U;
				}
			}
			// The other candidates are counted as consider() is handed them.
			directSurvivors = 0;
			considerDirect(fallbackPhase, false);
			if (!fallbackPhase) {
				considerDirect(false, true);
			}
			return survivors + static_cast<uint32_t>(directSurvivors);
		}

		// --- The pick ---

		[[nodiscard]] std::size_t weightedPick(const std::vector<QueryCandidate>& chosen) const {
			const std::size_t pool = std::min(chosen.size(), kWeightedPool);
			if (world.generator == nullptr || pool <= 1) {
				return 0;
			}
			float lowest = chosen[0].score;
			for (std::size_t index = 1; index < pool; ++index) {
				lowest = std::min(lowest, chosen[index].score);
			}
			const auto chance = [&](const QueryCandidate& candidate) { return (candidate.score - lowest + 1.0F) * sourceOf(candidate).weight; };
			float	   total = 0.0F;
			for (std::size_t index = 0; index < pool; ++index) {
				total += chance(chosen[index]);
			}
			const float draw = world.generator->nextFloat() * total;
			float		reached = 0.0F;
			for (std::size_t index = 0; index < pool; ++index) {
				reached += chance(chosen[index]);
				if (draw < reached) {
					return index;
				}
			}
			return pool - 1;
		}

		// --- The wait ---

		/// The colony's claims, and whose this creature's reading leaves out.
		[[nodiscard]] uint64_t claimsNow() const {
			return combined(world.claims != nullptr ? world.claims->fingerprint() : 0, request.claims.self.colonist);
		}

		/// What the walk read that can change: the creature's memory, its verdicts, the storage containers, the request, the
		/// claims (colony-wide, so only when a candidate was passed over as taken), the mesh's connectivity (only
		/// when one was passed over as not joined), and where it stands (its exact position when the query has
		/// places or a distance exclusion, or the request's reach left something out, else the component it stands on).
		[[nodiscard]] Wait stampNow() const {
			Wait wait{
				.memoryVersion = memory.worldEntityChanges.version(),
				.readyAt = firstReadyAt,
				.rulingsVersion = request.reach != nullptr ? request.reach->rulingsVersion() : 0,
				.storageContainersStamp = world.storageContainersStamp,
				.ownPackStamp = world.ownPackStamp,
				.givenToolsStamp = world.givenToolsStamp,
				.requestStamp = requestStamp,
			};
			if (passedOverClaimed) {
				wait.claimsFingerprint = claimsNow();
			}
			if (passedOverUnreachable && haveMesh) {
				wait.connectivityEpoch = world.navigation->connectivityEpoch();
			}
			if (plan.hasPlaceRows || plan.excludesDistance || pastReach) {
				wait.position = request.position;
			} else {
				wait.component = hisLabel;
			}
			return wait;
		}

		[[nodiscard]] bool waitHolds(const Wait& wait) const {
			const bool epochHolds =
				!wait.connectivityEpoch.has_value() || (haveMesh && world.navigation->connectivityEpoch() == *wait.connectivityEpoch);
			const bool claimsHold = !wait.claimsFingerprint.has_value() || claimsNow() == *wait.claimsFingerprint;
			const bool placeHolds = wait.position.has_value() ? *wait.position == request.position : wait.component == hisLabel;
			return memory.worldEntityChanges.version() == wait.memoryVersion && world.now < wait.readyAt && claimsHold &&
				   (request.reach != nullptr ? request.reach->rulingsVersion() : 0) == wait.rulingsVersion &&
				   world.storageContainersStamp == wait.storageContainersStamp && world.ownPackStamp == wait.ownPackStamp &&
				   world.givenToolsStamp == wait.givenToolsStamp && requestStamp == wait.requestStamp && epochHolds && placeHolds;
		}

		QueryEvaluator&				  evaluator;
		const QueryRequest&			  request;
		const QueryWorld&			  world;
		const assets::QueryEntry&	  entry;
		const Plan&					  plan;
		const ecs::Memory&			  memory;
		/// The plan's rows that apply to this evaluation; the weights in QueryEvaluator::rowWeights go by their
		/// index here.
		std::span<const FactRowPlan> rows;
		/// Which conditional rows apply; 0 when none does.
		uint64_t conditionStamp = 0;
		/// How far from him a source can be: the request's reach, and the far side of its ground.
		float sourceReach = kInfinity;
		/// The smallest `<exclude fact="distance" above>` among the rows that apply, and `sourceReach`.
		float distanceAbove = kInfinity;
		/// Something known lay past the request's reach (QueryRequest::withinMeters).
		bool pastReach = false;
		/// The prefer rows rank every place below what they keep, wherever the place is, so place rows are walked
		/// only while nothing of the upper class survives.
		bool						  placesRankBelow = false;
		Record*						  record = nullptr;
		uint64_t					  definitionStamp = 0;
		bool						  haveMesh = false;
		geometry::nav::ComponentLabel hisLabel = geometry::nav::kNoComponent;
		float						  distanceWeight = 0.0F;
		/// The weight of `trip_seconds`, with a supply to cost it by.
		float						  tripWeight = 0.0F;
		/// The walk straight in with what he already carries, for a query costing trips.
		float						  straightInSeconds = 0.0F;
		float						  itemBound = 0.0F;
		float						  markedBound = 0.0F;
		float						  ownedBound = 0.0F;
		uint64_t					  requestStamp = 0;
		std::size_t					  capacity = 1;
		bool						  itemPreferRows = false;
		bool						  counting = false;
		std::size_t					  directSurvivors = 0;
		uint32_t					  visits = 0;
		uint32_t					  cellsTouched = 0;
		bool						  anyCandidate = false;
		bool						  passedOverClaimed = false;
		bool						  passedOverAny = false;
		bool						  passedOverUnreachable = false;
		/// A builder spot nobody else holds was passed over (no stand point, a verdict, not joined).
		bool   spotFreeButPassedOver = false;
		bool   waitable = true;
		bool   gated = false;
		bool   liveCountRead = false;
		double firstReadyAt = std::numeric_limits<double>::infinity();
		/// The kept target already asked: a thing or a storage container (every item it lists) by its place key, a builder
		/// spot by its index, a strip by its own key.
		struct KeptTarget {
			CandidateKind		kind = CandidateKind::Thing;
			ecs::TargetIdentity identity;

			[[nodiscard]] bool matches(const QueryCandidate& candidate) const {
				const ecs::PlaceKey* place = ecs::placeKeyOf(candidate.identity);
				return candidate.kind() == kind &&
					   (place != nullptr ? identity == ecs::TargetIdentity{*place} : candidate.identity == identity);
			}
		};
		std::optional<KeptTarget>	  keptConsidered;
		/// The row of the storage container candidate being considered, so its facts and claims need no search for it.
		const KnownStorageContainer*  consideredStorage = nullptr;
		/// The strip candidate being scored or considered, so its facts need no search for it.
		const ecs::OpenStrip*		  consideredStrip = nullptr;
		std::optional<ecs::OpenStrip> stripAtWork; // the kept one, both its ends where his work has come to
		/// Those whose ends this evaluation was the first to ask about, and that were on no ground joined to his.
		std::size_t					  stripsShut = 0;
		std::optional<QueryCandidate> waitingOn;
		PassOverReason				  waitingOnReason = PassOverReason::None;
		std::optional<QueryCandidate> bestRefused;
		/// By prefer class, then by measure.
		std::array<std::array<std::optional<QueryCandidate>, 2>, 2> cheapestBack;
		std::array<std::array<float, 2>, 2>							cheapestBackCost{{{kInfinity, kInfinity}, {kInfinity, kInfinity}}};
		std::optional<QueryCandidate> bestClaimed;
		ecs::EntityID				  bestClaimedHolder = ecs::kInvalidEntity;
	};

	QueryResult QueryEvaluator::evaluate(const QueryRequest& request, const QueryWorld& world) {
		assert(request.query.valid() && request.memory != nullptr);
#ifdef DEVELOPMENT_BUILD
		++evaluations;
#endif
		Evaluation evaluation(*this, request, world);
		return evaluation.run();
	}

	QueryCount QueryEvaluator::count(const QueryRequest& request, const QueryWorld& world) {
		assert(request.query.valid() && request.memory != nullptr);
		Evaluation evaluation(*this, request, world);
		return evaluation.count();
	}

	std::optional<double>
	QueryEvaluator::factOf(const QueryRequest& request, const QueryWorld& world, const QueryCandidate& candidate, uint16_t fact) {
		assert(request.query.valid() && request.memory != nullptr && fact < kFactSpecs.size());
		Evaluation evaluation(*this, request, world);
		return evaluation.factOf(fact, candidate);
	}

} // namespace queries
