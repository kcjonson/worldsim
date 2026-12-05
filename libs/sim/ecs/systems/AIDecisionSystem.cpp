#include "AIDecisionSystem.h"

#include "GoalSystemHelpers.h"

#include "../ColonyMembership.h"
#include "../FoodServices.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../LoosePileIndex.h"
#include "../StoreOrDrop.h"
#include "../WorkServices.h"
#include "../WorkingStation.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/PlayerControlled.h"
#include "../components/ResourceStack.h"
#include "../components/Skills.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"
#include "../components/WorkQueue.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "NavigationSystem.h"
#include "PlacedItemSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/ItemProperties.h"
#include "assets/PriorityConfig.h"
#include "assets/RecipeDef.h"
#include "assets/RecipeRegistry.h"
#include "assets/WorkConfig.h"
#include "world/chunk/ChunkManager.h"

#include <utils/Log.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <span>
#include <utility>

namespace ecs {

	namespace {

		/// Whether `task` is colony work: a work chain, or a hand-written craft.
		[[nodiscard]] bool isColonyWork(const Task& task) {
			switch (task.type) {
				case TaskType::Craft:
					return true;
				case TaskType::Chain:
					return task.chain.entryKind == ChainEntryKind::Work;
				default:
					return false;
			}
		}

		/// Whether `task` serves a goal that is, or whose root is, NowhereToStand, or works at an item with nowhere to
		/// stand: the craft at its item, or a chain with such a goal or target.
		[[nodiscard]] bool servesNowhereToStand(World& world, const Task& task) {
			const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
			const auto				atItem = [&goals](uint64_t entity) {
				 const GoalTask* goal = entity != 0 ? goals.getGoalByDestination(static_cast<EntityID>(entity)) : nullptr;
				 return goal != nullptr && goal->status == GoalStatus::NowhereToStand;
			};
			if (task.type == TaskType::Chain) {
				const ChainProgress& chain = task.chain;
				return goals.nowhereToStand(chain.goal.goalId) || goals.nowhereToStand(chain.goal.rootGoalId) ||
					   nowhereToStand(world, chain.target.entity) || nowhereToStand(world, chain.source.entity) ||
					   nowhereToStand(world, chain.destination.entity);
			}
			return atItem(task.targetStationId);
		}

		/// Whether `task`, a placement (`installs`: a work chain whose entry installs), places a thing that no longer waits for
		/// the spot the chain took: gone, installed, its spot taken away by the player, or given another spot. No work is
		/// left to hold the chain to.
		[[nodiscard]] bool placementWithdrawn(World& world, const Task& task, bool installs) {
			if (!installs || task.type != TaskType::Chain || task.chain.entryKind != ChainEntryKind::Work) {
				return false;
			}
			const EntityID thing = task.chain.target.entity;
			const auto*	   packaged = thing != kInvalidEntity && world.isAlive(thing) ? world.getComponent<Packaged>(thing) : nullptr;
			return packaged == nullptr || !packaged->targetPosition.has_value() || *packaged->targetPosition != task.chain.destination.position;
		}

		/// The installed item a task aiming at `target` uses from its use areas (a parts item stands exactly there); null
		/// for any other target, which is reached as before.
		[[nodiscard]] const PlacedItemIndex::Entry* itemUsedAt(World& world, glm::vec2 target) {
			const PlacedItemSystem* items = world.tryGetSystem<PlacedItemSystem>();
			const PlacedItemIndex::Entry* item = items != nullptr ? items->items().installedAt(target) : nullptr;
			return item != nullptr && !item->world.useAreas.empty() ? item : nullptr;
		}

		/// The needs `chained` names (those the creature's chains meet) that are critical now, a bit per slot
		/// (Task::criticalNeedsAtDecision).
		[[nodiscard]] NeedMask criticalNeedMask(const NeedsComponent& needs, NeedMask chained) {
			NeedMask mask = 0;
			for (std::size_t slot = 0; chained != 0 && slot < needs.all().size(); ++slot) {
				if ((chained & slotBit(slot)) != 0 && needs.at(slot).isCritical()) {
					mask = static_cast<NeedMask>(mask | slotBit(slot));
				}
			}
			return mask;
		}

		/// The entry of the action a task performs first, for the hands rule; none for a task with no action.
		[[nodiscard]] const ActionValues* firstAction(const ActionEntries& actions, TaskType taskType) {
			switch (taskType) {
				case TaskType::Craft:
					return &actions.craft();
				case TaskType::None:
					return nullptr;
				case TaskType::Chain:
					// A chain option's hands key is its offer's (AIDecisionSystem::needsFreeHands).
					return nullptr;
			}
			return nullptr;
		}

		/// Whether a task's first action needs free hands, as its action entry says (task-chains.md).
		[[nodiscard]] bool taskFirstActionNeedsHands(const ActionEntries& actions, TaskType taskType) {
			const ActionValues* action = firstAction(actions, taskType);
			if (action == nullptr) {
				// A hand-written option's task with no first action may be a missing case in firstAction.
				LOG_WARNING(
					Engine, "taskFirstActionNeedsHands: no first action for TaskType %d; assuming no hands needed", static_cast<int>(taskType)
				);
				return false;
			}
			return action->freeHands;
		}

		/// The key a route's verdict is held under in SourceReachMemo: a remembered source by its Memory key,
		/// else the target point itself (a pickup, a deposit, a toilet spot, a work site), quantized like
		/// Memory keys so the same point picked again maps to the same verdict.
		[[nodiscard]] std::uint64_t verdictKey(std::uint64_t sourceKey, const glm::vec2& target) {
			return sourceKey != 0 ? sourceKey : hashWorldEntity(target, 0);
		}

		/// The verdict key of what a task is heading for.
		[[nodiscard]] std::uint64_t verdictKeyOf(const Task& task) {
			if (task.type == TaskType::Chain) {
				// As a query reads its candidates' verdicts: a thing's memory key, a storage container's world key, else the point.
				const ChainTarget& target = task.chain.stepTarget;
				const bool		   keyed = target.kind == ChainTarget::Kind::Thing || target.kind == ChainTarget::Kind::StorageContainer;
				return verdictKey(keyed ? target.key : 0U, target.resolved() ? target.position : task.workTarget());
			}
			return verdictKey(0U, task.workTarget());
		}

		/// The skill the hand-written craft option scores with.
		constexpr const char* kSkillCrafting = "Crafting";

		/// Classify an option's rung, as its ladder position (the option's tier; a lower one outranks a higher): a craft is
		/// committed_work; a chain option carries the rung it was offered on.
		[[nodiscard]] uint8_t classifyTier(const EvaluatedOption& option, const assets::DecisionRungs& rungs) {
			switch (option.taskType) {
				case TaskType::Craft:
					return rungs.committedWork;
				case TaskType::None:
					return rungs.idle;
				case TaskType::Chain:
					// Ranked when offered (addChainOptions): its need's rung, its work entry's, or idle.
					return option.tier;
			}
			return rungs.idle;
		}

		/// Check if an option matches the current task (for the hysteresis margin)
		[[nodiscard]] bool isOptionCurrentTask(const EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers) {
			if (!currentTask.isActive() || option.status != OptionStatus::Available) {
				return false;
			}
			if (option.taskType != currentTask.type) {
				return false;
			}

			switch (option.taskType) {
				case TaskType::Craft:
					return option.craftRecipeDefName == currentTask.craftRecipeDefName &&
						   option.stationEntityId == currentTask.targetStationId;
				case TaskType::Chain:
					return option.chainOffer < offers.size() && chainMatches(offers[option.chainOffer], currentTask);
				default:
					return false;
			}
		}

		/// The in-progress margin of an option that matches the current task, else 0.
		[[nodiscard]] int16_t hysteresisBonusOf(const EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers) {
			return isOptionCurrentTask(option, currentTask, offers) ? assets::PriorityConfig::Get().getInProgressBonus() : int16_t{0};
		}

		/// Populate the (tier, score) arbitration key for an evaluated option.
		/// Sets option.tier (classifyTier) and the within-tier score breakdown (distanceFactor,
		/// taskAgeBonus, hysteresisBonus), then composes option.score. skillBonus is set by the
		/// evaluators.
		/// @param world ECS world (to read a stocking option's destination storage container priority)
		/// @param containers This update's storage container cache, holding each (container, item)'s priority
		/// @param option The option to populate (skillBonus already set by its evaluator)
		/// @param currentTask Current colonist task (for the hysteresis margin)
		/// @param currentTime Current game time (for task age calculation)
		/// @param rungs The ladder positions of the rungs options are ranked on
		void populatePriorityBonuses(
			World&						 world,
			StorageContainerRoomCache&				 containers,
			const assets::AssetRegistry& registry,
			EvaluatedOption&			 option,
			const Task&					 currentTask,
			float						 currentTime,
			const assets::DecisionRungs& rungs,
			std::span<const ChainOffer>	 offers
		) {
			const auto& priorityConfig = assets::PriorityConfig::Get();

			// Categorical tier first: it is compared before any score term.
			option.tier = classifyTier(option, rungs);

			// A wander (an idle row walking to a drawn place) is the idle floor: the draw, not its distance, chose the
			// point, so no nearest preference applies. Its whole within-tier score is 0 (no distance, skill, age, or
			// hysteresis).
			if (option.chainOffer < offers.size() && offers[option.chainOffer].drawsPlace) {
				option.distanceFactor = 0.0F;
				option.skillBonus = 0;
				option.taskAgeBonus = 0;
				option.hysteresisBonus = 0;
				option.score = 0.0F;
				return;
			}

			// Within-tier distance factor: the dominant score term, decreasing with distance, so the
			// nearest reachable source wins within a tier.
			option.distanceFactor = priorityConfig.calculateDistanceFactor(option.distanceToTarget);

			// Hysteresis margin: stick the in-progress option so a same-tier challenger must beat it
			// by more than this to win (prevents thrashing). Only matters within a tier. Assigned, not
			// only set: an option the walk moves to another source loses it.
			option.hysteresisBonus = hysteresisBonusOf(option, currentTask, offers);

			// Storage-priority within-tier bias: work stocking a storage container (a pile pickup, a pull from a
			// lower-priority storage container, a carry-in, or a cut toward a storage root) is ordered within its rung by
			// its DESTINATION storage container's priority for the item. Rank the dest storage container's StoragePriority (Low=0..Critical=3)
			// and weight it to dominate distance, so a Critical storage container farther away beats a Low storage container nearer, and
			// goods never go first to a storage container a higher one would pull them from. Tier is compared first, so
			// this never lets stocking preempt an ordinary need or committed work. 0 for every non-stocking option.
			const ChainOffer* stockingChain = option.chainOffer < offers.size() && offers[option.chainOffer].stocks ? &offers[option.chainOffer] : nullptr;
			if (stockingChain != nullptr && stockingChain->destination.entity != kInvalidEntity) {
				if (const auto destPriority = containers.priority(world, registry, stockingChain->destination.entity, stockingChain->goal.item)) {
					const auto rank = static_cast<int16_t>(static_cast<uint8_t>(*destPriority)); // 0..3
					option.storagePriorityBias = static_cast<int16_t>(rank * priorityConfig.getStoragePriorityWeight());
				}
			}

			// Task age bonus: old unclaimed goals rise within their tier. A chain option of work ages by the goal it serves,
			// unless its entry says it does not age.
			const bool ages = option.chainOffer < offers.size() && offers[option.chainOffer].ages;
			if (option.taskType == TaskType::Chain && option.status == OptionStatus::Available && option.chainGoalId != 0 && ages) {
				if (const auto* goal = GoalTaskRegistry::Get().getGoal(option.chainGoalId)) {
					option.taskAgeBonus = priorityConfig.calculateTaskAgeBonus(currentTime - goal->createdAt);
				}
			}

			// Compose the within-tier score from the breakdown fields (kept for the UI display).
			option.score = option.computeScore();
		}

		/// populatePriorityBonuses with one deciding colonist's context.
		struct OptionPriority {
			World&							   world;
			StorageContainerRoomCache&					   containers;
			const assets::AssetRegistry&	   registry;
			const Task&						   currentTask;
			float							   currentTime = 0.0F;
			const assets::DecisionRungs&	   rungs;
			/// The decision's chain offers, read as they stand when an option is ranked.
			const std::vector<ChainOffer>& offers;

			void operator()(EvaluatedOption& option) const {
				populatePriorityBonuses(world, containers, registry, option, currentTask, currentTime, rungs, offers);
			}
		};

	} // namespace

	SkillBonus SkillBonus::of(const Skills* skills, const std::string& skillName) {
		// The bonus is the level times this, up to the most (priority-config.md).
		constexpr float	  kSkillBonusMultiplier = 10.0F;
		constexpr int16_t kSkillBonusMax = 100;
		if (skills == nullptr) {
			return {};
		}
		const float level = skills->getLevel(skillName);
		return {level, static_cast<int16_t>(std::min(level * kSkillBonusMultiplier, static_cast<float>(kSkillBonusMax)))};
	}

	StorageContainerRoomCache::Slot& StorageContainerRoomCache::slotFor(EntityID container, uint32_t item) {
		if ((used + 1) * 2 > slots.size()) {
			std::vector<Slot> old;
			old.swap(slots);
			slots.assign(std::max<size_t>(64, old.size() * 2), Slot{});
			const size_t oldMask = slots.size() - 1;
			for (const Slot& slot : old) {
				if (slot.pass != pass) {
					continue;
				}
				size_t at = std::hash<uint64_t>{}((static_cast<uint64_t>(slot.container) * 0x9E3779B97F4A7C15ULL) ^ slot.item) & oldMask;
				while (slots[at].pass == pass) {
					at = (at + 1) & oldMask;
				}
				slots[at] = slot;
			}
		}
		const size_t mask = slots.size() - 1;
		size_t		 index = std::hash<uint64_t>{}((static_cast<uint64_t>(container) * 0x9E3779B97F4A7C15ULL) ^ item) & mask;
		for (; slots[index].pass == pass; index = (index + 1) & mask) {
			if (slots[index].container == container && slots[index].item == item) {
				return slots[index];
			}
		}
		Slot& slot = slots[index];
		slot = {.pass = pass, .container = container, .item = item};
		++used;
		return slot;
	}

	std::optional<StorageContainerRoomCache::Room> StorageContainerRoomCache::get(World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item) {
		Slot& slot = slotFor(container, item);
		if (!slot.roomRead) {
			read(world, registry, slot);
		}
		return slot.hasStore ? std::optional<Room>{slot.room} : std::nullopt;
	}

	uint32_t StorageContainerRoomCache::roomNetOfInbound(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, EntityID container, uint32_t item
	) {
		const auto room = get(world, registry, container, item);
		if (!room.has_value()) {
			return 0;
		}
		const auto stackRoom = [&](uint32_t id) { return get(world, registry, container, id)->stack; };
		const InboundStackRoom own = room->stack;
		const uint64_t		   stack = own.stackSize == 0 ? UINT32_MAX : own.stackSize;
		const uint64_t		   inbound = claims.inboundItems(container, item, self);
		const uint64_t		   ownSlots = inbound > own.partialRoom ? (inbound - own.partialRoom + stack - 1) / stack : 0;
		const uint64_t		   ownRoom = own.partialRoom + ownSlots * stack - inbound;
		const uint32_t		   promised = claims.inboundSlots(container, self, stackRoom);
		const uint64_t		   free = room->freeSlots > promised ? room->freeSlots - promised : 0U;
		return static_cast<uint32_t>(std::min<uint64_t>(ownRoom + free * stack, UINT32_MAX));
	}

	std::optional<StoragePriority> StorageContainerRoomCache::priority(World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item) {
		Slot& slot = slotFor(container, item);
		if (!slot.priorityRead) {
#ifdef DEVELOPMENT_BUILD
			++priorityReadOut;
#endif
			slot.priorityRead = true;
			const auto* config = world.getComponent<StorageConfiguration>(container);
			const auto* itemDef = registry.getDefinitionById(item);
			if (config != nullptr && itemDef != nullptr) {
				slot.priority = config->getPriorityFor(itemDef->defName, itemDef->category);
			}
		}
		return slot.priority;
	}

	void StorageContainerRoomCache::refresh(World& world, const assets::AssetRegistry& registry, EntityID container) {
		for (Slot& slot : slots) {
			if (slot.pass == pass && slot.container == container && slot.roomRead) {
				read(world, registry, slot);
			}
		}
	}

	void StorageContainerRoomCache::read(World& world, const assets::AssetRegistry& registry, Slot& slot) {
#ifdef DEVELOPMENT_BUILD
		++readOut;
#endif
		slot.roomRead = true;
		const auto* store = world.getComponent<Inventory>(slot.container);
		slot.hasStore = store != nullptr;
		if (store == nullptr) {
			return;
		}
		const uint32_t stackSize = Inventory::stackSizeOf(registry.getDefinitionById(slot.item));
		slot.room = {.stack = {.partialRoom = store->partialStackRoom(registry.getDefName(slot.item), stackSize), .stackSize = stackSize},
					 .freeSlots = store->freeSlots()};
	}

	void SharedWork::invalidate() {
		stationsBuilt = false;
	}

	void SharedWork::storageContainerChanged() {
		stationsBuilt = false;
	}

	const std::vector<SharedWork::Station>& SharedWork::stations(World& world, const assets::RecipeRegistry& recipes) {
		if (stationsBuilt) {
			return stationList;
		}
		stationsBuilt = true;
		stationList.clear();
		for (auto [stationEntity, stationPos, workQueue] : world.view<Position, WorkQueue>()) {
			if (!workQueue.hasPendingWork() || !isWorkingStation(world, stationEntity)) {
				continue;
			}
			const CraftingJob* nextJob = workQueue.getNextJob();
			if (nextJob == nullptr) {
				continue;
			}
			const auto* recipe = recipes.getRecipe(nextJob->recipeDefName);
			if (recipe == nullptr) {
				continue;
			}
			// Does the STATION's store already hold every input? Materials are hauled into the
			// station during provisioning (mirroring construction); the craft work is only
			// available once they're all physically present in the station, not in the colonist.
			const auto* stationStore = world.getComponent<Inventory>(stationEntity);
			bool		hasAllInputs = stationStore != nullptr;
			if (hasAllInputs) {
				for (const auto& input : recipe->inputs) {
					if (stationStore->getQuantity(input.defName) < input.count) {
						hasAllInputs = false;
						break;
					}
				}
			}
			stationList.push_back({.entity = stationEntity, .position = stationPos.value, .recipeDefName = nextJob->recipeDefName, .hasAllInputs = hasAllInputs});
		}
		return stationList;
	}

	std::vector<glm::vec2> joinRoute(std::vector<glm::vec2> waypoints, glm::vec2 at) {
		if (waypoints.size() < 2) {
			return waypoints;
		}
		constexpr float kJoinMarginMeters = 1.0F;
		constexpr float kOnLegMeters	  = 0.01F;
		const float		reach			  = glm::distance(waypoints.front(), at) + kJoinMarginMeters;
		std::size_t		leg				  = 0;
		glm::vec2		joinAt			  = waypoints.front();
		float			nearest			  = std::numeric_limits<float>::max();
		float			along			  = 0.0F;
		for (std::size_t i = 0; i + 1 < waypoints.size() && along <= reach; ++i) {
			const glm::vec2 d	 = waypoints[i + 1] - waypoints[i];
			const float		len2 = glm::dot(d, d);
			const float		t	 = len2 > 0.0F ? std::clamp(glm::dot(at - waypoints[i], d) / len2, 0.0F, 1.0F) : 0.0F;
			const glm::vec2 p	 = waypoints[i] + d * t;
			const float		off	 = glm::distance(at, p);
			if (off <= nearest) {
				nearest = off;
				leg		= i;
				joinAt	= p;
			}
			along += std::sqrt(len2);
		}
		// [at, joinAt, end of the leg, ...]: joinAt is dropped when he stands on it or it is the leg's end.
		waypoints.erase(waypoints.begin(), waypoints.begin() + static_cast<std::ptrdiff_t>(leg + 1));
		if (nearest > kOnLegMeters && glm::distance(joinAt, waypoints.front()) > kOnLegMeters) {
			waypoints.insert(waypoints.begin(), joinAt);
		}
		waypoints.insert(waypoints.begin(), at);
		return waypoints;
	}

	AIDecisionSystem::AIDecisionSystem(
		const assets::AssetRegistry&  registry,
		const assets::RecipeRegistry& recipeRegistry,
		const ActionEntries&		  actions,
		uint32_t					  rngSeed
	)
		: m_registry(registry),
		  m_recipeRegistry(recipeRegistry),
		  actionEntries(actions),
		  m_rng(rngSeed) {}

	void AIDecisionSystem::update(float deltaTime) {
		// Advance this system's monotonic clock (used for lastEvaluationTime + within-tier task age).
		m_elapsedTime += deltaTime;
		++m_tick;
		m_rungs = assets::PriorityConfig::Get().decisionRungs();
		m_needs.invalidate();
		m_storageContainerRooms.invalidate();
		m_sharedWork.invalidate();
		builderStands.clear();
		m_claimsBuilt = false;
		auto* actionSystem = world->tryGetSystem<ActionSystem>();
		m_loosePiles = actionSystem != nullptr ? &actionSystem->loosePiles() : nullptr;
		std::erase_if(chainRefusals, [this](const ChainRefusal& refusal) { return refusal.until <= m_tick || !world->isAlive(refusal.creature); });
		// What the evaluator keeps per goal goes with the goal.
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		if (evaluator != nullptr && goals.clears() != goalClearsSeen) {
			// Ids restart after a clear, so a record kept for an old goal could read as one made since: all go.
			goalClearsSeen = goals.clears();
			goalRemovalsSeen = goals.removals();
			evaluator->forgetGoals([](uint64_t) { return true; });
		} else if (evaluator != nullptr && goals.removals() != goalRemovalsSeen) {
			goalRemovalsSeen = goals.removals();
			evaluator->forgetGoals([&goals](uint64_t goal) { return goals.getGoal(goal) == nullptr; });
		}

		// A suspended record holds goods the colonist may since have eaten, used, or dropped, or toward a
		// goal that is gone or wants no more of them; true it up before this update's index is built from
		// it. Only colonists interrupted by a need hold one. Then cargo whose claims ended since the last
		// update, here or as an action finished, is settled before anyone decides.
		for (auto [entity, task, inventory] : world->view<Task, Inventory>()) {
			refreshSuspended(*world, m_needs, m_registry, inventory, task);
			setDownAbandonedCargo(entity, task, inventory);
		}

		// Process all entities with the required components
		for (auto [entity, position, needs, memory, task, movementTarget, inventory] :
			 world->view<Position, NeedsComponent, Memory, Task, MovementTarget, Inventory>()) {

			// Stranded-colonist recovery. A colonist standing off the walkable mesh -- it beelined
			// into a water hole before the async mesh finished building, spawned on a riverbank
			// edge, was teleported there, or terrain shifted under it -- can never plan a route
			// from where it stands, and freezes. Snap it to the nearest pathable point and clear
			// its task so it re-decides from solid ground.
			//
			// GATE: only recover a colonist that is genuinely STRANDED -- on meshed ground but off a
			// face a mover can cross (in water). A colonist whose ground isn't meshed is left exactly
			// where it stands: there is no mesh to judge it against. Its own anchor keeps its ground
			// loaded whatever the camera does, so that is only ever a moment before its chunk lands.
			// inSimArea && !isOnMesh is exactly "on meshed ground, off its walkable faces".
			//
			// A "fresh route" (a valid NavPath stamped to the current mesh generation) does NOT
			// prove on-mesh: a teleport can leave a current-version path under a colonist that is
			// itself off-mesh. So recovery keys ONLY on isOnMesh.
			if (m_navSystem != nullptr && m_navSystem->inSimArea(position.value)) {
				if (!m_navSystem->isOnMesh(position.value)) {
					// Snap to the nearest walkable point that ALSO clears the colonist's wall
					// collision band. The bare nearest-walkable point sits on the walkable-face
					// edge, inside the band, so WallCollisionSystem would shove the colonist back
					// off-mesh and the two would oscillate forever (the colonist-wall-trap bug).
					float recoverRadius = 0.3F;
					if (const auto* ar = world->getComponent<AgentRadius>(entity)) {
						recoverRadius = ar->radiusMeters;
					}
					const auto snapped = m_navSystem->nearestPathablePoint(position.value, recoverRadius);
					// Permanent stranded-recovery diagnostic (DEBUG, gated to the off-mesh branch):
					// records the snap decision for the colonist-freeze bug class. Keep on cleanup.
					LOG_DEBUG(Engine,
						"[NavDiag] reconcile %llu offMesh at (%.2f, %.2f): nearestFloor=%d (%.2f, %.2f)",
						static_cast<unsigned long long>(entity), position.value.x, position.value.y,
						snapped.has_value() ? 1 : 0, snapped.has_value() ? snapped->x : -999.0F,
						snapped.has_value() ? snapped->y : -999.0F);
					if (snapped) {
						position.value = *snapped;
						if (auto* np = world->getComponent<NavPath>(entity)) {
							np->valid = false;
						}
						m_claims.retire(task.instanceId); // later deciders this update see the work free
						dropRoute(task);
						// The action goes with its task.
						if (auto* stale = world->getComponent<Action>(entity)) {
							stale->clear();
						}
						task.clear();
					} else if (m_colonyOrigin.has_value()) {
						// Last-resort guarantee: the mesh has NO walkable face anywhere in range
						// (nearestPathablePoint found nothing -- a degenerate or all-blocked local
						// mesh), so there is nowhere nearer to snap. Teleport back to the colony
						// origin (the home clearing), which the spawn path guarantees is an open,
						// on-mesh walkable spot. Without this the colonist would be permanently stranded.
						LOG_DEBUG(Engine,
							"[NavDiag] reconcile %llu offMesh at (%.2f, %.2f): no nearestFloor; snapping to colony origin (%.2f, %.2f)",
							static_cast<unsigned long long>(entity), position.value.x, position.value.y,
							m_colonyOrigin->x, m_colonyOrigin->y);
						position.value = *m_colonyOrigin;
						if (auto* np = world->getComponent<NavPath>(entity)) {
							np->valid = false;
						}
						m_claims.retire(task.instanceId);
						dropRoute(task);
						if (auto* stale = world->getComponent<Action>(entity)) {
							stale->clear();
						}
						task.clear();
					}
				}
			}

			// Get optional Action component (may be nullptr if entity doesn't have one)
			auto* action = world->getComponent<Action>(entity);

			// His route's answer, once nav has it: applied without a decision. A ticket whose task ended
			// outside this system (an action finished or replaced it) is cancelled.
			if (task.routeTicket != 0) {
				if (task.state == TaskState::Moving) {
					takeRouteAnswer(entity, task, position, memory, movementTarget);
				} else {
					dropRoute(task);
				}
			}

			// A Moving task with no route and none asked for: a chain leg ActionSystem handed on
			// (Haul pickup->deposit: same task, so the re-eval below keeps
			// it and never routes it, and with its target active and no route MovementSystem would steer
			// straight at the goal), or one the snap held, once it lets go or the mesh moves under him.
			// Asked here, before the requests below, so a route asked later this update is not asked twice.
			if (auto* navPath = world->getComponent<NavPath>(entity);
				task.state == TaskState::Moving && task.routeTicket == 0 && (navPath == nullptr || !navPath->valid) &&
				(task.navState == NavState::AwaitingRoute || movementTarget.active) &&
				(!task.awaitingSnap || m_navSystem == nullptr || !m_navSystem->snapHolds(entity) || awaitedGroundDue(task))) {
				requestRoute(entity, task, position, memory, movementTarget, false);
			}

			// Replan-on-discovery: this is the free-space-assumption loop. A colonist
			// plans over what it remembers, walks, and when vision reveals a wall that
			// cuts its corridor (Memory::beliefVersion moves) or the navmesh rebuilds
			// under it (NavigationSystem::generation() moves, or nav marks the route stale),
			// ask again for the SAME goal with current belief, and walk on meanwhile. Not a re-task --
			// the destination is unchanged. Runs before the shouldReEvaluate gate so it isn't skipped
			// between re-evals, and only when a version changed and no replacement is already out, so
			// it can't thrash: a change while one is out is caught when its route lands, stamped with
			// the versions it was asked under.
			if (auto* navPath = world->getComponent<NavPath>(entity);
				navPath != nullptr && navPath->valid && task.state == TaskState::Moving && task.routeTicket == 0) {
				const bool beliefMoved = memory.beliefVersion != navPath->builtBeliefVersion;
				const bool navMoved =
					(m_navSystem != nullptr) && (m_navSystem->generation() != navPath->builtNavVersion);
				if (beliefMoved || navMoved) {
					requestRoute(entity, task, position, memory, movementTarget, true);
				}
			}

			// Waiting for ground on its way (AwaitingMesh): nothing else asks again.
			if (task.state == TaskState::Moving && task.navState == NavState::AwaitingMesh && m_navSystem != nullptr && awaitedGroundDue(task)) {
				requestRoute(entity, task, position, memory, movementTarget, false);
			}

			// Standing, the panel says "Finding a way" once the wait is noticeable; walking his old route
			// while the replacement is that late, "Re-routing".
			if (task.state == TaskState::Moving && (task.navState == NavState::AwaitingRoute || task.routeTicket != 0) &&
				task.routeWaitTicks < std::numeric_limits<std::uint16_t>::max()) {
				++task.routeWaitTicks;
				if (task.navState == NavState::Traveling && task.routeWaitTicks >= Task::kFindingWayTicks) {
					setNavState(entity, task, NavState::Rerouting);
				}
			}

			// Direct player control: skip autonomous task selection entirely. The player drives this
			// colonist via issuePlayerMoveOrder, which sets a Moving task that the route blocks above
			// (answers, asking again, replan-on-discovery) carry exactly like an AI route;
			// the colonist otherwise stands and waits. Only buildDecisionTrace/selectTaskFromTrace are
			// suppressed -- off-mesh recovery and repath still run, and VisionSystem is independent, so
			// discovery keeps working.
			if (world->getComponent<PlayerControlled>(entity) != nullptr) {
				task.timeSinceEvaluation = 0.0F;
				continue;
			}

			// Check if we should re-evaluate (uses current timer value)
			if (!shouldReEvaluate(task, needs, movementTarget.active)) {
				// Only increment timer when NOT re-evaluating (timer tracks time since last eval)
				task.timeSinceEvaluation += deltaTime;
				continue;
			}
			// Held by the snap inside a placed obstacle he is connected to nothing, so a decision there could
			// only drop his task: each interval passes as a wait on the snap instead (a decision asked for
			// sooner waits for the interval). After kSnapWaitDecisions the decision runs, and a route that
			// waited on the snap fails, with no verdict on its target: his start was the problem.
			if (m_navSystem != nullptr && m_navSystem->snapHolds(entity)) {
				if (task.snapWaitDecisions < Task::kSnapWaitDecisions) {
					if (task.timeSinceEvaluation < kReEvalInterval) {
						task.timeSinceEvaluation += deltaTime;
						continue;
					}
					task.timeSinceEvaluation = 0.0F;
					if (++task.snapWaitDecisions < Task::kSnapWaitDecisions) {
						continue;
					}
				}
				if (task.awaitingSnap && task.routeTicket == 0) {
					failRoute(entity, task, memory, movementTarget, RouteFailure::SnapHeld);
				}
			} else {
				task.snapWaitDecisions = 0;
			}
			task.criticalNeedsAtDecision = criticalNeedMask(needs, chainedNeedsOf(needs));
			task.decideAtInterval = false;
			const bool decidingOnFailedRoute = task.navState == NavState::CantFindWayTo;

			// Store current task state for the (tier, score) interruption comparison
			uint8_t	  currentTier = task.rankedTier(m_rungs.idle);
			bool	  hasActiveAction = (action != nullptr && action->isActive());
			TaskState previousState = task.state;

			// Check if entity has the decision components for trace-based selection
			auto* trace = world->getComponent<DecisionTrace>(entity);
			auto* sourceReach = world->getComponent<SourceReachMemo>(entity);
			if (trace != nullptr && sourceReach != nullptr) {
				// Get optional Skills component for skill bonus calculation
				auto* skills = world->getComponent<Skills>(entity);

				ensureClaimIndex();

				// Build full decision trace (always, for UI updates)
				buildDecisionTrace(entity, position, needs, memory, task, inventory, skills, *sourceReach, *trace);

				// Get the best option's (tier, score) key
				const auto* selected = trace->getSelected();
				settleUnstartedOrder(entity, *trace, selected);
				uint8_t		newTier = (selected != nullptr) ? selected->tier : m_rungs.idle;
				float		newScore = (selected != nullptr) ? selected->score : 0.0F;

				// Check if the new task is actually different from current task
				bool isSameTask = false;
				if (selected != nullptr && task.type == TaskType::Chain) {
					// A running chain is the offered option it matches by identity, unless its route failed: a fresh pick. So is
					// a wander waiting on ground still to be meshed, which takes the fresh point its option drew.
					const bool wanderAwaitsGround = task.navState == NavState::AwaitingMesh && walksToADrawnPlace(task);
					isSameTask = task.navState != NavState::CantFindWayTo && !wanderAwaitsGround && selected->chainOffer < chainOffers.size() &&
								 chainMatches(chainOffers[selected->chainOffer], task);
				} else if (selected != nullptr && task.isActive()) {
					// Compare task type
					bool sameType = (task.type == selected->taskType);
					bool sameTarget = false;
					if (selected->targetPosition.has_value()) {
						// Within 0.5 m is the same target; a target moved to a stand point is the same as the
						// target it stands beside. The world origin is a target like any other: an eater
						// there must keep its meal, which a switch would clear.
						const auto& selectedPos = selected->targetPosition.value();
						sameTarget = glm::distance(task.targetPosition, selectedPos) < 0.5F ||
									 glm::distance(task.workTarget(), selectedPos) < 0.5F;
					}
					// A task whose route failed is always a fresh pick. Its target holds a verdict, so it is
					// offered again only once the verdict is forgotten (SourceReachMemo::keep), and keeping
					// it then would leave him stopped with a stale failure and no new route request.
					const bool failed = task.navState == NavState::CantFindWayTo;
					isSameTask = sameType && sameTarget && !failed;
				}

				// A running chain no option of this decision names (a need's or work's chain whose option is no longer
				// offered) keeps its task against every option on a lower rung, and yields to its own rung or a higher
				// one. One whose route failed is a fresh pick, as is one whose item has nowhere to stand, an order's
				// whose order he no longer holds (a new order ends the old one's claim on him), work its guards
				// would refuse on the structure it acts on (a site ordered demolished), and a clear whose blocker
				// stands off its site, or whose site is gone, and work whose root goal is gone: no work is left to hold it to.
				// A human who left the colony drops the colony work he was doing, as an interruption drops it: no hold
				// keeps it and no action, however uninterruptable, finishes it.
				const bool leftColonyWork = !isColonyMember(*world, entity) && isColonyWork(task);
				const bool rootGone = task.type == TaskType::Chain && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.rootGoalId != 0 &&
									  GoalTaskRegistry::Get().getGoal(task.chain.goal.rootGoalId) == nullptr;
				const bool unofferedChainHolds =
					!leftColonyWork && !rootGone && task.type == TaskType::Chain && task.navState != NavState::CantFindWayTo && !servesNowhereToStand(*world, task) &&
					!runsAnOrderNotHeld(entity, task) && !placementWithdrawn(*world, task, installsWork(task)) && !workRefused(task) && !blockerGone(task) &&
					std::none_of(chainOffers.begin(), chainOffers.end(), [&task](const ChainOffer& offer) { return chainMatches(offer, task); }) &&
					(selected == nullptr || selected->tier > currentTier);
				if (unofferedChainHolds) {
					task.timeSinceEvaluation = 0.0F;
				}

				// Decision: Should we switch tasks?
				// Don't switch if it's the same task we're already doing
				bool shouldSwitch = (!isSameTask && !unofferedChainHolds) || leftColonyWork;

				// The next leg of the same gathering: a further cut toward the root the colonist carries
				// goods for, a pile toward it, or their carry-in. The goods ride along under the same claims, so
				// nothing is stowed or dropped and they are never uncommitted between two cuts.
				const std::optional<SuspendedWork> handedCargo =
					shouldSwitch && selected != nullptr ? nextGatheringLeg(*selected, task) : std::nullopt;

				// Two-hand-carry-must-finish-deposit invariant. A two-hand armful (e.g. Wood) rides in
				// BOTH hands and can't be stowed to belt/backpack, so ANY switch whose first action needs
				// the hands makes the chain-interruption below DROP the whole load on the ground. Protect
				// the in-flight delivery against any same-or-lower-priority challenger that would otherwise
				// drop it -- whether to fetch MORE of the very item it's already carrying (a withdraw/drop
				// loop that never provisions the destination) or to wander off idle with the load still in
				// hand. Hold the delivery so it completes; the colonist
				// re-evaluates with empty hands once the load is deposited. The armful is what is guarded,
				// whatever leg of a work chain carries it under its cargo claims: a delivery, or a cut between
				// two others of a gathering.
				//
				// Two escapes/limits keep this from ever pinning a colonist on a stuck haul:
				//   - It never fires when the delivery itself has no believed route to its destination
				//     (navState CantFindWayTo) -- holding an undeliverable load would strand it.
				//   - A strictly-higher-tier challenger (critical need, committed work) still preempts;
				//     dropping for an emergency is acceptable. Only same-or-lower-priority challengers
				//     (the opportunistic pull, an idle wander) are blocked.
				const bool currentHaulUnreachable = (task.navState == NavState::CantFindWayTo);
				const uint32_t chainGoods = chainItem(task);
				// A haul (a fetch or a carry-in that brings the goods, not a cut) guards the armful before its take as after.
				const bool hauls = task.chain.entryKind == ChainEntryKind::Work && task.chain.work.valid() &&
								   task.chain.work.index < workChains.size() && workChains[task.chain.work.index].bringsGoods &&
								   !workChains[task.chain.work.index].cutsSource;
				const bool carryingTwoHandLoad = chainGoods != 0 && (hauls || taskCargo(task) > 0) && ecs::itemIsTwoHand(m_registry, chainGoods) &&
												 inventory.isHolding(m_registry.getDefName(chainGoods));
				// A root that no longer wants the goods (no carry-in of them to it is offered) is no delivery
				// to protect: the armful is let go like any other the colonist carries.
				const auto rootStillWants = [&] {
					return std::any_of(trace->options.begin(), trace->options.end(), [&](const EvaluatedOption& option) {
						return carriesIn(option, chainGoods) && claimedCargo(task, carryInRoot(option), chainGoods) > 0;
					});
				};
				if (shouldSwitch && !leftColonyWork && !handedCargo && !currentHaulUnreachable && carryingTwoHandLoad && selected != nullptr &&
					rootStillWants()) {
					// Case 1: a cut of the same yield (a cut for Wood, or a site clear of a tree). Held regardless of
					// tier: the chop->drop->chop loop it forms is the two-hand drop this guard is for.
					const bool sameYieldHarvest = cutsYield(*selected, chainGoods);
					// Case 2: ANY same-or-lower-priority challenger. A two-hand carry must finish its deposit
					// before taking on any task that does not outrank it -- an idle wander included. Two
					// ways this fires: (a) the storage-priority pull, where mid-carry the pull's source query
					// offers a fresh withdraw from the SOURCE storage container (it still has stock) with a high
					// score (the colonist is standing on it), a switch that would drop the un-stowable armful to
					// withdraw again, then drop again, in a loop; (b) the source is drained to its min so no pull
					// is offered and the top option is a wander, so the colonist would walk off carrying the load.
					// A strictly-higher-tier challenger (critical need, committed work) still preempts; dropping
					// for an emergency is acceptable.
					const bool sameOrLowerPriorityChallenger = selected->tier >= task.rankedTier(m_rungs.idle);
					if (sameYieldHarvest || sameOrLowerPriorityChallenger) {
						shouldSwitch = false;
						task.timeSinceEvaluation = 0.0F; // we did evaluate; hold the delivery
					}
				}

				if (isSameTask) {
					task.timeSinceEvaluation = 0.0F; // Reset timer, we did evaluate
					// Keeping a delivery leg is choosing to deliver: a top-up cut no longer turns it back.
					task.deliveryChosen = task.deliveryChosen || onWorkDelivery(task);
					// Update the (tier, score) key even when staying on the same task (the score can
					// change, e.g. a placement promotes to committed_work when the colonist starts carrying).
					task.priorityTier = newTier;
					task.priority = newScore;
					// A meal is sized to the hunger at each decision: one who turns critical on the way takes
					// the larger meal, and the source share it claims follows.
					if (task.type == TaskType::Chain) {
						resizeMeal(entity, task, chainOffers[selected->chainOffer]);
					}
				}

				// If action in progress, check if we can/should interrupt. Tier is inviolable; the
				// within-tier anti-thrash margin is already applied at SELECTION (the in-progress
				// option carries the hysteresis bonus), so re-applying a score gap here would
				// double-count it. The gate's remaining job is the tier rule and the
				// non-interruptable block.
				if (shouldSwitch && !leftColonyWork && hasActiveAction && previousState == TaskState::Arrived) {
					if (!action->interruptable) {
						// A non-interruptable action (an eat, a drink, a relief) runs to its end
						shouldSwitch = false;
						task.timeSinceEvaluation = 0.0F; // Reset timer, we did evaluate
					} else if (newTier > currentTier && !servesNowhereToStand(*world, task) && !runsAnOrderNotHeld(entity, task)) {
						// A lower-tier challenger never preempts in-progress work, unless that work's item has
						// nowhere to stand, or it is an order he no longer holds. (A higher tier always interrupts; a same-tier winner already beat the
						// hysteresis margin at selection, so it is honored.)
						shouldSwitch = false;
						task.timeSinceEvaluation = 0.0F; // Reset timer, we did evaluate
					}
				}

				if (shouldSwitch) {
					// Handle chain interruption if the abandoned task carries goods and the new task needs hands
					if (!handedCargo && taskCargo(task) > 0 && selected != nullptr) {
						handleChainInterruption(entity, task, inventory, position, *selected);
					}
					if (selected != nullptr) {
						setDownCarriedPackage(entity, inventory, position, *selected);
					}

					// The abandoned task's claims leave the index now, unless it just became the
					// suspended record or hands its cargo on, so a colonist deciding later this update
					// sees them free.
					if (!handedCargo && (!task.suspended || task.suspended->instanceId != task.instanceId)) {
						m_claims.retire(task.instanceId);
					}

					// The action goes with its task: ActionSystem starts one only when none is active, so a
					// woken sleeper's Sleep would otherwise run on at the new target and its completion would
					// clear the new task undone. Only an interruptable action, or a stale one whose task
					// already ended, gets past the gate above.
					if (action != nullptr) {
						action->clear();
					}
					dropRoute(task);
					task.clear();
					task.timeSinceEvaluation = 0.0F;
					const bool idles = selected == nullptr || selected->tier == m_rungs.idle;
					if (selected != nullptr && selected->chainOffer != EvaluatedOption::kNoChainOffer) {
						startChainOption(entity, task, movementTarget, *selected, position, memory, handedCargo);
					} else {
						selectTaskFromTrace(entity, task, movementTarget, *trace, position, memory);
						task.priorityTier = newTier; // Store the (tier, score) key for future comparisons
						task.priority = newScore;
						acceptClaims(entity, task);
					}
					// Every idle outcome (an idle row's chain, or the hold with no option) lets go of an armful nobody wants.
					if (idles) {
						putDownUnwantedArmful(inventory, position, *trace);
					}

					// A chain that did not start, or finished as it started, leaves no task to report.
					if (task.isActive()) {
						LOG_INFO(
							Engine,
							"[AI] Entity %llu: %s (tier %d, score %.0f) → (%.1f, %.1f)",
							static_cast<unsigned long long>(entity),
							task.reason.c_str(),
							static_cast<int>(task.priorityTier) + 1, // tiers are counted from 1 at the top rung, as the task list shows them
							task.priority,
							task.targetPosition.x,
							task.targetPosition.y
						);
					}
				}
			} else if (warnedMissingDecisionComponents.insert(entity).second) {
				LOG_WARNING(
					Engine,
					"[AI] Entity %llu has no %s, so it never decides anything",
					static_cast<unsigned long long>(entity),
					trace == nullptr ? (sourceReach == nullptr ? "DecisionTrace and SourceReachMemo" : "DecisionTrace") : "SourceReachMemo"
				);
			}
			task.routeFailureDecided = task.routeFailureDecided || decidingOnFailedRoute;
		}

#ifdef DEVELOPMENT_BUILD
		if (m_claimsBuilt) {
			if (const auto violation = m_claims.findViolation(*world, m_claimsCheck)) {
				LOG_ERROR(Engine, "[AI] Claim index violation: %s", violation->c_str());
				std::abort();
			}
		}
#endif
	}

	void AIDecisionSystem::ensureClaimIndex() {
		if (!m_claimsBuilt) {
			m_claims.rebuild(*world);
			m_claimsBuilt = true;
		}
	}

	void AIDecisionSystem::acceptClaims(EntityID entity, Task& task) {
		const uint64_t seq = GoalTaskRegistry::Get().allocateClaimSeq();
		task.instanceId = seq;
		task.claimSeq = seq;
		// A craft, or the hold with no option, takes no goods on: the suspended record goes, its cargo abandoned. Its claims
		// are indexed under its own instance id, so they leave through the index.
		if (task.suspended) {
			m_claims.retire(task.suspended->instanceId);
			task.abandonSuspended();
		}
		recordCraftSlotClaim(task);
		m_claims.append(entity, task);
	}

	bool AIDecisionSystem::shouldReEvaluate(const Task& task, const NeedsComponent& needs, bool movementTargetActive) {
		// Always re-evaluate if no active task, at the interval when a start refused or he holds with no option; a need
		// newly critical still decides at once (below).
		if (!task.isActive()) {
			if (!task.decideAtInterval || task.timeSinceEvaluation >= kReEvalInterval) {
				return true;
			}
		} else {
			// Re-evaluate if task has arrived (completed movement)
			// Note: We still re-evaluate even with action in progress to update DecisionTrace for UI
			// The actual task switch decision is made AFTER re-evaluation based on priority gap
			if (task.state == TaskState::Arrived) {
				return true;
			}

			// Nav has stopped the colonist: no believed route to its target (a wander point or work
			// site across water, or a route the freshly-built mesh invalidated). Decide once at once so it
			// picks a reachable target instead of standing frozen. Until a route is found again, every later
			// failure (the picks that decision and the next make) waits for the interval below.
			if (task.navState == NavState::CantFindWayTo && !task.routeFailureDecided) {
				return true;
			}

			// Re-evaluate periodically
			if (task.timeSinceEvaluation >= kReEvalInterval) {
				return true;
			}

			// Its item has nowhere to stand: the task is dropped at once (rotatable-placed-items 12).
			if (servesNowhereToStand(*world, task)) {
				return true;
			}
		}

		// A need crossing into critical decides at once (critical_need interrupts every lower rung); one that
		// stays critical waits for the interval, so a colonist with nothing reachable doesn't decide
		// every frame. Already serving a critical need, he isn't interrupted for another.
		// The masks are worked out only while some need is critical; most ticks none is.
		if (std::ranges::any_of(needs.all(), &Need::isCritical)) {
			const NeedMask critical = criticalNeedMask(needs, chainedNeedsOf(needs));
			const auto	   newlyCritical = static_cast<NeedMask>(critical & ~task.criticalNeedsAtDecision);
			if (newlyCritical != 0) {
				const bool servingCriticalNeed = task.type == TaskType::Chain && (task.chain.needs & critical) != 0;
				if (!servingCriticalNeed) {
					return true;
				}
			}
		}

		// A walking wander is freely preemptible: re-evaluate every tick so any higher-tier task is taken the
		// instant it appears, with no commitment lag. The decision keeps the place it walks to (nothing better ->
		// stays on the same leg), so discovery is preserved; this trades a per-tick decision-trace rebuild for that
		// responsiveness. Every other task keeps its periodic throttle above, and so does a wander whose movement is
		// off (awaiting its route), instead of rebuilding the trace every frame while standing still.
		if (task.state == TaskState::Moving && walksToADrawnPlace(task)) {
			return movementTargetActive;
		}

		return false;
	}

	bool AIDecisionSystem::walksToADrawnPlace(const Task& task) const {
		return library != nullptr && task.type == TaskType::Chain && task.chain.depth == 1 && task.chain.frames[0].step == 0 &&
			   task.chain.entryKind == ChainEntryKind::Idle && firstGoDrawsAPlace(*library, task.chain.frames[0].chain);
	}

	void AIDecisionSystem::buildDecisionTrace(
		EntityID			  entity,
		const Position&		  position,
		const NeedsComponent& needs,
		const Memory&		  memory,
		const Task&			  currentTask,
		const Inventory&	  inventory,
		const Skills*		  skills,
		SourceReachMemo&	  sourceReach,
		DecisionTrace&		  trace
	) {
		trace.clear();

		// Agent footprint for the stand points below (need sources and the option filter).
		float agentRadius = 0.3F;
		if (const auto* ar = world->getComponent<AgentRadius>(entity)) {
			agentRadius = ar->radiusMeters;
		}
		const bool haveMesh = (m_navSystem != nullptr) && m_navSystem->hasMesh();

		// What he can get to, with no search in the decision. His component label, found once, against each
		// target's (one locate a target) is the filter: a different label is no known way, never stored. A
		// route's "no known way" is the truth for him (his width, the walls he believes in): a verdict on its
		// target (SourceReachMemo), held as SourceReachMemo::keep says, and a target with one is not asked
		// about again. With no mesh nothing is known unreachable.
		if (haveMesh) {
			sourceReach.keep({.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, m_tick);
		}
		const geometry::nav::ComponentLabel hisLabel = haveMesh ? m_navSystem->componentAt(position.value) : geometry::nav::kNoComponent;
		const auto hasVerdict = [&](std::uint64_t sourceKey, const glm::vec2& target) {
			return haveMesh && sourceReach.hasVerdict(verdictKey(sourceKey, target));
		};
		// Where a route to `target` ends when he is connected to it (routeEndAt): the stand point beside it, the
		// target itself on ground his disc fits. nullopt: no known way, or nowhere to stand. A source whose end is
		// not the target is chosen with the target as its obstructed target. Each target once a decision, kept in
		// m_routeEnds.
		m_routeEnds.clear();
		regrowthAnswers.clear();
		if (evaluator != nullptr) {
			evaluator->beginDecision();
		}
		const auto routeEnd = [&](const glm::vec2& target) -> std::optional<glm::vec2> {
			return haveMesh ? routeEndFor(position.value, hisLabel, agentRadius, target) : std::optional<glm::vec2>(target);
		};
		const auto canGetTo = [&](const glm::vec2& target) { return routeEnd(target).has_value(); };
		const ClaimExclusion self = ClaimExclusion::of(currentTask);
		// Colony work is offered to colony members alone.
		const bool member = isColonyMember(*world, entity);

		// The craft at each station with pending work, scoring with the colonist's Crafting.
		if (member) {
			static const std::string kCrafting = kSkillCrafting;
			const SkillBonus		 crafting = SkillBonus::of(skills, kCrafting);
			for (const SharedWork::Station& station : m_sharedWork.stations(*world, m_recipeRegistry)) {
				const EntityID	 stationEntity = station.entity;
				const glm::vec2& stationPos = station.position;
				// No craft at a station with nowhere to stand; its bills wait on it.
				if (const GoalTask* craft = GoalTaskRegistry::Get().getGoalByDestination(stationEntity);
					craft != nullptr && craft->status == GoalStatus::NowhereToStand) {
					continue;
				}

				// Add craft option with skill bonus
				EvaluatedOption craftOption;
				craftOption.taskType = TaskType::Craft;
				craftOption.needType = NeedType::Count; // N/A for crafting
				craftOption.needValue = 100.0F;			// Not a need
				craftOption.threshold = 0.0F;
				craftOption.targetPosition = stationPos;
				craftOption.distanceToTarget = glm::distance(position.value, stationPos);
				craftOption.craftRecipeDefName = station.recipeDefName;
				craftOption.stationEntityId = static_cast<uint64_t>(stationEntity);
				craftOption.tiebreakId = static_cast<uint64_t>(stationEntity);

				craftOption.skillLevel = crafting.level;
				craftOption.skillBonus = crafting.bonus;

				// Provisioning the materials is the gathering's work, for the craft goal's children; the Craft
				// option is the crafting WORK, workable only once the station holds every input.
				if (station.hasAllInputs) {
					craftOption.status = OptionStatus::Available;
					craftOption.reason = "Crafting {}";
					// Another crafter on its way holds the station's slot from its Craft selection.
					if (const auto holder = m_claims.slotHolder(
							{.kind = TargetKind::Entity, .key = static_cast<uint64_t>(stationEntity)}, kAnySlot, self
						)) {
						craftOption.status = OptionStatus::Reserved;
						craftOption.reservedBy = holder->colonist;
					}
				} else {
					craftOption.status = OptionStatus::NoSource;
					craftOption.reason = "Crafting {} (awaiting materials)";
				}
				// No room on seen ground, but maybe on ground nobody has seen: the option says so, and is not taken.
				if (const PlacedItemSystem* placed = world->tryGetSystem<PlacedItemSystem>()) {
					if (const PlacedItemIndex::Entry* item = placed->items().find(stationEntity); item != nullptr && item->use == UseState::Unexplored) {
						craftOption.status = OptionStatus::NoSource;
						craftOption.reason = "Crafting {} (use area unexplored)";
					}
				}

				trace.options.push_back(std::move(craftOption));
			}
		}
		// Goal createdAt is always 0, so a goal's age is m_elapsedTime, monotonic, which is all the
		// within-tier age term needs.
		const OptionPriority priority{
			.world = *world,
			.containers = m_storageContainerRooms,
			.registry = m_registry,
			.currentTask = currentTask,
			.currentTime = m_elapsedTime,
			.rungs = m_rungs,
			.offers = chainOffers,
		};
		chainOffers.clear();
		m_offeredPiles.clear();

		// The chains the colonist's needs, its idle rows, and the colony's work entries name.
		ChainDecision chainDecision{
			.entity = entity,
			.position = position,
			.needs = needs,
			.memory = memory,
			.currentTask = currentTask,
			.inventory = inventory,
			.sourceReach = sourceReach,
			.agentRadius = agentRadius,
			.haveMesh = haveMesh,
			.hisLabel = hisLabel,
		};
		addChainOptions(chainDecision, trace);

		// Populate the (tier, score) key for all options: classify tier, compute the within-tier
		// score (distance factor, skill, age, hysteresis).
		for (auto& option : trace.options) {
			priority(option);
		}

		// Sort by the lexicographic (tier asc, score desc, tiebreakId asc) key. Tier is categorical
		// and compared first: a far committed_work option always beats any ordinary_need option, with no floor
		// constants. The tiebreak id gives a deterministic total order independent of container
		// iteration (the goal registry is hash-bucket ordered), so two equal-(tier,score) options
		// can't route colonists nondeterministically (a multiplayer desync). higherPriority()
		// encodes the full ordering.
		std::sort(trace.options.begin(), trace.options.end(), EvaluatedOption::higherPriority);

		// Select the first actionable option the colonist may be sent to, scanning in priority order. The
		// test is cheap, a verdict lookup and a label check: false means no known way (off meshed ground,
		// or a different component -- e.g. a reed or water across a river with no land bridge, or a
		// target a route already found sealed for him). Probing in priority order means we only test down
		// to the best option, not the whole list. A higher-priority option with no known way drops to
		// NoSource so the colonist won't commit to it and freeze at the bank; a wander's drawn point is joined
		// to him already, so it is the fallback that keeps him moving and exploring for new sources. No mesh yet
		// -> the test passes, so startup / outdoor beelining is unaffected.
		const auto canTake = [&](std::uint64_t sourceKey, const glm::vec2& target) { return !hasVerdict(sourceKey, target) && canGetTo(target); };
		std::size_t at = 0;
		while (at < trace.options.size()) {
			EvaluatedOption& option = trace.options[at];
			if (option.status != OptionStatus::Available) {
				++at;
				continue;
			}
			// An idle row's chain gets its target only once reached here; its row's order, not its score, places it.
			if (resolveDeferredChain(chainDecision, option)) {
				// A wander none of whose drawn points fits is no option: the next decision draws others.
				if (option.status != OptionStatus::Available && chainOffers[option.chainOffer].drawsPlace) {
					trace.options.erase(trace.options.begin() + static_cast<std::ptrdiff_t>(at));
					continue;
				}
				priority(option);
				if (option.status != OptionStatus::Available) {
					++at;
					continue;
				}
			}
			// A target is offered when no route found no known way to it and he is connected to where a route to it
			// ends (beside the placed obstacle it lies in, if it does); one the option already admitted
			// (targetReachable), and one where he stands, aren't tested again. The route asked for the chosen option
			// settles the rest.
			if (option.targetPosition.has_value() && !option.targetReachable && *option.targetPosition != position.value &&
				!canTake(option.sourceKey, *option.targetPosition)) {
				option.status = OptionStatus::NoSource; // no known way: skip it rather than freeze on it
				++at;
				continue;
			}
			option.status = OptionStatus::Selected;
			break;
		}

		// Stamp the evaluation time so the inspector can detect a changed trace: any monotonic stamp
		// does, and m_elapsedTime is one.
		trace.lastEvaluationTime = m_elapsedTime;
	}

	void AIDecisionSystem::selectTaskFromTrace(
		EntityID			 entity,
		Task&				 task,
		MovementTarget&		 movementTarget,
		const DecisionTrace& trace,
		const Position&		 position,
		const Memory&		 memory
	) {
		const auto* selected = trace.getSelected();
		if (selected == nullptr) {
			// Nothing to navigate to right now -- typically all needs are met and the navmesh isn't built yet, so
			// the wander was withheld on purpose. Hold: stand in place with no task and movement off, deciding
			// again at the interval, not every frame; the colonist takes the first option a decision offers once
			// the mesh lands.
			task.decideAtInterval = true;
			task.reason = "Waiting for the area to settle";
			movementTarget.active = false;
			return;
		}

		task.type = selected->taskType;
		task.targetPosition = selected->targetPosition.value_or(position.value);
		task.reason = describeOption(*world, *selected);

		// Copy crafting-specific fields for Craft tasks
		if (selected->taskType == TaskType::Craft) {
			task.craftRecipeDefName = selected->craftRecipeDefName;
			task.targetStationId = selected->stationEntityId;
		}

		movementTarget.target = task.targetPosition;

		// Check if ground fallback (already at target)
		bool isGroundFallback = (task.targetPosition == position.value);
		if (isGroundFallback) {
			movementTarget.active = false;
			task.state = TaskState::Arrived;
			// Already at the goal: drop any stale route from a prior task.
			if (auto* navPath = world->getComponent<NavPath>(entity)) {
				navPath->valid = false;
			}
		} else {
			movementTarget.active = true;
			task.state = TaskState::Moving;
			requestRoute(entity, task, position, memory, movementTarget, false);
		}
	}

	void AIDecisionSystem::requestRoute(EntityID entity, Task& task, const Position& position, const Memory& memory,
										MovementTarget& movementTarget, bool keepWalking) {
		auto* navPath = world->getComponent<NavPath>(entity);
		const bool walking = keepWalking && navPath != nullptr && !navPath->done() && movementTarget.active;
		if (!walking && navPath != nullptr) {
			navPath->valid = false;
		}
		if (m_navSystem == nullptr) {
			setNavState(entity, task, NavState::Traveling);
			return;
		}
		dropRoute(task);
		task.awaitingSnap = false;
		float radius = 0.3F;
		if (const auto* agentRadius = world->getComponent<AgentRadius>(entity)) {
			radius = agentRadius->radiusMeters;
		}
		// A target lying in a placed obstacle is reached from the stand point beside it, chosen the first time.
		// Any other target is asked for its stand points every time: one inside a built wall (which reads as
		// clear ground) from whichever side of it is still clear, both asked of the route, so the answer is the
		// side he can get to as he now believes. Nowhere to stand there is no way. Several sources' goals were
		// found when they were chosen.
		static_assert(StandPoints::kCapacity <= SourceChoices::kCapacity, "a target's stand points fit the goals");
		std::array<glm::vec2, SourceChoices::kCapacity> goals{task.targetPosition};
		std::size_t										   goalCount = 1;
		// A stand point in a use area is picked again at every request: the region it was picked from may have shrunk.
		const bool standChosen = task.obstructedTarget.has_value() && !task.standsInUseArea && !m_navSystem->isValidPosition(*task.obstructedTarget);
		if (task.sourceChoices.empty() && !standChosen) {
			const glm::vec2	  target = task.workTarget();
			const StandPoints stands = standPointFor(target, position.value, radius, false);
			if (stands.empty()) {
				failRoute(entity, task, memory, movementTarget, RouteFailure::NoStandPoint);
				return;
			}
			task.obstructedTarget = stands[0] != target ? std::optional<glm::vec2>(target) : std::nullopt;
			task.standsInUseArea  = itemUsedAt(*world, target) != nullptr;
			task.targetPosition	  = stands[0];
			movementTarget.target = stands[0];
			goalCount			  = stands.size();
			for (std::size_t index = 0; index < goalCount; ++index) {
				goals[index] = stands[index];
			}
		}
		// Planned over what he remembers: unseen walls are absent, seen walls block, known doors pass.
		// requestRoute copies the sets.
		// A need with several sources asks for all of them at once: the answer's goal is the choice.
		const geometry::nav::BeliefFilter belief{&memory.knownSegments, &memory.knownOpenings};
		if (!task.sourceChoices.empty()) {
			goalCount = task.sourceChoices.size();
			for (std::uint8_t index = 0; index < task.sourceChoices.size(); ++index) {
				goals[index] = task.sourceChoices[index].goal;
			}
		}
		task.routeTicket		= m_navSystem->requestRoute(position.value, std::span<const glm::vec2>(goals.data(), goalCount), radius, belief);
		task.routeGoal			= task.targetPosition;
		task.routeBeliefVersion = memory.beliefVersion;
		task.routeWaitTicks		= 0;
		task.routeAskedAt		= m_elapsedTime;
		task.routeAskedGroundEpoch = m_navSystem->awaitedGroundEpoch();
		if (!walking) {
			movementTarget.active = false;
			setNavState(entity, task, NavState::AwaitingRoute);
		}
		takeRouteAnswer(entity, task, position, memory, movementTarget);
	}

	void AIDecisionSystem::takeRouteAnswer(EntityID entity, Task& task, const Position& position, const Memory& memory,
										   MovementTarget& movementTarget) {
		if (task.routeTicket == 0 || m_navSystem == nullptr) {
			return;
		}
		std::optional<NavigationSystem::RouteAnswer> answer = m_navSystem->takeRouteAnswer(task.routeTicket);
		if (!answer.has_value()) {
			// Nav no longer holds it (dropped, or never issued): it will never answer.
			if (!m_navSystem->routeTicketLive(task.routeTicket)) {
				task.routeTicket = 0;
				requestRoute(entity, task, position, memory, movementTarget, true);
			}
			return;
		}
		task.routeTicket = 0;
		if (task.routeGoal != task.targetPosition) {
			requestRoute(entity, task, position, memory, movementTarget, false);
			return;
		}
		auto* navPath = world->getComponent<NavPath>(entity);
		switch (answer->outcome) {
			case nav::RouteOutcome::Routed: {
				// Of several sources, the one the route reached is the choice: it ends there. One another
				// colonist claimed while the request was out, and holds against him, is not taken: he decides
				// again at once, and that decision passes over it.
				if (!task.sourceChoices.empty()) {
					if (answer->goalIndex > 0 && answer->goalIndex < static_cast<std::int32_t>(task.sourceChoices.size()) &&
						sourceHeldAgainst(entity, task, task.sourceChoices[static_cast<std::uint8_t>(answer->goalIndex)])) {
						if (navPath != nullptr) {
							navPath->valid = false;
						}
						movementTarget.active = false;
						m_claims.retire(task.instanceId);
						task.clear();
						return;
					}
					if (answer->goalIndex > 0 && answer->goalIndex < static_cast<std::int32_t>(task.sourceChoices.size())) {
						// Only a need chain's option names several sources.
						if (!moveChainTarget(entity, task, static_cast<std::uint8_t>(answer->goalIndex))) {
							if (navPath != nullptr) {
								navPath->valid = false;
							}
							movementTarget.active = false;
							m_claims.retire(task.instanceId);
							task.clear();
							return;
						}
						movementTarget.target = task.targetPosition;
						if (m_claimsBuilt) {
							m_claims.append(entity, task);
						}
					}
					task.sourceChoices.clear();
				} else if (answer->goalIndex > 0 && !answer->waypoints.empty()) {
					// Of the stand points either side of a target in a wall, the one the route reached.
					task.targetPosition	  = answer->waypoints.back();
					movementTarget.target = task.targetPosition;
				}
				NavPath route;
				route.waypoints			 = joinRoute(std::move(answer->waypoints), position.value);
				route.current			 = route.waypoints.size() >= 2 ? 1 : 0;
				route.valid				 = true;
				route.builtBeliefVersion = task.routeBeliefVersion;
				route.builtNavVersion	 = m_navSystem->generation();
				LOG_DEBUG(Engine, "[Nav] Entity %llu: route to (%.2f, %.2f), %zu waypoints", static_cast<unsigned long long>(entity),
						  task.targetPosition.x, task.targetPosition.y, route.waypoints.size());
				if (navPath != nullptr) {
					*navPath = std::move(route);
				} else {
					world->addComponent<NavPath>(entity, std::move(route));
				}
				movementTarget.active	 = true;
				task.snapWaitDecisions	 = 0;
				task.routeFailureDecided = false;
				if (auto* memo = world->getComponent<SourceReachMemo>(entity); memo != nullptr) {
					if (std::uint8_t* widening = roundWideningOf(*memo, task)) {
						*widening = 0;
					}
				}
				setNavState(entity, task, NavState::Traveling);
				return;
			}
			case nav::RouteOutcome::AwaitingMesh:
				if (navPath != nullptr) {
					navPath->valid = false;
				}
				movementTarget.active = false;
				setNavState(entity, task, NavState::AwaitingMesh);
				LOG_DEBUG(Engine, "[Nav] Entity %llu: his route's ground is on its way, waiting for it", static_cast<unsigned long long>(entity));
				return;
			case nav::RouteOutcome::NoKnownWay:
				break;
		}
		// The snap holds him inside a placed obstacle and moves him out: no way from there is "not now".
		// He stands with no ticket until the snap lets go or the mesh moves (update() asks then), or
		// kSnapWaitDecisions decisions pass.
		if (m_navSystem->snapHolds(entity)) {
			if (navPath != nullptr) {
				navPath->valid = false;
			}
			movementTarget.active	   = false;
			task.awaitingSnap		 = true;
			setNavState(entity, task, NavState::AwaitingRoute);
			return;
		}
		failRoute(entity, task, memory, movementTarget, RouteFailure::NoKnownWay);
	}

	bool AIDecisionSystem::awaitedGroundDue(const Task& task) const {
		return m_navSystem->awaitedGroundEpoch() != task.routeAskedGroundEpoch && m_elapsedTime - task.routeAskedAt >= kReEvalInterval;
	}

	StandPoints AIDecisionSystem::standPointFor(glm::vec2 target, glm::vec2 from, float radius, bool placedTarget) const {
		StandPoints stands;
		// An item used from its use areas: its stand point on his component (rotatable-placed-items 12).
		if (m_navSystem != nullptr) {
			if (const PlacedItemIndex::Entry* item = itemUsedAt(*world, target)) {
				if (const std::optional<glm::vec2> stand = standPointIn(*m_navSystem, item->standing, from, m_navSystem->componentAt(from))) {
					stands.push(*stand);
				}
				return stands;
			}
		}
		// Water and unmeshed ground are left to the route: off every face a mover may stand on (isOnMesh).
		if (m_navSystem == nullptr || (!placedTarget && !m_navSystem->isOnMesh(target))) {
			stands.push(target);
			return stands;
		}
		return m_navSystem->standPointsBeside(target, from, radius);
	}

	std::optional<glm::vec2>
	AIDecisionSystem::askRouteEnd(glm::vec2 from, geometry::nav::ComponentLabel his, float radius, glm::vec2 target) const {
		return routeEndAt(*m_navSystem, itemUsedAt(*world, target), from, his, radius, target);
	}

	std::optional<glm::vec2>
	AIDecisionSystem::routeEndFor(glm::vec2 from, geometry::nav::ComponentLabel his, float radius, glm::vec2 target) {
		for (const auto& [asked, end] : m_routeEnds) {
			if (asked == target) {
				return end;
			}
		}
		const std::optional<glm::vec2> end = askRouteEnd(from, his, radius, target);
		m_routeEnds.emplace_back(target, end);
		return end;
	}

	bool AIDecisionSystem::sourceHeldAgainst(EntityID entity, const Task& task, const SourceChoice& choice) {
		if (task.type != TaskType::Chain || task.chain.needs == 0) {
			return false;
		}
		// A chain whose step names no claim on its target is held by nobody.
		if (std::none_of(task.claims.begin(), task.claims.end(), [](const Claim& claim) {
				return claim.kind() == ClaimKind::Use || claim.kind() == ClaimKind::SourceQuantity;
			})) {
			return false;
		}
		ensureClaimIndex();
		const ClaimExclusion self	= ClaimExclusion::of(task);
		const uint8_t		 tier	= task.rankedTier(m_rungs.idle);
		const NeedMask		 served = task.chain.needs;
		// Only food is read by holder: anything else any other holder takes.
		const auto*			 memory = world->getComponent<Memory>(entity);
		const auto*			 known = memory != nullptr ? memory->getWorldEntity(choice.sourceKey) : nullptr;
		const bool			 food = queries::isFood(m_registry, known != nullptr ? known->defNameId : 0U, choice.itemDefNameId);
		const auto			 eats = [tier, served, food](const ClaimHolder& holder) {
			  return !food || ((holder.needs & served) != 0 && holder.tier <= tier);
		};
		if (choice.itemDefNameId == 0) {
			return m_claims.useHolderWhere({.kind = TargetKind::WorldKey, .key = choice.sourceKey}, self, eats).has_value();
		}
		// A pile or storage container: held when what eaters at least as urgent leave of it is short of his meal.
		const ClaimTarget target = choice.storageId != 0 ? ClaimTarget{.kind = TargetKind::Entity, .key = choice.storageId}
														 : ClaimTarget{.kind = TargetKind::WorldKey, .key = choice.sourceKey};
		const auto		  eaten	 = m_claims.sourceClaimedWhere(target, choice.itemDefNameId, self, eats);
		if (!eaten.holder.has_value()) {
			return false;
		}
		std::optional<uint32_t> live;
		if (choice.storageId != 0) {
			if (const auto* store = world->getComponent<Inventory>(static_cast<EntityID>(choice.storageId))) {
				live = store->getQuantity(m_registry.getDefName(choice.itemDefNameId));
			}
		} else if (const EntityID pile = m_loosePiles != nullptr ? m_loosePiles->find(*world, choice.itemDefNameId, choice.target) : kInvalidEntity;
				   pile != kInvalidEntity) {
			live = world->getComponent<ResourceStack>(pile)->quantity;
		}
		const uint32_t have = live.value_or(0U);
		return have < eaten.quantity + choice.quantity;
	}

	void AIDecisionSystem::failRoute(EntityID entity, Task& task, const Memory& memory, MovementTarget& movementTarget, RouteFailure why) {
		if (auto* navPath = world->getComponent<NavPath>(entity)) {
			navPath->valid = false;
		}
		movementTarget.active = false;
		task.awaitingSnap	  = false;
		// A verdict on every target the route was asked for, so none is asked about again until it may no
		// longer hold (SourceReachMemo::keep). Recorded under the epoch as it stands now, however long the
		// search took: the epoch moving during it says nothing of these targets for him. An answer asked
		// under a belief he has since left says nothing of them as he believes now. A wander's drawn point is
		// another point at every decision: nothing to remember.
		auto*	   memo	   = world->getComponent<SourceReachMemo>(entity);
		const bool verdict = memo != nullptr && !walksToADrawnPlace(task) &&
							 (why == RouteFailure::NoStandPoint || (why == RouteFailure::NoKnownWay && task.routeBeliefVersion == memory.beliefVersion));
		if (verdict) {
			const SourceReachMemo::Key now{.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion};
			if (task.sourceChoices.empty()) {
				memo->recordVerdict(verdictKeyOf(task), now, m_tick);
			}
			for (const SourceChoice& choice : task.sourceChoices) {
				memo->recordVerdict(verdictKey(choice.sourceKey, choice.target), now, m_tick);
			}
		}
		if (std::uint8_t* widening = memo != nullptr && why == RouteFailure::NoKnownWay ? roundWideningOf(*memo, task) : nullptr) {
			*widening = std::min<std::uint8_t>(static_cast<std::uint8_t>(*widening + 1), kMaxRoundWidening);
		}
		task.sourceChoices.clear();
		setNavState(entity, task, NavState::CantFindWayTo);
		LOG_DEBUG(Engine, "[Nav] Entity %llu: no known way to (%.2f, %.2f), stopping", static_cast<unsigned long long>(entity),
				  task.targetPosition.x, task.targetPosition.y);
	}

	void AIDecisionSystem::dropRoute(Task& task) {
		if (task.routeTicket != 0 && m_navSystem != nullptr) {
			m_navSystem->cancelRoute(task.routeTicket);
		}
		task.routeTicket = 0;
	}

	void AIDecisionSystem::setNavState(EntityID entity, Task& task, NavState navState) {
		const bool wasFailed = task.navState == NavState::CantFindWayTo;
		task.navState		 = navState;
		// A failed route holds only the goods it carries (ClaimIndex::addCurrent): re-filing the task as the
		// rebuild would see it lets colonists deciding later this update take what it has not reached while
		// it stays failed, and see it taken again once a route succeeds.
		const bool failed = navState == NavState::CantFindWayTo;
		if (m_claimsBuilt && failed != wasFailed) {
			m_claims.append(entity, task);
		}
	}

	std::optional<SuspendedWork> AIDecisionSystem::nextGatheringLeg(const EvaluatedOption& selected, const Task& task) const {
		if (selected.chainOffer == EvaluatedOption::kNoChainOffer) {
			return std::nullopt;
		}
		// A gathering's leg (a pile toward the root he gathers for, a cut, or the carry-in) takes the cargo of a gathering's
		// chain, or of any work chain on its delivery (a pull past its withdraw). A site clear brings nothing toward a need,
		// so it is never a leg.
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		const bool		  pileLeg = offer.gatheringLeg == GatheringLeg::Pile && selected.gatheringRank == kGatheringRankLoosePile;
		const bool		  leg = offer.gatheringLeg.has_value() && (pileLeg || offer.gatheringLeg != GatheringLeg::Pile);
		if (!leg || !handsCargoOn(task)) {
			return std::nullopt;
		}
		return handOverCargo(task, offer.goal.rootGoalId, offer.goal.item);
	}

	bool AIDecisionSystem::carriesIn(const EvaluatedOption& option, uint32_t item) const {
		return option.chainOffer < chainOffers.size() && chainOffers[option.chainOffer].carriesIn && chainOffers[option.chainOffer].goal.item == item;
	}

	uint64_t AIDecisionSystem::carryInRoot(const EvaluatedOption& option) const {
		return option.chainOffer < chainOffers.size() ? chainOffers[option.chainOffer].goal.rootGoalId : 0U;
	}

	void AIDecisionSystem::rankChainOption(EvaluatedOption& option, const Task& currentTask) {
		populatePriorityBonuses(*world, m_storageContainerRooms, m_registry, option, currentTask, m_elapsedTime, m_rungs, chainOffers);
	}

	bool AIDecisionSystem::needsFreeHands(EntityID entity, const EvaluatedOption& option) {
		if (option.chainOffer == EvaluatedOption::kNoChainOffer) {
			return taskFirstActionNeedsHands(actionEntries, option.taskType);
		}
		auto*			  actions = world->tryGetSystem<ActionSystem>();
		const ChainOffer& offer = chainOffers[option.chainOffer];
		return actions != nullptr &&
			   actions->firstActionNeedsHands(
				   entity, {.chain = offer.chain, .target = offer.target, .source = offer.source, .destination = offer.destination, .goal = offer.goal}
			   );
	}

	void AIDecisionSystem::handleChainInterruption(
		EntityID		entity,
		Task&			task,
		Inventory&		inventory,
		const Position& position,
		const EvaluatedOption& selected
	) {
		// The goods a work chain carries for its root.
		const uint32_t	   itemId = chainItem(task);
		const std::string& item = m_registry.getDefName(itemId);

		// A need or an order interrupting work whose goods the colonist keeps leaves it as its suspended
		// record, so the goods stay committed to where they were going. Called on every path that keeps
		// them; a drop keeps none, and the pile it leaves is an ordinary source with no claims.
		const auto keepGoods = [&]() {
			const bool keeps = selected.chainOffer != EvaluatedOption::kNoChainOffer && keepsSuspendedWork(chainOffers[selected.chainOffer]);
			if (!keeps) {
				return;
			}
			auto record = suspendableWork(task, ecs::availableQuantity(inventory, item));
			if (!record) {
				return;
			}
			// A record the interrupted task was keeping (an order's chain carrying goods of its own) ends here: one
			// record is kept, so its cargo is abandoned, not overwritten.
			if (task.suspended) {
				m_claims.retire(task.suspended->instanceId);
				task.abandonSuspended();
			}
			task.suspended = std::move(record);
			m_claims.suspend(entity, task);
		};

		// A carry-in delivers what the colonist holds, so it needs no free hands: the goods ride along to it.
		const bool carriesIn = selected.chainOffer != EvaluatedOption::kNoChainOffer && chainOffers[selected.chainOffer].carriesIn;
		if (carriesIn || !needsFreeHands(entity, selected)) {
			keepGoods();
			return;
		}

		// New task needs hands - must handle carried item
		const auto entityId = static_cast<unsigned long long>(entity);

		// The goods may be in hands
		if (task.type == TaskType::Chain && !item.empty()) {
			// Verify item is actually in hands before operating
			if (!inventory.isHolding(item)) {
				keepGoods(); // goods in the pack ride along
				return;
			}

			const auto* assetDef = m_registry.getDefinitionById(itemId);
			uint8_t		handsRequired = (assetDef != nullptr) ? assetDef->handsRequired : 1;

			if (handsRequired == 1) {
				// 1-handed item, one unit per hand: for each unit try the belt (quick-draw slot) first,
				// then the backpack. A belt stow seats a copy on the belt and clears the hand. A tool the task
				// carries for a root skips the belt: carried goods are counted in the hands and the pack
				// (availableQuantity), so there it would be lost to its record and pass for his own. A tool
				// beyond the task's cargo is his own, and takes the belt.
				const bool	   tool = assetDef != nullptr && assetDef->category == assets::ItemCategory::Tool;
				const uint32_t cargo = taskCargo(task);
				while (inventory.isHolding(item)) {
					const bool cargoTool = tool && ecs::availableQuantity(inventory, item) <= cargo;
					if (!cargoTool && inventory.stowToBelt(item)) {
						inventory.putDown(item);
						LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, stowed %s to belt", entityId, item.c_str());
					} else if (inventory.stowToBackpack(item)) {
						LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, stowed %s to backpack", entityId, item.c_str());
					} else {
						break;
					}
				}
				if (!inventory.isHolding(item)) {
					keepGoods();
					return;
				}
				// Belt and backpack full - fall through to drop what is left in hand
				LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, dropping %s (belt and backpack full)", entityId, item.c_str());
			} else {
				LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, dropping %s (2-handed)", entityId, item.c_str());
			}

			while (inventory.isHolding(item)) {
				auto dropped = inventory.putDown(item);
				if (!dropped.has_value()) {
					break;
				}
				if (dropped->quantity > 0) {
					ecs::storeOrDrop(*world, dropped->defName, dropped->quantity, position.value, onDropResource, [this](EntityID container) { storageContainerChanged(container); });
					// Units of an item are alike, so what went to the ground counts as the task's cargo first, up to
					// the cargo its claims carry and no further: the claims shrink by that much, so the task's end
					// does not note those units as abandoned and set down as many again from what was his own, and
					// what the task has still to lift stays claimed.
					cargoGone(task, itemId, std::min(dropped->quantity, taskCargo(task)));
				}
			}
		}
	}

	void AIDecisionSystem::setDownAbandonedCargo(EntityID entity, Task& task, Inventory& inventory) {
		if (task.abandoned.empty()) {
			return;
		}
		// With nowhere to set goods down the notes stay on the task.
		const auto* standing = world->getComponent<Position>(entity);
		if (standing == nullptr) {
			return;
		}
		const glm::vec2 position = standing->value;
		// The list is taken off the task before it is walked: setting goods down calls out, and nothing it does may
		// touch the list being walked.
		const std::vector<AbandonedCargo> abandoned = std::exchange(task.abandoned, {});
		for (const AbandonedCargo& cargo : abandoned) {
			// Only a tool is set down. Food stays his, as provisions, and anything else stays carried: the carry-in
			// offers it to whichever root wants it.
			if (!setDownWhenAbandoned(m_registry.getDefinitionById(cargo.itemDefNameId))) {
				continue;
			}
			// Only the abandoned count goes: what his claims still carry stays, and so does what was his before.
			const std::string& item = m_registry.getDefName(cargo.itemDefNameId);
			const uint32_t	   held = ecs::availableQuantity(inventory, item);
			const uint32_t	   claimed = cargoClaimed(task, cargo.itemDefNameId);
			const uint32_t	   setDown = ecs::removeAvailable(inventory, item, std::min(cargo.quantity, held > claimed ? held - claimed : 0U));
			if (setDown == 0) {
				continue;
			}
			ecs::storeOrDrop(*world, item, setDown, position, onDropResource, [this](EntityID container) { storageContainerChanged(container); });
			LOG_INFO(
				Engine, "[AI] Entity %llu: set down %u x %s whose delivery ended", static_cast<unsigned long long>(entity), setDown,
				item.c_str()
			);
		}
	}

	void AIDecisionSystem::setDownCarriedPackage(EntityID entity, Inventory& inventory, const Position& position, const EvaluatedOption& selected) {
		if (!inventory.carryingPackagedEntity.has_value()) {
			return;
		}
		// The placement of the thing he carries keeps it.
		const uint64_t carried = *inventory.carryingPackagedEntity;
		if (selected.chainOffer != EvaluatedOption::kNoChainOffer &&
			chainOffers[selected.chainOffer].target.entity == static_cast<EntityID>(carried)) {
			return;
		}
		// Sleep and other hands-free needs keep it, and the placement resumes after.
		const bool servesNeed = selected.chainOffer != EvaluatedOption::kNoChainOffer && chainOffers[selected.chainOffer].needs != 0;
		if (servesNeed && !needsFreeHands(entity, selected)) {
			return;
		}
		// Set down as the packaged item it is, where he stands or on the nearest valid ground off a site:
		// the placement, once offered again, picks it up from there.
		const auto		packaged = static_cast<EntityID>(carried);
		const glm::vec2 setDownAt = onSetDownSpot ? onSetDownSpot(position.value) : position.value;
		if (auto* packagedPos = world->getComponent<Position>(packaged)) {
			packagedPos->value = setDownAt;
			storageChanged();
		}
		if (auto* state = world->getComponent<Packaged>(packaged)) {
			state->beingCarried = false;
		}
		inventory.carryingPackagedEntity.reset();
		inventory.leftHand.reset();
		inventory.rightHand.reset();
		LOG_INFO(
			Engine, "[AI] Entity %llu: set down packaged entity %llu at (%.1f, %.1f)", static_cast<unsigned long long>(entity),
			static_cast<unsigned long long>(carried), setDownAt.x, setDownAt.y
		);
	}

	void AIDecisionSystem::putDownUnwantedArmful(Inventory& inventory, const Position& position, const DecisionTrace& trace) {
		if (inventory.carryingPackagedEntity.has_value() || !inventory.leftHand.has_value() ||
			!ecs::itemIsTwoHand(m_registry, inventory.leftHand->defName)) {
			return;
		}
		// An armful fills the carry, so every haul and cut would read no room: one that no root he knows
		// wants is put down where he stands, a pile any colonist can haul once a root wants it. A carry-in he
		// believes he cannot reach is not offered, so it wants nothing of him.
		const std::string name = inventory.leftHand->defName;
		const uint32_t	  item = m_registry.getDefNameId(name);
		const bool		  wanted = std::any_of(trace.options.begin(), trace.options.end(), [this, item](const EvaluatedOption& option) {
			   return carriesIn(option, item) && option.status == OptionStatus::Available;
		   });
		if (wanted) {
			return;
		}
		const auto dropped = inventory.putDown(name);
		if (dropped.has_value() && dropped->quantity > 0 && onDropResource) {
			onDropResource(dropped->defName, position.value.x, position.value.y, dropped->quantity, position.value);
			LOG_DEBUG(Engine, "[AI] Put down %u x %s nobody wants", dropped->quantity, dropped->defName.c_str());
		}
	}

	void AIDecisionSystem::storageContainerChanged(EntityID container) {
		m_storageContainerRooms.refresh(*world, m_registry, container);
		m_sharedWork.storageContainerChanged();
		if (const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(container)) {
			m_needs.refresh(*world, root->id);
		}
	}

	void AIDecisionSystem::enterControl(EntityID entity) {
		if (world->getComponent<PlayerControlled>(entity) == nullptr) {
			world->addComponent<PlayerControlled>(entity);
		}
		// Direct control wins over an order, as over any task: the player drives him now.
		dropOrder(entity, "the player took direct control");
		// Abandon the current task and its suspended record. Their claims go with them, so the work
		// returns to the pool at once; the cargo they carried is settled like any abandoned cargo.
		if (auto* task = world->getComponent<Task>(entity)) {
			m_claims.retire(task->instanceId);
			if (task->suspended) {
				m_claims.retire(task->suspended->instanceId);
			}
			task->abandonSuspended();
			dropRoute(*task);
			task->clear();
			task->timeSinceEvaluation = 0.0F;
			task->decideAtInterval = false;
		}
		// He decides nothing while controlled, so his last trace would keep offering its work to the
		// task panel (ColonyGoalWork) until release.
		if (auto* trace = world->getComponent<DecisionTrace>(entity)) {
			trace->clear();
		}
		// Clear any in-progress action too. Unlike the normal task-switch path (which is gated so a
		// non-interruptable Eat/Drink/Toilet is never abandoned), taking control unconditionally
		// abandons the task, so a stale active Action must be cleared here -- otherwise ActionSystem
		// would later run it against whatever task the colonist picks up after release (it starts a
		// new action only when the current one is inactive), applying a mismatched effect.
		if (auto* action = world->getComponent<Action>(entity)) {
			action->clear();
		}
		if (auto* navPath = world->getComponent<NavPath>(entity)) {
			navPath->valid = false;
		}
		if (auto* mt = world->getComponent<MovementTarget>(entity)) {
			mt->active = false;
		}
	}

	void AIDecisionSystem::releaseControl(EntityID entity) {
		if (world->getComponent<PlayerControlled>(entity) != nullptr) {
			world->removeComponent<PlayerControlled>(entity);
		}
		// Clear the player-issued move task so the next update() re-selects autonomously; a
		// half-finished walk order shouldn't masquerade as an AI task.
		if (auto* task = world->getComponent<Task>(entity)) {
			dropRoute(*task);
			task->clear();
			task->timeSinceEvaluation = 0.0F;
			task->decideAtInterval = false;
		}
		if (auto* action = world->getComponent<Action>(entity)) {
			action->clear();
		}
		if (auto* navPath = world->getComponent<NavPath>(entity)) {
			navPath->valid = false;
		}
		if (auto* mt = world->getComponent<MovementTarget>(entity)) {
			mt->active = false;
		}
	}

	std::optional<glm::vec2> AIDecisionSystem::issuePlayerMoveOrder(EntityID entity, glm::vec2 worldGoal) {
		auto* position = world->getComponent<Position>(entity);
		auto* task = world->getComponent<Task>(entity);
		auto* movementTarget = world->getComponent<MovementTarget>(entity);
		if (position == nullptr || task == nullptr || movementTarget == nullptr) {
			return std::nullopt;
		}

		// Snap an unwalkable click (water, inside a wall, off the sim area) to the nearest pathable
		// point so a near-miss click still walks the colonist as close as it can get. With no
		// NavigationSystem (headless), take the raw goal -- there's no mesh to judge it against.
		float radius = 0.3F;
		if (const auto* agentRadius = world->getComponent<AgentRadius>(entity)) {
			radius = agentRadius->radiusMeters;
		}
		glm::vec2 goal = worldGoal;
		if (m_navSystem != nullptr && !m_navSystem->isValidPosition(goal)) {
			const auto snapped = m_navSystem->nearestPathablePoint(goal, radius);
			if (!snapped.has_value()) {
				return std::nullopt;  // nothing reachable near the click; leave the colonist be
			}
			goal = *snapped;
		}

		// Express the walk as an ordinary Moving task so the existing repath-on-discovery and
		// arrival hand-off carry it. type=None means ActionSystem does nothing on arrival -- the
		// colonist just stands at the destination. Leave movementTarget.speed alone (spawn-owned).
		dropRoute(*task);
		task->clear();
		task->type = TaskType::None;
		task->state = TaskState::Moving;
		task->navState = NavState::Traveling;
		task->targetPosition = goal;
		task->timeSinceEvaluation = 0.0F;
		movementTarget->target = goal;
		movementTarget->active = true;

		if (const Memory* memory = world->getComponent<Memory>(entity)) {
			// The answer is applied by update() ahead of the control gate, like any AI route. No known
			// way shows "can't get there" and waits for the player to re-click (the control gate skips
			// re-eval); a start in ground on its way waits and asks again once it lands.
			requestRoute(entity, *task, *position, *memory, *movementTarget, false);
		}
		return goal;
	}

} // namespace ecs
