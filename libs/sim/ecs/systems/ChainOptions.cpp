// Chain options in the decision: an option for each chain a creature's needs name, for each of its idle rows, and for
// each work entry, goal, and item the colony's goals offer, ranked with the hand-written options and started through
// ActionSystem::startChain. See /docs/technical/queries-and-chains.md (Chains, The runner, Work, Rungs, Idle and player
// orders).

#include "AIDecisionSystem.h"

#include "ActionSystem.h"
#include "ChainClaims.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../ActionEntries.h"
#include "../InventoryMass.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Traits.h"
#include "../components/Transform.h"

#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/PriorityConfig.h>

#include <utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <bit>

namespace ecs {

	namespace {

		[[nodiscard]] std::optional<GoalType> goalTypeOf(assets::WorkGoal goal) {
			switch (goal) {
				case assets::WorkGoal::Haul:
					return GoalType::Haul;
				case assets::WorkGoal::Harvest:
					return GoalType::Harvest;
				case assets::WorkGoal::Clear:
					return GoalType::Clear;
				case assets::WorkGoal::Craft:
					return GoalType::Craft;
				case assets::WorkGoal::Build:
					return GoalType::Build;
				case assets::WorkGoal::Deconstruct:
					return GoalType::Deconstruct;
				case assets::WorkGoal::PlacePackaged:
					return GoalType::PlacePackaged;
				case assets::WorkGoal::Root:
				case assets::WorkGoal::Care:
					break;
			}
			return std::nullopt;
		}

		constexpr std::array<GoalType, 7> kGoalTypes = {
			GoalType::Haul, GoalType::Harvest, GoalType::Clear, GoalType::Craft, GoalType::Build, GoalType::Deconstruct, GoalType::PlacePackaged
		};

		/// The claim kinds the step acting on a work entry's source names: the `do` after a `go to="source"` with no `on`,
		/// or a `do on="source"`, in the chain and the chains it runs.
		[[nodiscard]] uint8_t claimsOnSource(const assets::EntryLibrary& library, assets::EntryHandle<assets::ChainEntry> chain, uint8_t depth) {
			uint8_t claims = 0;
			if (!chain.valid() || depth >= ChainProgress::kMaxDepth) {
				return claims;
			}
			const std::vector<assets::ChainStep>& steps = library.chains[chain.index].steps;
			for (std::size_t index = 0; index < steps.size(); ++index) {
				const assets::ChainStep& step = steps[index];
				if (const auto* go = std::get_if<assets::GoStep>(&step.step); go != nullptr && go->to == assets::StepTarget::Source) {
					const auto* next = index + 1 < steps.size() ? std::get_if<assets::DoStep>(&steps[index + 1].step) : nullptr;
					claims |= next != nullptr && !next->on ? next->claims : uint8_t{0};
				} else if (const auto* doStep = std::get_if<assets::DoStep>(&step.step); doStep != nullptr && doStep->on == assets::StepTarget::Source) {
					claims |= doStep->claims;
				} else if (const auto* have = std::get_if<assets::HaveStep>(&step.step)) {
					claims |= claimsOnSource(library, have->fetch.handle, static_cast<uint8_t>(depth + 1));
				} else if (const auto* run = std::get_if<assets::RunStep>(&step.step)) {
					claims |= claimsOnSource(library, run->chain.handle, static_cast<uint8_t>(depth + 1));
				}
			}
			return claims;
		}

		/// A goal's destination as a chain target: the entity work happens at or goods go to.
		[[nodiscard]] ChainTarget destinationOf(const GoalTask& goal) {
			ChainTarget target;
			target.kind = ChainTarget::Kind::Entity;
			target.entity = goal.destinationEntity;
			target.defNameId = goal.destinationDefNameId;
			target.position = goal.destinationPosition;
			target.goal = goal.destinationPosition;
			return target;
		}

		/// A place as a chain target.
		[[nodiscard]] ChainTarget placeAt(glm::vec2 at) {
			ChainTarget target;
			target.kind = ChainTarget::Kind::Place;
			target.position = at;
			target.goal = at;
			return target;
		}

		/// Two of a chain's targets are one: both unresolved, the same remembered thing, the same box and item, the same
		/// creature or entity, or a place within 0.5 m (ActionSystem::kSameSpotMeters) that is the same builder spot.
		[[nodiscard]] bool sameChainTarget(const ChainTarget& a, const ChainTarget& b) {
			if (!a.resolved() || !b.resolved()) {
				return a.resolved() == b.resolved();
			}
			if (a.kind != b.kind) {
				return false;
			}
			switch (a.kind) {
				case ChainTarget::Kind::Thing:
					return a.key == b.key;
				case ChainTarget::Kind::Box:
					return a.entity == b.entity && a.item == b.item;
				case ChainTarget::Kind::Mover:
				case ChainTarget::Kind::Entity:
					return a.entity == b.entity;
				case ChainTarget::Kind::Place:
					return a.claimKind == b.claimKind && (a.claimKind != assets::ClaimKind::Slot || a.key == b.key) &&
						   glm::distance(a.position, b.position) <= ActionSystem::kSameSpotMeters;
				case ChainTarget::Kind::None:
					break;
			}
			return true;
		}

	} // namespace

	bool chainMatches(const ChainOffer& offer, const Task& task) {
		const ChainProgress& progress = task.chain;
		if (task.type != TaskType::Chain || !progress.active()) {
			return false;
		}
		const bool sameEntry = progress.entryKind == offer.kind && progress.frames[0].chain == offer.chain && progress.work == offer.work;
		if (sameEntry && progress.goal.goalId == offer.goal.goalId && progress.goal.item == offer.goal.item &&
			sameChainTarget(progress.source, offer.source) && sameChainTarget(progress.destination, offer.destination)) {
			return true;
		}
		return offer.carriesIn && progress.entryKind == ChainEntryKind::Work && progress.goodsTaken &&
			   progress.goal.rootGoalId == offer.goal.rootGoalId && progress.goal.item == offer.goal.item &&
			   sameChainTarget(progress.destination, offer.destination);
	}

	queries::QueryGoal queryGoalOf(World& world, const assets::AssetRegistry& registry, const GoalTask& goal, uint32_t item) {
		queries::QueryGoal query{
			.goalId = goal.id,
			.destination = goal.destinationEntity,
			.destinationPosition = goal.destinationPosition,
			.item = item,
			.builderSpots = goal.builderSpots,
		};
		const auto* config = world.isAlive(goal.destinationEntity) ? world.getComponent<StorageConfiguration>(goal.destinationEntity) : nullptr;
		const auto* itemDef = registry.getDefinitionById(item);
		if (config != nullptr && itemDef != nullptr) {
			query.destinationPriority = static_cast<uint8_t>(config->getPriorityFor(itemDef->defName, itemDef->category));
		}
		return query;
	}

	uint64_t listColonyBoxes(
		World& world, const assets::AssetRegistry& registry, ColonyStorageKnowledge& knowledge, std::vector<queries::KnownBox>& boxes
	) {
		boxes.clear();
		uint64_t stamp = 0xCBF29CE484222325ULL;
		const auto mix = [&stamp](uint64_t value) { stamp = (stamp ^ value) * 0x100000001B3ULL; };
		for (auto [box, config, store, at, appearance] : world.view<StorageConfiguration, Inventory, Position, Appearance>()) {
			if (store.items.empty() || !knowledge.knows(world, registry, box)) {
				continue;
			}
			const uint64_t key = hashWorldEntity(at.value, registry.getDefNameId(appearance.defName));
			const bool	   packaged = world.hasComponent<Packaged>(box);
			const size_t   first = boxes.size();
			for (const ItemStack& stack : store.items) {
				const uint32_t item = registry.getDefNameId(stack.defName);
				const auto	   same = std::find_if(boxes.begin() + static_cast<std::ptrdiff_t>(first), boxes.end(), [item](const queries::KnownBox& known) {
					return known.item == item;
				});
				if (same != boxes.end()) {
					same->quantity += stack.quantity;
					continue;
				}
				const auto* itemDef = registry.getDefinitionById(item);
				boxes.push_back({
					.box = box,
					.key = key,
					.position = at.value,
					.item = item,
					.quantity = stack.quantity,
					.priority = itemDef != nullptr ? static_cast<uint8_t>(config.getPriorityFor(itemDef->defName, itemDef->category)) : uint8_t{0},
					.packaged = packaged,
				});
			}
		}
		for (const queries::KnownBox& known : boxes) {
			mix(static_cast<uint64_t>(known.box));
			mix((uint64_t{known.item} << 32) | known.quantity);
			mix((uint64_t{known.priority} << 1) | (known.packaged ? 1U : 0U));
		}
		return stamp;
	}

	std::span<const queries::KnownBox> AIDecisionSystem::colonyBoxes(uint64_t& stamp) {
		if (!knownBoxesListed) {
			knownBoxesStamp = listColonyBoxes(*world, m_registry, m_colonyStorage, knownBoxes);
			knownBoxesListed = true;
		}
		stamp = knownBoxesStamp;
		return knownBoxes;
	}

	void AIDecisionSystem::setChains(const assets::EntryLibrary& entries, queries::QueryEvaluator& queries) {
		library = &entries;
		evaluator = &queries;
		chainedNeeds = 0;
		creatureChains.clear();
		for (const assets::CreatureEntry& creature : entries.creatures) {
			CreatureChains chains;
			chains.definition = m_registry.getDefNameId(creature.name);
			for (const assets::CreatureNeed& need : creature.needs) {
				const std::optional<NeedType> tracked = trackedNeed(entries, need.id);
				for (const assets::SatisfiedBy& row : need.satisfiedBy) {
					if (!row.chain.has_value()) {
						continue;
					}
					// A row's condition is evaluated by the entries' conditions pass, which the decision does not run.
					if (!row.when.empty()) {
						LOG_WARNING(
							Engine, "[AI] %s's %s: a <satisfiedBy> row with a condition offers no option", creature.name.c_str(),
							entries.needIds[need.id.index].c_str()
						);
						continue;
					}
					if (!tracked.has_value()) {
						LOG_WARNING(
							Engine, "[AI] %s's %s is no need the sim tracks, so its chains are offered for nothing", creature.name.c_str(),
							entries.needIds[need.id.index].c_str()
						);
						continue;
					}
					chains.needChains.push_back({.need = *tracked, .chain = row.chain->handle, .label = need.label.c_str()});
					chainedNeeds = static_cast<uint8_t>(chainedNeeds | needBit(*tracked));
				}
			}
			for (const assets::EntryHandle<assets::BehaviorEntry> behavior : creature.behaviors) {
				const assets::BehaviorEntry& entry = entries.behaviors[behavior.index];
				for (const assets::IdleRow& row : entry.idle) {
					if (!row.when.empty()) {
						LOG_WARNING(Engine, "[AI] %s: an <idle> row with a condition offers no option", entry.id.c_str());
						continue;
					}
					chains.idleChains.push_back({.chain = row.chain.handle, .label = entry.label.empty() ? entry.id.c_str() : entry.label.c_str()});
				}
			}
			creatureChains.push_back(std::move(chains));
		}
		workChains.clear();
		for (const assets::WorkEntry& work : entries.work) {
			const assets::CategoryEntry& category = entries.categories[work.category.handle.index];
			workChains.push_back({
				.goalType = goalTypeOf(work.goal),
				.claimsOnSource = claimsOnSource(entries, work.chain.handle, 0),
				.label = category.label.empty() ? category.id.c_str() : category.label.c_str(),
			});
		}
	}

	void AIDecisionSystem::addChainOptions(const ChainDecision& decision, DecisionTrace& trace) {
		auto* actions = world->tryGetSystem<ActionSystem>();
		if (library == nullptr || evaluator == nullptr || actions == nullptr) {
			return;
		}
		const CreatureChains* creature = nullptr;
		if (const auto* appearance = world->getComponent<Appearance>(decision.entity)) {
			const uint32_t definition = m_registry.getDefNameId(appearance->defName);
			for (const CreatureChains& chains : creatureChains) {
				creature = chains.definition == definition ? &chains : creature;
			}
		}
		const auto offerOption = [&](ChainOffer offer, EvaluatedOption option, uint64_t stableKey, std::size_t round) {
			const auto index = static_cast<uint16_t>(chainOffers.size());
			option.taskType = TaskType::Chain;
			option.chainOffer = index;
			option.tiebreakId = (stableKey << 16) | index;
			chainOffers.push_back(std::move(offer));
			resolveChainTarget(decision, chainOffers.back(), option, round);
			trace.options.push_back(option);
		};

		// One option per chain the creature's seeking needs name, serving every one of them, on the rung of the most
		// pressing.
		if (creature != nullptr) {
			struct NamedChain {
				assets::EntryHandle<assets::ChainEntry> chain;
				uint8_t									needs = 0;
			};
			std::array<NamedChain, static_cast<std::size_t>(NeedType::Count)> named{};
			std::size_t														  namedCount = 0;
			for (const CreatureChains::NeedChain& row : creature->needChains) {
				if (!decision.needs.get(row.need).needsAttention()) {
					continue;
				}
				const auto end = named.begin() + static_cast<std::ptrdiff_t>(namedCount);
				const auto existing = std::find_if(named.begin(), end, [&](const NamedChain& each) { return each.chain == row.chain; });
				if (existing != end) {
					existing->needs = static_cast<uint8_t>(existing->needs | needBit(row.need));
				} else if (namedCount < named.size()) {
					named[namedCount++] = {.chain = row.chain, .needs = needBit(row.need)};
				}
			}
			for (std::size_t chainIndex = 0; chainIndex < namedCount; ++chainIndex) {
				const NamedChain& served = named[chainIndex];
				// The need it shows is the lowest of those it serves; the label is that need's.
				NeedType	shown = NeedType::Count;
				const char* label = "";
				bool		critical = false;
				for (const CreatureChains::NeedChain& row : creature->needChains) {
					if ((served.needs & needBit(row.need)) == 0 || row.chain != served.chain) {
						continue;
					}
					const Need& need = decision.needs.get(row.need);
					critical = critical || need.isCritical();
					if (shown == NeedType::Count || need.value < decision.needs.get(shown).value) {
						shown = row.need;
						label = row.label;
					}
				}
				EvaluatedOption option;
				option.needType = shown;
				option.needValue = decision.needs.get(shown).value;
				option.threshold = decision.needs.get(shown).seekThreshold;
				option.critical = critical;
				option.tier = critical ? m_rungs.criticalNeed : m_rungs.ordinaryNeed;
				option.needsServed = static_cast<uint8_t>(std::popcount(served.needs));
				option.reason = label;
				// Its round widens as its first need's does (widenedSlotOf).
				const auto		  slot = static_cast<std::size_t>(std::countr_zero(served.needs));
				const std::size_t round = kNearestOfCount << decision.sourceReach.roundWidening[slot];
				offerOption({.chain = served.chain, .kind = ChainEntryKind::Need, .needs = served.needs}, option, served.chain.index, round);
			}

			// Idle rows, ranked in the creature's order ahead of any score.
			for (std::size_t row = 0; row < creature->idleChains.size(); ++row) {
				const CreatureChains::IdleChain& idle = creature->idleChains[row];
				EvaluatedOption					 option;
				option.tier = m_rungs.idle;
				option.orderRank = static_cast<uint8_t>(std::numeric_limits<uint8_t>::max() - std::min<std::size_t>(row, 254));
				option.reason = idle.label;
				offerOption({.chain = idle.chain, .kind = ChainEntryKind::Idle}, option, idle.chain.index, 0);
			}
		}

		// Colony work: each work entry once per goal of its type and, for goals that take items, per item the goal still
		// wants, in goal id order.
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const ClaimExclusion	self = ClaimExclusion::of(decision.currentTask);
		const float				carriedKg = carriedCargoMassKg(decision.inventory, m_registry);
		for (std::size_t workIndex = 0; workIndex < library->work.size(); ++workIndex) {
			const assets::WorkEntry& work = library->work[workIndex];
			const WorkChains&		 resolved = workChains[workIndex];
			const bool				 roots = work.goal == assets::WorkGoal::Root;
			if (!roots && !resolved.goalType.has_value()) {
				continue;
			}
			goalOrder.clear();
			for (const GoalType type : kGoalTypes) {
				if (roots || type == *resolved.goalType) {
					goals.forEachGoalOfType(type, [&](const GoalTask& goal) {
						if (goal.status == GoalStatus::Available && (!roots || !goal.parentGoalId.has_value())) {
							goalOrder.push_back(goal.id);
						}
					});
				}
			}
			std::sort(goalOrder.begin(), goalOrder.end());
			for (const uint64_t goalId : goalOrder) {
				const GoalTask* goal = goals.getGoal(goalId);
				const uint64_t	rootId = goals.rootOf(goalId);
				const GoalTask* root = goals.getGoal(rootId);
				if (goal == nullptr || root == nullptr) {
					continue;
				}
				const NeedBasis basis = goal->type == GoalType::Harvest ? harvestBasis(*root) : NeedBasis::Stock;
				const auto		offerFor = [&](uint32_t item) {
					 const uint32_t rootLeft = item != 0 ? rootAvailable(m_needs.get(*world, rootId, item, basis), m_claims, rootId, item, self)
														 : std::numeric_limits<uint32_t>::max();
					 if (rootLeft == 0) {
						 return;
					 }
					 ChainOffer offer{
						 .chain = work.chain.handle,
						 .kind = ChainEntryKind::Work,
						 .work = {static_cast<uint32_t>(workIndex)},
						 .carriesIn = work.sourceCarried,
					 };
					 offer.goal = {.goalId = goalId, .rootGoalId = rootId, .item = item, .quantity = item != 0 ? rootLeft : 1U};
					 // A placement carries its packaged thing (the goal's destination entity) to the goal's spot.
					 if (goal->type == GoalType::PlacePackaged) {
						 const auto* at = world->getComponent<Position>(goal->destinationEntity);
						 offer.target = destinationOf(*goal);
						 offer.target.position = at != nullptr ? at->value : goal->destinationPosition;
						 offer.target.goal = offer.target.position;
						 offer.destination = placeAt(goal->destinationPosition);
					 } else {
						 offer.destination = destinationOf(*goal);
					 }
					 EvaluatedOption option;
					 option.chainGoalId = goalId;
					 option.reason = resolved.label;
					 // Work whose root is a craft or a build, and a placement being carried, is committed.
					 const bool carryingPlacement =
						 goal->type == GoalType::PlacePackaged &&
						 decision.inventory.carryingPackagedEntity == static_cast<uint64_t>(goal->destinationEntity);
					 option.tier = root->type == GoalType::Craft || root->type == GoalType::Build || carryingPlacement ? m_rungs.committedWork
																														: work.rung;
					 // The goods it carries toward the root: all it holds of anything but food; of food only what its own
					 // task's claims carry.
					 if (work.sourceCarried) {
						 const auto*	def = m_registry.getDefinitionById(item);
						 const uint32_t held = item != 0 ? availableQuantity(decision.inventory, m_registry.getDefName(item)) : 0U;
						 const uint32_t carried = cargoToward(decision.currentTask, rootId, item, held, def != nullptr && def->isEdible());
						 if (carried == 0) {
							 return;
						 }
						 offer.goal.quantity = std::min(offer.goal.quantity, carried);
					 }
					 offerOption(std::move(offer), option, goalId, 0);
					 EvaluatedOption& offered = trace.options.back();
					 ChainOffer&		 made = chainOffers.back();
					 if (offered.status != OptionStatus::Available || item == 0 || work.sourceCarried) {
						 return;
					 }
					 // The planned amount: the root's need, what the source has left, and what the creature can lift.
					 // A cut's expected yield sizes its in-flight.
					 uint32_t planned = made.goal.quantity;
					 if (made.source.resolved()) {
						 if (made.source.claimKind == assets::ClaimKind::SourceQuantity) {
							 planned = std::min(planned, made.source.claimQuantity);
						 }
						 const auto* sourceDef = m_registry.getDefinitionById(made.source.defNameId);
						 if (sourceDef != nullptr && sourceDef->capabilities.harvestable.has_value() &&
							 m_registry.harvestYieldId(made.source.defNameId) == item) {
							 made.goal.expectedYield = std::min(planned, sourceDef->capabilities.harvestable->amountMax);
							 planned = made.goal.expectedYield;
						 } else {
							 planned = std::min(planned, pickupUnitsThatFit(decision.inventory, m_registry, item, carriedKg));
						 }
					 }
					 if (planned == 0) {
						 offered.status = OptionStatus::NoRoom;
						 return;
					 }
					 made.goal.quantity = planned;
				};
				if (work.sourceCarried || !goal->acceptedDefNameIds.empty()) {
					for (const uint32_t item : goal->acceptedDefNameIds) {
						offerFor(item);
					}
				} else {
					offerFor(goal->yieldDefNameId);
				}
			}
		}
	}

	void AIDecisionSystem::resolveChainTarget(const ChainDecision& decision, ChainOffer& offer, EvaluatedOption& option, std::size_t round) {
		auto*			  actions = world->tryGetSystem<ActionSystem>();
		const ChainStart  start{.chain = offer.chain, .target = offer.target, .source = offer.source, .destination = offer.destination, .goal = offer.goal};
		const glm::vec2	  here = decision.position.value;
		const auto		  routeEnd = [&](const ChainTarget& target) -> std::optional<glm::vec2> {
			   const bool	  keyed = target.kind == ChainTarget::Kind::Thing || target.kind == ChainTarget::Kind::Box;
			   const uint64_t verdict = keyed ? target.key : hashWorldEntity(target.position, 0);
			   if (decision.haveMesh && decision.sourceReach.hasVerdict(verdict)) {
				   return std::nullopt;
			   }
			   if (!decision.haveMesh || target.position == here) {
				   return target.position;
			   }
			   return routeEndFor(here, decision.hisLabel, decision.agentRadius, target.position);
		};

		option.status = OptionStatus::NoSource;
		const ActionSystem::ReachedStep reached = actions->firstReachedStep(decision.inventory, start);
		ChainTarget						first;
		if (reached.go == nullptr) {
			// A chain that acts before it walks acts where the creature stands.
			first = placeAt(here);
		} else if (reached.go->to) {
			switch (*reached.go->to) {
				case assets::StepTarget::Target:
					first = offer.target;
					break;
				case assets::StepTarget::Source:
					first = offer.source;
					break;
				case assets::StepTarget::Destination:
					first = offer.destination;
					break;
			}
		}
		// A work entry's source query picks its source; a chain whose first `go` asks a query picks its first target.
		const assets::WorkEntry* work = offer.work.valid() ? &library->work[offer.work.index] : nullptr;
		// While the creature runs this option, the target it chose is asked first and kept while it survives.
		const ChainProgress& running = decision.currentTask.chain;
		const bool			 sameEntry = decision.currentTask.type == TaskType::Chain && running.active() && running.entryKind == offer.kind &&
								 running.frames[0].chain == offer.chain && running.work == offer.work && running.goal.goalId == offer.goal.goalId &&
								 running.goal.item == offer.goal.item;
		const auto keptKey = [sameEntry](const ChainTarget& chosen) -> std::optional<uint64_t> {
			return sameEntry && (chosen.kind == ChainTarget::Kind::Thing || chosen.kind == ChainTarget::Kind::Box) ? std::optional(chosen.key)
																												   : std::nullopt;
		};
		const auto ask = [&](assets::EntryHandle<assets::QueryEntry> query, uint8_t kinds, std::size_t alternates, std::optional<uint64_t> keep) {
			queries::QueryRequest request;
			request.query = query;
			request.creature = decision.entity;
			request.position = here;
			request.agentRadius = decision.agentRadius;
			request.memory = &decision.memory;
			request.reach = &decision.sourceReach;
			if (const auto* traits = world->getComponent<Traits>(decision.entity)) {
				request.traits = traits->ids;
			}
			request.claims = {
				.kinds = kinds,
				.needs = offer.needs,
				.tier = option.tier,
				.wanted = std::max(offer.goal.quantity, 1U),
				.self = ClaimExclusion::of(decision.currentTask),
			};
			request.alternates = alternates;
			const GoalTask*	   goal = offer.goal.goalId != 0 ? GoalTaskRegistry::Get().getGoal(offer.goal.goalId) : nullptr;
			queries::QueryGoal queryGoal;
			if (goal != nullptr) {
				queryGoal = queryGoalOf(*world, m_registry, *goal, offer.goal.item);
				request.goal = &queryGoal;
			}
			request.keepKey = keep;
			const auto regrowth = onSourceRegrowth ? &onSourceRegrowth : nullptr;
			queries::QueryWorld queryWorld{
				.navigation = m_navSystem,
				.chunks = m_chunkManager,
				.claims = &m_claims,
				.world = world,
				.piles = m_loosePiles,
				.regrowth = regrowth,
				.now = simulationSeconds(*world),
				.recentSightingGameMinutes = assets::MemoryConfig::Get().recentSightingGameMinutes(),
				.generator = &m_rng,
				.routeEnds = &m_routeEnds,
			};
			queryWorld.boxes = colonyBoxes(queryWorld.boxesStamp);
			return evaluator->evaluate(request, queryWorld);
		};
		const auto take = [&](const queries::QueryResult& result, ChainTarget& into) {
			if (const queries::QueryCandidate* pick = result.target()) {
				into = chainTargetOf(*pick);
				return true;
			}
			if (result.reserved.has_value() && result.target() == nullptr) {
				option.status = OptionStatus::Reserved;
				option.reservedBy = result.reservedBy;
				option.targetDefNameId = result.reserved->defNameId;
			} else if (result.outcome == queries::QueryOutcome::AllPassedOver && result.waitingOnReason == queries::PassOverReason::Regrowing) {
				option.status = OptionStatus::Regrowing;
			}
			if (result.waitingOn.has_value()) {
				option.targetDefNameId = result.waitingOn->defNameId;
			}
			return false;
		};
		if (work != nullptr && work->source.has_value()) {
			if (!take(ask(work->source->handle, workChains[offer.work.index].claimsOnSource, 0, keptKey(running.source)), offer.source)) {
				return;
			}
			if (reached.go != nullptr && reached.go->to == assets::StepTarget::Source) {
				first = offer.source;
			}
		}
		if (reached.go != nullptr && reached.go->query.has_value()) {
			const std::size_t		   alternates = round > 0 ? round - 1 : 0;
			const queries::QueryResult result =
				ask(reached.go->query->handle, reached.acting != nullptr ? reached.acting->claims : uint8_t{0}, alternates, keptKey(running.stepTarget));
			if (!take(result, first)) {
				return;
			}
			offer.target = first;
			// A need's nearest-of round names every ranked survivor a route request may pick among.
			if (result.ranked.size() > 1 && (first.kind == ChainTarget::Kind::Thing || first.kind == ChainTarget::Kind::Box)) {
				offer.choices.clear();
				for (const queries::QueryCandidate& candidate : result.ranked) {
					if (candidate.kind != queries::CandidateKind::Thing && candidate.kind != queries::CandidateKind::Box) {
						continue;
					}
					const bool fromSource = candidate.claimKind == assets::ClaimKind::SourceQuantity;
					offer.choices.push({
						.target = candidate.position,
						.goal = candidate.goal,
						.sourceKey = candidate.key,
						.storageId = candidate.kind == queries::CandidateKind::Box ? static_cast<uint64_t>(candidate.entity) : 0U,
						.itemDefNameId = fromSource ? candidate.item : 0U,
						.quantity = fromSource ? candidate.claimQuantity : 0U,
					});
				}
			}
		}
		if (!first.resolved()) {
			return;
		}
		// The first target and the destination are reach-tested at selection: no verdict, and joined to where he stands.
		const std::optional<glm::vec2> end = routeEnd(first);
		if (!end.has_value()) {
			return;
		}
		if (offer.destination.resolved() && glm::distance(offer.destination.position, first.position) > ActionSystem::kSameSpotMeters &&
			!routeEnd(offer.destination).has_value()) {
			return;
		}
		option.status = OptionStatus::Available;
		option.targetPosition = first.goal != first.position ? first.goal : *end;
		option.targetReachable = true;
		option.targetDefNameId = first.defNameId;
		option.sourceKey = first.kind == ChainTarget::Kind::Thing || first.kind == ChainTarget::Kind::Box ? first.key : 0U;
		option.distanceToTarget = glm::distance(here, first.position);
	}

	void AIDecisionSystem::startChainOption(
		EntityID entity, Task& task, MovementTarget& movementTarget, const EvaluatedOption& selected, const Position& position, const Memory& memory
	) {
		auto*			  actions = world->tryGetSystem<ActionSystem>();
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		// A need keeps the suspended record; any other selection discards it.
		if (task.suspended && offer.needs == 0) {
			m_claims.retire(task.suspended->instanceId);
			task.discardSuspended();
		}
		const ChainStart start{
			.chain = offer.chain,
			.target = offer.target,
			.source = offer.source,
			.destination = offer.destination,
			.goal = offer.goal,
			.tier = selected.tier,
			.entryKind = offer.kind,
			.work = offer.work,
			.needs = offer.needs,
		};
		const bool running = actions != nullptr && actions->startChain(entity, start);
		if (task.suspended) {
			m_claims.suspend(entity, task);
		}
		if (!running) {
			// Nothing started, or it finished at once: the next decision waits for the interval, so a chain that cannot
			// start is never asked to every frame.
			task.decideAtInterval = true;
			return;
		}
		task.priority = selected.score;
		task.reason = describeOption(*world, selected);
		if (offer.choices.size() > 1 && task.state == TaskState::Moving && task.chain.stepTarget.key == offer.choices[0].sourceKey) {
			task.sourceChoices = offer.choices;
		}
		m_claims.append(entity, task);
		if (task.state == TaskState::Moving) {
			requestRoute(entity, task, position, memory, movementTarget, false);
		}
	}

	bool AIDecisionSystem::moveChainTarget(EntityID entity, Task& task, std::uint8_t index) {
		auto*		actions = world->tryGetSystem<ActionSystem>();
		const auto* memory = world->getComponent<Memory>(entity);
		if (actions == nullptr || memory == nullptr) {
			return false;
		}
		const SourceChoice& choice = task.sourceChoices[index];
		ChainTarget			target;
		target.kind = choice.storageId != 0 ? ChainTarget::Kind::Box : ChainTarget::Kind::Thing;
		target.key = choice.sourceKey;
		target.entity = static_cast<EntityID>(choice.storageId);
		target.position = choice.target;
		target.goal = choice.goal;
		target.item = choice.itemDefNameId;
		if (const KnownWorldEntity* known = target.kind == ChainTarget::Kind::Thing ? memory->getWorldEntity(choice.sourceKey) : nullptr) {
			target.defNameId = known->defNameId;
			if (target.item == 0) {
				target.item = m_registry.harvestYieldId(known->defNameId);
			}
		}
		target.claimKind = choice.itemDefNameId != 0 ? assets::ClaimKind::SourceQuantity : assets::ClaimKind::Use;
		target.claimSpace = static_cast<uint8_t>(target.kind == ChainTarget::Kind::Box ? TargetKind::Entity : TargetKind::WorldKey);
		target.claimKey = target.kind == ChainTarget::Kind::Box ? choice.storageId : choice.sourceKey;
		target.claimQuantity = choice.quantity;
		if (!actions->moveGoTarget(entity, target)) {
			return false;
		}
		task.targetPosition = choice.goal;
		task.obstructedTarget = choice.goal != choice.target ? std::optional<glm::vec2>(choice.target) : std::nullopt;
		return true;
	}

} // namespace ecs
