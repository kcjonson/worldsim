#include "SimulationChecksum.h"

#include "GoalTaskRegistry.h"
#include "MarkRegistry.h"
#include "StateHash.h"
#include "World.h"
#include "components/Action.h"
#include "components/Appearance.h"
#include "components/Communal.h"
#include "components/Inventory.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/Mood.h"
#include "components/Movement.h"
#include "components/NavPath.h"
#include "components/Needs.h"
#include "components/Owner.h"
#include "components/Packaged.h"
#include "components/PlayerControlled.h"
#include "components/PlayerOrder.h"
#include "components/ResourceStack.h"
#include "components/StorageConfiguration.h"
#include "components/Structure.h"
#include "components/StructureBlueprint.h"
#include "components/Task.h"
#include "components/Transform.h"
#include "components/UniqueItem.h"
#include "components/WorkPriorities.h"
#include "components/WorkQueue.h"
#include "systems/AIDecisionSystem.h"
#include "systems/ActionSystem.h"
#include "systems/MarkSystem.h"
#include "systems/ThoughtSystem.h"
#include "systems/TimeSystem.h"

#include <construction/ConstructionWorld.h>

#include <random>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		constexpr std::array<const char*, kChecksumParts> kPartNames = {
			"clock", "random", "routes", "positions", "memories", "needs", "tasks", "inventories", "goals", "construction",
		};

		void add(StateHash& hash, const PlaceKey& key) {
			hash.add(static_cast<const world::WorldCell&>(key));
			hash.add(key.defNameId);
		}
		void add(StateHash& hash, const StorageContainerKey& key) {
			add(hash, key.place);
			hash.add(key.container);
		}
		void add(StateHash& hash, const MoverKey& key) { hash.add(key.entity); }
		void add(StateHash& hash, const EntityKey& key) { hash.add(key.entity); }
		void add(StateHash& hash, const SpotIndex& index) { hash.add(index.value); }
		void add(StateHash& hash, const DrawIndex& index) { hash.add(index.value); }
		void add(StateHash& hash, const GoalId& goal) { hash.add(goal.value); }
		void add(StateHash& hash, EntityID entity) { hash.add(entity); }
		void add(StateHash& /*hash*/, const GoalStand& /*stand*/) {}
		void add(StateHash& /*hash*/, const PointPlace& /*place*/) {}
		void add(StateHash& /*hash*/, const std::monostate& /*nothing*/) {}

		template <typename... Alternatives>
		void add(StateHash& hash, const std::variant<Alternatives...>& value) {
			hash.add(value.index());
			std::visit([&hash](const auto& held) { add(hash, held); }, value);
		}

		void add(StateHash& hash, const ChainTarget& target) {
			add(hash, target.identity);
			hash.addAll(
				target.defNameId, target.item, target.uniqueItem, target.position, target.goal, target.claimKind, target.claimQuantity,
				target.turn
			);
		}

		template <uint8_t Capacity>
		void add(StateHash& hash, const BasicClaimList<Capacity>& claims) {
			hash.add(claims.size());
			for (const Claim& claim : claims) {
				add(hash, static_cast<const std::variant<PlaceKey, EntityID, GoalId>&>(claim.target()));
				hash.addAll(claim.itemDefNameId(), claim.quantity(), claim.slotIndex(), claim.kind());
			}
		}

		void add(StateHash& hash, const std::vector<std::pair<std::string, uint32_t>>& goods) {
			hash.add(goods.size());
			for (const auto& [defName, quantity] : goods) {
				hash.addAll(defName, quantity);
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

		/// Its next draws, which stand for the generator: every one starts from a seed of the session's.
		[[nodiscard]] uint64_t hashOf(std::mt19937 generator) {
			constexpr int kDraws = 4;
			StateHash	  hash;
			for (int draw = 0; draw < kDraws; ++draw) {
				hash.add(generator());
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t clock(const World& world) {
			StateHash hash;
			if (const auto* time = world.tryGetSystem<TimeSystem>()) {
				hash.addAll(time->simulationSeconds(), time->speed());
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t generators(const World& world) {
			StateHash hash;
			if (const auto* decisions = world.tryGetSystem<AIDecisionSystem>()) {
				decisions->visitGenerators([&hash](const std::mt19937& generator) { hash.add(hashOf(generator)); });
			}
			if (const auto* actions = world.tryGetSystem<ActionSystem>()) {
				hash.add(hashOf(actions->generator()));
			}
			if (const auto* thoughts = world.tryGetSystem<ThoughtSystem>()) {
				hash.add(hashOf(thoughts->generator()));
			}
			return hash.value();
		}

		[[nodiscard]] uint64_t routes(const World& world) {
			return sumOver<MovementTarget>(
					   world,
					   [](StateHash& hash, const MovementTarget& movement) { hash.addAll(movement.target, movement.speed, movement.active); }
				   ) +
				   // Which nav generation a route was found over counts every patch, and patches land when the worker is done.
				   sumOver<NavPath>(world, [](StateHash& hash, const NavPath& path) {
					   hash.addAll(path.valid, path.current, path.waypoints);
				   }) +
				   sumOver<Task>(world, [](StateHash& hash, const Task& task) {
					   hash.addAll(task.navState, task.routeTicket != 0, task.routeGoal, task.routeWaitTicks, task.awaitingSnap);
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
			return sumOver<Memory>(world, [](StateHash& hash, const Memory& memory) {
				uint64_t things = 0;
				for (const auto& [key, known] : memory.knownWorldEntities) {
					StateHash thing;
					add(thing, key);
					thing.addAll(known.position, known.capabilityMask);
					things += thing.value();
				}
				uint64_t movers = 0;
				for (const auto& [entity, known] : memory.knownDynamicEntities) {
					StateHash mover(entity);
					mover.addAll(known.lastKnownPosition, known.lastSeenAt);
					movers += mover.value();
				}
				uint64_t structures = 0;
				for (const uint64_t segment : memory.knownSegments) {
					structures += StateHash(segment).value();
				}
				for (const uint64_t opening : memory.knownOpenings) {
					StateHash known(opening);
					known.add(true);
					structures += known.value();
				}
				hash.addAll(things, movers, structures, memory.lastPlaces.slept, memory.lastPlaces.ate, memory.lastPlaces.worked);
			});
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
				   sumOver<Mood>(world, [](StateHash& hash, const Mood& mood) { hash.addAll(mood.value, mood.target); });
		}

		void add(StateHash& hash, const ChainProgress& chain) {
			hash.add(chain.depth);
			for (uint8_t level = 0; level < chain.depth; ++level) {
				hash.addAll(chain.frames[level].chain.index, chain.frames[level].step);
			}
			hash.addAll(
				chain.entryKind, chain.work.index, chain.order.index, chain.lowMood.index, chain.row.index, chain.idleRow != nullptr, chain.needs
			);
			for (const ChainTarget* target : {&chain.target, &chain.source, &chain.destination, &chain.stepTarget}) {
				add(hash, *target);
			}
			hash.addAll(
				chain.goal.goalId, chain.goal.rootGoalId, chain.goal.item, chain.goal.quantity, chain.goal.cargo, chain.stepStartedAt,
				chain.takenItem, chain.takenQuantity, chain.takenUniqueItem, chain.heldItem, chain.heldAtStart
			);
		}

		[[nodiscard]] uint64_t tasks(const World& world) {
			return sumOver<Task>(
					   world,
					   [](StateHash& hash, const Task& task) {
						   hash.addAll(
							   task.state, task.targetPosition, task.obstructedTarget, task.priorityTier, task.priority, task.instanceId,
							   task.timeSinceEvaluation, task.decideAtInterval, task.bumpedBy
						   );
						   add(hash, task.chain);
					   }
				   ) +
				   sumOver<Action>(world, [](StateHash& hash, const Action& action) {
					   hash.addAll(
						   std::string_view(actionName(action)), action.state, action.duration, action.elapsed, action.paidFraction, action.rounds,
						   action.targetPosition, action.rowTarget.index(), action.heldTarget
					   );
				   }) +
				   sumOver<PlayerOrder>(world, [](StateHash& hash, const PlayerOrder& order) {
					   hash.addAll(order.order.index, order.stage, order.underWay);
					   add(hash, order.target);
				   }) +
				   sumOver<PlayerControlled>(world, [](StateHash& /*hash*/, const PlayerControlled& /*controlled*/) {});
		}

		void add(StateHash& hash, const ItemStack& stack) { hash.addAll(stack.defName, stack.quantity, stack.uniqueItem); }
		void add(StateHash& hash, const std::optional<ItemStack>& stack) {
			hash.add(stack.has_value());
			if (stack.has_value()) {
				add(hash, *stack);
			}
		}

		[[nodiscard]] uint64_t inventories(const World& world) {
			return sumOver<Inventory>(
					   world,
					   [](StateHash& hash, const Inventory& inventory) {
						   for (const std::optional<ItemStack>* slot :
								{&inventory.leftHand, &inventory.rightHand, &inventory.belt[0], &inventory.belt[1]}) {
							   add(hash, *slot);
						   }
						   for (const std::vector<ItemStack>* stacks : {&inventory.items, &inventory.worn}) {
							   hash.add(stacks->size());
							   for (const ItemStack& stack : *stacks) {
								   add(hash, stack);
							   }
						   }
						   hash.add(inventory.carryingPackagedEntity);
					   }
				   ) +
				   sumOver<ResourceStack>(
					   world, [](StateHash& hash, const ResourceStack& pile) { hash.addAll(pile.quantity, pile.uniqueItem); }
				   ) +
				   sumOver<Packaged>(
					   world,
					   [](StateHash& hash, const Packaged& crate) {
						   hash.addAll(crate.targetPosition, crate.targetRotation, crate.beingCarried);
					   }
				   ) +
				   sumOver<Appearance>(world, [](StateHash& hash, const Appearance& appearance) { hash.add(appearance.defName); }) +
				   sumOver<UniqueItem>(world, [](StateHash& hash, const UniqueItem& item) { hash.addAll(item.defName, item.material); }) +
				   sumOver<Owner>(world, [](StateHash& hash, const Owner& owner) { hash.addAll(owner.colonist, owner.given); }) +
				   sumOver<Communal>(world, [](StateHash& hash, const Communal& /*communal*/) { hash.add(std::string_view("communal")); });
		}

		[[nodiscard]] uint64_t goals(const World& world) {
			uint64_t sum = 0;
			for (const GoalType type :
				 {GoalType::Haul, GoalType::Harvest, GoalType::Craft, GoalType::Build, GoalType::Deconstruct, GoalType::PlacePackaged,
				  GoalType::Marked}) {
				GoalTaskRegistry::Get().forEachGoalOfType(type, [&sum](const GoalTask& goal) {
					StateHash hash(goal.id);
					hash.addAll(
						goal.type, goal.destinationEntity, goal.destinationPosition, goal.owner, goal.parentGoalId, goal.status, goal.yieldDefNameId,
						goal.acceptedDefNameIds, goal.acceptedCategories
					);
					sum += hash.value();
				});
			}
			sum += sumOver<Task>(world, [](StateHash& hash, const Task& task) {
				hash.add(task.claimSeq);
				add(hash, task.claims);
				hash.add(task.suspended.has_value());
				if (task.suspended.has_value()) {
					hash.addAll(task.suspended->instanceId, task.suspended->claimSeq, task.suspended->goalId, task.suspended->letGo);
					add(hash, task.suspended->claims);
				}
			});
			if (const auto* marks = world.tryGetSystem<MarkSystem>()) {
				for (const auto& [target, mark] : marks->registry().all()) {
					StateHash hash;
					add(hash, target);
					hash.addAll(mark.kind.index, mark.placedAt, mark.byPlayer, mark.regions, mark.goalId, mark.wait);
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
				for (const StorageRule& rule : storage.rules) {
					hash.addAll(rule.defName, rule.category, rule.priority, rule.minAmount, rule.maxAmount);
				}
			});
			sum += sumOver<WorkPriorities>(world, [](StateHash& hash, const WorkPriorities& priorities) {
				for (const WorkPrioritySetting& setting : priorities.settings) {
					hash.addAll(setting.value, setting.forbidden);
				}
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
				}
				hash.addAll(segment.material, segment.thicknessPreset, segment.hostFoundation, segment.state, segment.entity);
				sum += hash.value();
			}
			for (const construction::Opening& opening : construction->openings()) {
				StateHash hash = recordHash(Record::Opening, opening.id);
				hash.addAll(opening.segment, opening.t, opening.type, opening.material, opening.thicknessPreset, opening.state, opening.entity);
				sum += hash.value();
			}
			for (const construction::FloorRemoval& removal : construction->removals()) {
				StateHash hash = recordHash(Record::Removal, removal.id);
				hash.addAll(removal.target, removal.piece, removal.outline, removal.entity);
				sum += hash.value();
			}
			return sum;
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

	SimulationChecksum checksumOf(const World& world, const construction::ConstructionWorld* construction) {
		SimulationChecksum sum;
		sum.of(ChecksumPart::Clock) = clock(world);
		sum.of(ChecksumPart::Random) = generators(world);
		sum.of(ChecksumPart::Routes) = routes(world);
		sum.of(ChecksumPart::Positions) = positions(world);
		sum.of(ChecksumPart::Memories) = memories(world);
		sum.of(ChecksumPart::Needs) = needs(world);
		sum.of(ChecksumPart::Tasks) = tasks(world);
		sum.of(ChecksumPart::Inventories) = inventories(world);
		sum.of(ChecksumPart::Goals) = goals(world);
		sum.of(ChecksumPart::Construction) = constructed(world, construction);
		return sum;
	}

} // namespace ecs
