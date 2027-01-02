#include "AIDecisionSystem.h"

#include "GoalSystemHelpers.h"

#include "../ClothesChange.h"
#include "../ColonyMembership.h"
#include "../FoodServices.h"
#include "../GoalTaskRegistry.h"
#include "../InventoryMass.h"
#include "../LoosePileIndex.h"
#include "../Ownership.h"
#include "../PointText.h"
#include "../SetDown.h"
#include "../StoreOrDrop.h"
#include "../WorkPriorities.h"
#include "../WorkServices.h"
#include "../EntityPosition.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/LaidByPack.h"
#include "../components/LowMood.h"
#include "../components/Memory.h"
#include "../components/MemoryQueries.h"
#include "../components/MinimumsBeingMet.h"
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
#include "../components/Location.h"
#include "../components/Transform.h"
#include "../components/UniqueItem.h"
#include "../components/WildAnimal.h"
#include "ActionSystem.h"
#include "ChainClaims.h"
#include "FarAnimalSystem.h"
#include "NavigationSystem.h"
#include "ObtainableTools.h"
#include "PlacedItemSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/ItemProperties.h"
#include "assets/PriorityConfig.h"
#include "assets/WorkConfig.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <span>
#include <utility>

namespace ecs {

	namespace {

		/// Whether `task` is colony work: a work chain.
		[[nodiscard]] bool isColonyWork(const Task& task) {
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work;
		}

		/// Whether `task` is a chain serving a goal that is, or whose root is, NowhereToStand, or working at an item with
		/// nowhere to stand.
		[[nodiscard]] bool servesNowhereToStand(World& world, const Task& task) {
			if (!task.chain.active()) {
				return false;
			}
			const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
			const ChainProgress&	chain = task.chain;
			return goals.nowhereToStand(chain.goal.goalId) || goals.nowhereToStand(chain.goal.rootGoalId) ||
				   nowhereToStand(world, chain.target.entity()) || nowhereToStand(world, chain.source.entity()) ||
				   nowhereToStand(world, chain.destination.entity());
		}

		/// Whether `task`, a placement (`installs`: a work chain whose entry installs), places a thing that no longer waits for
		/// the spot the chain took: gone, installed, its spot taken away by the player, or given another spot. No work is
		/// left to hold the chain to.
		[[nodiscard]] bool placementWithdrawn(World& world, const Task& task, bool installs) {
			if (!installs || !task.chain.active() || task.chain.entryKind != ChainEntryKind::Work) {
				return false;
			}
			const EntityID thing = task.chain.target.entity();
			const auto*	   packaged = thing != kInvalidEntity && world.isAlive(thing) ? world.getComponent<Packaged>(thing) : nullptr;
			return packaged == nullptr || !packaged->targetPosition.has_value() ||
				   *packaged->targetPosition != task.chain.destination.position;
		}

		/// Whether `colonist` stands out the minute after an episode's burst that nobody saw begin (LowMoodEpisode::unseenWaitUntil).
		[[nodiscard]] bool waitsForAWitness(const World& world, EntityID colonist, const Task& task) {
			const auto* episode = task.chain.entryKind == ChainEntryKind::LowMood ? world.getComponent<LowMoodEpisode>(colonist) : nullptr;
			return episode != nullptr && episode->behavior == task.chain.lowMood && episode->unseenWaitUntil > 0.0;
		}

		/// The installed item a task aiming at `target` uses from its use areas (a parts item stands exactly there); null
		/// for any other target, which is reached as before.
		[[nodiscard]] const PlacedItemIndex::Entry* itemUsedAt(World& world, world::WorldPoint target) {
			const PlacedItemSystem* items = world.tryGetSystem<PlacedItemSystem>();
			const PlacedItemIndex::Entry* item = items != nullptr ? items->items().installedAt(target) : nullptr;
			return item != nullptr && !item->world.useAreas.empty() ? item : nullptr;
		}

		/// The needs `chained` names (those the creature's chains meet) that are `past` now (Need::isCritical or
		/// Need::isUrgent), a bit per slot (Task::criticalNeedsAtDecision, Task::urgentNeedsAtDecision).
		[[nodiscard]] NeedMask needMaskPast(const NeedsComponent& needs, NeedMask chained, bool (Need::*past)() const) {
			NeedMask mask = 0;
			for (std::size_t slot = 0; chained != 0 && slot < needs.all().size(); ++slot) {
				if ((chained & slotBit(slot)) != 0 && (needs.at(slot).*past)()) {
					mask = static_cast<NeedMask>(mask | slotBit(slot));
				}
			}
			return mask;
		}

		constexpr std::uint32_t kLevelBits = 2;
		static_assert(kNeedCapacity * kLevelBits <= 32);

		/// Need::level of each need, two bits a slot.
		[[nodiscard]] std::uint32_t needLevels(const NeedsComponent& needs) {
			std::uint32_t levels = 0;
			for (std::size_t slot = 0; slot < needs.all().size(); ++slot) {
				levels |= static_cast<std::uint32_t>(needs.at(slot).level()) << (slot * kLevelBits);
			}
			return levels;
		}

		/// Whether a need is at a better level than in `levels`, or one he goes for that was not. One that only got worse
		/// says so itself (newlyPressingNeed).
		[[nodiscard]] bool needChangedSince(std::uint32_t levels, const NeedsComponent& needs) {
			for (std::size_t slot = 0; slot < needs.all().size(); ++slot) {
				const std::size_t was = (levels >> (slot * kLevelBits)) & 3U;
				const std::size_t now = needs.at(slot).level();
				if (now < was || (was == 0 && now > 0)) {
					return true;
				}
			}
			return false;
		}

		/// The key a route's verdict is held under in SourceReachMemo: a remembered source by its Memory key,
		/// else the target point's own place key (a pickup, a deposit, a toilet spot, a work site), so the same
		/// point picked again maps to the same verdict.
		[[nodiscard]] PlaceKey verdictKey(const std::optional<PlaceKey>& sourceKey, world::WorldPoint target) {
			return sourceKey.has_value() ? *sourceKey : placeKey(target, 0);
		}

		/// The verdict key of what a task is heading for.
		[[nodiscard]] PlaceKey verdictKeyOf(const Task& task) {
			if (task.chain.active()) {
				// As a query reads its candidates' verdicts: a thing's memory key, a storage container's world key, a creature's
				// own key, else the point.
				const ChainTarget& target = task.chain.stepTarget;
				return ecs::verdictKeyOf(target.identity, target.resolved() ? target.position : task.workTarget());
			}
			return verdictKey(std::nullopt, task.workTarget());
		}

		/// Check if an option matches the current task (for the hysteresis margin)
		[[nodiscard]] bool isOptionCurrentTask(const EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers) {
			if (!currentTask.isActive() || option.status != OptionStatus::Available) {
				return false;
			}
			return option.chainOffer < offers.size() && chainMatches(offers[option.chainOffer], currentTask);
		}

		/// The in-progress margin of an option that matches the current task, else 0.
		[[nodiscard]] int16_t hysteresisBonusOf(const EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers) {
			return isOptionCurrentTask(option, currentTask, offers) ? assets::PriorityConfig::Get().getInProgressBonus() : int16_t{0};
		}

		/// Populate the within-tier score of an evaluated option, whose tier (its rung's ladder position) was set when it
		/// was offered: the terms of the score, then option.score. skillBonus and workPriorityBonus are set by the evaluators.
		/// @param world ECS world (to read a stocking option's destination storage container priority)
		/// @param containers This update's storage container cache, holding each (container, item)'s priority
		/// @param option The option to populate (skillBonus already set by its evaluator)
		/// @param currentTask Current colonist task (for the hysteresis margin)
		/// @param loadWalk The walk in of the goods he holds for storage, which he makes whichever stocking work he takes
		void populatePriorityBonuses(
			World&						 world,
			StorageContainerRoomCache&	 containers,
			const assets::AssetRegistry& registry,
			EvaluatedOption&			 option,
			const Task&					 currentTask,
			std::span<const ChainOffer>	 offers,
			const std::optional<LoadWalk>& loadWalk
		) {
			const auto& priorityConfig = assets::PriorityConfig::Get();

			// The need he has set out to meet is seen to before another on its rung, however near that one is met: sleep, met
			// where he stands, would turn him back from the water again and again. Only a higher rung takes him off it.
			if (option.needsServed > 0 && option.chainOffer < offers.size()) {
				option.orderRank = (offers[option.chainOffer].needs & needsSeenTo(currentTask)) != 0 ? 1 : 0;
			}

			// A wander (an idle row walking to a drawn place) is the idle floor: the draw, not its distance, chose the
			// point, so no nearest preference applies. Its whole within-tier score is 0.
			if (option.chainOffer < offers.size() && offers[option.chainOffer].drawsPlace) {
				option.distanceFactor = 0.0F;
				option.skillBonus = 0;
				option.hysteresisBonus = 0;
				option.score = 0.0F;
				return;
			}

			const ChainOffer* stockingChain = option.chainOffer < offers.size() && offers[option.chainOffer].goal.stocks ? &offers[option.chainOffer] : nullptr;

			// Decreasing with distance, so of two alike the nearer wins within a tier.
			const bool addsToWalkIn = loadWalk.has_value() && stockingChain != nullptr && stockingChain->wholeTrip;
			const float metersSaved = option.chainOffer < offers.size() ? offers[option.chainOffer].metersSaved : 0.0F;
			const float meters =
				(addsToWalkIn ? loadWalk->addedBy(option.distanceToTarget, stockingChain->destination.position) : option.distanceToTarget) - metersSaved;
			option.distanceFactor = priorityConfig.calculateDistanceFactor(meters);
			if (metersSaved > 0.0F && meters < 0.0F) {
				// Work begun that saves more than its walk still ranks by how much more, by too little to outweigh a priority.
				constexpr float kPointsPerMeterPastWalk = 0.01F;
				option.distanceFactor -= meters * kPointsPerMeterPastWalk;
			}

			// Hysteresis margin: stick the in-progress option so a same-tier challenger must beat it
			// by more than this to win (prevents thrashing). Only matters within a tier. Assigned, not
			// only set: an option the walk moves to another source loses it.
			option.hysteresisBonus = hysteresisBonusOf(option, currentTask, offers);

			// Work stocking a storage container (a pile pickup, a pull from another storage container, a carry-in, or a cut toward
			// a storage root) is weighed by its DESTINATION storage container's level for the item (Low=0..Critical=3), by how
			// short of its minimum that is, by whether the pile was cut for that, by how long it has lain there, and by
			// whether it is more of what he carries (hauling-priority.md). Tier is compared first, so this lets no stocking preempt an
			// ordinary need or committed work but a refill that goes up (weighRefillsAgainstWork). 0 for every non-stocking option.
			if (stockingChain != nullptr && stockingChain->destination.entity() != kInvalidEntity) {
				if (const auto destPriority =
						containers.priority(world, registry, stockingChain->destination.entity(), stockingChain->goal.item)) {
					option.storagePriorityBias = static_cast<int16_t>(static_cast<int>(*destPriority) * priorityConfig.getStoragePriorityWeight());
				}
				option.belowMinimumBonus = stockingChain->goal.refills ? priorityConfig.calculateBelowMinimumBonus(stockingChain->missingShare) : 0.0F;
				option.boundGoodsBonus = stockingChain->liftsBoundGoods ? priorityConfig.getBoundGoodsBonus() : int16_t{0};
				option.sameGoodsBonus = option.gatheringRank == kGatheringRankTopUp && stockingChain->gatheringLeg != GatheringLeg::CarryIn &&
												claimedCargo(currentTask, stockingChain->goal.rootGoalId, stockingChain->goal.item) > 0
											? priorityConfig.getSameGoodsBonus()
											: int16_t{0};
				option.waitingBonus = priorityConfig.calculateWaitingBonus(stockingChain->waitedHours);
			}

			option.markBonus =
				option.chainOffer < offers.size() ? offers[option.chainOffer].markBonus : int16_t{0};

			// Compose the within-tier score from the breakdown fields (kept for the UI display). A term added here is added to
			// markScoreCeiling, and one that goes by the source is set at its most in mostWithRoom.
			option.score = option.computeScore();
		}

		/// Sets EvaluatedOption::leadRank, once every option is scored. The thing in his hands leads whatever the numbers: work
		/// ranked above it would outscore it as he walked past.
		void rankWhatGoesFirst(std::vector<EvaluatedOption>& options, const std::vector<ChainOffer>& offers, const Inventory& inventory) {
			const EvaluatedOption* lead = nullptr;
			for (EvaluatedOption& option : options) {
				if (option.status == OptionStatus::Available && offers[option.chainOffer].goesFirst) {
					option.leadRank = inventory.carryingPackagedEntity == static_cast<uint64_t>(offers[option.chainOffer].target.entity()) ? 3 : 1;
					lead = lead == nullptr || option.score > lead->score ? &option : lead;
				}
			}
			for (EvaluatedOption& option : options) {
				if (lead != nullptr && option.status == OptionStatus::Available && option.tier == lead->tier && !offers[option.chainOffer].goesFirst) {
					// What the player ranks above it and outscores it, and goods in his hands.
					option.leadRank = (option.workPriorityBonus > lead->workPriorityBonus && option.score > lead->score) || offers[option.chainOffer].carriesIn ? 2 : 0;
				}
			}
		}

	} // namespace

	float LoadWalk::addedBy(float tripMeters, world::WorldPoint container) const {
		return tripMeters + metersApart(container, to) - meters;
	}

	// Beside populatePriorityBonuses, whose terms it bounds: a term added there is added here.
	float AIDecisionSystem::markScoreCeiling(float skill, float meters, float markBonus, float priority) {
		const assets::PriorityConfig& tuning = assets::PriorityConfig::Get();
		// The thing stands within kPlaceKeyCentreReachMeters of its key cell's centre, which `meters` is measured to.
		const float distance = tuning.calculateDistanceFactor(std::max(0.0F, meters - kPlaceKeyCentreReachMeters));
		// No mark's option stocks a storage container, and the in-progress margin is the running mark's and the walk saved a
		// part-cut one's, both offered before any is read.
		return distance + skill + markBonus + priority;
	}

	float AIDecisionSystem::leastMetersOn(const WorkChains& resolved, const GoalTask& goal) {
		if (!resolved.carriesOff || !resolved.ranksByTrip) {
			return 0.0F;
		}
		// The thing may stand that much nearer its spot than its key cell's centre does.
		return std::max(0.0F, metersApart(placeKeyCentre(std::get<PlaceKey>(goal.marked->key)), goal.destinationPosition) - kPlaceKeyCentreReachMeters);
	}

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
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, EntityID container, uint32_t item,
		uint32_t slotsKept
	) {
		const auto room = get(world, registry, container, item);
		if (!room.has_value()) {
			return 0;
		}
		const auto stackRoom = [&](uint32_t id) { return get(world, registry, container, id)->stack; };
		const InboundStackRoom own = room->stack;
		const uint64_t		   inbound = claims.inboundItems(container, item, self);
		const uint64_t		   ownRoom = own.partialRoom + own.slotsFor(inbound) * own.unitsPerSlot() - inbound;
		const uint64_t		   promised = uint64_t{claims.inboundSlots(container, self, stackRoom)} + slotsKept;
		const uint64_t		   free = room->freeSlots > promised ? room->freeSlots - promised : 0U;
		return static_cast<uint32_t>(std::min<uint64_t>(ownRoom + free * own.unitsPerSlot(), UINT32_MAX));
	}

	uint32_t StorageContainerRoomCache::slotsForOtherCargo(
		World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, ClaimExclusion self, EntityID container, uint64_t rootGoalId,
		uint32_t item, const Task& his
	) {
		uint64_t			  slots = 0;
		std::vector<uint32_t> counted;
		const auto			  count = [&](const auto& held) {
			   for (const Claim& claim : held) {
				   const uint32_t other = claim.itemDefNameId();
				   if (claim.kind() != ClaimKind::InFlight || claim.target().goalId() != rootGoalId || other == item ||
					   std::ranges::find(counted, other) != counted.end()) {
					   continue;
				   }
				   counted.push_back(other);
				   if (const auto room = get(world, registry, container, other); room.has_value()) {
					   const uint64_t othersBring = claims.inboundItems(container, other, self);
					   slots += room->stack.slotsFor(othersBring + claimedCargo(his, rootGoalId, other)) - room->stack.slotsFor(othersBring);
				   }
			   }
		};
		count(his.claims);
		for (const SuspendedWork& record : his.load) {
			count(record.claims);
		}
		return static_cast<uint32_t>(std::min<uint64_t>(slots, UINT32_MAX));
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

	std::vector<world::WorldPoint> joinRoute(std::vector<world::WorldPoint> waypoints, world::WorldPoint at) {
		if (waypoints.size() < 2) {
			return waypoints;
		}
		// Measured from him throughout: the leg ahead is metres away, whatever the coordinates.
		constexpr float kJoinMarginMeters = 1.0F;
		constexpr float kOnLegMeters	  = 0.01F;
		const float		reach			  = metersApart(at, waypoints.front()) + kJoinMarginMeters;
		std::size_t		leg				  = 0;
		glm::dvec2		joinAt			  = world::offsetExact(at, waypoints.front());
		float			nearest			  = std::numeric_limits<float>::max();
		float			along			  = 0.0F;
		for (std::size_t i = 0; i + 1 < waypoints.size() && along <= reach; ++i) {
			const glm::dvec2 start	 = world::offsetExact(at, waypoints[i]);
			const glm::dvec2 step	 = world::offsetExact(at, waypoints[i + 1]) - start;
			const double	 squared = glm::dot(step, step);
			const double	 share	 = squared > 0.0 ? std::clamp(-glm::dot(start, step) / squared, 0.0, 1.0) : 0.0;
			const glm::dvec2 point	 = start + step * share;
			const float		 off	 = static_cast<float>(glm::length(point));
			if (off <= nearest) {
				nearest = off;
				leg		= i;
				joinAt	= point;
			}
			along += metersApart(waypoints[i], waypoints[i + 1]);
		}
		// [at, joinAt, end of the leg, ...]: joinAt is dropped when he stands on it or it is the leg's end.
		waypoints.erase(waypoints.begin(), waypoints.begin() + static_cast<std::ptrdiff_t>(leg + 1));
		if (nearest > kOnLegMeters && glm::distance(joinAt, world::offsetExact(at, waypoints.front())) > static_cast<double>(kOnLegMeters)) {
			waypoints.insert(waypoints.begin(), at + joinAt);
		}
		waypoints.insert(waypoints.begin(), at);
		return waypoints;
	}

	AIDecisionSystem::AIDecisionSystem(const assets::AssetRegistry& registry, const assets::RecipeRegistry& recipeRegistry)
		: m_registry(registry),
		  m_recipeRegistry(recipeRegistry) {}

	void AIDecisionSystem::update(float deltaTime) {
		decisionClock.advance(deltaTime);
		++m_tick;
		m_rungs = assets::PriorityConfig::Get().decisionRungs();
		m_needs.invalidate();
		m_storageContainerRooms.invalidate();
		m_craftStations.clear();
		builderStands.clear();
		m_claimsBuilt = false;
		std::erase_if(heldJobs, [this](const HeldJob& job) { return !world->isAlive(job.colonist); });
		auto* actionSystem = world->tryGetSystem<ActionSystem>();
		m_loosePiles = actionSystem != nullptr ? &actionSystem->loosePiles() : nullptr;
		cutWork = actionSystem != nullptr ? &actionSystem->cutWork() : nullptr;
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

		// Work on a goal moved under another root follows it first, claims and all.
		// A suspended record holds goods the colonist may since have eaten, used, or dropped, or toward a
		// goal that is gone or wants no more of them; true each up before this update's index is built from
		// it. Only colonists interrupted by a need hold any. Then cargo whose claims ended since the last
		// update, here or as an action finished, is settled before anyone decides.
		for (auto [entity, task, inventory] : world->view<Task, Inventory>()) {
			followMovedRoots(task);
			setDownWhatIsNotHisToKeep(entity, task, inventory);
			refreshLoad(*world, m_needs, m_registry, inventory, task);
			setDownAbandonedCargo(entity, task, inventory);
		}

		for (auto [entity, location, sourceReach, memory] : world->view<Location, SourceReachMemo, Memory>()) {
			if (!isBetweenTurns(*world, entity)) {
				keepRouteVerdicts(sourceReach, memory, location.point);
			}
		}
		walkOverSharedGround();
		lookForWaysDue();

		const double now = world->getSystem<TimeSystem>().simulationSeconds();
		workTableRevision = workPrioritiesRevision(*world);

		// Process all entities with the required components
		for (auto [entity, location, needs, memory, task, movementTarget, inventory] :
			 world->view<Location, NeedsComponent, Memory, Task, MovementTarget, Inventory>()) {
			if (isBetweenTurns(*world, entity)) {
				// Nav checks an answer against the ground only until it gives it out, so he takes his at once, and a route of his
				// own is checked as anybody's.
				if (task.routeTicket != 0 && task.state == TaskState::Moving) {
					takeRouteAnswer(entity, task, location.point, memory, movementTarget);
				}
				continue;
			}
			const std::uint32_t step = isUpdatedInTurns(*world, entity) ? ticks::updatesFor(stepOf(*world, entity, deltaTime)) : decisionClock.passed();
			const MoverTimer timer = world->moverTimer(entity);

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
			if (m_navSystem != nullptr && m_navSystem->inSimArea(location.point)) {
				if (!m_navSystem->isOnMesh(location.point)) {
					// Snap to the nearest walkable point that ALSO clears the colonist's wall
					// collision band. The bare nearest-walkable point sits on the walkable-face
					// edge, inside the band, so WallCollisionSystem would shove the colonist back
					// off-mesh and the two would oscillate forever (the colonist-wall-trap bug).
					float recoverRadius = 0.3F;
					if (const auto* ar = world->getComponent<AgentRadius>(entity)) {
						recoverRadius = ar->radiusMeters;
					}
					const std::optional<world::WorldPoint> snapped = m_navSystem->nearestPathablePoint(location.point, recoverRadius);
					// Permanent stranded-recovery diagnostic (DEBUG, gated to the off-mesh branch):
					// records the snap decision for the colonist-freeze bug class. Keep on cleanup.
					LOG_DEBUG(Engine,
						"[NavDiag] reconcile %llu offMesh at %s: nearestFloor=%d %s",
						static_cast<unsigned long long>(entity), pointText(location.point).c_str(),
						snapped.has_value() ? 1 : 0, snapped.has_value() ? pointText(*snapped).c_str() : "none");
					if (snapped) {
						setPosition(*world, entity, *snapped);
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
					} else {
						// Nowhere to stand in the ground meshed round it (the open sea): it drops what it was doing and stands,
						// and is looked at again every update. It is never set down on ground far off.
						standStill(entity, task, movementTarget);
					}
				}
			}

			// A creature another's action holds (a hunter's kill) stands, starting nothing, until that action is over.
			if (actionSystem != nullptr && actionSystem->isHeld(entity)) {
				standStill(entity, task, movementTarget);
				continue;
			}

			// Get optional Action component (may be nullptr if entity doesn't have one)
			auto* action = world->getComponent<Action>(entity);

			// His route's answer, once nav has it: applied without a decision. A ticket whose task ended
			// outside this system (an action finished or replaced it) is cancelled.
			if (task.routeTicket != 0) {
				if (task.state == TaskState::Moving) {
					takeRouteAnswer(entity, task, location.point, memory, movementTarget);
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
				requestRoute(entity, task, location.point, memory, movementTarget, false);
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
					requestRoute(entity, task, location.point, memory, movementTarget, true);
				}
			}

			// Waiting for ground on its way (AwaitingMesh): nothing else asks again.
			if (task.state == TaskState::Moving && task.navState == NavState::AwaitingMesh && m_navSystem != nullptr && awaitedGroundDue(task)) {
				requestRoute(entity, task, location.point, memory, movementTarget, false);
			}

			// Direct player control: skip autonomous task selection entirely. The player drives this
			// colonist via issuePlayerMoveOrder, which sets a Moving task that the route blocks above
			// (answers, asking again, replan-on-discovery) carry exactly like an AI route;
			// the colonist otherwise stands and waits. Only the decision is suppressed -- off-mesh recovery and repath still run, and VisionSystem is independent, so
			// discovery keeps working.
			// The episode roll keeps its own clock, so it runs whether or not he decides in this update; a hit asks for a
			// decision at once. Without a clock no game hour ever passes. A hit takes him from direct control, so whether he
			// is controlled is read after it.
			if (clock != nullptr) {
				rollLowMood(entity, location.point, memory, task, now);
			}
			if (world->getComponent<PlayerControlled>(entity) != nullptr) {
				task.restartDecisionTimer();
				continue;
			}

			task.updatesSinceDecision += step;

			// Check if we should re-evaluate (uses current timer value)
			const bool						   wild = world->hasComponent<WildAnimal>(entity);
			const std::optional<DecisionCause> cause = shouldReEvaluate(entity, task, needs, movementTarget.active, wild);
			if (!cause.has_value()) {
				// Only increment timer when NOT re-evaluating (timer tracks time since last eval)
				task.updatesSinceEvaluation += step;
				continue;
			}
			// Held by the snap inside a placed obstacle he is connected to nothing, so a decision there could
			// only drop his task: each interval passes as a wait on the snap instead (a decision asked for
			// sooner waits for the interval). After kSnapWaitDecisions the decision runs, and a route that
			// waited on the snap fails, with no verdict on its target: his start was the problem.
			if (m_navSystem != nullptr && m_navSystem->snapHolds(entity)) {
				if (task.snapWaitDecisions < Task::kSnapWaitDecisions) {
					if (!task.decisionAskedFor.has_value() && task.updatesSinceEvaluation < kReEvalInterval) {
						task.updatesSinceEvaluation += step;
						continue;
					}
					task.restartDecisionTimer();
					if (++task.snapWaitDecisions < Task::kSnapWaitDecisions) {
						continue;
					}
				}
				if (task.awaitingSnap && task.routeTicket == 0) {
					failRoute(entity, task, memory, movementTarget, RouteFailure::StartBlocked);
				}
			} else {
				task.snapWaitDecisions = 0;
			}
			const DecisionTally tally(
				counts.of(wild ? MoverKind::Animal : MoverKind::Colonist, *cause), {.task = task, .movement = movementTarget, .action = action},
				world->timesMovers()
			);
			const NeedMask chainedNeeds = chainedNeedsOf(entity, needs);
			task.criticalNeedsAtDecision = needMaskPast(needs, chainedNeeds, &Need::isCritical);
			task.urgentNeedsAtDecision	 = needMaskPast(needs, chainedNeeds, &Need::isUrgent);
			task.needLevelsAtDecision = needLevels(needs);
			task.openingsSeen = GoalTaskRegistry::Get().openings();
			task.decideAtInterval = false;
			task.updatesSinceDecision = 0;
			task.lossesAtDecision = workLosses(entity, task, inventory);
			task.workTableSeen = workTableRevision;
			if (action != nullptr && action->isActive()) {
				action->decidedDuring = true;
			}
			const bool decidingOnFailedRoute = task.navState == NavState::CantFindWayTo;

			// Store current task state for the (tier, score) interruption comparison
			uint8_t	  currentTier = task.rankedTier(m_rungs.idle);
			bool	  hasActiveAction = (action != nullptr && action->isActive());
			TaskState previousState = task.state;

			// Check if entity has the decision components for trace-based selection
			auto* trace = world->getComponent<DecisionTrace>(entity);
			auto* sourceReach = world->getComponent<SourceReachMemo>(entity);
			if (trace != nullptr && sourceReach != nullptr) {
				ensureClaimIndex();
				if (setDownForbiddenGoods(entity, task, inventory, location.point)) {
					requestDecision(task, DecisionCause::GoodsSetDown);
					continue;
				}

				const bool dressingForAJob = letGoOfHeldJob(entity);
				// Build full decision trace (always, for UI updates)
				foundation::Pcg32	draws = world->drawsFor(entity, DrawPurpose::Decision);
				const ChainDecision decision = buildDecisionTrace(entity, location.point, needs, memory, task, inventory, *sourceReach, draws, *trace);
				// Filed as this decision ends, whichever way it does.
				JobToHold toHold{.system = *this, .job = std::nullopt};
				if (const EvaluatedOption* job = jobToDressFor(decision, *trace, dressingForAJob)) {
					toHold.job = heldBy(entity, *job);
				}
				if (decision.searchDrewNothing) {
					noteSearchMiss(task);
				} else if (trace->needsWithNoSource == 0) {
					task.searchMisses = 0;
				}
				const bool waitsToSearch = decision.waitsToSearch != nullptr;

				// With his hands or pack freed of it he decides again, on what he holds now.
				const bool settled = settleGarments(decision, inventory);
				if (setDownUnwantedGoods(entity, task, inventory, location.point, *trace) || settled) {
					requestDecision(task, DecisionCause::GoodsSetDown);
					continue;
				}

				// Get the best option's (tier, score) key
				const EvaluatedOption* selected = trace->getSelected();
				// Every option a decision may select is a chain's, filed with its offer.
				assert(selected == nullptr || selected->chainOffer < chainOffers.size());
				// A selection a search ended says nothing of the order: what ranks below was not looked at.
				if (!waitsToSearch) {
					settleUnstartedOrder(entity, *trace, selected);
				}
				settleUnstartedEpisode(entity, *trace);
				uint8_t		newTier = (selected != nullptr) ? selected->tier : m_rungs.idle;
				float		newScore = (selected != nullptr) ? selected->score : 0.0F;

				// Check if the new task is actually different from current task
				bool isSameTask = false;
				if (selected != nullptr && task.chain.active()) {
					// A running chain is the offered option it matches by identity, unless its route failed: a fresh pick. So is
					// a wander waiting on ground still to be meshed, which takes the fresh point its option drew.
					const bool wanderAwaitsGround = task.navState == NavState::AwaitingMesh && walksToADrawnPlace(task);
					// A bumped task is never kept: its target is another's, and the switch below ends it as any interruption.
					isSameTask = task.navState != NavState::CantFindWayTo && !wanderAwaitsGround && task.bumpedBy == kInvalidEntity &&
								 chainMatches(chainOffers[selected->chainOffer], task);
				}

				// A running chain no option of this decision names (a need's or work's chain whose option is no longer
				// offered) keeps its task against every option on a lower rung, and yields to its own rung or a higher
				// one; and while he waits to draw another point to search from, any chain keeps its task. One whose route
				// failed is a fresh pick, as is one whose item has nowhere to stand, an order's
				// whose order he no longer holds (a new order ends the old one's claim on him), an episode's whose episode
				// ended by its own <ends>, work its guards
				// would refuse on the structure it acts on (a site ordered demolished), work whose root goal is gone, work
				// that stops when withdrawn whose own goal is gone (a site's mark let go), and a task whose target a higher rung
				// bumped it from: no work is left to hold it to.
				const auto [leftColonyWork, switchedOffNow, withdrawn, carryingOff, mayHold] = workHold(entity, task, inventory);
				// A craft no option of this decision names holds nothing: its next decision picks freely, on any rung.
				const bool crafts = task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.work.valid() &&
									task.chain.work.index < workChains.size() && workChains[task.chain.work.index].crafts;
				const bool offered =
					mayHold && std::ranges::any_of(chainOffers, [&task](const ChainOffer& offer) { return chainMatches(offer, task); });
				const bool keepsUnselected =
					mayHold && (offered || !crafts) && (waitsToSearch || (!offered && (selected == nullptr || selected->tier > currentTier)));
				if (keepsUnselected) {
					task.restartDecisionTimer();
				}

				// Decision: Should we switch tasks?
				// Don't switch if it's the same task we're already doing. A bumped task ends here on every path: it holds
				// no claim on the target it was bound for, so nothing may keep it, not the armful guard and not an action
				// begun at that target after the bump.
				const bool bumped = task.bumpedBy != kInvalidEntity;
				bool	   shouldSwitch = (!isSameTask && !keepsUnselected) || leftColonyWork || bumped;

				// The armful guard. An armful fills both hands, so most work he could turn to would have him set it down. While
				// something still wants it, carried by his chain or on record in his load, it is brought in first:
				//
				//   He would turn to                                  | His leg goes on     | It has ended
				//   the next leg of the armful's own trip             | turns, and keeps it | turns, and keeps it
				//   a critical need, an order, work on a rung above   | turns               | turns
				//   a cut of the same item, whatever its rung         | stays               | carries it in
				//   an urgent or ordinary need, any other work, idle  | stays               | carries it in
				//
				// A leg has ended when he has none, when he was bumped off it, or when the player switched its work off, but for one
				// that brings goods in already. So he is never sent to carry in what he is carrying in. One whose route failed is not
				// held to: that would strand the armful. That an urgent need waits is interruptable-crafts.md, decision 12.
				const uint32_t chainGoods = chainItem(task);
				const uint32_t armful = holdsArmful(inventory) ? m_registry.getDefNameId(inventory.leftHand->defName) : 0U;
				// A haul (a fetch or a carry-in that brings the goods, not a cut) guards the armful before its take as after.
				const bool hauls = task.chain.entryKind == ChainEntryKind::Work && task.chain.work.valid() &&
								   task.chain.work.index < workChains.size() && workChains[task.chain.work.index].bringsGoods &&
								   !workChains[task.chain.work.index].cutsSource;
				const bool onHisLoad = armful != 0 && task.recordOf(armful) != nullptr;
				const bool carryingTwoHandLoad = armful != 0 && ((armful == chainGoods && (hauls || taskCargo(task) > 0)) ||
																 (onHisLoad && (!task.chain.active() || task.chain.goal.stocks)));
				// A root that no longer wants the goods (no carry-in of them to it is offered) is no delivery
				// to protect: the armful is let go like any other the colonist carries.
				const auto stillWantedCarryIn = [&](const EvaluatedOption& option) {
					return carriesIn(option, armful) && claimedCargo(task, carryInRoot(option), armful) > 0;
				};
				// The next leg of the same gathering: a further cut toward the root the colonist carries
				// goods for, a pile toward it, or their carry-in. The goods ride along under the same claims, so
				// nothing is stowed or dropped and they are never uncommitted between two cuts.
				std::optional<SuspendedWork> handedCargo = shouldSwitch && selected != nullptr ? nextGatheringLeg(*selected, task) : std::nullopt;
				// The armful he brings in to another storage container, adding no more to it, stays in his arms.
				const bool bringsItIn = selected != nullptr && selected->gatheringRank == kGatheringRankBringsIn &&
										(carriesIn(*selected, chainGoods) || carriesIn(*selected, armful));
				const bool ridesAlong = shouldSwitch && selected != nullptr && goodsRideAlong(*selected, task);
				// So does one on record on his way to add to the load, before he has taken any of it.
				const ChainOffer* next = selected != nullptr ? &chainOffers[selected->chainOffer] : nullptr;
				const bool		  addsToHisLoad = onHisLoad && next != nullptr && next->goal.item != armful &&
										 loadGoesTo(*next) != kInvalidEntity && goesTo(*task.recordOf(armful), loadGoesTo(*next));
				const bool keepsArmful = handedCargo || ridesAlong || addsToHisLoad || bringsItIn;
				const bool mayHoldArmful = shouldSwitch && !leftColonyWork && !keepsArmful && task.navState != NavState::CantFindWayTo &&
										   carryingTwoHandLoad && selected != nullptr;
				const auto wanted = mayHoldArmful ? std::ranges::find_if(trace->options, stillWantedCarryIn) : trace->options.end();
				// With no leg under way the armful ranks as its carry-in does, and never below it: a refill's may have gone up since.
				const uint8_t legTier =
					task.chain.active() || wanted == trace->options.end() ? task.rankedTier(m_rungs.idle) : wanted->tier;
				const uint8_t armfulTier = wanted != trace->options.end() ? std::min(legTier, wanted->tier) : legTier;
				const bool outranksArmful = selected != nullptr && selected->tier < armfulTier && selected->tier != m_rungs.urgentNeed &&
											selected->tier != m_rungs.ordinaryNeed && !cutsYield(*selected, armful);
				if (wanted != trace->options.end() && !outranksArmful) {
					const bool legGoesOn = task.chain.active() && !bumped && (!switchedOffNow || onWorkDelivery(task));
					if (legGoesOn) {
						shouldSwitch = false;
						task.restartDecisionTimer(); // we did evaluate; hold the delivery
					} else {
						// The carry-in is one the selection could have taken, each still-wanted one in priority order checked as the
						// selection checks a row; with none, he takes his pick as any interruption.
						std::size_t at = 0;
						while (at < trace->options.size()) {
							if (trace->options[at].status != OptionStatus::Available || !stillWantedCarryIn(trace->options[at])) {
								++at;
								continue;
							}
							const RowCheck check = checkRow(decision, *trace, at);
							if (check == RowCheck::Gone) {
								// The row after it moved into its place, and the pick moved with the rows.
								selected = trace->getSelected();
								continue;
							}
							if (check == RowCheck::Passed) {
								++at;
								continue;
							}
							EvaluatedOption& option = trace->options[at];
							for (EvaluatedOption& other : trace->options) {
								other.status = other.status == OptionStatus::Selected ? OptionStatus::Available : other.status;
							}
							option.status = OptionStatus::Selected;
							selected = &option;
							newTier = selected->tier;
							newScore = selected->score;
							handedCargo = nextGatheringLeg(*selected, task);
							break;
						}
					}
				}

				// A load is carried off to its end for the same reason, whatever its size: only a critical need, or a rung
				// above its own, puts it down on the way.
				if (shouldSwitch && mayHold && carryingOff &&
					(selected == nullptr || selected->tier >= currentTier || selected->tier == m_rungs.urgentNeed || selected->tier == m_rungs.ordinaryNeed)) {
					shouldSwitch = false;
					task.restartDecisionTimer();
				}

				if (isSameTask) {
					task.restartDecisionTimer(); // Reset timer, we did evaluate
					// Keeping a delivery leg is choosing to deliver: a top-up cut no longer turns it back.
					if (onWorkDelivery(task)) {
						task.chooseDelivery();
					}
					// Update the (tier, score) key even when staying on the same task (the score can
					// change, e.g. a placement promotes to committed_work when the colonist starts carrying).
					task.priorityTier = newTier;
					task.priority = newScore;
					task.chain.goal.makesRoom = task.chain.active() && chainOffers[selected->chainOffer].goal.makesRoom;
					// A meal is sized to the hunger at each decision: one who turns critical on the way takes
					// the larger meal, and the source share it claims follows.
					if (task.chain.active()) {
						const ChainOffer& offer = chainOffers[selected->chainOffer];
						resizeMeal(entity, task, offer);
						// Another need may have come to be met by the same chain, or searched for with it.
						if (task.chain.needs != offer.needs) {
							task.chain.needs = offer.needs;
							m_claims.append(entity, task);
						}
					}
				}

				// He took the order's job on already very hungry, or thirsty: that need waits for its work, the walks between
				// its actions and back to it included, until it is critical. A need turning urgent during the work puts it down.
				if (shouldSwitch && !leftColonyWork && !bumped && selected != nullptr && task.navState != NavState::CantFindWayTo &&
					urgentBeforeTheWork(entity, task, *selected)) {
					shouldSwitch = false;
					task.restartDecisionTimer();
				}

				// If action in progress, check if we can/should interrupt. Tier is inviolable; the
				// within-tier anti-thrash margin is already applied at SELECTION (the in-progress
				// option carries the hysteresis bonus), so re-applying a score gap here would
				// double-count it. The gate's remaining job is the tier rule and the
				// non-interruptable block.
				// A bumped holder was walking when bumped (bumpable), so an action he is in began after, on a target no longer
				// his: it goes with the task, however uninterruptable.
				// Work the player switched off ends the same way.
				if (shouldSwitch && !leftColonyWork && !bumped && !withdrawn && !switchedOffNow && hasActiveAction &&
					previousState == TaskState::Arrived) {
					// Work under way (a craft at its station, a strip tilled, an order's work) ranks on own_unfinished_work: no other work
					// order takes him off it, only what outranks finishing (an urgent or critical need, a new order, a mood
					// episode).
					const uint8_t runningTier = workUnderWay(entity, task, *action) ? m_rungs.ownUnfinishedWork : currentTier;
					// A cut is put down only for what outranks both it and finishing work, and one that feeds him never for the
					// need it meets, however urgent that has become.
					const bool cuts = action->hasTakeSource() && action->takeSource().workPerSecond > 0.0F;
					const bool finishesCut =
						cuts && (newTier >= std::min(runningTier, m_rungs.ownUnfinishedWork) ||
								 (selected != nullptr && (chainOffers[selected->chainOffer].needs & task.chain.needs) != 0));
					if (!action->interruptable || finishesCut || (mayHold && newTier == currentTier && selected != nullptr && chainOffers[selected->chainOffer].goesFirst)) {
						// A non-interruptable action (an eat, a drink, a relief) runs to its end, as does a cut nothing above
						// puts down, and any action before work of its own rung that goes first.
						shouldSwitch = false;
						task.restartDecisionTimer(); // Reset timer, we did evaluate
					} else if (newTier > runningTier && !servesNowhereToStand(*world, task) && !runsWhatIsNoLongerHeld(entity, task)) {
						// A lower-tier challenger never preempts in-progress work, unless its item has nowhere to stand,
						// or it is an order or an episode he no longer holds. (A higher tier always interrupts; a same-tier winner already beat the
						// hysteresis margin at selection, so it is honored.)
						shouldSwitch = false;
						task.restartDecisionTimer(); // Reset timer, we did evaluate
					} else if (action->values->asleep && newTier == m_rungs.urgentNeed) {
						// An urgent need interrupts work but waits for a sleeper to wake; a critical need, or anything else
						// that outranks his sleep, wakes him.
						shouldSwitch = false;
						task.restartDecisionTimer();
					}
				}

				// Somebody who puts a need down for work is between jobs, as somebody who has met one is: they change, and put on
				// what they laid by to sleep, before they begin it.
				const bool leavesForWork = shouldSwitch && selected != nullptr && isPutDownForWork(task, chainOffers[selected->chainOffer]);
				if (!waitsToSearch &&
					(chooseClothes(decision, *trace, selected, shouldSwitch) || (leavesForWork && isChanging(*world, entity)))) {
					if (leavesForWork) {
						standStill(entity, task, movementTarget);
					}
					requestDecision(task, DecisionCause::ClothesChange);
					continue;
				}
				// Nothing to hold once they begin the job, or when they stay at what they would have put down for it.
				if (selected != nullptr && chainOffers[selected->chainOffer].kind == ChainEntryKind::Work &&
					(shouldSwitch || !dressingForAJob || isPutDownForWork(task, chainOffers[selected->chainOffer]))) {
					toHold.job.reset();
				}

				if (shouldSwitch) {
					// Handle chain interruption if the abandoned task carries goods and the new task needs hands
					// A thing hauled by its id is no cargo to stow: it is set down below.
					const bool haulsThing = task.chain.carriesOff && task.chain.takenUniqueItem != kInvalidEntity;
					if (ridesAlong) {
						suspendGoods(entity, task, inventory);
					} else if (!handedCargo && !haulsThing && taskCargo(task) > 0 && selected != nullptr) {
						handleChainInterruption(entity, task, inventory, location.point, *selected);
					}
					if (selected != nullptr) {
						setDownCarriedPackage(entity, inventory, location.point, *selected);
						putOrderDown(entity, task, *selected);
					}

					// The abandoned task's claims leave the index now, unless it just became the
					// suspended record or hands its cargo on, so a colonist deciding later this update
					// sees them free.
					if (!handedCargo && !task.hasRecordOfInstance(task.instanceId)) {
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
					if (selected != nullptr && isToolFor(entity, inventory, *selected, task.abandonedThing)) {
						task.abandonedThing = kInvalidEntity;
					}
					// Now, not at the next update: he may fall asleep where he stands and be at that by then.
					setDownWhatIsNotHisToKeep(entity, task, inventory);
					task.restartDecisionTimer();
					const bool idles = selected == nullptr || selected->tier == m_rungs.idle;
					if (selected != nullptr) {
						if (!handedCargo) {
							putDownArmfulFor(entity, *selected, task, inventory, location.point, *trace);
						}
						startChainOption(entity, task, movementTarget, *selected, location.point, memory, handedCargo, draws);
					} else {
						holdWithNoOption(task, movementTarget, waitsToSearch ? decision.waitsToSearch : "Waiting for the area to settle");
						task.priorityTier = newTier; // Store the (tier, score) key for future comparisons
						task.priority = newScore;
						// The hold takes no goods on: his load goes, its cargo abandoned. Between two walks of a search it stays.
						if (!waitsToSearch) {
							abandonLoad(task);
						}
						acceptClaims(entity, task);
					}
					// Every idle outcome (an idle row's chain, or the hold with no option) lets go of an armful nobody wants.
					if (idles) {
						putDownUnwantedArmful(inventory, location.point, *trace);
					}

					// A chain that did not start, or finished as it started, leaves no task to report.
					if (task.isActive()) {
						LOG_INFO(
							Engine,
							"[AI] Entity %llu: %s (tier %d, score %.0f) → %s",
							static_cast<unsigned long long>(entity),
							task.reason.c_str(),
							static_cast<int>(task.priorityTier) + 1, // tiers are counted from 1 at the top rung, as the task list shows them
							task.priority,
							pointText(task.targetPosition).c_str()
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

	bool AIDecisionSystem::isCarryingOff(const Task& task, const Inventory& inventory) const {
		const ChainProgress& chain = task.chain;
		// A crate's mark stays while it is in his arms.
		const bool marked = isColonyWork(task) && chain.work.valid() && library != nullptr && chain.work.index < library->work.size() &&
							library->work[chain.work.index].goal == assets::WorkGoal::Marked;
		return (marked && inventory.carryingPackagedEntity == static_cast<uint64_t>(chain.target.entity())) ||
			   (chain.carriesOff && chain.takenQuantity > 0);
	}

	WorkLosses AIDecisionSystem::workLosses(EntityID colonist, const Task& task, const Inventory& inventory) const {
		const ChainGoal& goal = task.chain.goal;
		const bool		 colonyWork = isColonyWork(task);
		const auto		 gone = [colonyWork](uint64_t goalId) {
			  return colonyWork && goalId != 0 && GoalTaskRegistry::Get().getGoal(goalId) == nullptr;
		};
		WorkLosses losses = 0;
		const auto lose = [&losses](WorkLoss loss, bool lost) {
			losses = static_cast<WorkLosses>(losses | (lost ? static_cast<WorkLosses>(loss) : 0U));
		};
		lose(WorkLoss::LeftColony, colonyWork && !isColonyMember(*world, colonist));
		lose(WorkLoss::SwitchedOff, runsSwitchedOffWork(colonist, task));
		lose(WorkLoss::GoalGone, gone(goal.goalId) && !isCarryingOff(task, inventory));
		lose(WorkLoss::RootGone, gone(goal.rootGoalId));
		lose(WorkLoss::Bumped, task.bumpedBy != kInvalidEntity);
		lose(WorkLoss::NoLongerHeld, runsWhatIsNoLongerHeld(colonist, task));
		lose(WorkLoss::NowhereToStand, servesNowhereToStand(*world, task));
		lose(WorkLoss::PlacementWithdrawn, placementWithdrawn(*world, task, installsWork(task)));
		return losses;
	}

	AIDecisionSystem::WorkHold AIDecisionSystem::workHold(EntityID colonist, const Task& task, const Inventory& inventory) const {
		const ChainProgress& chain = task.chain;
		const WorkLosses	 losses = workLosses(colonist, task, inventory);
		const auto			 lost = [losses](WorkLoss loss) { return (losses & static_cast<WorkLosses>(loss)) != 0; };
		const bool			 goalGone = lost(WorkLoss::GoalGone);
		const bool			 hasEntry = isColonyWork(task) && chain.work.valid() && library != nullptr && chain.work.index < library->work.size();
		const bool			 lostMore = (losses & ~static_cast<WorkLosses>(WorkLoss::GoalGone)) != 0;

		WorkHold hold;
		hold.leftColony = lost(WorkLoss::LeftColony);
		hold.switchedOff = lost(WorkLoss::SwitchedOff);
		hold.carryingOff = isCarryingOff(task, inventory);
		hold.withdrawn = (lost(WorkLoss::RootGone) || goalGone) && hasEntry && library->work[chain.work.index].stopsWhenWithdrawn;
		// Other work whose own goal is gone he may finish for its root, unless work of its rung is on offer.
		hold.mayKeep = !lostMore && !hold.withdrawn && chain.active() && task.navState != NavState::CantFindWayTo && !workRefused(task);
		return hold;
	}

	void AIDecisionSystem::keepRouteVerdicts(SourceReachMemo& sourceReach, const Memory& memory, world::WorldPoint position) {
		if (m_navSystem != nullptr && m_navSystem->hasMesh()) {
			sourceReach.keep({.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, m_tick);
		}
		sourceReach.noteStand(position);
		// A creature that has walked out of the place there was no way to may be reached again.
		sourceReach.forgetMovedCreatures([this](EntityID creature) -> std::optional<world::WorldPoint> {
			const world::WorldPoint at = world->isAlive(creature) ? placeOf(*world, creature) : world::WorldPoint{};
			return at.isSomewhere() ? std::optional(at) : std::nullopt;
		});
		std::erase_if(sourceReach.waysToProve, [this](const SourceReachMemo::WayToProve& way) {
			const auto* at = world->isAlive(way.container) ? world->getComponent<Location>(way.container) : nullptr;
			if (way.container == kInvalidEntity || (at != nullptr && at->point == way.at)) {
				return false;
			}
			if (m_navSystem != nullptr) {
				m_navSystem->cancelRoute(way.ticket);
			}
			return true;
		});
	}

	void AIDecisionSystem::ensureClaimIndex() {
		if (!m_claimsBuilt) {
			counts.countClaimIndexBuild();
			m_claims.rebuild(*world);
			for (const HeldJob& job : heldJobs) {
				if (world->isAlive(job.colonist)) {
					m_claims.append(job.colonist, job.claims);
				}
			}
			m_claimsBuilt = true;
		}
	}

	void AIDecisionSystem::acceptClaims(EntityID entity, Task& task) {
		const uint64_t seq = GoalTaskRegistry::Get().allocateClaimSeq();
		task.instanceId = seq;
		task.claimSeq = seq;
		m_claims.append(entity, task);
	}

	void AIDecisionSystem::standStill(EntityID entity, Task& task, MovementTarget& movementTarget) {
		if (auto* navPath = world->getComponent<NavPath>(entity)) {
			navPath->valid = false;
		}
		movementTarget.active = false;
		m_claims.retire(task.instanceId);
		dropRoute(task);
		if (auto* stale = world->getComponent<Action>(entity)) {
			stale->clear();
		}
		task.clear();
		task.decideAtInterval = true;
		task.restartDecisionTimer();
	}

	std::optional<DecisionCause> AIDecisionSystem::shouldReEvaluate(
		EntityID entity, Task& task, const NeedsComponent& needs, bool movementTargetActive, bool wild
	) {
		// Somebody's thing in hand with no way to its storage container, or no room to stand there: the haul itself finds it
		// another, or ends for want of one (ActionSystem::keepsHaulBound). A decision now would only have him put it down.
		const auto* inventory = world->getComponent<Inventory>(entity);
		const auto* action = world->getComponent<Action>(entity);
		if ((action == nullptr || !action->isActive()) && task.chain.active() && task.chain.entryKind == ChainEntryKind::Work &&
			task.chain.carriesOff && inventory != nullptr && holdsItem(*inventory, task.chain.goal.uniqueItem) &&
			(task.navState == NavState::CantFindWayTo || nowhereToStand(*world, task.chain.destination.entity()))) {
			return std::nullopt;
		}
		if (task.decisionAskedFor.has_value()) {
			return task.decisionAskedFor;
		}
		if (const std::optional<DecisionCause> need = newlyPressingNeed(entity, task, needs)) {
			return need;
		}
		const std::uint32_t interval = wild ? kWildReEvalInterval : kReEvalInterval;
		// Always re-evaluate if no active task, at the interval when a start refused or he holds with no option; a need
		// newly critical still decides at once (above).
		if (!task.isActive()) {
			if (!task.decideAtInterval) {
				return DecisionCause::NoTask;
			}
			if (task.updatesSinceEvaluation >= interval) {
				return DecisionCause::HoldTimer;
			}
		} else {
			if (task.state == TaskState::Arrived) {
				// An order goes under way in the first decision of its action (addOrderOption), and an episode's act begins there.
				if (action != nullptr && action->isActive()) {
					if (!action->decidedDuring) {
						return DecisionCause::ActionStarted;
					}
				} else if (!waitsForAWitness(*world, entity, task)) {
					return DecisionCause::Arrived;
				}
				return wild ? std::nullopt : causeWhileAtIt(entity, task, needs, action);
			}

			// Nav has stopped the colonist: no believed route to its target (a wander point or work
			// site across water, or a route the freshly-built mesh invalidated). Decide once at once so it
			// picks a reachable target instead of standing frozen. Until a route is found again, every later
			// failure (the picks that decision and the next make) waits for the interval below.
			if (task.navState == NavState::CantFindWayTo && !task.routeFailureDecided) {
				return DecisionCause::RouteFailed;
			}

			// Strolling, he looks for better work. One whose movement is off (awaiting his route) waits
			// for the interval below, as any walk does.
			if (!wild && movementTargetActive && task.state == TaskState::Moving && walksToADrawnPlace(task)) {
				return causeWhileAtIt(entity, task, needs, nullptr);
			}

			// Re-evaluate periodically
			if (task.updatesSinceEvaluation >= interval) {
				return DecisionCause::Timer;
			}

			// Its item has nowhere to stand: the task is dropped at once (rotatable-placed-items 12).
			if (servesNowhereToStand(*world, task)) {
				return DecisionCause::NowhereToStand;
			}
		}

		return std::nullopt;
	}

	std::optional<DecisionCause> AIDecisionSystem::causeWhileAtIt(EntityID entity, Task& task, const NeedsComponent& needs, const Action* action) const {
		const auto*		 inventory = world->getComponent<Inventory>(entity);
		const WorkLosses losses = inventory != nullptr ? workLosses(entity, task, *inventory) : WorkLosses{0};
		task.lossesAtDecision = static_cast<WorkLosses>(task.lossesAtDecision & losses);
		if (losses != task.lossesAtDecision) {
			return DecisionCause::WorkLost;
		}
		if (workTableChangedFor(entity, task)) {
			return DecisionCause::WorkTableChanged;
		}
		// An episode's <ends> are asked in its decisions.
		if (world->hasComponent<LowMoodEpisode>(entity)) {
			return task.updatesSinceDecision >= kReEvalInterval ? std::optional(DecisionCause::Look) : std::nullopt;
		}
		const bool	  lookIsDue = task.updatesSinceDecision >= kLookUpdates;
		const uint8_t tier = task.rankedTier(m_rungs.idle);
		if (action == nullptr || !action->isActive() || action->waiting || tier == m_rungs.idle) {
			return lookIsDue ? std::optional(DecisionCause::Look) : std::nullopt;
		}
		// At work he looks for nothing better until his action ends. What could still take him off it says so.
		if (!action->interruptable) {
			return std::nullopt;
		}
		if (needChangedSince(task.needLevelsAtDecision, needs)) {
			return DecisionCause::NeedChanged;
		}
		// An urgent need he could do nothing for, and works on with, is asked about again and again: nothing tells him that
		// food has regrown, a claim on it ended, or a search may go on.
		const NeedMask unmet = static_cast<NeedMask>(task.urgentNeedsAtDecision & (task.chain.active() ? ~task.chain.needs : ~0));
		if (unmet != 0 && task.updatesSinceDecision >= kReEvalInterval) {
			return DecisionCause::Look;
		}
		const bool mayBeOutranked = tier > m_rungs.committedWork;
		return lookIsDue && mayBeOutranked && task.openingsSeen != GoalTaskRegistry::Get().openings() ? std::optional(DecisionCause::WorkOpened)
																									   : std::nullopt;
	}

	bool AIDecisionSystem::workTableChangedFor(EntityID entity, Task& task) const {
		if (task.workTableSeen == workTableRevision) {
			return false;
		}
		const auto* trace = world->getComponent<DecisionTrace>(entity);
		if (trace != nullptr && forbiddenWorkRows(*world, entity) != trace->rowsOff) {
			return true;
		}
		task.workTableSeen = workTableRevision;
		return false;
	}

	std::optional<DecisionCause>
	AIDecisionSystem::newlyPressingNeed(EntityID entity, Task& task, const NeedsComponent& needs) const {
		// A need crossing into critical decides at once (critical_need interrupts every lower rung), and so does one
		// crossing into urgent (urgent_need interrupts work); one that stays there waits for the interval, so a colonist
		// with nothing reachable doesn't decide every frame. Already serving a critical need, he isn't interrupted for
		// another, and already serving an urgent or critical one, not for another turning urgent.
		// A need that recovered since then asks again when it next turns.
		// The masks are worked out only while some need is urgent.
		if (std::ranges::none_of(needs.all(), &Need::isUrgent)) {
			task.criticalNeedsAtDecision = 0;
			task.urgentNeedsAtDecision = 0;
		} else {
			const NeedMask chained = chainedNeedsOf(entity, needs);
			const NeedMask critical = needMaskPast(needs, chained, &Need::isCritical);
			const NeedMask urgent = needMaskPast(needs, chained, &Need::isUrgent);
			task.criticalNeedsAtDecision = static_cast<NeedMask>(task.criticalNeedsAtDecision & critical);
			task.urgentNeedsAtDecision = static_cast<NeedMask>(task.urgentNeedsAtDecision & urgent);
			const bool	   servingCritical = task.chain.active() && (task.chain.needs & critical) != 0;
			const bool	   servingUrgent = task.chain.active() && (task.chain.needs & urgent) != 0;
			if ((critical & ~task.criticalNeedsAtDecision) != 0 && !servingCritical) {
				return DecisionCause::NeedCritical;
			}
			if ((urgent & ~task.urgentNeedsAtDecision) != 0 && !servingUrgent) {
				return DecisionCause::NeedUrgent;
			}
		}

		return std::nullopt;
	}

	bool AIDecisionSystem::walksToADrawnPlace(const Task& task) const {
		return library != nullptr && task.chain.depth == 1 && task.chain.frames[0].step == 0 &&
			   task.chain.idleRow != nullptr && firstGoDrawsAPlace(*library, task.chain.frames[0].chain);
	}

	void AIDecisionSystem::forgetLastDecision() {
		m_routeEnds.clear();
		cantCut.clear();
		cantClear.clear();
		regrowthAnswers.clear();
		if (evaluator != nullptr) {
			evaluator->beginDecision();
		}
		chainOffers.clear();
		othersNext.reset();
		loadWalk.reset();
		gathered = {};
		awaitingRoom.clear();
		knownPiles.clear();
		requestsRead.clear();
		leftAfterDeliveries.clear();
		itemReadings.clear();
		returnTrips.clear();
		cutShortfalls.clear();
		toolsToGet.clear();
		toolsLooked.clear();
		toolChoices.clear();
		fetchedItem = 0;
	}

	AIDecisionSystem::ChainDecision AIDecisionSystem::buildDecisionTrace(
		EntityID			  entity,
		world::WorldPoint	  position,
		const NeedsComponent& needs,
		const Memory&		  memory,
		const Task&			  currentTask,
		const Inventory&	  inventory,
		SourceReachMemo&	  sourceReach,
		foundation::Pcg32&	  draws,
		DecisionTrace&		  trace
	) {
		const std::optional<DecisionTrace::NextWork> nextBefore = trace.next;
		trace.clear();
		noteForbiddenNeeds(entity, needs, trace);

		// Agent footprint for the stand points below (need sources and the option filter).
		float agentRadius = 0.3F;
		if (const auto* ar = world->getComponent<AgentRadius>(entity)) {
			agentRadius = ar->radiusMeters;
		}
		const bool haveMesh = (m_navSystem != nullptr) && m_navSystem->hasMesh();

		// What he can get to, with no search in the decision. His component label, found once, against each
		// target's (one locate a target) is the filter: a different label is no known way, never stored. A
		// route's "no known way" is the truth for him (his width, the walls he believes in): a verdict on its
		// target (SourceReachMemo), held as SourceReachMemo::keep says (keepRouteVerdicts), and a target with one is
		// not asked about again. With no mesh nothing is known unreachable.
		// His own are kept up once more: a route's answer since the update began may have left one that no longer holds.
		keepRouteVerdicts(sourceReach, memory, position);
		const geometry::nav::ComponentLabel hisLabel =
			haveMesh ? m_navSystem->componentAt(position) : geometry::nav::kNoComponent;
		forgetLastDecision();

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
			.nextBefore = nextBefore,
			.draws = draws,
		};
		addChainOptions(chainDecision, trace);

		scoreOptions(chainDecision, trace.options);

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
		// to him already, so it is the fallback that keeps him moving. No mesh yet -> the test passes, so startup / outdoor
		// beelining is unaffected.
		std::size_t at = 0;
		while (at < trace.options.size()) {
			if (trace.options[at].status != OptionStatus::Available) {
				++at;
				continue;
			}
			const RowCheck check = checkRow(chainDecision, trace, at);
			if (check == RowCheck::Gone) {
				continue;
			}
			// He draws others at the next decision, about what he was: what ranks below a search would only take him off for that
			// long and be left again. After enough such tries he turns to it all the same.
			if (check == RowCheck::SearchDrewNothing) {
				chainDecision.searchDrewNothing = true;
				const char* label = trace.options[at].reason;
				trace.options.erase(trace.options.begin() + static_cast<std::ptrdiff_t>(at));
				if (currentTask.searchMisses + 1 < Task::kSearchTries) {
					chainDecision.waitsToSearch = label;
					break;
				}
				continue;
			}
			if (check == RowCheck::Passed) {
				++at;
				continue;
			}
			trace.options[at].status = OptionStatus::Selected;
			break;
		}
		noteNextWork(chainDecision, trace);

		trace.evaluatedAt = m_tick;
		trace.rowsOff = forbiddenWorkRows(*world, entity);
		return chainDecision;
	}

	std::optional<EvaluatedOption> AIDecisionSystem::bestOption(const ChainDecision& decision, const DecisionTrace& trace) {
		std::vector<EvaluatedOption> options = trace.options;
		scoreOptions(decision, options);
		const EvaluatedOption* best = nullptr;
		for (const EvaluatedOption& option : options) {
			if (option.status == OptionStatus::Available && (best == nullptr || EvaluatedOption::higherPriority(option, *best))) {
				best = &option;
			}
		}
		return best != nullptr ? std::optional(*best) : std::nullopt;
	}

	std::optional<uint8_t> AIDecisionSystem::sleepComesFirst(const ChainDecision& decision, const DecisionTrace& trace) {
		const std::optional<EvaluatedOption> best = bestOption(decision, trace);
		return best.has_value() && isSleepOnOffer(decision, *best) ? std::optional(best->tier) : std::nullopt;
	}

	AIDecisionSystem::RowCheck AIDecisionSystem::checkRow(const ChainDecision& decision, DecisionTrace& trace, std::size_t at) {
		EvaluatedOption& option = trace.options[at];
		// An idle row's chain gets its target only once reached here; its row's order, not its score, places it.
		if (resolveDeferredChain(decision, option)) {
			// A wander none of whose drawn points fits is no option: the next decision draws others.
			if (option.status != OptionStatus::Available && chainOffers[option.chainOffer].drawsPlace) {
				if (chainOffers[option.chainOffer].searches()) {
					return RowCheck::SearchDrewNothing;
				}
				trace.options.erase(trace.options.begin() + static_cast<std::ptrdiff_t>(at));
				return RowCheck::Gone;
			}
			rankChainOption(option, decision.currentTask);
			if (option.status != OptionStatus::Available) {
				return RowCheck::Passed;
			}
		}
		// A target is offered when no route found no known way to it and he is connected to where a route to it
		// ends (beside the placed obstacle it lies in, if it does); one the option already admitted
		// (targetReachable), and one where he stands, aren't tested again. The route asked for the chosen option
		// settles the rest. With no mesh nothing is known unreachable.
		if (option.targetPosition.has_value() && !option.targetReachable && *option.targetPosition != decision.position) {
			const world::WorldPoint target = *option.targetPosition;
			// A verdict settles it before any route end is asked.
			const bool takeable = !(decision.haveMesh && knowsNoWayTo(decision.sourceReach, m_navSystem, verdictKey(option.sourceKey, target))) &&
								  (!decision.haveMesh ||
								   routeEndFor(decision.position, decision.hisLabel, decision.agentRadius, target).has_value());
			if (!takeable) {
				option.status = OptionStatus::NoSource; // no known way: skip it rather than freeze on it
				return RowCheck::Passed;
			}
		}
		return RowCheck::Takeable;
	}

	void AIDecisionSystem::noteSearchMiss(Task& task) const {
		task.searchMisses = static_cast<std::uint8_t>(std::min<int>(task.searchMisses + 1, Task::kSearchTries));
		if (task.searchMisses == Task::kSearchTries) {
			task.searchAgainAt = decisionClock.now() + Task::kSearchRestUpdates;
		}
	}

	void AIDecisionSystem::holdWithNoOption(Task& task, MovementTarget& movementTarget, const char* why) {
		// Nothing to navigate to right now -- typically all needs are met and the navmesh isn't built yet, so the wander
		// was withheld on purpose, or a search drew no point that will do. Hold: stand in place with no task and movement
		// off, deciding again at the interval, not every update; the colonist takes the first option a decision offers once the mesh lands.
		task.decideAtInterval = true;
		task.reason = why;
		movementTarget.active = false;
	}

	void AIDecisionSystem::requestRoute(EntityID entity, Task& task, world::WorldPoint position, const Memory& memory,
										MovementTarget& movementTarget, bool keepWalking) {
		auto* navPath = world->getComponent<NavPath>(entity);
		const bool walking = keepWalking && !isUpdatedInTurns(*world, entity) && navPath != nullptr && !navPath->done() && movementTarget.active;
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
		static_assert(WorldStandPoints::kCapacity <= SourceChoices::kCapacity, "a target's stand points fit the goals");
		std::array<world::WorldPoint, SourceChoices::kCapacity> goals{task.targetPosition};
		std::size_t												goalCount = 1;
		// A stand point in a use area is picked again at every request: the region it was picked from may have shrunk.
		const bool standChosen = task.obstructedTarget.has_value() && !task.standsInUseArea &&
								 !m_navSystem->isValidPosition(*task.obstructedTarget);
		if (task.sourceChoices.empty() && !standChosen) {
			const world::WorldPoint target = task.workTarget();
			const WorldStandPoints	stands = standPointFor(target, position, radius, false);
			if (stands.empty()) {
				failRoute(entity, task, memory, movementTarget, RouteFailure::NoStandPoint);
				return;
			}
			const bool				onTarget = stands[0] == target;
			const world::WorldPoint stand	 = stands[0];
			task.obstructedTarget = onTarget ? std::nullopt : std::optional<world::WorldPoint>(target);
			task.standsInUseArea  = itemUsedAt(*world, target) != nullptr;
			task.targetPosition	  = stand;
			movementTarget.target = stand;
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
		task.routeTicket = m_navSystem->requestRoute(position, std::span<const world::WorldPoint>(goals.data(), goalCount), radius, belief, entity);
		task.routeGoal			= task.targetPosition;
		task.routeBeliefVersion = memory.beliefVersion;
		task.routeAskedAt		= decisionClock.now();
		task.routeAskedGroundEpoch = m_navSystem->awaitedGroundEpoch();
		task.routeAskedFrom		   = position;
		if (!walking) {
			movementTarget.active = false;
			setNavState(entity, task, NavState::AwaitingRoute);
		}
		takeRouteAnswer(entity, task, position, memory, movementTarget);
	}

	void AIDecisionSystem::takeRouteAnswer(EntityID entity, Task& task, world::WorldPoint position, const Memory& memory,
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
						// A need's option names several sources, and a delivery several places at its one site.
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
				auto* memo = world->getComponent<SourceReachMemo>(entity);
				if (memo != nullptr && !answer->waypoints.empty()) {
					memo->noteWay(answer->waypoints.back(), !walksToADrawnPlace(task));
				}
				NavPath route;
				route.waypoints			 = joinRoute(std::move(answer->waypoints), position);
				route.current			 = route.waypoints.size() >= 2 ? 1 : 0;
				route.valid				 = true;
				route.routeNumber		 = ++m_routesLanded;
				route.builtBeliefVersion = task.routeBeliefVersion;
				route.builtNavVersion	 = m_navSystem->generation();
				LOG_DEBUG(Engine, "[Nav] Entity %llu: route to %s, %zu waypoints", static_cast<unsigned long long>(entity),
						  pointText(task.targetPosition).c_str(), route.waypoints.size());
				if (navPath != nullptr) {
					*navPath = std::move(route);
				} else {
					world->addComponent<NavPath>(entity, std::move(route));
				}
				movementTarget.active	 = true;
				task.snapWaitDecisions	 = 0;
				task.routeFailureDecided = false;
				if (task.chain.searches()) {
					task.searchMisses = 0;
				}
				if (std::uint8_t* widening = memo != nullptr ? roundWideningOf(*memo, task) : nullptr) {
					*widening = 0;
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
		// Something may have come to stand where he asked from. He asks again only from a point a route can start at, so an
		// answer to that is of the goals, unless the ground or his belief changes under him once more.
		const geometry::nav::BeliefFilter belief{&memory.knownSegments, &memory.knownOpenings};
		if (answer->expansions == 0 && !m_navSystem->canStartFrom(task.routeAskedFrom, belief, entity)) {
			if (m_navSystem->canStartFrom(position, belief, entity)) {
				requestRoute(entity, task, position, memory, movementTarget, true);
			} else {
				failRoute(entity, task, memory, movementTarget, RouteFailure::StartBlocked);
			}
			return;
		}
		// One refused with no search is a mover something holds fast (NavigationSystem::refusedRoute), or has no ground at an end.
		if (answer->expansions > 0) {
			noteRefusal(entity, task, position, memory);
		}
		failRoute(entity, task, memory, movementTarget, RouteFailure::NoKnownWay);
	}

	void AIDecisionSystem::noteRefusal(EntityID entity, const Task& task, world::WorldPoint position, const Memory& memory) {
		auto* memo = world->getComponent<SourceReachMemo>(entity);
		if (memo == nullptr || walksToADrawnPlace(task) || task.routeBeliefVersion != memory.beliefVersion) {
			return;
		}
		if (memo->noteRefusal({.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion}, m_tick)) {
			walkOverHisGround(entity, *memo, position, memory);
		}
		const auto* strip = task.chain.active() ? std::get_if<fields::StripKey>(&task.chain.stepTarget.identity) : nullptr;
		if (strip == nullptr) {
			return;
		}
		memo->putOffField(strip->field, std::max(memo->looksForFieldFrom(strip->field), m_tick + 1));
	}

	std::vector<world::WorldPoint> AIDecisionSystem::endsOfStrips(EntityID field) const {
		std::vector<world::WorldPoint> ends;
		if (const auto* strips = world->tryGetSystem<StripSystem>()) {
			for (const fields::StripWork work : {fields::StripWork::Till, fields::StripWork::Sow, fields::StripWork::Reap}) {
				for (const OpenStrip& strip : strips->openStrips(field, work)) {
					ends.push_back(strip.firstEnd);
					ends.push_back(strip.lastEnd);
				}
			}
		}
		// Two strips of a row meet in one end.
		std::ranges::sort(ends);
		const auto repeated = std::ranges::unique(ends);
		ends.erase(repeated.begin(), repeated.end());
		return ends;
	}

	void AIDecisionSystem::lookForWaysDue() {
		if (m_navSystem == nullptr || !m_navSystem->hasMesh()) {
			return;
		}
		std::size_t steps = lookStepsAnUpdate;
		LookState	state = LookState::Dropped;
		while (state == LookState::Dropped) {
			if (!lookUnderWay.has_value()) {
				lookUnderWay = nextFieldLook();
				if (!lookUnderWay.has_value()) {
					return;
				}
			}
			state = goOnWith(*lookUnderWay, steps);
			if (state != LookState::GoesOn) {
				lookUnderWay.reset();
			}
		}
	}

	std::optional<AIDecisionSystem::FieldLook> AIDecisionSystem::nextFieldLook() {
		struct Due {
			EntityID						  entity = kInvalidEntity;
			const SourceReachMemo*			  memo = nullptr;
			const Memory*					  memory = nullptr;
			world::WorldPoint				  stand;
			const SourceReachMemo::FieldEnds* field = nullptr;
		};
		Due		   longest;
		const auto isBefore = [&longest](const SourceReachMemo::FieldEnds& field, EntityID entity) {
			return longest.field == nullptr || field.dueAt < longest.field->dueAt || (field.dueAt == longest.field->dueAt && entity < longest.entity);
		};
		for (auto [entity, location, memo, memory] : world->view<Location, SourceReachMemo, Memory>()) {
			for (const SourceReachMemo::FieldEnds& field : memo.fieldsLookedOver()) {
				if (field.isDue(location.point, m_tick) && isBefore(field, entity)) {
					longest = {.entity = entity, .memo = &memo, .memory = &memory, .stand = location.point, .field = &field};
				}
			}
		}
		if (longest.field == nullptr) {
			return std::nullopt;
		}
		const bool				isForStand = !longest.field->isPutOff;
		const world::WorldPoint from = isForStand ? longest.field->at : longest.stand;
		std::vector<EntityID>	fields{longest.field->field};
		for (const SourceReachMemo::FieldEnds& field : longest.memo->fieldsLookedOver()) {
			const bool isOfThisLook = isForStand ? !field.isPutOff && field.at == from : field.isPutOff;
			if (isOfThisLook && field.isDue(longest.stand, m_tick) && field.field != fields.front()) {
				fields.push_back(field.field);
			}
		}
		return FieldLook{
			.colonist = longest.entity,
			.beliefVersion = longest.memory->beliefVersion,
			.from = from,
			.isForStand = isForStand,
			.fields = std::move(fields),
			.ways = waysFrom(from, longest.entity),
		};
	}

	WayLook AIDecisionSystem::waysFrom(world::WorldPoint from, EntityID colonist) const {
		return {*m_navSystem, from, radiusOf(colonist), colonist};
	}

	float AIDecisionSystem::radiusOf(EntityID entity) const {
		const auto* agentRadius = world->getComponent<AgentRadius>(entity);
		return agentRadius != nullptr ? agentRadius->radiusMeters : 0.3F;
	}

	AIDecisionSystem::LookState AIDecisionSystem::goOnWith(FieldLook& look, std::size_t& steps) {
		const bool	isThere = world->isAlive(look.colonist);
		const auto* location = isThere ? world->getComponent<Location>(look.colonist) : nullptr;
		const auto* memory = isThere ? world->getComponent<Memory>(look.colonist) : nullptr;
		auto*		memo = isThere ? world->getComponent<SourceReachMemo>(look.colonist) : nullptr;
		if (location == nullptr || memory == nullptr || memo == nullptr || memory->beliefVersion != look.beliefVersion) {
			return LookState::Dropped;
		}
		bool	   isAnyDone = false;
		const auto goToNextField = [&look] {
			look.fields.erase(look.fields.begin());
			look.isFieldBegun = false;
			look.updates = 0;
			look.isBegunAgain = false;
		};
		// He may have been refused one since, or what was known of it forgotten.
		const auto isStillAsked = [&](EntityID field) {
			const SourceReachMemo::FieldEnds* const record = memo->fieldLookedOver(field);
			return record != nullptr && record->isPutOff != look.isForStand;
		};
		const auto giveUp = [&](EntityID field) {
			if (!isStillAsked(field)) {
				return;
			}
			if (look.isForStand) {
				memo->forgetField(field);
			} else {
				memo->putOffField(field, m_tick + SourceReachMemo::kVerdictMinTicks);
			}
		};
		while (!look.fields.empty()) {
			const EntityID field = look.fields.front();
			if (!world->isAlive(field)) {
				memo->forgetField(field);
			}
			if (!isStillAsked(field)) {
				goToNextField();
				continue;
			}
			if (!look.isFieldBegun) {
				look.ways.lookFor(look.isForStand ? std::vector<world::WorldPoint>{} : endsOfStrips(field));
				look.isFieldBegun = true;
			}
			const world::WorldPoint stand = location->point;
			const WayLook::Progress progress = look.ways.goOn({&memory->knownSegments, &memory->knownOpenings}, stand, steps);
			look.isBegunAgain = look.ways.takeBegunAgain() || look.isBegunAgain;
			switch (progress) {
				case WayLook::Progress::Looking:
					if (++look.updates < kMostUpdatesAField) {
						return LookState::GoesOn;
					}
					if (!look.isBegunAgain) {
						look.updates = 0;
						return LookState::GoesOn;
					}
					if (look.isForStand) { // one question for all of them
						std::ranges::for_each(look.fields, giveUp);
						return LookState::Over;
					}
					giveUp(field);
					goToNextField();
					return look.fields.empty() ? LookState::Over : LookState::GoesOn;
				case WayLook::Progress::NowhereToStand:
					std::ranges::for_each(look.fields, giveUp);
					return LookState::Over;
				case WayLook::Progress::OnOtherGround:
					if (!look.isForStand) {
						look.from = stand;
						look.ways = waysFrom(stand, look.colonist);
						look.isFieldBegun = false;
						look.isBegunAgain = true;
						continue;
					}
					memo->forgetField(field);
					break;
				case WayLook::Progress::Done:
					if (!look.isForStand) {
						const std::span<const world::WorldPoint> noWayTo = look.ways.noWayTo();
						memo->recordFieldEnds(field, look.from, m_tick, {noWayTo.begin(), noWayTo.end()});
					}
					memo->noteOnFieldsGround(field, stand, m_tick);
					break;
			}
			isAnyDone = true;
			goToNextField();
		}
		return isAnyDone ? LookState::Over : LookState::Dropped;
	}

	void AIDecisionSystem::walkOverSharedGround() {
		if (m_navSystem == nullptr || !m_navSystem->hasMesh()) {
			return;
		}
		std::vector<const SourceReachMemo*> shutIn;
		for (auto [entity, memo, member] : world->view<SourceReachMemo, ColonyMember>()) {
			if (memo.isShutIn()) {
				shutIn.push_back(&memo);
			}
		}
		if (shutIn.empty()) {
			return;
		}
		for (auto [entity, location, memo, memory, member] : world->view<Location, SourceReachMemo, Memory, ColonyMember>()) {
			const auto seemsToHoldHim = [&at = location.point](const SourceReachMemo* other) { return !other->isOffHisGround(at); };
			if (!memo.hisGround().has_value() && std::ranges::any_of(shutIn, seemsToHoldHim)) {
				walkOverHisGround(entity, memo, location.point, memory);
			}
		}
	}

	void AIDecisionSystem::walkOverHisGround(EntityID entity, SourceReachMemo& memo, world::WorldPoint position, const Memory& memory) {
		const float radius = radiusOf(entity);
		memo.recordGround(
			{.at = position,
			 .tick = m_tick,
			 .radius = radius,
			 .extent = m_navSystem->extentWalkedFrom(position, radius, {&memory.knownSegments, &memory.knownOpenings}, entity)}
		);
	}

	bool AIDecisionSystem::awaitedGroundDue(const Task& task) const {
		return m_navSystem->awaitedGroundEpoch() != task.routeAskedGroundEpoch && decisionClock.now() - task.routeAskedAt >= kReEvalInterval;
	}

	WorldStandPoints AIDecisionSystem::standPointFor(world::WorldPoint target, world::WorldPoint from, float radius, bool placedTarget) const {
		WorldStandPoints stands;
		// An item used from its use areas: its stand point on his component (rotatable-placed-items 12).
		if (m_navSystem != nullptr) {
			if (const PlacedItemIndex::Entry* item = itemUsedAt(*world, target)) {
				if (const std::optional<world::WorldPoint> stand =
						standPointIn(*m_navSystem, item->frame, item->standing, from, m_navSystem->componentAt(from))) {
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

	std::optional<world::WorldPoint>
	AIDecisionSystem::askRouteEnd(world::WorldPoint from, geometry::nav::ComponentLabel his, float radius, world::WorldPoint target) const {
		return routeEndAt(*m_navSystem, itemUsedAt(*world, target), from, his, radius, target);
	}

	bool AIDecisionSystem::inReach(
		EntityID entity, world::WorldPoint place, PlaceKey key, std::optional<geometry::nav::ComponentLabel>& standsIn, ReachMemory* memory
	) const {
		const world::WorldPoint here = world->getComponent<Location>(entity)->point;
		if (metersApart(here, place) > kWorkDistanceLimitMeters) {
			return false;
		}
		if (m_navSystem == nullptr || !m_navSystem->hasMesh() || place == here) {
			return true;
		}
		const auto* memo = world->getComponent<SourceReachMemo>(entity);
		if (memo != nullptr && knowsNoWayTo(*memo, m_navSystem, key)) {
			return false;
		}
		const auto ask = [&] {
			const auto* agent = world->getComponent<AgentRadius>(entity);
			if (!standsIn.has_value()) {
				standsIn = m_navSystem->componentAt(here);
			}
			return askRouteEnd(here, *standsIn, agent != nullptr ? agent->radiusMeters : AgentRadius{}.radiusMeters, place).has_value();
		};
		if (memory == nullptr) {
			return ask();
		}
		constexpr std::uint32_t kWayKeptUpdates = ticks::updatesFor(1.0);
		constexpr float kStoodWithinMeters = 1.0F;
		if (const uint64_t epoch = m_navSystem->connectivityEpoch(); epoch != memory->epoch) {
			memory->epoch = epoch;
			memory->answers.clear();
		}
		std::vector<ReachMemory::Answer>& answers = memory->answers[key];
		const auto						  known = std::ranges::find(answers, entity, &ReachMemory::Answer::colonist);
		if (known != answers.end() && metersApart(known->from, here) <= kStoodWithinMeters &&
			(!known->inReach || decisionClock.now() - known->askedAt < kWayKeptUpdates)) {
			return known->inReach;
		}
		ReachMemory::Answer& answer = known != answers.end() ? *known : answers.emplace_back();
		answer = {.colonist = entity, .from = here, .askedAt = decisionClock.now(), .inReach = ask()};
		return answer.inReach;
	}

	bool AIDecisionSystem::standsBesideGoods(geometry::nav::ComponentLabel label, float radius, world::WorldPoint goods, bool stored) const {
		const PlacedItemIndex::Entry* container = stored ? itemUsedAt(*world, goods) : nullptr;
		if (container != nullptr) {
			return label != geometry::nav::kNoComponent &&
				   standPointIn(*m_navSystem, container->frame, container->standing, goods, label).has_value();
		}
		return m_navSystem->hasStandPointOn(label, goods, radius);
	}

	std::optional<world::WorldPoint>
	AIDecisionSystem::routeEndFor(world::WorldPoint from, geometry::nav::ComponentLabel his, float radius, world::WorldPoint target) {
		for (const auto& [asked, end] : m_routeEnds) {
			if (asked == target) {
				return end;
			}
		}
		const std::optional<world::WorldPoint> end = askRouteEnd(from, his, radius, target);
		m_routeEnds.emplace_back(target, end);
		return end;
	}

	bool AIDecisionSystem::knowsNoWay(const ChainDecision& decision, const ChainTarget& target) {
		if (knowsNoWayTo(*world, decision.sourceReach, m_navSystem, target.identity, target.position)) {
			return true;
		}
		return !routeEndFor(decision.position, decision.hisLabel, decision.agentRadius, target.position).has_value() &&
			   !isRouteEndUnknown(*m_navSystem, itemUsedAt(*world, target.position), decision.hisLabel, target.position);
	}

	bool AIDecisionSystem::sourceHeldAgainst(EntityID entity, const Task& task, const SourceChoice& choice) {
		if (!task.chain.active() || task.chain.needs == 0) {
			return false;
		}
		// A chain whose step names no claim on its target is held by nobody.
		if (std::none_of(task.claims.begin(), task.claims.end(), [](const Claim& claim) {
				return claim.kind() == ClaimKind::Use || claim.kind() == ClaimKind::SourceQuantity;
			})) {
			return false;
		}
		ensureClaimIndex();
		const ClaimExclusion self{.colonist = entity};
		const uint8_t		 tier	= task.rankedTier(m_rungs.idle);
		const NeedMask		 served = task.chain.needs;
		// Only food is read by holder: anything else any other holder takes.
		const auto*			 memory = world->getComponent<Memory>(entity);
		const auto*			 known = memory != nullptr ? memory->getWorldEntity(choice.sourceKey) : nullptr;
		const bool			 food = queries::isFood(m_registry, known != nullptr ? known->defNameId : 0U, choice.itemDefNameId);
		// What a bumping rung took holds against him as an eater's would (queries::takes).
		const auto eats = [tier, served, food](const ClaimHolder& holder) {
			return !food || ((holder.needs & served) != 0 && holder.tier <= tier) ||
				   (holder.tier < tier && assets::PriorityConfig::Get().bumps(holder.tier));
		};
		if (choice.uniqueItem != kInvalidEntity) {
			return m_claims.useHolder(ClaimTarget::entity(choice.uniqueItem), self).has_value();
		}
		if (choice.itemDefNameId == 0) {
			return m_claims.useHolderWhere(ClaimTarget::worldKey(choice.sourceKey), self, eats).has_value();
		}
		// A pile or storage container: held when what eaters at least as urgent leave of it is short of his meal.
		const ClaimTarget target = choice.storageId != 0 ? ClaimTarget::entity(choice.storageId) : ClaimTarget::worldKey(choice.sourceKey);
		const auto		  eaten	 = m_claims.sourceClaimedWhere(target, choice.itemDefNameId, self, eats);
		if (!eaten.holder.has_value()) {
			return false;
		}
		std::optional<uint32_t> live;
		const ItemsClaimed		claimed{.index = &m_claims, .self = self};
		if (choice.storageId != 0) {
			if (const auto* store = goodsAt(*world, static_cast<EntityID>(choice.storageId))) {
				live = sharedQuantity(*world, *store, m_registry.getDefName(choice.itemDefNameId), claimed);
			}
		} else if (const EntityID pile = m_loosePiles != nullptr
											 ? m_loosePiles->find(*world, choice.itemDefNameId, choice.target, kInvalidEntity, claimed)
											 : kInvalidEntity;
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
		// another point at every decision: only that he is shut in is remembered (SourceReachMemo::recordShutIn).
		auto*	   memo	   = world->getComponent<SourceReachMemo>(entity);
		const bool verdict = memo != nullptr && !walksToADrawnPlace(task) &&
							 (why == RouteFailure::NoStandPoint || (why == RouteFailure::NoKnownWay && task.routeBeliefVersion == memory.beliefVersion));
		if (verdict) {
			const SourceReachMemo::Key now{.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion};
			const ChainProgress& chain = task.chain;
			// Of a site that takes deliveries anywhere only that place is out, and the verdict is the site's once he has tried all.
			const bool bringsToSite = chain.active() && chain.stepTarget.entity() == chain.destination.entity() &&
									  takesDeliveriesAnywhere(*world, chain.destination.entity());
			const PlaceKey key = bringsToSite ? ecs::verdictKeyOf(chain.destination.identity, chain.destination.position) : verdictKeyOf(task);
			if (task.sourceChoices.empty() && !(bringsToSite && memo->noteTried(chain.destination.entity(), chain.stepTarget.position, m_tick))) {
				if (const EntityID creature = creatureOfVerdictKey(key); creature != kInvalidEntity) {
					memo->recordCreatureVerdict(creature, task.chain.stepTarget.position, now, m_tick);
				} else {
					memo->recordVerdict(key, now, m_tick);
				}
				const bool bringsOwned = chain.active() && chain.entryKind == ChainEntryKind::Work && chain.goal.uniqueItem != kInvalidEntity &&
										 chain.stepTarget.entity() != kInvalidEntity && chain.stepTarget.entity() == chain.destination.entity();
				if ((installsWork(task) || bringsOwned) && !memo->hasWayToProve(key)) {
					const EntityID container = bringsOwned ? chain.destination.entity() : kInvalidEntity;
					const auto*	   at = world->getComponent<Location>(container);
					memo->waysToProve.push_back({.target = key, .container = container, .at = at != nullptr ? at->point : world::WorldPoint{}});
				}
			}
			if (bringsToSite && !task.sourceChoices.empty()) {
				memo->forgetTried(chain.destination.entity());
			}
			for (const SourceChoice& choice : task.sourceChoices) {
				memo->recordVerdict(verdictKey(choice.sourceKey, choice.target), now, m_tick);
			}
		}
		if (std::uint8_t* widening = memo != nullptr && why == RouteFailure::NoKnownWay ? roundWideningOf(*memo, task) : nullptr) {
			*widening = std::min<std::uint8_t>(static_cast<std::uint8_t>(*widening + 1), kMaxRoundWidening);
		}
		task.sourceChoices.clear();
		// A stroll's next points are drawn on his side of the walls.
		if (memo != nullptr && why == RouteFailure::NoKnownWay && task.routeBeliefVersion == memory.beliefVersion && walksToADrawnPlace(task) &&
			!task.chain.searches()) {
			memo->recordShutIn(
				world->getComponent<Location>(entity)->point,
				{.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory.beliefVersion},
				m_tick
			);
		}
		// Walls read open to the draw, so shut in by them he draws points well enough and finds no way to any.
		if (task.chain.searches() && why != RouteFailure::StartBlocked) {
			noteSearchMiss(task);
		}
		setNavState(entity, task, NavState::CantFindWayTo);
		LOG_DEBUG(Engine, "[Nav] Entity %llu: no known way to %s, stopping", static_cast<unsigned long long>(entity),
				  pointText(task.targetPosition).c_str());
	}

	void AIDecisionSystem::recordNoWayTo(EntityID colonist, world::WorldPoint place) {
		auto*		memo = world->getComponent<SourceReachMemo>(colonist);
		const auto* memory = world->getComponent<Memory>(colonist);
		if (memo == nullptr || memory == nullptr || m_navSystem == nullptr) {
			return;
		}
		memo->recordVerdict(
			verdictKeyOf({}, place), {.connectivityEpoch = m_navSystem->connectivityEpoch(), .beliefVersion = memory->beliefVersion}, m_tick
		);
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
		// A gathering's leg (a pile toward the root he gathers for, a cut, or the carry-in) takes the cargo of a gathering's
		// chain, or of any work chain on its delivery (a pull past its withdraw). A site clear brings nothing toward a need,
		// so it is never a leg.
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		const bool		  leg = offer.gatheringLeg.has_value() &&
						 (offer.gatheringLeg != GatheringLeg::Pile || gathersFor(task, offer.goal.rootGoalId, offer.goal.item));
		if (!leg || !handsCargoOn(task)) {
			return std::nullopt;
		}
		return handOverCargo(task, offer.goal.rootGoalId, offer.goal.item);
	}

	bool AIDecisionSystem::carriesIn(const EvaluatedOption& option, uint32_t item) const {
		return option.chainOffer < chainOffers.size() && chainOffers[option.chainOffer].carriesIn && chainOffers[option.chainOffer].goal.item == item;
	}

	bool AIDecisionSystem::bringsToStorage(const EvaluatedOption& option, uint32_t item) const {
		return option.status == OptionStatus::Available && carriesIn(option, item) && loadGoesTo(chainOffers[option.chainOffer]) != kInvalidEntity;
	}

	uint64_t AIDecisionSystem::carryInRoot(const EvaluatedOption& option) const {
		return option.chainOffer < chainOffers.size() ? chainOffers[option.chainOffer].goal.rootGoalId : 0U;
	}

	void AIDecisionSystem::rankChainOption(EvaluatedOption& option, const Task& currentTask) {
		scoreOption(option, currentTask, chainOffers);
	}

	void AIDecisionSystem::scoreOption(EvaluatedOption& option, const Task& currentTask, std::span<const ChainOffer> offers) {
		populatePriorityBonuses(*world, m_storageContainerRooms, m_registry, option, currentTask, offers, loadWalk);
	}

	void AIDecisionSystem::scoreOptions(const ChainDecision& decision, std::vector<EvaluatedOption>& options) {
		for (EvaluatedOption& option : options) {
			// The options are scored more than once a decision, some of them copies (bestOption).
			if (const AwaitingRoom* awaiting = awaitingRoomOf(option); awaiting != nullptr && awaiting->found.has_value()) {
				option = *awaiting->found;
			}
			rankChainOption(option, decision.currentTask);
		}
		weighRefillsAgainstWork(decision, options);
		rankWhatGoesFirst(options, chainOffers, decision.inventory);
		weighTopUps(decision, options);
	}

	void AIDecisionSystem::weighRefillsAgainstWork(const ChainDecision& decision, std::vector<EvaluatedOption>& options) {
		const Task& task = decision.currentTask;
		const auto	refillOf = [&](const EvaluatedOption& option) -> const ChainOffer* {
			 const ChainOffer* offer = option.chainOffer < chainOffers.size() ? &chainOffers[option.chainOffer] : nullptr;
			 return offer != nullptr && offer->goal.stocks && offer->goal.refills ? offer : nullptr;
		};
		// The options are scored more than once a decision, so one that went up before may have to come down.
		for (EvaluatedOption& option : options) {
			if (option.chainOffer < chainOffers.size() && (chainOffers[option.chainOffer].goal.stocks || awaitingRoomOf(option) != nullptr)) {
				ChainOffer& offer = chainOffers[option.chainOffer];
				option.tier = library->work[offer.work.index].rung;
				offer.goal.makesRoom = task.chain.goal.makesRoom && offer.carriesIn && chainMatches(offer, task);
			}
		}
		std::optional<float>  best;
		bool				  mayCraft = false;
		bool				  goesBeforeCarryIn = false; // a thing to install, or goods on him for a site
		std::vector<uint32_t> fetched; // the items he could fetch for a site or a strip
		for (const EvaluatedOption& option : options) {
			if (option.status != OptionStatus::Available || option.tier != m_rungs.committedWork ||
				option.chainOffer >= chainOffers.size() || refillOf(option) != nullptr) {
				continue;
			}
			goesBeforeCarryIn = goesBeforeCarryIn || chainOffers[option.chainOffer].goesFirst || chainOffers[option.chainOffer].carriesIn;
			const GoalTask* root = GoalTaskRegistry::Get().getGoal(chainOffers[option.chainOffer].goal.rootGoalId);
			mayCraft = mayCraft || (root != nullptr && root->type == GoalType::Craft);
			const ChainGoal& served = chainOffers[option.chainOffer].goal;
			const GoalTask*	 goal = GoalTaskRegistry::Get().getGoal(served.goalId);
			const bool		 sows = goal != nullptr && goal->type == GoalType::Sow;
			if (served.item != 0 && (sows || (root != nullptr && root->type == GoalType::Build))) {
				fetched.push_back(served.item);
			}
			best = std::max(best.value_or(option.score), option.score);
		}
		if (!best.has_value() || mayCraft || decision.inventory.carryingPackagedEntity.has_value()) {
			return;
		}
		const assets::PriorityConfig& tuning = assets::PriorityConfig::Get();
		// Of a container's sources the one that costs him least is ranked before the rest, so where any of them is worth leaving work
		// for, that one goes up too.
		std::vector<EntityID> worthIt;
		const auto			  missingOf = [&](const ChainOffer& refill) {
			   const auto* met = world->getComponent<MinimumsBeingMet>(refill.destination.entity());
			   const auto* definition = m_registry.getDefinitionById(refill.goal.item);
			   const float since = met != nullptr && definition != nullptr ? met->mostMissing(refill.goal.item, definition->category) : 0.0F;
			   return refill.missingShare >= tuning.getRefillStartsAt() ? std::max(since, refill.missingShare) : since;
		};
		const auto mayGoUp = [&](const ChainOffer& refill) {
			return std::ranges::find(fetched, refill.goal.item) == fetched.end() && missingOf(refill) > 0.0F;
		};
		const auto againstWork = [&](const EvaluatedOption& option, const ChainOffer& refill) {
			return option.score - option.belowMinimumBonus - static_cast<float>(option.boundGoodsBonus) +
				   tuning.calculateRefillAgainstWork(missingOf(refill));
		};
		for (EvaluatedOption& option : options) {
			const ChainOffer* refill = refillOf(option);
			if (refill == nullptr || option.status != OptionStatus::Available || option.tier <= m_rungs.committedWork) {
				continue;
			}
			const bool bringsIn = (refill->carriesIn || chainMatches(*refill, task)) &&
								  containerBoundFor(task, refill->goal.item) == refill->destination.entity();
			if (bringsIn) {
				option.tier = m_rungs.committedWork;
			} else if (againstWork(option, *refill) > *best && mayGoUp(*refill)) {
				worthIt.push_back(refill->destination.entity());
			}
		}
		for (EvaluatedOption& option : options) {
			const ChainOffer* refill = worthIt.empty() ? nullptr : refillOf(option);
			if (refill != nullptr && option.status == OptionStatus::Available && option.tier > m_rungs.committedWork &&
				std::ranges::find(worthIt, refill->destination.entity()) != worthIt.end() && mayGoUp(*refill)) {
				option.tier = m_rungs.committedWork;
			}
		}

		// One he has no room for goes up with the carry-in that makes room, unless one he has room for goes before it. That carry-in he
		// walks to its end, though the refill looks dearer on the way: turned back, he would only set out again.
		const auto makesRoomFor = [&](const EvaluatedOption& option, uint32_t item) {
			if (option.status != OptionStatus::Available || option.chainOffer >= chainOffers.size()) {
				return false;
			}
			const ChainOffer& offer = chainOffers[option.chainOffer];
			const uint32_t	  goods = offer.goal.item;
			const auto		  bound = boundForStorage(task, goods);
			// All of it goes in there, or he may have as little room after. Goods don't go back where they were pulled from, and
			// what is left of a site or a craft is brought in only once there is no work.
			return offer.carriesIn && loadGoesTo(offer) != kInvalidEntity && std::ranges::find(fetched, goods) == fetched.end() &&
				   bound.has_value() && bound->pulledFrom != offer.destination.entity() &&
				   offer.goal.quantity >= sharedQuantity(*world, decision.inventory, m_registry.getDefName(goods)) &&
				   liftOnceDelivered(decision, goods, item) > 0;
		};
		bool isMakingRoom = false;
		for (EvaluatedOption& option : options) {
			if (option.status == OptionStatus::Available && option.chainOffer < chainOffers.size() && chainOffers[option.chainOffer].goal.makesRoom) {
				option.tier = m_rungs.committedWork;
				isMakingRoom = true;
			}
		}
		if (goesBeforeCarryIn && !isMakingRoom) {
			return;
		}
		const EvaluatedOption* first = nullptr;
		for (const EvaluatedOption& option : options) {
			if (refillOf(option) != nullptr && option.status == OptionStatus::Available && option.tier == m_rungs.committedWork &&
				(first == nullptr || EvaluatedOption::higherPriority(option, *first))) {
				first = &option;
			}
		}
		struct Waiting {
			EvaluatedOption* refill = nullptr;
			EvaluatedOption* carryIn = nullptr; // the best that makes room
			float			 most = 0.0F;
		};
		std::vector<Waiting> waiting;
		for (EvaluatedOption& option : options) {
			AwaitingRoom* awaiting = awaitingRoomOf(option);
			if (awaiting == nullptr || option.status != OptionStatus::NoRoom || !chainOffers[option.chainOffer].goal.refills ||
				option.tier <= m_rungs.committedWork || !mayGoUp(chainOffers[option.chainOffer])) {
				continue;
			}
			const ChainOffer& refill = chainOffers[option.chainOffer];
			Waiting			  each{.refill = &option};
			for (EvaluatedOption& carryIn : options) {
				if ((each.carryIn == nullptr || EvaluatedOption::higherPriority(carryIn, *each.carryIn)) && makesRoomFor(carryIn, refill.goal.item)) {
					each.carryIn = &carryIn;
				}
			}
			each.most = awaiting->found.has_value() ? option.score : mostWithRoom(decision, *awaiting, option);
			const float mostAgainstWork =
				each.most - tuning.calculateBelowMinimumBonus(refill.missingShare) + tuning.calculateRefillAgainstWork(missingOf(refill));
			if (each.carryIn != nullptr && (isMakingRoom || mostAgainstWork > *best)) {
				waiting.push_back(each);
			}
		}
		std::ranges::sort(waiting, [](const Waiting& a, const Waiting& b) {
			return a.most != b.most ? a.most > b.most : a.refill->tiebreakId < b.refill->tiebreakId;
		});
		const Waiting* next = nullptr;
		for (const Waiting& each : waiting) {
			if (next != nullptr && each.most <= next->refill->score) {
				break;
			}
			EvaluatedOption& option = *each.refill;
			AwaitingRoom&	 awaiting = *awaitingRoomOf(option);
			if (!awaiting.found.has_value()) {
				findSourceOf(decision, awaiting, option);
			}
			// The walk in is part of the trip he leaves his work for.
			const float walkIn = tuning.calculateDistanceFactor(option.distanceToTarget) -
								 tuning.calculateDistanceFactor(option.distanceToTarget + each.carryIn->distanceToTarget);
			if (!isMakingRoom && againstWork(option, chainOffers[option.chainOffer]) - walkIn <= *best) {
				continue;
			}
			EvaluatedOption up = option;
			up.tier = m_rungs.committedWork;
			up.score -= walkIn;
			if ((first == nullptr || EvaluatedOption::higherPriority(up, *first)) &&
				(next == nullptr || EvaluatedOption::higherPriority(option, *next->refill)) &&
				workOnceDelivered(decision, option, chainOffers[each.carryIn->chainOffer].goal.item).has_value()) {
				next = &each;
			}
		}
		if (next == nullptr) {
			return;
		}
		next->refill->tier = m_rungs.committedWork;
		if (!isMakingRoom) {
			next->carryIn->tier = m_rungs.committedWork;
			chainOffers[next->carryIn->chainOffer].goal.makesRoom = true;
		}
	}

	bool AIDecisionSystem::needsFreeHands(EntityID entity, const EvaluatedOption& option) {
		auto*			  actions = world->tryGetSystem<ActionSystem>();
		const ChainOffer& offer = chainOffers[option.chainOffer];
		return offer.searches() ||
			   (actions != nullptr &&
				actions->firstActionNeedsHands(
					entity, {.chain = offer.chain, .target = offer.target, .source = offer.source, .destination = offer.destination, .goal = offer.goal}
				));
	}

	void AIDecisionSystem::abandonLoad(Task& task, EntityID keptFor, uint32_t item) {
		for (std::size_t at = 0; at < task.load.size();) {
			const SuspendedWork& record = task.load[at];
			if (keptFor != kInvalidEntity && record.itemDefNameId != item && goesTo(record, keptFor)) {
				++at;
				continue;
			}
			m_claims.retire(record.instanceId);
			task.abandonRecord(record.itemDefNameId);
		}
	}

	void AIDecisionSystem::suspendGoods(EntityID entity, Task& task, const Inventory& inventory) {
		if (auto record = suspendableWork(task, sharedQuantity(*world, inventory, m_registry.getDefName(chainItem(task))))) {
			task.load.push_back(std::move(*record));
			m_claims.suspend(entity, task);
		}
	}

	EntityID AIDecisionSystem::loadGoesTo(const ChainOffer& offer) {
		return offer.goal.stocks && offer.gatheringLeg.has_value() ? offer.destination.entity() : kInvalidEntity;
	}

	bool AIDecisionSystem::goodsRideAlong(const EvaluatedOption& selected, const Task& task) const {
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		const EntityID	  into = loadGoesTo(offer);
		return into != kInvalidEntity && task.chain.goal.stocks && taskCargo(task) > 0 && offer.goal.item != chainItem(task) &&
			   deliveryDestination(task) == static_cast<uint64_t>(into);
	}

	void AIDecisionSystem::handleChainInterruption(
		EntityID		entity,
		Task&			task,
		Inventory&		  inventory,
		world::WorldPoint position,
		const EvaluatedOption& selected
	) {
		// The goods a work chain carries for its root.
		const uint32_t	   itemId = chainItem(task);
		const std::string& item = m_registry.getDefName(itemId);

		// A need or an order interrupting work whose goods the colonist keeps leaves it as its suspended
		// record, so the goods stay committed to where they were going. Called on every path that keeps
		// them; a drop keeps none, and the pile it leaves is an ordinary source with no claims.
		const auto keepGoods = [&]() {
			const bool keeps = keepsSuspendedWork(chainOffers[selected.chainOffer]);
			if (!keeps) {
				return;
			}
			// What the interrupted task was keeping (an order's chain carrying goods of its own) ends here, its cargo
			// abandoned: only the goods of the work last put down are kept, with the rest of their load.
			if (sharedQuantity(*world, inventory, item) > 0) {
				abandonLoad(task, task.chain.goal.stocks ? task.chain.destination.entity() : kInvalidEntity, itemId);
			}
			suspendGoods(entity, task, inventory);
		};

		// A carry-in delivers what the colonist holds, so it needs no free hands: the goods ride along to it.
		const bool carriesIn = chainOffers[selected.chainOffer].carriesIn;
		if (carriesIn || !needsFreeHands(entity, selected)) {
			keepGoods();
			return;
		}

		// New task needs hands - must handle carried item
		const auto entityId = static_cast<unsigned long long>(entity);

		// His own tools leave his hands before the goods do. With the belt and the pack full, a stack he hauls in the pack is
		// set down to seat one; with none there he keeps hold of it.
		const auto hisTool = [&](const ItemStack& held) {
			const auto* definition = m_registry.getDefinition(held.defName);
			return definition != nullptr && definition->category == assets::ItemCategory::Tool &&
				   !itemIsTwoHand(m_registry, held.defName) && ownerOf(*world, held.uniqueItem) == entity;
		};
		const auto setDownCargoStack = [&] {
			const uint32_t cargo = taskCargo(task);
			const auto stack = std::ranges::find_if(inventory.items, [&](const ItemStack& each) {
				return each.defName == item && mayTake(*world, kInvalidEntity, each.uniqueItem) &&
					   (each.quantity <= cargo || !carriedAsOwn(m_registry.getDefinitionById(itemId)));
			});
			if (cargo == 0 || stack == inventory.items.end()) {
				return false;
			}
			const uint32_t quantity = stack->quantity;
			LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, set down %u x %s to keep his own tool", entityId, quantity, item.c_str());
			Goods setDown = inventory.takeFromSlot(static_cast<size_t>(stack - inventory.items.begin()), quantity);
			setDown.boundFor = containerBoundFor(task, itemId);
			ecs::storeOrDrop(*world, std::move(setDown), position, onDropResource, [this](EntityID container) { storageContainerChanged(container); });
			cargoGone(task, itemId, std::min(quantity, cargo));
			return true;
		};
		for (std::optional<ItemStack>* hand : {&inventory.rightHand, &inventory.leftHand}) {
			while (hand->has_value() && hisTool(**hand)) {
				if (inventory.beltHasFreeSlot()) {
					[[maybe_unused]] const Goods left = inventory.stowToBelt(liftFrom(*hand, 1));
					assert(left.empty());
				} else if (!inventory.stowToBackpack(*hand) && !setDownCargoStack()) {
					break;
				}
			}
		}
		const auto handWithGoods = [&]() -> std::optional<ItemStack>* {
			for (std::optional<ItemStack>* hand : {&inventory.rightHand, &inventory.leftHand}) {
				if (hand->has_value() && (*hand)->defName == item && !hisTool(**hand)) {
					return hand;
				}
			}
			return nullptr;
		};

		// The goods may be in hands
		if (task.chain.active() && !item.empty()) {
			// Verify item is actually in hands before operating
			if (handWithGoods() == nullptr) {
				keepGoods(); // goods in the pack ride along
				return;
			}

			const auto* assetDef = m_registry.getDefinitionById(itemId);
			uint8_t		handsRequired = (assetDef != nullptr) ? assetDef->handsRequired : 1;

			if (handsRequired == 1) {
				// 1-handed item, one unit per hand: for each unit try the belt (quick-draw slot) first,
				// then the backpack. A belt stow moves it from the hand to the belt. A tool the task
				// carries for a root skips the belt: carried goods are counted in the hands and the pack
				// (availableQuantity), so there it would be lost to its record and pass for his own. A tool beyond
				// the task's cargo is equipment and takes the belt.
				const bool	   tool = assetDef != nullptr && assetDef->category == assets::ItemCategory::Tool;
				const uint32_t cargo = taskCargo(task);
				for (std::optional<ItemStack>* hand : {&inventory.rightHand, &inventory.leftHand}) {
					while (hand->has_value() && (*hand)->defName == item && !hisTool(**hand)) {
						const bool cargoTool = tool && sharedQuantity(*world, inventory, item) <= cargo;
						if (!cargoTool && inventory.beltHasFreeSlot()) {
							[[maybe_unused]] const Goods left = inventory.stowToBelt(liftFrom(*hand, 1));
							assert(left.empty());
							LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, stowed %s to belt", entityId, item.c_str());
						} else if (inventory.stowToBackpack(*hand)) {
							LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, stowed %s to backpack", entityId, item.c_str());
						} else {
							break;
						}
					}
				}
				if (handWithGoods() == nullptr) {
					keepGoods();
					return;
				}
				// Belt and backpack full - fall through to drop what is left in hand
				LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, dropping %s (belt and backpack full)", entityId, item.c_str());
			} else {
				LOG_INFO(Engine, "[AI] Entity %llu: chain interrupted, dropping %s (2-handed)", entityId, item.c_str());
			}

			// Both hands are emptied before either is settled: a garment may go back in one.
			std::vector<Goods> lifted;
			while (std::optional<ItemStack>* hand = handWithGoods()) {
				lifted.push_back(handsRequired == 1 ? liftFrom(*hand, (*hand)->quantity) : inventory.putDown(item));
			}
			bool		   stayed = false;
			const EntityID boundFor = containerBoundFor(task, itemId);
			for (Goods& goods : lifted) {
				goods.boundFor = boundFor;
				const uint32_t quantity = goods.quantity();
				// His own is no cargo.
				const bool	   own = anyOwned(*world, goods);
				const uint32_t before = sharedQuantity(*world, inventory, item);
				ecs::storeOrDropHeld(*world, entity, std::move(goods), position, onDropResource, [this](EntityID container) {
					storageContainerChanged(container);
				});
				const uint32_t kept = sharedQuantity(*world, inventory, item) - before;
				stayed = stayed || kept > 0;
				if (quantity > kept) {
					// Units of an item are alike, so what went to the ground counts as the task's cargo first, up to
					// the cargo its claims carry and no further: the claims shrink by that much, so the task's end
					// does not note those units as abandoned and set down as many again from what was his own, and
					// what the task has still to lift stays claimed.
					cargoGone(task, itemId, own ? 0U : std::min(quantity - kept, taskCargo(task)));
				}
			}
			if (stayed) {
				keepGoods();
			}
		}
	}

	void AIDecisionSystem::setDownAbandonedCargo(EntityID entity, Task& task, Inventory& inventory) {
		if (task.abandoned.empty()) {
			return;
		}
		// With nowhere to set goods down the notes stay on the task.
		const auto* standing = world->getComponent<Location>(entity);
		if (standing == nullptr) {
			return;
		}
		const world::WorldPoint position = standing->point;
		// The tools come off the list before any is set down: setting goods down calls out, and nothing it does may touch
		// the list being walked.
		std::vector<AbandonedCargo> tools;
		for (AbandonedCargo& cargo : task.abandoned) {
			// Only the abandoned count goes: what his claims still carry stays, and so does what was his before.
			cargo.quantity = std::min(cargo.quantity, heldBeyondClaims(task, inventory, cargo.itemDefNameId));
			if (setDownWhenAbandoned(m_registry.getDefinitionById(cargo.itemDefNameId))) {
				tools.push_back(cargo);
			}
		}
		// Food stays his, as provisions; a material's note waits for his next decision (setDownUnwantedGoods).
		std::erase_if(task.abandoned, [this](const AbandonedCargo& cargo) {
			return cargo.quantity == 0 || carriedAsOwn(m_registry.getDefinitionById(cargo.itemDefNameId));
		});
		for (const AbandonedCargo& cargo : tools) {
			putAway(entity, inventory, cargo.itemDefNameId, cargo.quantity, position, "whose delivery ended", cargo.bound.boundFor);
		}
	}

	uint32_t AIDecisionSystem::heldBeyondClaims(const Task& task, const Inventory& inventory, uint32_t item) const {
		const bool	   chainTook = task.chain.active() && (task.chain.entryKind != ChainEntryKind::Work || task.chain.carriesOff) &&
								   task.chain.takenItem == item;
		const uint32_t kept = cargoClaimed(task, item) + (chainTook ? task.chain.takenQuantity : 0U);
		const uint32_t held = sharedQuantity(*world, inventory, m_registry.getDefName(item));
		return held - std::min(held, kept);
	}

	bool AIDecisionSystem::putAway(
		EntityID entity, Inventory& inventory, uint32_t item, uint32_t quantity, world::WorldPoint position, const char* why, EntityID boundFor
	) {
		const std::string& name = m_registry.getDefName(item);
		Goods			   goods = removeShared(*world, inventory, name, quantity);
		goods.boundFor = boundFor;
		const uint32_t	   setDown = goods.quantity();
		if (setDown == 0) {
			return false;
		}
		ecs::storeOrDrop(*world, std::move(goods), position, onDropResource, [this](EntityID container) { storageContainerChanged(container); });
		LOG_INFO(Engine, "[AI] Entity %llu: set down %u x %s %s", static_cast<unsigned long long>(entity), setDown, name.c_str(), why);
		return true;
	}

	bool AIDecisionSystem::setDownUnwantedGoods(
		EntityID entity, Task& task, Inventory& inventory, world::WorldPoint position, const DecisionTrace& trace
	) {
		if (task.abandoned.empty() || !onDropResource) {
			return false;
		}
		std::vector<AbandonedCargo> unwanted;
		std::erase_if(task.abandoned, [&](const AbandonedCargo& cargo) {
			const bool wanted = isCarriedIn(trace, cargo.itemDefNameId);
			if (!wanted) {
				unwanted.push_back(cargo);
			}
			return !wanted;
		});
		bool any = false;
		for (const AbandonedCargo& cargo : unwanted) {
			const uint32_t item = cargo.itemDefNameId;
			// All he holds of it that is nobody's own: one shared unit is as good as another.
			any = putAway(entity, inventory, item, heldBeyondClaims(task, inventory, item), position, "that nothing takes any more", cargo.bound.boundFor) || any;
		}
		return any;
	}

	bool AIDecisionSystem::isCarriedIn(const DecisionTrace& trace, uint32_t item) const {
		return std::ranges::any_of(trace.options, [this, item](const EvaluatedOption& option) {
			return carriesIn(option, item) && (option.status == OptionStatus::Available || option.status == OptionStatus::Selected);
		});
	}

	bool AIDecisionSystem::isToolFor(EntityID entity, const Inventory& inventory, const EvaluatedOption& selected, EntityID item) const {
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		if (!holdsItem(inventory, item) || ownerOf(*world, item) != entity || assets::toolStepOf(*library, offer.chain) == nullptr) {
			return false;
		}
		const std::string& toolType = toolToCut(m_registry.getDefinitionById(offer.source.defNameId));
		const auto		   serves = [&](const std::string& defName) {
			return !toolType.empty() && !itemIsTwoHand(m_registry, defName) && m_registry.getToolType(m_registry.getDefNameId(defName)) == toolType;
		};
		return serves(world->getComponent<UniqueItem>(item)->defName) && forEachHeldStack(inventory, [&](const ItemStack& stack) {
			return stack.uniqueItem == item || ownerOf(*world, stack.uniqueItem) != entity || !serves(stack.defName);
		});
	}

	void AIDecisionSystem::setDownWhatIsNotHisToKeep(EntityID entity, Task& task, Inventory& inventory) {
		const bool givenOnTheWay = ownerOf(*world, task.abandonedThing) == entity && task.abandonedThingOwner != entity;
		if (!holdsItem(inventory, task.abandonedThing) || givenOnTheWay || isInClothesSteps(*world, entity, task.abandonedThing)) {
			task.abandonedThing = kInvalidEntity;
		}
		if (const auto* action = world->getComponent<Action>(entity); action != nullptr && action->isActive()) {
			return;
		}
		// What he is carrying off for a region goes down where it is bound.
		const EntityID		  settingAside = task.chain.carriesOff ? task.chain.takenUniqueItem : kInvalidEntity;
		std::vector<EntityID> toSetDown;
		const auto			  mayKeep = [&](EntityID item) {
			   return item == kInvalidEntity || (item != task.abandonedThing && mayTake(*world, entity, item));
		};
		// Those in a pack he laid by and hasn't put back on go down beside it.
		struct Resting {
			EntityID		  item = kInvalidEntity;
			EntityID		  pack = kInvalidEntity;
			world::WorldPoint at;
		};
		std::vector<Resting> inPack;
		world->visitEach<LaidByPack>([&](EntityID pack, const LaidByPack& laidBy) {
			const auto isAnothers = [&](const ItemStack& stack) { return !mayTake(*world, entity, stack.uniqueItem); };
			if (laidBy.colonist != entity || std::ranges::none_of(laidBy.goods.items, isAnothers)) {
				return true;
			}
			const std::optional<ItemWhere> where = findItem(*world, pack);
			const auto*					   at = where.has_value() ? world->getComponent<Location>(where->holder) : nullptr;
			for (const ItemStack& stack : laidBy.goods.items) {
				if (at != nullptr && isAnothers(stack)) {
					inPack.push_back({.item = stack.uniqueItem, .pack = pack, .at = at->point});
				}
			}
			return true;
		});
		const auto			  note = [&](const std::optional<ItemStack>& slot) {
			   if (slot.has_value() && slot->uniqueItem != settingAside && !mayKeep(slot->uniqueItem) &&
				   std::ranges::find(toSetDown, slot->uniqueItem) == toSetDown.end()) {
				   toSetDown.push_back(slot->uniqueItem);
			   }
		};
		note(inventory.leftHand);
		note(inventory.rightHand);
		note(inventory.belt[0]);
		note(inventory.belt[1]);
		for (const ItemStack& stack : inventory.items) {
			if (stack.uniqueItem != settingAside && !mayKeep(stack.uniqueItem)) {
				toSetDown.push_back(stack.uniqueItem);
			}
		}
		for (const Resting& each : inPack) {
			toSetDown.push_back(each.item);
		}
		const auto* standing = !toSetDown.empty() && onDropResource ? world->getComponent<Location>(entity) : nullptr;
		if (standing == nullptr) {
			return;
		}
		const world::WorldPoint position = standing->point;
		bool					haulEnded = false;
		for (const EntityID item : toSetDown) {
			const uint32_t itemId = m_registry.getDefNameId(world->getComponent<UniqueItem>(item)->defName);
			LOG_INFO(
				Engine, "[AI] Entity %llu: set down item %llu, not his to keep", static_cast<unsigned long long>(entity),
				static_cast<unsigned long long>(item)
			);
			const auto resting = std::ranges::find(inPack, item, &Resting::item);
			const world::WorldPoint at = resting != inPack.end() ? resting->at : position;
			onDropResource(takeItem(resting != inPack.end() ? world->getComponent<LaidByPack>(resting->pack)->goods : inventory, item), at, at);
			haulEnded = ownedThingGone(*world, task, inventory, item, itemId) || haulEnded;
		}
		// With none of its goods left there is nothing to deliver.
		if (haulEnded) {
			dropRoute(task);
			if (auto* navPath = world->getComponent<NavPath>(entity)) {
				navPath->valid = false;
			}
			task.clear();
		}
		task.abandonedThing = kInvalidEntity;
	}

	void AIDecisionSystem::setDownCarriedPackage(EntityID entity, Inventory& inventory, world::WorldPoint position, const EvaluatedOption& selected) {
		if (!inventory.carryingPackagedEntity.has_value()) {
			return;
		}
		// The placement of the thing he carries keeps it.
		const uint64_t carried = *inventory.carryingPackagedEntity;
		if (chainOffers[selected.chainOffer].target.entity() == static_cast<EntityID>(carried)) {
			return;
		}
		// A need met with full hands keeps it, and the placement resumes after. Sleep does until he lies down
		// (ActionSystem::setDownForSleep).
		const bool servesNeed = chainOffers[selected.chainOffer].needs != 0;
		if (servesNeed && !needsFreeHands(entity, selected)) {
			return;
		}
		// Set down as the packaged item it is, where he stands or on the nearest valid ground off a site:
		// the placement, once offered again, picks it up from there.
		setDownPackage(*world, inventory, position, onSetDownSpot);
	}

	void AIDecisionSystem::putDownUnwantedArmful(Inventory& inventory, world::WorldPoint position, const DecisionTrace& trace) {
		if (!holdsArmful(inventory)) {
			return;
		}
		// An armful fills the carry, so every haul and cut would read no room: one that no root he knows
		// wants is put down where he stands, a pile any colonist can haul once a root wants it. A carry-in he
		// believes he cannot reach is not offered, so it wants nothing of him.
		if (!isCarriedIn(trace, m_registry.getDefNameId(inventory.leftHand->defName))) {
			putDownArmful(inventory, position);
		}
	}

	bool AIDecisionSystem::holdsArmful(const Inventory& inventory) const {
		return !inventory.carryingPackagedEntity.has_value() && inventory.leftHand.has_value() &&
			   ecs::itemIsTwoHand(m_registry, inventory.leftHand->defName);
	}

	uint32_t AIDecisionSystem::putDownArmful(Inventory& inventory, world::WorldPoint position, EntityID boundFor) {
		// Put down only when it can land: with no drop callback the goods would leave the world.
		if (!onDropResource) {
			return 0;
		}
		Goods dropped = inventory.putDown(std::string(inventory.leftHand->defName));
		dropped.boundFor = boundFor;
		const uint32_t shared = anyOwned(*world, dropped) ? 0U : dropped.quantity();
		LOG_DEBUG(Engine, "[AI] Put down %u x %s", dropped.quantity(), dropped.defName().c_str());
		onDropResource(std::move(dropped), position, position);
		return shared;
	}

	void AIDecisionSystem::putDownArmfulFor(
		EntityID entity, const EvaluatedOption& selected, Task& task, Inventory& inventory, world::WorldPoint position,
		const DecisionTrace& trace
	) {
		const ChainOffer& offer = chainOffers[selected.chainOffer];
		if (!holdsArmful(inventory)) {
			return;
		}
		const uint32_t item = m_registry.getDefNameId(inventory.leftHand->defName);
		const EntityID boundFor = containerBoundFor(task, item);
		if (offer.kind == ChainEntryKind::Need && selected.critical && !offer.searches()) {
			if (!onDropResource || !needsFreeHands(entity, selected)) {
				return;
			}
			if (const SuspendedWork* record = task.recordOf(item)) {
				m_claims.retire(record->instanceId);
				task.discardRecord(item);
			}
			Goods armful = inventory.putDown(std::string(inventory.leftHand->defName));
			armful.boundFor = boundFor;
			const uint32_t shared = anyOwned(*world, armful) ? 0U : armful.quantity();
			ecs::storeOrDropHeld(*world, entity, std::move(armful), position, onDropResource, [this](EntityID container) {
				storageContainerChanged(container);
			});
			carryAbandonedOn(task, item, shared);
			return;
		}
		if (offer.kind != ChainEntryKind::Work && !offer.searches()) {
			return;
		}
		// Goods fetched or cut toward a goal are carried in with what he holds of them. An armful for storage that something still
		// takes goes along while he brings other goods in, whichever goes first and wherever each goes.
		const bool moves = !offer.searches() && offer.goal.item == item && !offer.leavesGoods && workChains[offer.work.index].bringsGoods;
		const bool goesAlong = loadGoesTo(offer) != kInvalidEntity && boundForStorage(task, item).has_value() && isCarriedIn(trace, item);
		if (!moves && !goesAlong) {
			carryAbandonedOn(task, item, putDownArmful(inventory, position, boundFor));
		}
	}

	bool AIDecisionSystem::setDownForbiddenGoods(EntityID entity, const Task& task, Inventory& inventory, world::WorldPoint position) {
		const auto* priorities = world->getComponent<WorkPriorities>(entity);
		if (priorities == nullptr || priorities->settings.empty() || inventory.carryingPackagedEntity.has_value() || !onDropResource ||
			!isColonyMember(*world, entity)) {
			return false;
		}
		std::vector<std::string> forbidden;
		const auto				 consider = [&](const ItemStack& stack) {
			const uint32_t item = m_registry.getDefNameId(stack.defName);
			if (item != 0 && std::ranges::find(forbidden, stack.defName) == forbidden.end() && !carriedAsOwn(m_registry.getDefinitionById(item)) &&
				!mayCarry(*priorities, item)) {
				forbidden.push_back(stack.defName);
			}
		};
		for (const std::optional<ItemStack>& hand : {inventory.leftHand, inventory.rightHand}) {
			if (hand.has_value()) {
				consider(*hand);
			}
		}
		for (const ItemStack& stack : inventory.items) {
			consider(stack);
		}
		bool any = false;
		for (const std::string& name : forbidden) {
			const uint32_t item = m_registry.getDefNameId(name);
			const EntityID boundFor = containerBoundFor(task, item);
			any = putAway(entity, inventory, item, heldBeyondClaims(task, inventory, item), position, "he may not carry", boundFor) || any;
		}
		return any;
	}

	void AIDecisionSystem::storageContainerChanged(EntityID container) {
		m_storageContainerRooms.refresh(*world, m_registry, container);
		if (const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(container)) {
			m_needs.refresh(*world, root->id);
		}
	}

	AIDecisionSystem::OrderRefusal AIDecisionSystem::enterControl(EntityID entity) {
		// The player cannot take over a colonist in an episode until it ends.
		if (world->hasComponent<LowMoodEpisode>(entity)) {
			return OrderRefusal::InEpisode;
		}
		if (world->getComponent<PlayerControlled>(entity) == nullptr) {
			world->addComponent<PlayerControlled>(entity);
		}
		// Direct control wins over an order, as over any task: the player drives him now.
		dropOrder(entity, "the player took direct control");
		letGoOfHeldJob(entity);
		// Abandon the current task and his load. Their claims go with them, so the work
		// returns to the pool at once; the cargo they carried is settled like any abandoned cargo.
		if (auto* task = world->getComponent<Task>(entity)) {
			m_claims.retire(task->instanceId);
			abandonLoad(*task);
			dropRoute(*task);
			task->clear();
			task->restartDecisionTimer();
			task->decideAtInterval = false;
		}
		if (auto* memory = world->getComponent<Memory>(entity)) {
			memory->lastPlaces.stopIdling();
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
		return OrderRefusal::None;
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
			task->restartDecisionTimer();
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

	std::optional<world::WorldPoint> AIDecisionSystem::issuePlayerMoveOrder(EntityID entity, world::WorldPoint worldGoal) {
		auto* location = world->getComponent<Location>(entity);
		auto* task = world->getComponent<Task>(entity);
		auto* movementTarget = world->getComponent<MovementTarget>(entity);
		if (location == nullptr || task == nullptr || movementTarget == nullptr) {
			return std::nullopt;
		}

		// Snap an unwalkable click (water, inside a wall, off the sim area) to the nearest pathable
		// point so a near-miss click still walks the colonist as close as it can get. With no
		// NavigationSystem (headless), take the raw goal -- there's no mesh to judge it against.
		float radius = 0.3F;
		if (const auto* agentRadius = world->getComponent<AgentRadius>(entity)) {
			radius = agentRadius->radiusMeters;
		}
		world::WorldPoint goal = worldGoal;
		if (m_navSystem != nullptr && !m_navSystem->isValidPosition(goal)) {
			const auto snapped = m_navSystem->nearestPathablePoint(goal, radius);
			if (!snapped.has_value()) {
				return std::nullopt;  // nothing reachable near the click; leave the colonist be
			}
			goal = *snapped;
		}

		// Express the walk as an ordinary Moving task so the existing repath-on-discovery and
		// arrival hand-off carry it. With no chain ActionSystem does nothing on arrival: the
		// colonist just stands at the destination. Leave movementTarget.speed alone (spawn-owned).
		dropRoute(*task);
		task->clear();
		task->state = TaskState::Moving;
		task->navState = NavState::Traveling;
		task->targetPosition = goal;
		task->restartDecisionTimer();
		movementTarget->target = task->targetPosition;
		movementTarget->active = true;

		if (const Memory* memory = world->getComponent<Memory>(entity)) {
			// The answer is applied by update() ahead of the control gate, like any AI route. No known
			// way shows "can't get there" and waits for the player to re-click (the control gate skips
			// re-eval); a start in ground on its way waits and asks again once it lands.
			requestRoute(entity, *task, location->point, *memory, *movementTarget, false);
		}
		return goal;
	}

} // namespace ecs
