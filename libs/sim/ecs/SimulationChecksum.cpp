#include "SimulationChecksum.h"

#include "ColonyMembership.h"
#include "GoalTaskRegistry.h"
#include "MarkRegistry.h"
#include "StateHash.h"
#include "WorkPriorities.h"
#include "World.h"
#include "components/Action.h"
#include "components/Appearance.h"
#include "components/Attributes.h"
#include "components/ChosenClothes.h"
#include "components/ClothesChange.h"
#include "components/Communal.h"
#include "components/DecisionTrace.h"
#include "components/Inventory.h"
#include "components/Knowledge.h"
#include "components/LaidByPack.h"
#include "components/Location.h"
#include "components/LowMood.h"
#include "components/Memory.h"
#include "components/MinimumsBeingMet.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/NavPath.h"
#include "components/Needs.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/PlayerControlled.h"
#include "components/PlayerOrder.h"
#include "components/Posture.h"
#include "components/ResourceStack.h"
#include "components/Skills.h"
#include "components/SourceReachMemo.h"
#include "components/StorageConfiguration.h"
#include "components/Structure.h"
#include "components/StructureBlueprint.h"
#include "components/StructureHealth.h"
#include "components/Task.h"
#include "components/ThoughtSourceState.h"
#include "components/Thoughts.h"
#include "components/Traits.h"
#include "components/Transform.h"
#include "components/UniqueItem.h"
#include "components/WorkHistory.h"
#include "components/WorkPriorities.h"
#include "components/WorkQueue.h"
#include "systems/AIDecisionSystem.h"
#include "systems/ActionSystem.h"
#include "systems/CropSystem.h"
#include "systems/MarkSystem.h"
#include "systems/StripSystem.h"
#include "systems/ThoughtSystem.h"
#include "systems/TimeSystem.h"

#include <construction/ConstructionWorld.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>

#include <algorithm>
#include <ranges>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		constexpr std::array<const char*, kChecksumParts> kPartNames = {
			"clock", "random", "routes", "positions", "memories", "people", "needs", "tasks", "inventories", "goals", "construction", "fields", "ground",
		};

		/// A list whose order matters.
		template <typename Range, typename AddOne>
		void addEach(StateHash& hash, const Range& range, AddOne&& addOne) {
			hash.add(std::ranges::size(range));
			for (const auto& one : range) {
				addOne(hash, one);
			}
		}
		/// A table or set, whose order is nothing.
		template <typename Range, typename AddOne>
		void addSet(StateHash& hash, const Range& range, AddOne&& addOne) {
			uint64_t sum = 0;
			for (const auto& one : range) {
				StateHash each;
				addOne(each, one);
				sum += each.value();
			}
			hash.addAll(std::ranges::size(range), sum);
		}

		void add(StateHash& hash, const PlaceKey& key) {
			hash.add(static_cast<const world::WorldCell&>(key));
			hash.add(key.defNameId);
		}
		void add(StateHash& hash, const StorageContainerKey& key) {
			add(hash, key.place);
			hash.add(key.container);
		}
		void add(StateHash& hash, const MoverKey& key) { hash.add(key.entity); }
		void add(StateHash& hash, const AnimalKey& key) { hash.addAll(key.chunk.key(), key.group, key.number); }
		void add(StateHash& hash, const fields::StripKey& key) { hash.addAll(key.field, key.rowMillidegrees, key.band, key.segment, key.work, key.patch); }
		void add(StateHash& hash, const EntityKey& key) { hash.add(key.entity); }
		void add(StateHash& hash, const SpotIndex& index) { hash.add(index.value); }
		void add(StateHash& hash, const DrawIndex& index) { hash.add(index.value); }
		void add(StateHash& hash, const GoalId& goal) { hash.add(goal.value); }
		void add(StateHash& hash, EntityID entity) { hash.add(entity); }
		void add(StateHash& /*hash*/, const GoalStand& /*stand*/) {}
		void add(StateHash& /*hash*/, const PointPlace& /*place*/) {}
		void add(StateHash& /*hash*/, const std::monostate& /*nothing*/) {}
		void add(StateHash& hash, const geometry::Ring& ring) {
			addEach(hash, ring, [](StateHash& into, const geometry::Vec2i64& corner) { into.addAll(corner.x, corner.y); });
		}
		void add(StateHash& hash, const geometry::RegionPolygon& polygon) {
			const geometry::RegionRings rings(polygon);
			addEach(hash, rings, [](StateHash& into, const geometry::Ring& ring) { add(into, ring); });
		}
		void add(StateHash& hash, const fields::RowAxes& rows) {
			hash.addAll(rows.frame.origin(), rows.origin.x, rows.origin.y, rows.rowMillidegrees);
		}
		void add(StateHash& hash, const std::vector<std::pair<std::string, uint32_t>>& goods) {
			addEach(hash, goods, [](StateHash& into, const auto& good) { into.addAll(good.first, good.second); });
		}

		// What an action's row acts on.
		void add(StateHash& hash, const TakeSource& source) {
			hash.addAll(
				source.itemDefName, source.quantity, source.sourcePosition, source.sourceDefName, source.destroySource, source.regrowthTime,
				source.clears, source.setsAside, source.dropAt, source.leavesGoods, source.sourceStorageId, source.uniqueItem,
				source.leavesMinimum, source.boundFor, source.askedFor, source.asEquipment, source.workPerSecond
			);
		}
		void add(StateHash& hash, const WorkedBlueprint& work) { hash.addAll(work.targetEntityId, work.skillLevel); }
		void add(StateHash& hash, const CraftAtStation& craft) {
			hash.addAll(craft.recipeDefName, craft.material, craft.stationEntityId);
			add(hash, craft.inputs);
			addEach(hash, craft.outputs, [](StateHash& into, const CraftOutput& output) {
				into.addAll(output.defName, output.count, output.material);
			});
		}
		void add(StateHash& hash, const PutReceiver& put) {
			hash.addAll(put.itemDefName, put.quantity, put.receiverEntityId, put.deliverToCraftStation, put.uniqueItem);
		}
		void add(StateHash& hash, const PackagedThing& thing) {
			hash.addAll(thing.packagedEntityId, thing.targetPosition, thing.targetRotation);
		}
		void add(StateHash& hash, const KilledCreature& killed) { hash.addAll(killed.creature, killed.yieldDefName); }
		void add(StateHash& hash, const ChangedGarment& garment) { hash.add(garment.item); }
		void add(StateHash& hash, const WorkedStrip& till) {
			add(hash, till.strip);
			hash.addAll(till.millimetersPerSecond, till.millimetersPerSeed, till.stand, till.standMm, till.halfMetre, till.isAtStart, till.metersToStart);
		}

		template <typename... Alternatives>
		void add(StateHash& hash, const std::variant<Alternatives...>& value) {
			hash.add(value.index());
			std::visit([&hash](const auto& held) { add(hash, held); }, value);
		}

		void add(StateHash& hash, const std::optional<ClaimTarget>& target) {
			hash.add(target.has_value());
			if (target.has_value()) {
				add(hash, static_cast<const std::variant<PlaceKey, EntityID, GoalId, AnimalKey, fields::StripKey>&>(*target));
			}
		}

		void add(StateHash& hash, const ChainTarget& target) {
			add(hash, target.identity);
			hash.addAll(
				target.defNameId, target.item, target.uniqueItem, target.position, target.goal, target.claimKind, target.claimQuantity,
				target.turn
			);
			add(hash, target.claimTarget);
		}

		template <uint8_t Capacity>
		void add(StateHash& hash, const BasicClaimList<Capacity>& claims) {
			hash.add(claims.size());
			for (const Claim& claim : claims) {
				add(hash, static_cast<const std::variant<PlaceKey, EntityID, GoalId, AnimalKey, fields::StripKey>&>(claim.target()));
				hash.addAll(claim.itemDefNameId(), claim.quantity(), claim.slotIndex(), claim.kind());
			}
		}

		/// Sums what `hashOf` makes of each entity holding a T, so the pool's order is nothing to it.
		template <typename T, typename HashOf>
		[[nodiscard]] uint64_t sumOver(const World& world, HashOf&& hashOf) {
			uint64_t sum = 0;
			world.visitEach<T>([&](EntityID entity, const T& component) {
				StateHash hash(entity);
				hashOf(hash, component);
				sum += hash.value();
				return true;
			});
			return sum;
		}

		[[nodiscard]] uint64_t clock(const World& world) {
			StateHash hash;
			if (const auto* time = world.tryGetSystem<TimeSystem>()) {
				hash.add(time->simulationSeconds());
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t draws(const World& world) {
			StateHash hash;
			hash.addAll(world.sessionSeed(), world.updateNumber());
			return hash.value();
		}

		[[nodiscard]] uint64_t routes(const World& world) {
			return sumOver<MovementTarget>(
					   world,
					   [](StateHash& hash, const MovementTarget& movement) {
						   const WalkProgress& progress = movement.progress;
						   hash.addAll(
							   movement.target, movement.speed, movement.active, progress.from, progress.creature, progress.goal,
							   progress.orderedMeters, progress.looksHeld, progress.askedAgain
						   );
					   }
				   ) +
				   // Which nav generation a route was found over counts every patch, and patches land when the worker is done.
				   sumOver<NavPath>(world, [](StateHash& hash, const NavPath& path) {
					   hash.addAll(path.valid, path.current, path.toCorner, path.waypoints);
				   }) +
				   sumOver<Task>(world, [](StateHash& hash, const Task& task) {
					   hash.addAll(
						   task.navState, task.routeAskedAt, task.routeTicket != 0, task.routeGoal, task.awaitingSnap,
						   task.snapWaitDecisions, task.routeFailureDecided
					   );
					   hash.add(task.routeAskedFrom);
					   addEach(hash, task.sourceChoices, [](StateHash& into, const SourceChoice& choice) {
						   into.addAll(choice.target, choice.goal);
						   add(into, choice.sourceKey);
						   into.addAll(choice.storageId, choice.itemDefNameId, choice.quantity, choice.left, choice.uniqueItem);
					   });
				   }) +
				   sumOver<SourceReachMemo>(world, [](StateHash& hash, const SourceReachMemo& memo) {
					   addEach(hash, memo.held(), [](StateHash& into, const SourceReachMemo::Verdict& verdict) {
						   add(into, verdict.target);
						   into.addAll(verdict.tick, verdict.at);
					   });
					   hash.add(memo.forgetsBefore());
					   const std::optional<SourceReachMemo::ShutIn>& shutIn = memo.lastShutIn();
					   hash.add(shutIn.has_value());
					   if (shutIn.has_value()) {
						   hash.addAll(shutIn->at, shutIn->tick, shutIn->key.beliefVersion);
					   }
					   const std::optional<SourceReachMemo::Ground>& ground = memo.hisGround();
					   hash.addAll(memo.refusalsInARow(), ground.has_value());
					   if (ground.has_value()) {
						   hash.addAll(ground->at, ground->tick, ground->radius, ground->extent.has_value());
						   if (ground->extent.has_value()) {
							   std::ranges::for_each(ground->extent->millimeters(), [&hash](std::int64_t reach) { hash.add(reach); });
						   }
					   }
					   addEach(hash, memo.fieldsLookedOver(), [](StateHash& into, const SourceReachMemo::FieldEnds& field) {
						   into.addAll(field.field, field.at, field.tick, field.noWayTo, field.isPutOff, field.dueAt, field.stoodAt);
					   });
					   addEach(hash, memo.placesTried(), [](StateHash& into, const SourceReachMemo::TriedPlaces& site) {
						   into.addAll(site.site, site.tick, site.places);
					   });
					   addEach(hash, memo.waysToProve, [](StateHash& into, const SourceReachMemo::WayToProve& way) {
						   add(into, way.target);
						   into.addAll(way.container, way.at, way.ticket != 0, way.beliefVersion, way.askedFrom);
					   });
					   addEach(hash, memo.queryRoundWidening, [](StateHash& into, const SourceReachMemo::QueryWidening& widening) {
						   into.addAll(widening.query, widening.times);
					   });
				   });
		}

		[[nodiscard]] uint64_t positions(const World& world) {
			return sumOver<Location>(
					   world, [](StateHash& hash, const Location& location) { hash.addAll(location.point, location.remainderMillimeters); }
				   ) +
				   sumOver<Velocity>(world, [](StateHash& hash, const Velocity& velocity) { hash.add(velocity.value); }) +
				   sumOver<Rotation>(world, [](StateHash& hash, const Rotation& rotation) { hash.add(rotation.radians); });
		}

		[[nodiscard]] uint64_t memories(const World& world) {
			return sumOver<Memory>(
					   world,
					   [](StateHash& hash, const Memory& memory) {
						   // The one seen longest ago first: that one is forgotten first.
						   hash.add(memory.knownWorldEntities.size());
						   for (uint32_t at = memory.lru.head; at != Memory::kLruNull; at = memory.lru.nodes[at].next) {
							   const PlaceKey&		   key = memory.lru.nodes[at].key;
							   const KnownWorldEntity* known = memory.getWorldEntity(key);
							   add(hash, key);
							   hash.add(known != nullptr);
							   if (known != nullptr) {
								   hash.addAll(known->position, known->capabilityMask);
							   }
						   }
						   addSet(hash, memory.knownDynamicEntities, [](StateHash& into, const auto& mover) {
							   std::visit(
								   [&into](const auto& who) {
									   if constexpr (std::is_same_v<std::decay_t<decltype(who)>, AnimalKey>) {
										   add(into, who);
									   } else {
										   into.add(who);
									   }
								   },
								   mover.first
							   );
							   into.addAll(mover.second.defNameId, mover.second.lastKnownPosition, mover.second.lastSeenAt);
						   });
						   addSet(hash, memory.knownCrates, [](StateHash& into, const auto& crate) {
							   into.add(crate.first);
							   add(into, crate.second);
						   });
						   addEach(hash, memory.knownGone, [](StateHash& into, const PlaceKey& gone) { add(into, gone); });
						   addEach(hash, memory.ownToolPlaces, [](StateHash& into, const Memory::OwnToolPlace& tool) {
							   into.add(tool.tool);
							   add(into, tool.place);
						   });
						   for (const std::unordered_set<uint64_t>* structures : {&memory.knownSegments, &memory.knownOpenings}) {
							   addSet(hash, *structures, [](StateHash& into, uint64_t id) { into.add(id); });
						   }
						   const LastPlaces& places = memory.lastPlaces;
						   hash.addAll(places.slept, places.ate, places.worked, places.idle.has_value());
						   if (places.idle.has_value()) {
							   hash.addAll(places.idle->query.index, places.idle->position, places.idle->drawnFrom, places.idle->keptUntil);
						   }
						   hash.add(memory.sightRadius);
					   }
				   ) +
				   sumOver<Knowledge>(world, [](StateHash& hash, const Knowledge& knowledge) {
					   addSet(hash, knowledge.knownDefs, [](StateHash& into, uint32_t defNameId) { into.add(defNameId); });
				   });
		}

		[[nodiscard]] uint64_t people(const World& world) {
			return sumOver<Skills>(
					   world,
					   [](StateHash& hash, const Skills& skills) {
						   addSet(hash, skills.levels, [](StateHash& into, const auto& skill) { into.addAll(skill.first, skill.second); });
					   }
				   ) +
				   sumOver<Attributes>(
					   world,
					   [](StateHash& hash, const Attributes& attributes) {
						   for (const AttributeField& field : kAttributeFields) {
							   hash.add(attributes.*(field.value));
						   }
					   }
				   ) +
				   sumOver<Traits>(world, [](StateHash& hash, const Traits& traits) { hash.add(traits.ids); }) +
				   sumOver<WorkHistory>(world, [](StateHash& hash, const WorkHistory& history) { hash.add(history.lastDoneAt); }) +
				   sumOver<ColonyMember>(world, [](StateHash& hash, const ColonyMember& /*member*/) { hash.add(std::string_view("member")); });
		}

		void add(StateHash& hash, const Thought& thought) {
			const ThoughtSubject& subject = thought.subject;
			hash.addAll(
				thought.id, thought.eventType, subject.kind, subject.entity, subject.definition, subject.place, thought.feeling,
				thought.typeFeeling, thought.line, thought.subjectName, thought.moodCause, thought.moodEffect.has_value()
			);
			if (thought.moodEffect.has_value()) {
				hash.addAll(thought.moodEffect->amount, thought.moodEffect->lasts, thought.moodEffect->durationGameHours);
			}
			hash.addAll(
				thought.importance, thought.arrivedAt, thought.arrivedClock.day, thought.arrivedClock.minuteOfDay, thought.lastRepeatedAt,
				thought.lastRepeatedClock.day, thought.lastRepeatedClock.minuteOfDay, thought.expiresAt, thought.nextCheckAt, thought.endedAt,
				thought.count, thought.burstsHeard, thought.merged
			);
		}

		[[nodiscard]] uint64_t moods(const World& world) {
			return sumOver<Mood>(
					   world,
					   [](StateHash& hash, const Mood& mood) {
						   hash.addAll(mood.value, mood.target, mood.cause.kind, mood.cause.needSlot, mood.cause.thought);
						   for (const float contribution : mood.needContributions) {
							   hash.add(contribution);
						   }
						   addEach(hash, mood.thoughtContributions, [](StateHash& into, const MoodThoughtContribution& contribution) {
							   into.addAll(contribution.thought, contribution.amount);
						   });
						   hash.addAll(mood.easedAt, mood.band, mood.toastedBand, mood.toastedAt);
					   }
				   ) +
				   sumOver<Thoughts>(
					   world,
					   [](StateHash& hash, const Thoughts& thoughts) {
						   addEach(hash, thoughts.record, [](StateHash& into, const Thought& thought) { add(into, thought); });
						   hash.addAll(thoughts.heldIds, thoughts.nextId, thoughts.revision, thoughts.subjectNames, thoughts.causeNames);
						   addSet(hash, thoughts.lastLines, [](StateHash& into, const auto& line) { into.addAll(line.first, line.second); });
					   }
				   ) +
				   sumOver<ThoughtSourceState>(
					   world,
					   [](StateHash& hash, const ThoughtSourceState& sources) {
						   hash.add(sources.needLevels.has_value());
						   if (sources.needLevels.has_value()) {
							   for (const uint8_t level : *sources.needLevels) {
								   hash.add(level);
							   }
						   }
						   hash.add(sources.idleRollsAt);
						   addSet(hash, sources.firstsFired, [](StateHash& into, uint64_t fired) { into.add(fired); });
					   }
				   ) +
				   sumOver<LowMoodEpisode>(
					   world,
					   [](StateHash& hash, const LowMoodEpisode& episode) {
						   hash.add(episode.behavior.index);
						   add(hash, episode.target);
						   hash.addAll(
							   episode.pickedAt, episode.actStartedAt, episode.cooldownHours, episode.setsDownTaken, episode.endsAskedAt,
							   episode.started, episode.chainFinished, episode.takenItem, episode.takenQuantity, episode.ateTaken,
							   episode.wantedBy, episode.bursts, episode.landed, episode.run, episode.runActed, episode.runLanded,
							   episode.burstBeganAt, episode.latestVisited, episode.gaveUpOn, episode.unseenBy, episode.unseenWaitUntil,
							   episode.walkCheckedAt, episode.walkCheckMeters
						   );
						   for (const std::vector<BurstReceiver>* receivers : {&episode.receivers, &episode.visited}) {
							   addEach(hash, *receivers, [](StateHash& into, const BurstReceiver& receiver) {
								   into.addAll(receiver.colonist, receiver.heard, receiver.lastRun);
							   });
						   }
					   }
				   ) +
				   sumOver<MoodTendencies>(
					   world,
					   [](StateHash& hash, const MoodTendencies& tendencies) {
						   addEach(hash, tendencies.affinities, [](StateHash& into, const BehaviorAffinity& affinity) {
							   into.addAll(affinity.behavior.index, affinity.learned, affinity.recentPicks);
						   });
						   hash.addAll(tendencies.lastPicked.index, tendencies.inARow, tendencies.lookedAt, tendencies.cooldownEndsAt);
						   for (const double lastAt : tendencies.lastAtOrAbove) {
							   hash.add(lastAt);
						   }
					   }
				   ) +
				   sumOver<Posture>(world, [](StateHash& hash, const Posture& posture) { hash.addAll(posture.name, posture.forced); });
		}

		[[nodiscard]] uint64_t needs(const World& world) {
			return sumOver<NeedsComponent>(
					   world,
					   [](StateHash& hash, const NeedsComponent& component) {
						   for (const Need& need : component.all()) {
							   hash.add(need.value);
						   }
					   }
				   ) +
				   moods(world);
		}

		void add(StateHash& hash, const ChainProgress& chain) {
			hash.add(chain.depth);
			for (uint8_t level = 0; level < chain.depth; ++level) {
				hash.addAll(chain.frames[level].chain.index, chain.frames[level].step);
			}
			hash.addAll(
				chain.entryKind, chain.work.index, chain.order.index, chain.lowMood.index, chain.row.index, chain.idleRow != nullptr, chain.needs
			);
			if (chain.idleRow != nullptr) {
				// Two rows may run one chain, and a row has no number of its own.
				hash.addAll(chain.idleRow->chain.handle.index, chain.idleRow->when, chain.idleRow->label);
			}
			for (const ChainTarget* target : {&chain.target, &chain.source, &chain.destination, &chain.stepTarget}) {
				add(hash, *target);
			}
			hash.addAll(
				chain.goal.goalId, chain.goal.rootGoalId, chain.goal.item, chain.goal.quantity, chain.goal.cargo, chain.goal.expectedYield,
				chain.goal.heldAtOffer, chain.goal.carried, chain.goal.refills, chain.goal.stocks, chain.goal.makesRoom, chain.goal.uniqueItem, chain.goal.owner, chain.stepStartedAt,
				chain.takenItem, chain.takenQuantity, chain.takenUniqueItem, chain.afterSharedTool, chain.givenUpOnTools, chain.carriesOff,
				chain.goodsTaken, chain.goodsClaimed, chain.heldItem, chain.heldAtStart, chain.liesDown, chain.targetAtStepStart
			);
		}

		[[nodiscard]] uint64_t clothesToChange(const World& world) {
			return sumOver<ClothesChange>(
					   world,
					   [](StateHash& hash, const ClothesChange& change) {
						   addEach(hash, change.steps, [](StateHash& into, const ClothesStep& step) {
							   into.addAll(
								   step.kind, step.item, step.putOnFor.definition, step.putOnFor.condition, step.laidBy, step.taken,
								   step.madeTheirs, step.beforeBed
							   );
						   });
					   }
				   ) +
				   sumOver<ChosenClothes>(world, [](StateHash& hash, const ChosenClothes& chosen) {
					   addEach(hash, chosen.activities, [](StateHash& into, const assets::EntryHandle<assets::WorkRow>& row) {
						   into.add(row.index);
					   });
					   addEach(hash, chosen.replaced, [](StateHash& into, const ChosenClothes::Replaced& replaced) {
						   into.addAll(replaced.garment, replaced.by);
					   });
					   addEach(hash, chosen.lacking.offered, [](StateHash& into, const ChosenClothes::Lacking::Kind& kind) {
						   into.addAll(kind.first, kind.second);
					   });
					   hash.addAll(
						   chosen.asked.conditions, chosen.asked.amounts, chosen.asked.keptFromThem, chosen.reason, chosen.chosenAt,
						   chosen.idleSince, chosen.forBed, chosen.sleepAsks, chosen.wearing, chosen.gaveUp, chosen.lacking.wouldDo,
						   chosen.lacking.outOfReach, chosen.lacking.farthest, chosen.lacking.lookedAt
					   );
				   });
		}

		[[nodiscard]] uint64_t tasks(const World& world) {
			const uint64_t tableRevision = workPrioritiesRevision(world);
			return sumOver<Task>(
					   world,
					   [tableRevision](StateHash& hash, const Task& task) {
						   hash.addAll(
							   task.state, task.targetPosition, task.obstructedTarget, task.priorityTier, task.priority, task.instanceId,
							   task.updatesSinceEvaluation, task.decisionAskedFor, task.decideAtInterval, task.bumpedBy, task.standsInUseArea, task.deliveryChosen, task.pulledFrom,
							   task.boundFor, task.boundForSleep, task.searchMisses, task.searchAgainAt, task.criticalNeedsAtDecision,
							   task.urgentNeedsAtDecision, task.liftedTools, task.abandonedThing, task.abandonedThingOwner,
							   task.updatesSinceDecision, task.lossesAtDecision, task.workTableSeen == tableRevision, task.needLevelsAtDecision,
							   task.openingsSeen
						   );
						   addEach(hash, task.abandoned, [](StateHash& into, const AbandonedCargo& cargo) {
							   into.addAll(cargo.itemDefNameId, cargo.quantity, cargo.bound.stocks, cargo.bound.pulledFrom, cargo.bound.boundFor);
						   });
						   add(hash, task.chain);
					   }
				   ) +
				   sumOver<Action>(world, [](StateHash& hash, const Action& action) {
					   hash.addAll(
						   std::string_view(actionName(action)), action.state, action.duration, action.elapsed, action.paidFraction, action.rounds,
						   action.restored, action.targetPosition, action.startPosition, action.interruptable, action.waiting, action.decidedDuring, action.heldTarget,
						   action.context.consumedDefNameId, action.context.bestConsumedDefNameId, action.context.nutrition,
						   action.context.sleepQuality, action.context.targetCreature
					   );
					   add(hash, action.rowTarget);
				   }) +
				   sumOver<PlayerOrder>(world, [](StateHash& hash, const PlayerOrder& order) {
					   hash.addAll(order.order.index, order.stage, order.underWay, order.urgentAtWork);
					   add(hash, order.target);
				   }) +
				   sumOver<PlayerControlled>(world, [](StateHash& /*hash*/, const PlayerControlled& /*controlled*/) {}) +
				   // What is decided by after the decision that made the trace: the rest of it is only shown.
				   sumOver<DecisionTrace>(world, [tableRevision](StateHash& hash, const DecisionTrace& trace) {
					   // As needsForbiddenTo reads them: none once the work table has changed.
					   hash.add(trace.needsOff.tableRevision == tableRevision ? trace.needsOff.needs : NeedMask{0});
					   hash.addAll(trace.rowsOff, trace.next.has_value());
					   if (trace.next.has_value()) {
						   hash.addAll(trace.next->rootGoalId, trace.next->item, trace.next->units);
						   add(hash, trace.next->source);
					   }
				   }) +
				   clothesToChange(world);
		}

		void add(StateHash& hash, const ItemStack& stack) { hash.addAll(stack.defName, stack.quantity, stack.uniqueItem, stack.askedFor); }
		void add(StateHash& hash, const std::optional<ItemStack>& stack) {
			hash.add(stack.has_value());
			if (stack.has_value()) {
				add(hash, *stack);
			}
		}

		void add(StateHash& hash, const Inventory& inventory) {
			for (const std::optional<ItemStack>* slot :
				 {&inventory.leftHand, &inventory.rightHand, &inventory.belt[0], &inventory.belt[1]}) {
				add(hash, *slot);
			}
			for (const std::vector<ItemStack>* stacks : {&inventory.items, &inventory.worn}) {
				addEach(hash, *stacks, [](StateHash& into, const ItemStack& stack) { add(into, stack); });
			}
			hash.addAll(inventory.carryingPackagedEntity, inventory.maxCapacity, inventory.carryCapacityKg);
		}

		[[nodiscard]] uint64_t inventories(const World& world) {
			return sumOver<Inventory>(world, [](StateHash& hash, const Inventory& inventory) { add(hash, inventory); }) +
				   sumOver<LaidByPack>(
					   world,
					   [](StateHash& hash, const LaidByPack& pack) {
						   hash.add(pack.colonist);
						   add(hash, pack.goods);
					   }
				   ) +
				   sumOver<ResourceStack>(
					   world, [](StateHash& hash, const ResourceStack& pile) { hash.addAll(pile.quantity, pile.uniqueItem, pile.waitingSince, pile.boundFor, pile.askedFor); }
				   ) +
				   sumOver<Packaged>(
					   world,
					   [](StateHash& hash, const Packaged& crate) {
						   hash.addAll(crate.targetPosition, crate.targetRotation, crate.beingCarried);
					   }
				   ) +
				   sumOver<Appearance>(world, [](StateHash& hash, const Appearance& appearance) { hash.add(appearance.defName); }) +
				   sumOver<UniqueItem>(
					   world,
					   [](StateHash& hash, const UniqueItem& item) {
						   hash.addAll(item.defName, item.material, item.putOnFor.definition, item.putOnFor.condition);
					   }
				   ) +
				   sumOver<Owner>(world, [](StateHash& hash, const Owner& owner) { hash.addAll(owner.colonist, owner.given); }) +
				   sumOver<Communal>(world, [](StateHash& hash, const Communal& /*communal*/) { hash.add(std::string_view("communal")); });
		}

		/// What a task holds for others to keep off.
		void addClaims(StateHash& hash, const Task& task) {
			hash.addAll(task.instanceId, task.claimSeq);
			add(hash, task.claims);
			hash.add(task.load.size());
			for (const SuspendedWork& record : task.load) {
				hash.addAll(
					record.instanceId, record.claimSeq, record.rootGoalId, record.goalId, record.itemDefNameId, record.row.index, record.letGo,
					record.stocks, record.pulledFrom, record.boundFor, record.deliveryChosen
				);
				add(hash, record.claims);
			}
		}

		void add(StateHash& hash, const GoalTask& goal) {
			hash.addAll(
				goal.type, goal.destinationEntity, goal.destinationPosition, goal.destinationDefNameId, goal.owner,
				goal.parentGoalId, goal.status, goal.yieldDefNameId, goal.acceptedDefNameIds, goal.acceptedCategories, goal.builderSpots,
				goal.marked.has_value()
			);
			if (goal.marked.has_value()) {
				const MarkedThing& marked = *goal.marked;
				add(hash, marked.key);
				hash.addAll(marked.kind.index, marked.purpose, marked.region);
			}
			addEach(hash, goal.wallStands, [](StateHash& into, const construction::WallStand& stand) {
				into.addAll(stand.midpoint, stand.outward, stand.halfThicknessMeters, stand.halfLengthMeters, stand.shutRegion != nullptr);
				if (stand.shutRegion != nullptr) {
					addEach(into, stand.shutRegion->rooms, [](StateHash& room, const construction::ShutRoom& shut) {
						add(room, shut.ring);
						addEach(room, shut.holes, [](StateHash& hole, const geometry::Ring& ring) { add(hole, ring); });
					});
				}
			});
		}

		[[nodiscard]] uint64_t waysLookedFor(const World& world) {
			const auto* decisions = world.tryGetSystem<AIDecisionSystem>();
			if (decisions == nullptr || !decisions->fieldLook().has_value()) {
				return 0;
			}
			const AIDecisionSystem::FieldLook& look = *decisions->fieldLook();
			StateHash						   hash(look.colonist);
			hash.addAll(
				look.beliefVersion,
				look.from,
				look.isForStand,
				look.fields,
				look.isFieldBegun,
				look.updates,
				look.isBegunAgain,
				look.ways.placesAsked(),
				look.ways.noWayTo().size(),
				look.ways.stepsFromStart()
			);
			return hash.value();
		}

		[[nodiscard]] uint64_t ownWaysAsked(const World& world) {
			uint64_t sum = 0;
			if (const auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
				decisions->visitOwnWaysAsked([&sum](EntityID cutter, uint32_t item, const PlaceKey& pile, bool hadWay, uint64_t count) {
					StateHash hash(cutter);
					hash.add(item);
					add(hash, pile);
					hash.addAll(hadWay, count);
					sum += hash.value();
				});
			}
			return sum;
		}

		[[nodiscard]] uint64_t goals(const World& world) {
			uint64_t sum = 0;
			for (const GoalType type :
				 {GoalType::Haul, GoalType::Harvest, GoalType::Craft, GoalType::Build, GoalType::Deconstruct, GoalType::PlacePackaged,
				  GoalType::Marked, GoalType::Field, GoalType::Till, GoalType::Seed, GoalType::Sow, GoalType::Reap}) {
				GoalTaskRegistry::Get().forEachGoalOfType(type, [&sum](const GoalTask& goal) {
					StateHash hash(goal.id);
					add(hash, goal);
					sum += hash.value();
				});
			}
			sum += sumOver<Task>(world, [](StateHash& hash, const Task& task) { addClaims(hash, task); });
			if (const auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
				decisions->visitHeldJobs([&sum](EntityID colonist, const Task& claims) {
					StateHash hash(colonist);
					hash.add(claims.priorityTier);
					addClaims(hash, claims);
					sum += hash.value();
				});
			}
			if (const auto* marks = world.tryGetSystem<MarkSystem>()) {
				for (const auto& [target, mark] : marks->registry().all()) {
					StateHash hash;
					add(hash, target);
					hash.addAll(
						mark.kind.index, mark.position, mark.placedAt, mark.byPlayer, mark.regions, mark.setDownAt, mark.crate, mark.goalId, mark.wait
					);
					sum += hash.value();
				}
			}
			if (const auto* actions = world.tryGetSystem<ActionSystem>()) {
				for (const auto& [thing, done] : actions->cutWork().all()) {
					StateHash hash;
					add(hash, thing);
					hash.add(done);
					sum += hash.value();
				}
			}
			sum += sumOver<WorkQueue>(world, [](StateHash& hash, const WorkQueue& queue) {
				for (const CraftingJob& job : queue.jobs) {
					hash.addAll(
						job.recipeDefName, job.quantity, job.completed, job.workDone, job.onlyMaterial, job.settledMaterial, job.openMaterials
					);
				}
			});
			sum += sumOver<StorageConfiguration>(world, [](StateHash& hash, const StorageConfiguration& storage) {
				for (const std::vector<StorageRule>* rules : {&storage.rules, &storage.untakenCategories}) {
					addEach(hash, *rules, [](StateHash& into, const StorageRule& rule) {
						into.addAll(rule.defName, rule.category, rule.priority, rule.minAmount, rule.maxAmount);
					});
				}
				addEach(hash, storage.refusedItems, [](StateHash& into, const RefusedItem& refused) {
					into.addAll(refused.defName, refused.category);
				});
			});
			sum += sumOver<MinimumsBeingMet>(world, [](StateHash& hash, const MinimumsBeingMet& met) {
				addEach(hash, met.minimums, [](StateHash& into, const MinimumsBeingMet::Minimum& minimum) {
					into.addAll(minimum.item, minimum.category, minimum.units, minimum.mostMissing);
				});
			});
			sum += sumOver<WorkPriorities>(world, [](StateHash& hash, const WorkPriorities& priorities) {
				for (const WorkPrioritySetting& setting : priorities.settings) {
					hash.addAll(setting.value, setting.forbidden);
				}
				addEach(hash, priorities.setRows, [](StateHash& into, const WorkPriorities::SetRow& set) {
					into.addAll(set.row.index, set.setting.value, set.setting.forbidden);
				});
			});
			return sum;
		}

		[[nodiscard]] uint64_t constructed(const World& world, const construction::ConstructionWorld* construction) {
			uint64_t sum = sumOver<StructureBlueprint>(world, [](StateHash& hash, const StructureBlueprint& blueprint) {
				hash.addAll(blueprint.phase, blueprint.demolishing, blueprint.teardownBegun, blueprint.workTotal, blueprint.workDone);
				add(hash, blueprint.required);
				add(hash, blueprint.delivered);
			});
			sum += sumOver<Structure>(world, [](StateHash& hash, const Structure& structure) { hash.addAll(structure.kind, structure.graphId); });
			sum += sumOver<StructureHealth>(world, [](StateHash& hash, const StructureHealth& health) { hash.addAll(health.hp, health.maxHp); });
			if (construction == nullptr) {
				return sum;
			}
			enum class Record : uint8_t { Foundation, Segment, Opening, Removal };
			const auto recordHash = [](Record record, uint64_t id) {
				StateHash hash(id);
				hash.add(record);
				return hash;
			};
			for (const construction::Foundation& foundation : construction->foundations()) {
				StateHash hash = recordHash(Record::Foundation, foundation.id);
				hash.addAll(foundation.ring, foundation.holes, foundation.material, foundation.state, foundation.entity, foundation.mergeTarget);
				sum += hash.value();
			}
			for (const construction::WallSegment& segment : construction->segments()) {
				StateHash hash = recordHash(Record::Segment, segment.id);
				for (const construction::VertexId end : {segment.v0, segment.v1}) {
					const construction::Vertex* vertex = construction->getVertex(end);
					hash.add(vertex != nullptr ? vertex->point : world::WorldPoint{});
					hash.add(vertex != nullptr && vertex->madeByMerge);
					hash.add(vertex != nullptr ? vertex->formerCorner : std::nullopt);
				}
				hash.addAll(
					segment.material, segment.thicknessPreset, segment.hostFoundation, segment.state, segment.entity, segment.lineStart.x,
					segment.lineStart.y, segment.lineEnd.x, segment.lineEnd.y, segment.madeByMerge
				);
				sum += hash.value();
			}
			for (const construction::Opening& opening : construction->openings()) {
				StateHash hash = recordHash(Record::Opening, opening.id);
				hash.addAll(
					opening.segment, opening.t, opening.type, opening.material, opening.thicknessPreset, opening.state, opening.entity, opening.setting
				);
				sum += hash.value();
			}
			for (const construction::FloorRemoval& removal : construction->removals()) {
				StateHash hash = recordHash(Record::Removal, removal.id);
				hash.addAll(
					removal.target, removal.piece, removal.pieceHoles, removal.outline, removal.outlineHoles, removal.entity,
					removal.wallsOrderedDown, removal.openingsOrderedDown
				);
				sum += hash.value();
			}
			return sum;
		}

		[[nodiscard]] uint64_t fieldsSet(const fields::FieldStore* store) {
			StateHash hash;
			if (store != nullptr) {
				hash.add(store->nextId());
				addEach(hash, store->all(), [](StateHash& into, const fields::Field& field) {
					into.addAll(field.id, field.name, field.frame.origin(), field.rowMillidegrees, field.crop, field.entity);
					add(into, field.ring);
				});
			}
			return hash.value();
		}

		// Which ends of strips have been asked about decides what the next query finds out, so it is state. What was told of them
		// is the ground's. So is which field is cut next, which half metre is looked at again next, and the seed
		// as it was last counted, and what each field has to its credit.
		[[nodiscard]] uint64_t stripsLookedAt(const World& world) {
			StateHash hash;
			if (const auto* strips = world.tryGetSystem<StripSystem>()) {
				hash.addAll(strips->groundAsksLeft(), strips->nextFieldToCut(), strips->nextFieldToLookAt(), strips->isFieldLookedAtInPart());
				hash.add(strips->seedCount().updatesLeft);
				for (const auto& [item, units] : strips->seedCount().onHand) {
					hash.addAll(item, units);
				}
				for (const auto& [field, credit] : strips->seedCredits()) {
					hash.addAll(field, credit.crop, credit.units);
				}
				addEach(hash, strips->foundClosed(), [](StateHash& into, const StripSystem::FoundClosed& each) {
					add(into, each.strip);
					into.add(each.halfMetre);
				});
				strips->visitFields([&hash](EntityID field, const OpenStrips& open) {
					hash.addAll(field, open.isAwaited(), open.groundsAwaitedFrom());
					addEach(hash, open.grounds(), [](StateHash& into, const OpenStrips::Ends& ends) {
						into.addAll(ends[0].has_value(), ends[1].has_value());
					});
				});
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t cropsGrowing(const World& world) {
			StateHash hash;
			if (const auto* crops = world.tryGetSystem<CropSystem>()) {
				hash.addAll(crops->lastDayPassed(), crops->plantings().nextId());
				addEach(hash, crops->plantings().all(), [](StateHash& into, const fields::Planting& planting) {
					into.addAll(
						planting.id, planting.sowing.field, planting.sowing.crop, planting.sowing.day, planting.place, planting.growth.degreeDays,
						planting.growth.daysSinceRipe, planting.owed
					);
				});
				addEach(hash, crops->floors(), [](StateHash& into, const CropSystem::Floor& floor) {
					add(into, floor.rows);
					add(into, floor.ground);
					into.add(floor.patchesLookedAt);
				});
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t groundWorked(const fields::WorkedGround* worked) {
			StateHash hash;
			if (worked != nullptr) {
				addEach(hash, worked->patches(), [](StateHash& into, const fields::GroundPatch& patch) {
					add(into, patch.rows);
					into.addAll(patch.use.state, patch.use.planting);
					addEach(into, patch.ground, [](StateHash& polygons, const geometry::RegionPolygon& polygon) {
						add(polygons, polygon);
					});
				});
				addEach(hash, worked->stretches(), [](StateHash& into, const fields::Stretch& stretch) {
					add(into, stretch.strip);
					add(into, stretch.rows);
					add(into, stretch.ground);
					add(into, stretch.outline);
					into.addAll(stretch.worker, stretch.from, stretch.to, stretch.workedMm, stretch.isEnded, stretch.crop, stretch.seedUnits);
					into.addAll(stretch.size.widthMm, stretch.size.lengthMm, stretch.reapedSquareMeters, stretch.unitsPerSquareMeter);
				});
			}
			return hash.value();
		}

	} // namespace

	const char* checksumPartName(ChecksumPart part) {
		return kPartNames[static_cast<std::size_t>(part)];
	}

	std::vector<ChecksumPart> SimulationChecksum::partsUnlike(const SimulationChecksum& other) const {
		std::vector<ChecksumPart> unlike;
		for (std::size_t part = 0; part < kChecksumParts; ++part) {
			if (parts[part] != other.parts[part]) {
				unlike.push_back(static_cast<ChecksumPart>(part));
			}
		}
		return unlike;
	}

	SimulationChecksum checksumOf(
		const World&						   world,
		const construction::ConstructionWorld* construction,
		const fields::FieldStore*			   fields,
		const fields::WorkedGround*			   worked
	) {
		SimulationChecksum sum;
		sum.of(ChecksumPart::Clock) = clock(world);
		sum.of(ChecksumPart::Random) = draws(world);
		sum.of(ChecksumPart::Routes) = routes(world) + waysLookedFor(world) + ownWaysAsked(world);
		sum.of(ChecksumPart::Positions) = positions(world);
		sum.of(ChecksumPart::Memories) = memories(world);
		sum.of(ChecksumPart::People) = people(world);
		sum.of(ChecksumPart::Needs) = needs(world);
		sum.of(ChecksumPart::Tasks) = tasks(world);
		sum.of(ChecksumPart::Inventories) = inventories(world);
		sum.of(ChecksumPart::Goals) = goals(world);
		sum.of(ChecksumPart::Construction) = constructed(world, construction);
		sum.of(ChecksumPart::Fields) = fieldsSet(fields) + stripsLookedAt(world) + cropsGrowing(world);
		sum.of(ChecksumPart::Ground) = groundWorked(worked);
		return sum;
	}

} // namespace ecs
