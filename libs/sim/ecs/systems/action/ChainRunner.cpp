// The chain runner: a Task runs its chain's steps in order on the Task, Action, and routing machinery.
// Every `do` step starts its action from its entry through one path (startChainAction, with its builders in
// ChainRunnerActions.cpp). See /docs/technical/queries-and-chains.md (Chains, The runner, Requirements on the chain
// runner).

#include "../ActionSystem.h"
#include "../MarkSystem.h"

#include "../../ClothesChange.h"
#include "../../ColonyMembership.h"
#include "../../EntityPosition.h"
#include "../../FoodServices.h"
#include "../../GoalTaskRegistry.h"
#include "../../InventoryMass.h"
#include "../../MoverNames.h"
#include "../../Ownership.h"
#include "../../SetDown.h"
#include "../../StoreOrDrop.h"
#include "../../UniqueItems.h"
#include "../../WhereItGoes.h"
#include "../../WorkServices.h"
#include "../../WorkingStation.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/AgentRadius.h"
#include "../../components/DecisionTrace.h"
#include "../../components/Inventory.h"
#include "../../components/LaidByPack.h"
#include "../../components/Location.h"
#include "../../components/LowMood.h"
#include "../../components/Memory.h"
#include "../../components/Mood.h"
#include "../../components/Movement.h"
#include "../../components/NavPath.h"
#include "../../components/Needs.h"
#include "../../components/Packaged.h"
#include "../../components/ResourceStack.h"
#include "../../components/SourceReachMemo.h"
#include "../../components/StorageConfiguration.h"
#include "../../components/Task.h"
#include "../../components/Thoughts.h"
#include "../../components/Traits.h"
#include "../../components/Transform.h"
#include "../../components/WorkQueue.h"
#include "../AIDecisionSystem.h"
#include "../ChainClaims.h"
#include "../ColonyStock.h"
#include "../DeliveryStands.h"
#include "../MovementSystem.h"
#include "../NavigationSystem.h"
#include "../PlacedItemSystem.h"
#include "../ThoughtSystem.h"
#include "../TimeSystem.h"
#include "../ToolSearch.h"
#include "../VisionSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/MemoryConfig.h>
#include <assets/PriorityConfig.h>
#include <queries/Facts.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <limits>
#include <optional>
#include <utility>
#include <variant>

namespace ecs {

	namespace {

		[[nodiscard]] uint8_t bit(assets::ClaimKind kind) {
			return static_cast<uint8_t>(1U << static_cast<unsigned>(kind));
		}

		[[nodiscard]] bool names(uint8_t bits, assets::EndEvent event) {
			return (bits & (1U << static_cast<unsigned>(event))) != 0;
		}

		[[nodiscard]] const ChainTarget& optionTarget(const Task& task, assets::StepTarget which) {
			switch (which) {
				case assets::StepTarget::Source:
					return task.chain.source;
				case assets::StepTarget::Destination:
					return task.chain.destination;
				case assets::StepTarget::Target:
					break;
			}
			return task.chain.target;
		}

		/// The claim `target` takes as a use, or as `quantity` units of its item from a pile or storage container, in its own key
		/// space; none for a target with nothing to claim (ChainTarget::claimedTarget) or one a query named a goal claim on.
		[[nodiscard]] std::optional<Claim> claimOn(const ChainTarget& target, bool sourceQuantity, uint32_t quantity) {
			const std::optional<ClaimTarget> on = target.claimedTarget();
			if (!on.has_value()) {
				return std::nullopt;
			}
			const auto claimed = [&](const auto& thing) -> std::optional<Claim> {
				return sourceQuantity ? Claim::sourceQuantity(thing, target.item, quantity) : Claim::use(thing);
			};
			return on->match(
				[&](const PlaceKey& place) { return claimed(place); },
				[&](EntityID entity) { return claimed(entity); },
				[](const GoalId&) -> std::optional<Claim> { return std::nullopt; },
				[](const AnimalKey& animal) -> std::optional<Claim> { return Claim::use(animal); },
				[](const fields::StripKey& strip) -> std::optional<Claim> { return Claim::use(strip); }
			);
		}

		[[nodiscard]] bool performsWork(const ActionValues& values) {
			return values.bound == ActionBound::Work;
		}

		/// An action starts at `at`: a sleep, a meal, or a step of the work table's work is where he last did it. A need's row
		/// in the table (recreation) is no work.
		void noteLastPlaces(LastPlaces& last, const ChainProgress& chain, const ActionValues& values, world::WorldPoint at) {
			if (values.asleep) {
				last.note(assets::CandidateSource::PlaceSlept, at);
			}
			const bool eats = std::ranges::any_of(values.effects, [](const auto& effect) {
				const auto* consumes = std::get_if<ConsumeRow>(&effect);
				return consumes != nullptr && consumes->capability == assets::CapabilityType::Edible;
			});
			if (eats) {
				last.note(assets::CandidateSource::PlaceAte, at);
			}
			if (chain.row.valid() && chain.entryKind != ChainEntryKind::Need) {
				last.note(assets::CandidateSource::PlaceWorked, at);
			}
		}

		/// How often a burst's walk is looked at, and how much nearer a minute's walking must bring him to the colonist he
		/// walks after: a colonist standing still is closed on at his full pace (2 m a game minute), one walking off at it
		/// not at all. A wait for someone to see a spell begin is as long.
		constexpr double kBurstWalkCheckSeconds = kSimulationSecondsPerGameMinute;
		constexpr float	 kBurstWalkClosingMeters = 1.0F;

		[[nodiscard]] LowMoodEpisode* burstsEpisodeOf(World& world, EntityID entity, const ChainProgress& progress) {
			auto* episode = progress.entryKind == ChainEntryKind::LowMood ? world.getComponent<LowMoodEpisode>(entity) : nullptr;
			return episode != nullptr && episode->behavior == progress.lowMood && episode->bursts > 0 ? episode : nullptr;
		}

		/// The range a `go` query draws within: its least `<exclude fact="distance" above>` with no condition; none for a
		/// query with no such row.
		[[nodiscard]] std::optional<float> rangeOf(const assets::QueryEntry& query) {
			std::optional<float> range;
			for (const assets::FactRow& row : query.rows) {
				if (row.kind == assets::FactRowKind::Exclude && row.fact.fact == queries::fact::kDistance && row.above.has_value() && row.when.empty()) {
					range = std::min(range.value_or(*row.above), *row.above);
				}
			}
			return range;
		}

	} // namespace

	ChainTarget chainTargetOf(const queries::QueryCandidate& candidate) {
		ChainTarget target;
		target.identity = candidate.identity;
		target.defNameId = candidate.defNameId;
		target.item = candidate.item;
		target.uniqueItem = candidate.uniqueItem;
		target.position = candidate.position;
		target.goal = candidate.goal;
		target.claimKind = candidate.claimKind;
		target.claimTarget = candidate.claimTarget;
		target.claimQuantity = candidate.claimQuantity;
		return target;
	}

	double ActionSystem::clockSeconds() const {
		return world->getSystem<TimeSystem>().simulationSeconds();
	}

	void ActionSystem::markEpisodeAct(EntityID entity, const Task& task) const {
		const ChainProgress& progress = task.chain;
		auto*				 episode = progress.entryKind == ChainEntryKind::LowMood ? world->getComponent<LowMoodEpisode>(entity) : nullptr;
		if (episode == nullptr || episode->behavior != progress.lowMood || (episode->actStartedAt.has_value() && (episode->bursts == 0 || episode->runActed))) {
			return;
		}
		// An action under a `have` starts no clock; under a `<run>` it is the behavior's own.
		if (inFetch(progress)) {
			return;
		}
		if (episode->bursts > 0 && !episode->runActed) {
			episode->runActed = true;
			episode->burstBeganAt = clockSeconds();
		}
		if (episode->actStartedAt.has_value()) {
			return;
		}
		episode->actStartedAt = clockSeconds();
		if (m_onEpisodeAct) {
			m_onEpisodeAct(entity);
		}
	}

	bool ActionSystem::inFetch(const ChainProgress& progress) const {
		for (std::size_t depth = 0; depth + 1 < progress.depth; ++depth) {
			const ChainFrame& frame = progress.frames[depth];
			if (std::holds_alternative<assets::HaveStep>(chainWiring.library->chains[frame.chain.index].steps[frame.step].step)) {
				return true;
			}
		}
		return false;
	}

	void ActionSystem::retireHanded(EntityID entity, const ChainStart& start) const {
		if (start.handed == nullptr || !chainWiring.appendClaims) {
			return;
		}
		Task emptied;
		emptied.instanceId = start.handed->instanceId;
		emptied.claimSeq = start.handed->claimSeq;
		chainWiring.appendClaims(entity, emptied);
	}

	ChainRun ActionSystem::startChain(EntityID entity, const ChainStart& start, foundation::Pcg32& draws) {
		auto* task = world->getComponent<Task>(entity);
		auto* action = world->getComponent<Action>(entity);
		auto* position = world->getComponent<Location>(entity);
		auto* needs = world->getComponent<NeedsComponent>(entity);
		auto* memory = world->getComponent<Memory>(entity);
		auto* inventory = world->getComponent<Inventory>(entity);
		if (task == nullptr || action == nullptr || position == nullptr || needs == nullptr || memory == nullptr || inventory == nullptr) {
			LOG_ERROR(Engine, "[Chain] Entity %llu lacks what a chain runs on; nothing started", static_cast<unsigned long long>(entity));
			retireHanded(entity, start);
			return ChainRun::Failed;
		}
		if (chainWiring.library == nullptr || chainWiring.chains == nullptr || chainWiring.evaluator == nullptr || !start.chain.valid() ||
			start.chain.index >= chainWiring.library->chains.size()) {
			LOG_ERROR(
				Engine,
				"[Chain] Entity %llu: the chain runner is not wired, or the chain named is none of its library's; nothing started",
				static_cast<unsigned long long>(entity)
			);
			retireHanded(entity, start);
			return ChainRun::Failed;
		}
		const ChainActor actor{
			.entity = entity,
			.position = position->point,
			.task = *task,
			.action = *action,
			.needs = *needs,
			.memory = *memory,
			.inventory = *inventory,
			.draws = &draws
		};

		// The action in progress goes with the task it served, and a route still out was asked for that task.
		action->clear();
		if (task->routeTicket != 0) {
			if (auto* nav = world->tryGetSystem<NavigationSystem>()) {
				nav->cancelRoute(task->routeTicket);
			}
			task->routeTicket = 0;
		}
		// The task it replaces leaves its claims behind, from the index too; the cargo they carried is noted first,
		// as clear() would note it.
		task->abandonCargo();
		task->claims.clear();
		fileClaims(actor);
		task->clear();
		task->timeSinceEvaluation = 0.0F;
		task->decideAtInterval = false;
		task->priorityTier = start.tier;
		task->reason = kRunningChainLabel;
		if (start.handed != nullptr) {
			task->instanceId = start.handed->instanceId;
			task->claimSeq = start.handed->claimSeq;
		} else {
			const uint64_t sequence = GoalTaskRegistry::Get().allocateClaimSeq();
			task->instanceId = sequence;
			task->claimSeq = sequence;
		}
		ChainProgress& progress = task->chain;
		progress.frames[0] = {.chain = start.chain, .step = start.step};
		progress.depth = 1;
		progress.target = start.target;
		progress.source = start.source;
		progress.destination = start.destination;
		progress.goal = start.goal;
		progress.entryKind = start.entryKind;
		progress.work = start.work;
		progress.order = start.order;
		progress.lowMood = start.lowMood;
		progress.row = start.row;
		progress.needs = start.needs;
		progress.idleRow = start.idleRow;
		keepLeftTool(actor, start);
		// Bound for sleep from the choice on, the walk to a bed and the laying by of gear included, so his records hold
		// nothing from the decision.
		task->boundForSleep = sleepsAhead(*task);
		// Of the idle rows' chains only a search is started with work suspended: any other abandons it (keepsSuspendedWork).
		for (SuspendedWork& record : task->load) {
			record.letGo = start.idleRow != nullptr;
		}

		// The claims of every step whose target the option already has are taken now, in its own steps and in the chains
		// its unmet `have` steps run; a step whose target a query finds later takes its claims when it is found. The
		// option's target is what the first `go` reached walks to.
		const ChainTarget* given = start.target.resolved() ? &start.target : nullptr;
		const ChainTarget* claimsGiven = given;
		if (!takeKnownClaims(actor, start.chain, start.step, claimsGiven, 0, true)) {
			endChain(actor, "a claim its steps name cannot be taken");
			return ChainRun::Failed;
		}
		return runSteps(actor, given);
	}

	void ActionSystem::keepLeftTool(const ChainActor& actor, const ChainStart& start) const {
		const assets::HaveStep* step = assets::toolStepOf(*chainWiring.library, start.chain);
		if (step == nullptr || haveMet(*world, actor.entity, actor.inventory, start.target, start.source, start.goal, *step)) {
			return;
		}
		// Sent after his own, he leaves these goods for it. With one of them to keep he is given nothing to go for.
		const auto&		   registry = assets::AssetRegistry::Get();
		const std::string& toolType = toolToCut(registry.getDefinitionById(start.source.defNameId));
		const bool		   ownOnly = start.target.resolved() && ownsTool(*world, actor.entity, toolType);
		const uint32_t	   kept = heldToolOf(*world, actor.entity, actor.inventory, registry, toolType, ownOnly);
		carryAbandonedOn(actor.task, kept, 1);
		if (kept != 0 && !ownOnly) {
			setOutForShared(actor, toolType);
		}
	}

	void ActionSystem::setOutForShared(const ChainActor& actor, const std::string& toolType) const {
		ChainProgress& progress = actor.task.chain;
		progress.afterSharedTool = true;
		progress.givenUpOnTools = ownTools(*world, actor.entity, toolType);
	}

	bool ActionSystem::takeKnownClaims(
		const ChainActor&						actor,
		assets::EntryHandle<assets::ChainEntry> chain,
		std::size_t								from,
		const ChainTarget*&						given,
		uint8_t									depth,
		bool									claiming
	) {
		Task&					  task = actor.task;
		const assets::ChainEntry& entry = chainWiring.library->chains[chain.index];
		ChainTarget				  walked;
		for (std::size_t index = from; index < entry.steps.size(); ++index) {
			const assets::ChainStep& step = entry.steps[index];
			if (const auto* go = std::get_if<assets::GoStep>(&step.step)) {
				walked = go->to ? optionTarget(task, *go->to) : given != nullptr ? *given : ChainTarget{};
				given = nullptr;
			} else if (const auto* doStep = std::get_if<assets::DoStep>(&step.step); doStep != nullptr && doStep->claims != 0 && claiming) {
				const ChainTarget& target = doStep->on ? optionTarget(task, *doStep->on) : walked;
				if (target.resolved() && !takeStepClaims(actor, *doStep, target)) {
					return false;
				}
			} else if (const auto* have = std::get_if<assets::HaveStep>(&step.step); have != nullptr && depth + 1 < ChainProgress::kMaxDepth) {
				// A `have` met at selection takes none of its fetch chain's claims.
				if (!haveMet(*world, actor.entity, actor.inventory, task.chain.target, task.chain.source, task.chain.goal, *have) &&
					!takeKnownClaims(actor, have->fetch.handle, 0, given, static_cast<uint8_t>(depth + 1), claiming)) {
					return false;
				}
			} else if (const auto* run = std::get_if<assets::RunStep>(&step.step); run != nullptr && depth + 1 < ChainProgress::kMaxDepth) {
				// A chain run by `run` takes its claims as it runs; its first `go` may still be the one the option's target
				// is for.
				if (!takeKnownClaims(actor, run->chain.handle, 0, given, static_cast<uint8_t>(depth + 1), false)) {
					return false;
				}
			}
		}
		return true;
	}

	ActionSystem::ReachedStep ActionSystem::firstReachedStep(EntityID holder, const Inventory& inventory, const ChainStart& start) const {
		ReachedStep reached;
		if (chainWiring.library == nullptr || !start.chain.valid() || start.chain.index >= chainWiring.library->chains.size()) {
			return reached;
		}
		struct Frame {
			assets::EntryHandle<assets::ChainEntry> chain;
			std::size_t								index = 0;
		};
		std::array<Frame, ChainProgress::kMaxDepth> frames{};
		std::size_t									depth = 1;
		frames[0] = {.chain = start.chain, .index = start.step};
		while (depth > 0) {
			Frame&									  frame = frames[depth - 1];
			const std::vector<assets::ChainStep>& steps = chainWiring.library->chains[frame.chain.index].steps;
			if (frame.index >= steps.size()) {
				if (--depth > 0) {
					++frames[depth - 1].index;
				}
				continue;
			}
			const assets::ChainStep& step = steps[frame.index];
			if (const auto* go = std::get_if<assets::GoStep>(&step.step)) {
				if (reached.go == nullptr) {
					reached.go = go;
					const auto* next = frame.index + 1 < steps.size() ? std::get_if<assets::DoStep>(&steps[frame.index + 1].step) : nullptr;
					reached.acting = next != nullptr && !next->on ? next : nullptr;
				}
			} else if (const auto* doStep = std::get_if<assets::DoStep>(&step.step)) {
				reached.firstDo = doStep;
				return reached;
			} else if (const auto* have = std::get_if<assets::HaveStep>(&step.step);
					   have != nullptr && depth < frames.size() && !haveMet(*world, holder, inventory, start.target, start.source, start.goal, *have)) {
				frames[depth++] = {.chain = have->fetch.handle, .index = 0};
				continue;
			} else if (const auto* run = std::get_if<assets::RunStep>(&step.step); run != nullptr && depth < frames.size()) {
				frames[depth++] = {.chain = run->chain.handle, .index = 0};
				continue;
			}
			++frame.index;
		}
		return reached;
	}

	bool ActionSystem::firstActionNeedsHands(EntityID entity, const ChainStart& start) {
		const auto* inventory = world->getComponent<Inventory>(entity);
		if (inventory == nullptr) {
			return false;
		}
		const ReachedStep reached = firstReachedStep(entity, *inventory, start);
		if (reached.firstDo == nullptr) {
			return false;
		}
		const assets::ActionEntry& named = chainWiring.library->actions[reached.firstDo->action.handle.index];
		if (!named.group) {
			return actionEntries.of(reached.firstDo->action.handle).freeHands;
		}
		// A group's member follows the target: the one the option names, else what the first `go` walks to, which is the
		// option's target when it names none; with neither known, any member that needs them.
		const assets::StepTarget* on = reached.firstDo->on ? &*reached.firstDo->on : nullptr;
		const ChainTarget&		  target = on == nullptr ? start.target
										   : *on == assets::StepTarget::Source		? start.source
										   : *on == assets::StepTarget::Destination ? start.destination
																					: start.target;
		if (target.resolved() && (on != nullptr || reached.acting == reached.firstDo)) {
			const assets::EntryHandle<assets::ActionEntry> member = memberFor(named, target);
			return member.valid() && actionEntries.of(member).freeHands;
		}
		return std::ranges::any_of(named.members, [this](const auto& member) { return actionEntries.of(member.handle).freeHands; });
	}

	bool ActionSystem::moveGoTarget(EntityID entity, const ChainTarget& target) {
		auto* task = world->getComponent<Task>(entity);
		auto* action = world->getComponent<Action>(entity);
		auto* position = world->getComponent<Location>(entity);
		auto* needs = world->getComponent<NeedsComponent>(entity);
		auto* memory = world->getComponent<Memory>(entity);
		auto* inventory = world->getComponent<Inventory>(entity);
		if (task == nullptr || action == nullptr || position == nullptr || needs == nullptr || memory == nullptr || inventory == nullptr ||
			!task->chain.active() || chainWiring.library == nullptr ||
			!std::holds_alternative<assets::GoStep>(currentStep(*task).step)) {
			return false;
		}
		const ChainActor actor{
			.entity = entity, .position = position->point, .task = *task, .action = *action, .needs = *needs, .memory = *memory, .inventory = *inventory
		};
		ChainTarget&					 walked = task->chain.stepTarget;
		task->claims.eraseIf([&walked](const Claim& claim) { return claimsTarget(claim, walked); });
		walked = target;
		task->chain.targetAtStepStart = standingAt(target);
		fileClaims(actor);
		return claimForGo(actor, target);
	}

	const assets::ChainStep& ActionSystem::currentStep(const Task& task) const {
		const ChainFrame& frame = task.chain.frame();
		return chainWiring.library->chains[frame.chain.index].steps[frame.step];
	}

	bool ActionSystem::walkEndsChain(const Task& task) const {
		const ChainFrame& frame = task.chain.frame();
		return task.chain.depth == 1 && frame.step + 1U >= chainWiring.library->chains[frame.chain.index].steps.size();
	}

	void ActionSystem::nextStep(Task& task) const {
		++task.chain.frame().step;
		task.boundForSleep = task.boundForSleep && sleepsAhead(task);
	}

	bool ActionSystem::sleepsFrom(assets::EntryHandle<assets::ChainEntry> chain, std::size_t from, uint8_t depth) const {
		const assets::EntryLibrary&			  library = *chainWiring.library;
		const std::vector<assets::ChainStep>& steps = library.chains[chain.index].steps;
		return std::any_of(steps.begin() + static_cast<std::ptrdiff_t>(std::min(from, steps.size())), steps.end(), [&](const assets::ChainStep& step) {
			if (const auto* doStep = std::get_if<assets::DoStep>(&step.step)) {
				return !library.actions[doStep->action.handle.index].group && actionEntries.of(doStep->action.handle).asleep;
			}
			const auto* run = std::get_if<assets::RunStep>(&step.step);
			return run != nullptr && depth < ChainProgress::kMaxDepth && sleepsFrom(run->chain.handle, 0, static_cast<uint8_t>(depth + 1));
		});
	}

	bool ActionSystem::sleepsAhead(const Task& task) const {
		for (uint8_t depth = task.chain.depth; depth > 0; --depth) {
			// An outer chain is on the step that runs the one inside it.
			const ChainFrame& frame = task.chain.frames[depth - 1];
			const std::size_t			from = depth == task.chain.depth ? frame.step : frame.step + 1U;
			if (sleepsFrom(frame.chain, from, depth)) {
				return true;
			}
		}
		return false;
	}

	void ActionSystem::endChain(const ChainActor& actor, const char* why) {
		const ChainProgress& progress = actor.task.chain;
		LOG_DEBUG(
			Engine,
			"[Chain] Entity %llu: %s ends (%s)",
			static_cast<unsigned long long>(actor.entity),
			progress.active() && chainWiring.library != nullptr && progress.frames[0].chain.index < chainWiring.library->chains.size()
				? chainWiring.library->chains[progress.frames[0].chain.index].id.c_str()
				: "a chain",
			why
		);
		actor.action.clear();
		// The claims go with the task, from the index too, so a creature reading it later this update sees them free.
		// The cargo they carried is noted first, as clear() would note it: a chain that ends holding goods it lifted
		// for a root settles them the way a chain the decision replaces does.
		actor.task.abandonCargo();
		actor.task.claims.clear();
		// No longer bound for sleep, he holds the work he put down again: its claims go back in the index here, or it is without
		// them until he next takes something up.
		actor.task.boundForSleep = false;
		fileClaims(actor);
		actor.task.clear();
		actor.task.timeSinceEvaluation = 0.0F;
	}

	void ActionSystem::endChainOf(EntityID worker, const char* why) {
		const auto* at = world->getComponent<Location>(worker);
		auto*		task = world->getComponent<Task>(worker);
		auto*		action = world->getComponent<Action>(worker);
		auto*		needs = world->getComponent<NeedsComponent>(worker);
		auto*		memory = world->getComponent<Memory>(worker);
		auto*		inventory = world->getComponent<Inventory>(worker);
		if (at == nullptr || task == nullptr || action == nullptr || needs == nullptr || memory == nullptr || inventory == nullptr) {
			return;
		}
		endChain({.entity = worker, .position = at->point, .task = *task, .action = *action, .needs = *needs, .memory = *memory, .inventory = *inventory}, why);
	}

	void ActionSystem::fileClaims(const ChainActor& actor) {
		if (chainWiring.appendClaims && actor.task.instanceId != 0) {
			chainWiring.appendClaims(actor.entity, actor.task);
		}
	}

	void ActionSystem::refuseChain(const ChainActor& actor, const char* why) {
		endChain(actor, why);
		actor.task.decideAtInterval = true;
	}

	void ActionSystem::headToTarget(EntityID entity, Task& task, const ChainTarget& target) {
		headTo(entity, task, target.goal);
		if (target.goal != target.position) {
			task.obstructedTarget = target.position;
		}
		task.standsInUseArea = usedFromUseArea(target);
	}

	bool ActionSystem::usedFromUseArea(const ChainTarget& target) const {
		const PlacedItemSystem*		  items = world->tryGetSystem<PlacedItemSystem>();
		const PlacedItemIndex::Entry* item = items != nullptr ? items->items().installedAt(target.position) : nullptr;
		return item != nullptr && !item->world.useAreas.empty();
	}

	EntityID ActionSystem::placedItemAt(const ChainTarget& target) const {
		const PlacedItemSystem*		  items = world->tryGetSystem<PlacedItemSystem>();
		const PlacedItemIndex::Entry* item =
			items != nullptr && target.kind() == ChainTarget::Kind::Thing ? items->items().installedAt(target.position) : nullptr;
		// Something else may lie at the very point, as a garment dropped in the middle of a Sleeping Spot.
		const bool same = item != nullptr && assets::AssetRegistry::Get().getDefNameId(item->defName) == target.defNameId;
		return same ? item->entity : kInvalidEntity;
	}

	bool ActionSystem::usesSomebodyElses(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target) const {
		return (step.claims & bit(assets::ClaimKind::Use)) != 0 && !mayTake(*world, actor.entity, placedItemAt(target));
	}

	bool ActionSystem::besideCreature(const ChainActor& actor, const ChainTarget& target, bool follows) const {
		const bool	alive = target.entity() != kInvalidEntity && world->isAlive(target.entity());
		const bool	carrier = alive && target.kind() == ChainTarget::Kind::StorageContainer && world->hasComponent<Task>(target.entity());
		const world::WorldPoint at = alive && (carrier || target.kind() == ChainTarget::Kind::Mover) ? placeOf(*world, target.entity())
																										 : world::WorldPoint{};
		if (!at.isSomewhere()) {
			return false;
		}
		const auto* own = world->getComponent<AgentRadius>(actor.entity);
		const auto* theirs = world->getComponent<AgentRadius>(target.entity());
		const float apart = (own != nullptr ? own->radiusMeters : 0.0F) + (theirs != nullptr ? theirs->radiusMeters : 0.0F);
		return world::distanceMeters(actor.position, follows ? at : target.position) <= apart + kActionReachMeters;
	}

	bool ActionSystem::besideCrate(const ChainActor& actor, const ChainTarget& target) const {
		constexpr float kGapMeters = 0.05F;
		if (!thingGround || target.kind() != ChainTarget::Kind::Entity || !world->isAlive(target.entity()) ||
			!world->hasComponent<Packaged>(target.entity())) {
			return false;
		}
		const world::WorldPoint crate = placeOf(*world, target.entity());
		const world::Frame		frame = world::Frame::at(actor.position);
		if (!crate.isSomewhere() || !frame.reaches(crate)) {
			return false;
		}
		const auto* own = world->getComponent<AgentRadius>(actor.entity);
		const float radius = own != nullptr ? own->radiusMeters : 0.0F;
		if (groundBoxOverlap(frame.meters(actor.position), {}, frame.meters(crate), thingGround(target.entity())) < -(radius + kGapMeters)) {
			return false;
		}
		// A crate packed up against a wall covers ground beyond it.
		const auto* navigation = world->tryGetSystem<NavigationSystem>();
		return navigation == nullptr || !navigation->wallBlocksReach(actor.position, crate);
	}

	std::optional<world::WorldPoint> ActionSystem::sightedAt(const ChainActor& actor, EntityID creature) const {
		const world::WorldPoint live = world->isAlive(creature) ? placeOf(*world, creature) : world::WorldPoint{};
		if (!live.isSomewhere()) {
			return std::nullopt;
		}
		// A fellow colonist is where he stands, as a `<from kind>` row finds him: the colony keeps track of its own.
		if (isColonyMember(*world, creature)) {
			return live;
		}
		const MoverName who = moverNameOf(*world, creature);
		const auto		sighting = actor.memory.knownDynamicEntities.find(who);
		if (sighting == actor.memory.knownDynamicEntities.end() || inSight(actor.memory, who)) {
			return live;
		}
		return sighting->second.lastKnownPosition;
	}

	bool ActionSystem::inSight(const Memory& memory, const MoverName& creature) const {
		const auto	 sighting = memory.knownDynamicEntities.find(creature);
		const double window = assets::MemoryConfig::Get().inSightGameMinutes() * kSimulationSecondsPerGameMinute;
		return sighting != memory.knownDynamicEntities.end() && sighting->second.lastSeenAt >= clockSeconds() - window;
	}

	bool ActionSystem::claimForGo(const ChainActor& actor, const ChainTarget& target) {
		if (toolFetchOf(*chainWiring.library, actor.task.chain) != nullptr) {
			const auto* place = placeKeyOf(target.identity);
			const auto* laidBy = world->getComponent<LaidByPack>(ownedThing(*world, target.entity()));
			const bool	his = target.uniqueItem != kInvalidEntity || (laidBy != nullptr && laidBy->colonist == actor.entity) ||
							 (place != nullptr && looksForOwnToolAt(*world, &m_loosePiles, actor.entity, actor.memory, *place));
			const std::string& toolType = toolFetched(actor.task.chain);
			if (his) {
				// Those given up on before he was given this one are still given up on.
				ChainProgress&		  progress = actor.task.chain;
				std::vector<EntityID> lost = ObtainableTools(*world, assets::AssetRegistry::Get()).lostTools(toolType, actor.entity, actor.memory);
				if (progress.afterSharedTool) {
					lost.insert(lost.end(), progress.givenUpOnTools.begin(), progress.givenUpOnTools.end());
				}
				progress.afterSharedTool = false;
				progress.givenUpOnTools = std::move(lost);
			} else {
				setOutForShared(actor, toolType);
			}
		}
		const assets::DoStep* next = doStepAfterGo(actor.task);
		return next == nullptr || next->claims == 0 || takeStepClaims(actor, *next, target);
	}

	void ActionSystem::chooseDeliveryStands(const ChainActor& actor, ChainTarget& target) const {
		if (!takesDeliveriesAnywhere(*world, target.entity())) {
			return;
		}
		const auto*		navigation = world->tryGetSystem<NavigationSystem>();
		const auto*		radius = world->getComponent<AgentRadius>(actor.entity);
		const Deliverer who{
			.position = actor.position,
			.label = navigation != nullptr ? navigation->componentAt(actor.position) : geometry::nav::kNoComponent,
			.radiusMeters = radius != nullptr ? radius->radiusMeters : AgentRadius{}.radiusMeters,
		};
		std::vector<world::WorldPoint> stands =
			deliveryStands(*world, constructionWorld, navigation, target.entity(), target.position, who, SourceChoices::kCapacity);
		// One he was held short of has a verdict of its own. With none left he heads for the site's own place, whose verdict is
		// the site's.
		if (const auto* reach = world->getComponent<SourceReachMemo>(actor.entity)) {
			std::erase_if(stands, [&](const world::WorldPoint& stand) { return reach->hasVerdict(verdictKeyOf(target.identity, stand)); });
		}
		if (stands.empty()) {
			return;
		}
		const PlaceKey site = verdictKeyOf(target.identity, target.position);
		for (const world::WorldPoint& stand : stands) {
			actor.task.sourceChoices.push({.target = stand, .goal = stand, .sourceKey = site});
		}
		target.position = stands.front();
		target.goal = stands.front();
	}

	ChainRun ActionSystem::runSteps(const ChainActor& actor, const ChainTarget* given) {
		constexpr uint32_t kUnseenSpellsAnUpdate = 3;
		Task&			   task = actor.task;
		ChainProgress&	   progress = task.chain;
		uint32_t		   unseenSpells = 0;
		// An episode over while an action that cannot be interrupted ran (its own end came) starts no further step.
		if (progress.entryKind == ChainEntryKind::LowMood) {
			const auto* episode = world->getComponent<LowMoodEpisode>(actor.entity);
			if (episode == nullptr || episode->behavior != progress.lowMood) {
				endChain(actor, "its episode is over");
				return ChainRun::Failed;
			}
		}
		for (;;) {
			ChainFrame& frame = progress.frame();
			if (frame.chain.index >= chainWiring.library->chains.size()) {
				LOG_ERROR(
					Engine, "[Chain] Entity %llu runs a chain its library does not hold", static_cast<unsigned long long>(actor.entity)
				);
				endChain(actor, "its chain is none of the library's");
				return ChainRun::Failed;
			}
			const assets::ChainEntry& chain = chainWiring.library->chains[frame.chain.index];
			if (frame.step >= chain.steps.size()) {
				if (--progress.depth == 0) {
					auto* episode = progress.entryKind == ChainEntryKind::LowMood ? world->getComponent<LowMoodEpisode>(actor.entity) : nullptr;
					if (episode != nullptr && episode->behavior != progress.lowMood) {
						episode = nullptr;
					}
					// An episode in bursts with fewer than its count landed runs its chain again from its first step in this
					// update, so no decision comes between bursts; its first `go` draws the next burst's colonist. A burst begins at an action, which
					// starts at most once an update, so a run that started none ends the chain: its bursts could pass with no
					// act, no clock, and no end. A run that landed on nobody ends it too, as nobody is about to take the next.
					if (episode != nullptr && episode->landed < episode->bursts) {
						if (!episode->runActed || !episode->runLanded) {
							endChain(actor, episode->runActed ? "a burst landed on nobody" : "a burst passed with no act");
							return ChainRun::Failed;
						}
						episode->runActed = false;
						episode->runLanded = false;
						++episode->run;
						progress.depth = 1;
						progress.frames[0].step = 0;
						continue;
					}
					// Only an episode's chain that runs to its end gives relief, so the decision is told which way it ended.
					if (episode != nullptr) {
						episode->chainFinished = true;
					}
					endChain(actor, "finished");
					return ChainRun::Finished;
				}
				nextStep(task);
				continue;
			}
			const assets::ChainStep& step = chain.steps[frame.step];
			const ChainStepValues&	 stepValues = chainWiring.chains->of(frame.chain, frame.step);
			progress.stepStartedAt = clockSeconds();

			if (const auto* go = std::get_if<assets::GoStep>(&step.step)) {
				// The option's target is for the first `go` reached, the one inside an unmet `have`'s fetch included; a
				// `go` naming an option target walks to that.
				ChainTarget target = given != nullptr && !go->to ? *given : goTarget(actor, *go);
				given = nullptr;
				if (!target.resolved()) {
					endChain(actor, "its go step found no target");
					return ChainRun::Failed;
				}
				// A walk to a creature sets off toward where it stands as he sees it, not where it was drawn or last walked to (a
				// burst's walk after its target has moved); one that does not follow ends beside that spot.
				if (const std::optional<world::WorldPoint> at =
						target.kind() == ChainTarget::Kind::Mover ? sightedAt(actor, target.entity()) : std::nullopt) {
					target.goal = target.goal + world::offsetExact(target.position, *at);
					target.position = *at;
				}
				task.sourceChoices.clear();
				if (go->to == assets::StepTarget::Destination) {
					chooseDeliveryStands(actor, target);
				}
				nameEpisodeTarget(actor, progress.stepTarget, target);
				progress.stepTarget = target;
				progress.liesDown = false;
				progress.targetAtStepStart = standingAt(target);
				startBurstWalk(actor, *go, target);
				if (!claimForGo(actor, target)) {
					endChain(actor, "a claim its steps name cannot be taken");
					return ChainRun::Failed;
				}
				// A walk that would arrive at once ends here on a creature already asleep, as one on the way does.
				const auto asleepBit = static_cast<uint8_t>(1U << static_cast<unsigned>(assets::EndEvent::TargetAsleep));
				if ((step.ends & asleepBit) != 0 && stepEndEvent(actor, asleepBit)) {
					endChain(actor, "the creature it walks to is asleep");
					return ChainRun::Failed;
				}
				// At a stand point in an item's use area only standing on it counts, not coming within reach of it; a walk
				// the chain ends with is done only within the movement's arrival, as on the way.
				const float done = walkEndsChain(task) ? MovementSystem::kArrivalMeters : usedFromUseArea(target) ? 0.0F : kActionReachMeters;
				if ((!walkEndsChain(task) && (besideCreature(actor, target, go->follow) || besideCrate(actor, target))) || world::distanceMeters(actor.position, target.goal) <= done) {
					task.sourceChoices.clear();
					nextStep(task);
					continue;
				}
				headToTarget(actor.entity, task, target);
				return ChainRun::Running;
			}
			if (const auto* doStep = std::get_if<assets::DoStep>(&step.step)) {
				// A step whose `when` is false as it is reached is skipped, asked once: it starts no action, the claims it
				// names (taken with the chain's) go, and the chain goes on. A step after it that names them holds them again.
				const conditions::RowConditions& stepConditions = chainWiring.evaluator->compiledConditions();
				const std::optional<uint32_t>	 condition = stepConditions.ofChainStep(frame.chain.index, frame.step);
				const conditions::Truth			 asked =
					condition.has_value() ? stepConditions.truthOf(*condition, {.world = *world, .colonist = actor.entity}) : conditions::Truth::True;
				if (asked != conditions::Truth::True) {
					// Unknown skips as false does, and says so: what the condition reads is missing for him.
					if (asked == conditions::Truth::Unknown) {
						LOG_WARNING(
							Engine, "[Chain] Entity %llu: %s step %u is skipped, its when (%s) Unknown", static_cast<unsigned long long>(actor.entity),
							chain.id.c_str(), static_cast<unsigned>(frame.step) + 1U, stepConditions.condition(*condition).text.c_str()
						);
					}
					releaseStepClaims(task, *doStep);
					fileClaims(actor);
					nextStep(task);
					continue;
				}
				// Where the creature stands: nothing moves it while it acts.
				task.state = TaskState::Arrived;
				task.targetPosition = actor.position;
				if (auto* movementTarget = world->getComponent<MovementTarget>(actor.entity)) {
					movementTarget->active = false;
				}
				if (auto* navPath = world->getComponent<NavPath>(actor.entity)) {
					navPath->valid = false;
				}
				const ChainTarget& target = doTarget(task, *doStep);
				// Two steps naming one claim on one target hold it as one, which the first lets go of as it ends: the step that
				// starts holds what it names again, so a bed slept in and then lain in stays his.
				if (doStep->claims != 0 && target.resolved() && !takeStepClaims(actor, *doStep, target)) {
					endChain(actor, "a claim its steps name cannot be taken");
					return ChainRun::Failed;
				}
				progress.targetAtStepStart = standingAt(target);
				progress.heldItem = 0;
				progress.heldAtStart = 0;
				if (names(step.ends, assets::EndEvent::HeldGone)) {
					// The goods it holds for the step: the food it would eat for an action that consumes, else the chain's.
					const assets::ActionEntry&					   named = chainWiring.library->actions[doStep->action.handle.index];
					const assets::EntryHandle<assets::ActionEntry> performed =
						named.group ? memberFor(named, target) : doStep->action.handle;
					const bool consumes =
						performed.valid() && std::ranges::any_of(actionEntries.of(performed).effects, [](const EffectRow& row) {
							return std::holds_alternative<ConsumeRow>(row);
						});
					const std::string* food =
						consumes ? heldEdibleUnit(actor.inventory, progress.takenItem, world->getComponent<LowMoodEpisode>(actor.entity)) : nullptr;
					progress.heldItem = food != nullptr			  ? assets::AssetRegistry::Get().getDefNameId(*food)
										: progress.takenItem != 0 ? progress.takenItem
																  : progress.goal.item;
					progress.heldAtStart = heldUnits(actor, progress.heldItem);
				}
				return ChainRun::Running;
			}
			const auto* have = std::get_if<assets::HaveStep>(&step.step);
			const auto* run = std::get_if<assets::RunStep>(&step.step);
			if (have != nullptr && haveMet(*world, actor.entity, actor.inventory, progress.target, progress.source, progress.goal, *have)) {
				nextStep(task);
				continue;
			}
			if (have != nullptr || run != nullptr) {
				if (progress.depth >= ChainProgress::kMaxDepth) {
					LOG_ERROR(Engine, "[Chain] %s nests deeper than a chain may", chain.id.c_str());
					endChain(actor, "it nests deeper than a chain may");
					return ChainRun::Failed;
				}
				progress.frames[progress.depth++] = {.chain = have != nullptr ? have->fetch.handle : run->chain.handle, .step = 0};
				continue;
			}
			if (const auto* think = std::get_if<assets::ThinkStep>(&step.step)) {
				const ChainTarget& about = task.chain.stepTarget.resolved() ? task.chain.stepTarget : task.chain.target;
				const auto* episode = progress.entryKind == ChainEntryKind::LowMood ? world->getComponent<LowMoodEpisode>(actor.entity) : nullptr;
				const bool	inBursts = episode != nullptr && episode->behavior == progress.lowMood && episode->bursts > 0 && !inFetch(progress);
				// A run lands once, as its first thought is given to another, however many of its steps give one; the episode
				// is looked up again, as the thought may add a record to its receiver. A fetch's thought is no burst's.
				const bool thoughtGiven = giveThought(actor.entity, actor.position, about, think->to, stepValues.thought, inBursts);
				auto*	   landing = inBursts ? world->getComponent<LowMoodEpisode>(actor.entity) : nullptr;
				if (thoughtGiven && landing != nullptr && !landing->runLanded) {
					landing->runLanded = true;
					++landing->landed;
					if (task.chain.stepTarget.kind() == ChainTarget::Kind::Mover) {
						landing->visit(task.chain.stepTarget.entity());
					}
				}
				// A spell nobody sees as it begins is not had: before its act he gives up on whom he walked to and draws again
				// at once, with no time spent on it; the draw finding nobody in range ends it. When the draws of one update
				// find nobody to see him he stands where he is a game minute, then draws afresh, those he gave up on for it
				// forgotten, so colonists in range who cannot see him cost a few draws a minute until his episode's time runs out.
				const assets::ChainStep& first = chainWiring.library->chains[progress.frames[0].chain.index].steps.front();
				const auto*				 firstGo = std::get_if<assets::GoStep>(&first.step);
				if (!thoughtGiven && landing != nullptr && !landing->runLanded && !landing->runActed &&
					think->to == assets::ThoughtRecipient::Witnesses && firstGo != nullptr && firstGo->query.has_value()) {
					if (task.chain.stepTarget.kind() == ChainTarget::Kind::Mover &&
						!landing->gaveUpOnColonist(task.chain.stepTarget.entity())) {
						landing->unseenBy.push_back(task.chain.stepTarget.entity());
					}
					progress.depth = 1;
					progress.frames[0].step = 0;
					if (++unseenSpells > kUnseenSpellsAnUpdate) {
						landing->unseenWaitUntil = clockSeconds() + kBurstWalkCheckSeconds;
						task.state = TaskState::Arrived;
						task.targetPosition = actor.position;
						if (auto* movementTarget = world->getComponent<MovementTarget>(actor.entity)) {
							movementTarget->active = false;
						}
						if (auto* navPath = world->getComponent<NavPath>(actor.entity)) {
							navPath->valid = false;
						}
						return ChainRun::Running;
					}
					continue;
				}
				nextStep(task);
				continue;
			}
			if (const auto* need = std::get_if<assets::NeedStep>(&step.step)) {
				// A creature without the need is not moved by the step.
				if (const uint8_t slot = chainNeedSlots.slotOf(actor.needs, need->need); slot != kNoNeedSlot) {
					actor.needs.at(slot).move(need->change);
				}
				nextStep(task);
				continue;
			}
			if (const auto* drop = std::get_if<assets::DropStep>(&step.step)) {
				dropTaken(actor, drop->toGround);
				nextStep(task);
				continue;
			}
			leaveColony(*world, actor.entity);
			nextStep(task);
		}
	}

	void ActionSystem::runChain(float deltaTime, const ChainActor& actor) {
		Task&	task = actor.task;
		Action& action = actor.action;
		if (chainWiring.library == nullptr || chainWiring.chains == nullptr || chainWiring.evaluator == nullptr) {
			if (!reportedUnwiredChains) {
				LOG_ERROR(
					Engine,
					"[Chain] Entity %llu runs a chain, but the chain runner is not wired; its task ends",
					static_cast<unsigned long long>(actor.entity)
				);
				reportedUnwiredChains = true;
			}
			endChain(actor, "the chain runner is not wired");
			return;
		}
		if (!task.chain.active() || task.chain.frame().chain.index >= chainWiring.library->chains.size()) {
			LOG_ERROR(
				Engine,
				"[Chain] Entity %llu has no chain of the library to run",
				static_cast<unsigned long long>(actor.entity)
			);
			endChain(actor, "it has no chain of the library to run");
			return;
		}

		// An episode about a creature that has died or been unloaded has nobody left to do it to: it is over unfinished, with
		// nothing more said or given. In bursts each burst has its own colonist: one gone before his burst landed is drawn
		// again among who is left, and one gone after it leaves the rest of the run (its pause) to finish.
		// One waiting for someone to see a spell begin stands until his minute is up, then draws afresh.
		if (LowMoodEpisode* waiting = burstsEpisodeOf(*world, actor.entity, task.chain); waiting != nullptr && waiting->unseenWaitUntil > 0.0) {
			if (clockSeconds() < waiting->unseenWaitUntil) {
				return;
			}
			waiting->unseenWaitUntil = 0.0;
			waiting->unseenBy.clear();
			task.chain.depth = 1;
			task.chain.frames[0].step = 0;
			runSteps(actor, nullptr);
			return;
		}
		if (task.chain.entryKind == ChainEntryKind::LowMood) {
			const auto*		   episode = world->getComponent<LowMoodEpisode>(actor.entity);
			const bool		   inBursts = episode != nullptr && episode->bursts > 0;
			const ChainTarget* about = episode == nullptr							  ? nullptr
									   : inBursts && task.chain.stepTarget.resolved() ? &task.chain.stepTarget
																					  : &episode->target;
			if (about != nullptr && about->kind() == ChainTarget::Kind::Mover && !world->isAlive(about->entity())) {
				if (!inBursts) {
					endChain(actor, "the creature its episode is about is gone");
					return;
				}
				if (!episode->runLanded) {
					restartBurstRun(actor);
					return;
				}
			}
		}

		const EntityID hauls = task.chain.entryKind == ChainEntryKind::Work && !task.chain.carriesOff ? task.chain.goal.uniqueItem : kInvalidEntity;
		if (hauls != kInvalidEntity && isInClothesSteps(*world, ownerOf(*world, hauls), hauls)) {
			endChain(actor, "the owner of what he was to haul is after it");
			return;
		}

		const assets::ChainStep& step = currentStep(task);
		const auto*				 go = std::get_if<assets::GoStep>(&step.step);
		feelBedGone(actor);
		if (step.ends != 0 && stepEndEvent(actor, step.ends)) {
			// The step's target gone or left: a `go` cannot reach it, so the chain ends; a `do` ends its step and goes on.
			if (go != nullptr) {
				endChain(actor, "the target it walked to is gone or has left");
				return;
			}
			action.clear();
			releaseStepClaims(task, std::get<assets::DoStep>(step.step));
			fileClaims(actor);
			nextStep(task);
			runSteps(actor, nullptr);
			return;
		}

		if (go != nullptr) {
			if (!keepsHaulBound(actor)) {
				return;
			}
			if (task.state == TaskState::Moving) {
				ChainTarget& target = task.chain.stepTarget;
				if (fetchesForAFullContainer(task)) {
					endChain(actor, "the storage container it fetches for takes no more of its goods");
					return;
				}
				// A target gone on the way (a remembered thing forgotten, a storage container or entity no longer there, a creature that
				// no longer exists), or one another creature's claim now takes: its query is asked again, and a target the
				// option named ends the chain. One a route found no known way to is asked again only when a query picked it:
				// a target the option named keeps its task, which holds only the goods it carries until a route is found.
				const world::WorldPoint live = livePlaceOf(target);
				const bool	byId = target.kind() == ChainTarget::Kind::StorageContainer && target.uniqueItem != kInvalidEntity;
				const auto* goods = byId ? goodsAt(*world, target.entity()) : nullptr;
				const bool	gone =
					(byId && (goods == nullptr || !holdsItem(*goods, target.uniqueItem) || !stillGivesUp(target.entity(), target.uniqueItem, actor.entity))) ||
					(target.thing() != nullptr && actor.memory.getWorldEntity(*target.thing()) == nullptr) ||
					((target.kind() == ChainTarget::Kind::StorageContainer || target.kind() == ChainTarget::Kind::Entity) &&
					 (!live.isSomewhere() || world::distanceMeters(live, task.chain.targetAtStepStart) > kSameSpotMeters)) ||
					(target.kind() == ChainTarget::Kind::Mover && !live.isSomewhere());
				const auto*		memo = world->getComponent<SourceReachMemo>(actor.entity);
				const PlaceKey	verdictKey = verdictKeyOf(target.identity, target.position);
				const bool		picked = go->query.has_value();
				const char*		why = gone ? "the target it walked to is gone"
									  : picked && memo != nullptr && memo->hasVerdict(verdictKey) ? "no known way to the target it walked to"
									  : goTargetTaken(actor, target) ? "the target it walked to is taken"
																	 : nullptr;
				if (why != nullptr && !requeryGo(actor, *go, why)) {
					return;
				}
				if (why == nullptr && !checkBurstWalk(actor, *go)) {
					return;
				}
				// A creature target is followed, walking on toward where it stands while he can see it, else to where he last
				// saw it, unless its walk ends where it stood.
				if (go->follow && target.kind() == ChainTarget::Kind::Mover) {
					if (const std::optional<world::WorldPoint> at = sightedAt(actor, target.entity());
						at.has_value() && world::distanceMeters(*at, target.position) > kSameSpotMeters) {
						target.goal = target.goal + world::offsetExact(target.position, *at);
						target.position = *at;
						headToTarget(actor.entity, task, target);
					}
				}
				// A walk something is done at after ends within reach of its target, as creatures bound for one point push
				// each other apart, and beside a creature or a crate it walks to; a walk the chain ends with (a wander) ends where the
				// movement does.
				const bool inReach = besideCreature(actor, target, go->follow) || besideCrate(actor, target) ||
									 (!task.standsInUseArea && world::distanceMeters(actor.position, task.targetPosition) <= kActionReachMeters);
				if (!walkEndsChain(task) && inReach) {
					task.state = TaskState::Arrived;
				}
			}
			if (task.state != TaskState::Arrived) {
				return;
			}
			// What started a need's trip is asked again where it ends, before the action after it starts. A search for its
			// source meets no need where it ends.
			AIDecisionSystem* ai = task.chain.entryKind == ChainEntryKind::Need && task.chain.idleRow == nullptr ? decisionSystem() : nullptr;
			const AIDecisionSystem::Arrival arrival = ai != nullptr ? ai->reconsiderOnArrival(actor.entity) : AIDecisionSystem::Arrival::GoesOn;
			if (arrival == AIDecisionSystem::Arrival::NotNeeded) {
				endChain(actor, "no need it serves is below seek where its walk ended");
				return;
			}
			if (arrival == AIDecisionSystem::Arrival::Replaced) {
				// The chain that took its place starts its action here, in this update, as this one would have.
				if (!task.chain.active()) {
					return;
				}
			} else {
				nextStep(task);
				if (runSteps(actor, nullptr) != ChainRun::Running) {
					return;
				}
			}
		}

		const auto* doStep = std::get_if<assets::DoStep>(&currentStep(task).step);
		if (doStep == nullptr) {
			return;
		}
		if (!action.isActive()) {
			ChainLift alreadyHeld;
			switch (startChainAction(actor, *doStep, alreadyHeld)) {
				case DoStart::Refused:
					refuseChain(actor, "its do step started nothing");
					return;
				case DoStart::Ended:
					endChain(actor, "its work may not start");
					return;
				case DoStart::GoesElsewhere:
					endChain(actor, "what it brought goes elsewhere");
					return;
				case DoStart::AlreadyHeld:
					if (doStepDone(actor, *doStep, alreadyHeld, true)) {
						nextStep(task);
						runSteps(actor, nullptr);
					}
					return;
				case DoStart::Started:
					if (action.values->asleep) {
						setDownForSleep(actor);
						if (!task.chain.liesDown) {
							ownBedSleptIn(*world, actor.entity, placedItemAt(doTarget(task, *doStep)));
						}
						task.chain.liesDown = true;
					}
					markEpisodeAct(actor.entity, task);
					noteLastPlaces(actor.memory.lastPlaces, task.chain, *action.values, actor.position);
					actionStarted(actor.entity, task, action, actor.memory);
					break;
			}
		}

		// The unit's materials and the work done on it stay with the station, for whoever goes on with it once it is installed.
		if (action.hasCraftAtStation() && !isWorkingStation(*world, static_cast<EntityID>(action.craftAtStation().stationEntityId))) {
			endChain(actor, "its station was packed up or is gone");
			return;
		}

		// Every action's first tick: where it started is where its spawn lands.
		if (action.state == ActionState::Starting) {
			action.startPosition = actor.position;
		}
		const Actor rows{
			.entity = actor.entity,
			.position = actor.position,
			.needs = actor.needs,
			.inventory = actor.inventory,
			.memory = actor.memory
		};
		advanceAction(deltaTime, rows, action);
		if (action.hasCraftAtStation() && action.isActive()) {
			addCraftWork(deltaTime, action.craftAtStation());
		}
		addCutWork(deltaTime, action);
		if (!action.isComplete()) {
			return;
		}
		// What a take lifts is what it adds to the creature from its source, and what a put puts what it takes from him. One
		// item taken by its id is that item, wherever on him it was before.
		const EntityID	   liftingItem = action.hasTakeSource() ? action.takeSource().uniqueItem : kInvalidEntity;
		const std::string* lifting = action.hasTakeSource() ? &action.takeSource().itemDefName : nullptr;
		const std::string* putting = action.hasPutReceiver() ? &action.putReceiver().itemDefName : nullptr;
		const uint32_t	   heldBefore = lifting != nullptr ? ecs::availableQuantity(actor.inventory, *lifting) : 0U;
		const uint32_t	   heldBeforePut = putting != nullptr ? ecs::availableQuantity(actor.inventory, *putting) : 0U;
		const bool		   took = finishAction(actor.entity, actor.position, action, actor.needs, task, actor.inventory, actor.memory);
		const uint32_t	   heldAfter = lifting != nullptr ? ecs::availableQuantity(actor.inventory, *lifting) : 0U;
		// The goods a put leaves on him are cargo whose delivery ends (task-claims.md, Cargo whose delivery ends): its
		// claims shrink by what left him, and what they still name is noted before the step lets them go, so a tool the
		// target did not take is set down and never passes for his own.
		if (putting != nullptr && took) {
			const uint32_t heldAfterPut = ecs::availableQuantity(actor.inventory, *putting);
			cargoGone(task, assets::AssetRegistry::Get().getDefNameId(*putting), heldBeforePut > heldAfterPut ? heldBeforePut - heldAfterPut : 0U);
			if (task.chain.carriesOff && action.putReceiver().uniqueItem == task.chain.takenUniqueItem) {
				task.chain.takenItem = 0;
				task.chain.takenUniqueItem = kInvalidEntity;
				task.chain.takenQuantity = 0;
			}
			task.abandonCargo();
			// The rest he holds of a material is noted with it, less what is somebody's own: a cut gives by its yield, not by
			// what was wanted.
			const uint32_t item = assets::AssetRegistry::Get().getDefNameId(*putting);
			if (!carriedAsOwn(assets::AssetRegistry::Get().getDefinitionById(item))) {
				const auto	   noted = std::ranges::find(task.abandoned, item, &AbandonedCargo::itemDefNameId);
				const uint32_t spokenFor = noted != task.abandoned.end() ? noted->quantity : 0U;
				const uint32_t shared = sharedQuantity(*world, actor.inventory, *putting);
				task.abandon(item, shared - std::min(shared, spokenFor), task.chainBound(item));
			}
		}
		// A tool may go on his belt, which counts toward nothing he carries.
		const bool		   seatedTool = lifting != nullptr && action.takeSource().asEquipment && took;
		const ChainLift	   lifted{
			   .item = lifting != nullptr ? assets::AssetRegistry::Get().getDefNameId(*lifting) : 0U,
			   .quantity = liftingItem != kInvalidEntity || seatedTool ? (took ? 1U : 0U) : heldAfter > heldBefore ? heldAfter - heldBefore : 0U,
			   .uniqueItem = liftingItem
		   };
		const bool takes = lifting != nullptr;
		action.clear();
		// A take that took nothing is a take that lifted nothing, which ends the chain unless it carries cargo on.
		if (!took && !takes) {
			endChain(actor, "its action's effect did not take");
			return;
		}
		// A material is noted as his work lifts it, since a marked cut has no claim on its goods and no put to note them at.
		// What the chain's claims carry is taken off the note before anyone sets it down (setDownAbandonedCargo).
		if (task.chain.entryKind == ChainEntryKind::Work && lifted.quantity > 0 &&
			!carriedAsOwn(assets::AssetRegistry::Get().getDefinitionById(lifted.item))) {
			task.abandon(lifted.item, lifted.quantity, task.chainBound(lifted.item));
		}
		if (doStepDone(actor, *doStep, lifted, takes)) {
			// The step runs again on the next item its `every` names, at the next update, as any action starts.
			if (lifted.quantity > 0 && takeNextOfEvery(actor, *doStep, lifted.item)) {
				return;
			}
			nextStep(task);
			runSteps(actor, nullptr);
		}
	}

	const std::string& ActionSystem::toolFetched(const ChainProgress& fetching) const {
		return toolToCut(assets::AssetRegistry::Get().getDefinitionById(fetching.source.defNameId));
	}

	ChainTarget ActionSystem::goTarget(const ChainActor& actor, const assets::GoStep& step) {
		if (step.to) {
			return optionTarget(actor.task, *step.to);
		}
		assert(actor.draws != nullptr && "a chain's step draws only in a turn that was given a generator");
		queries::QueryRequest request;
		request.query = step.query->handle;
		request.creature = actor.entity;
		request.position = actor.position;
		if (const auto* radius = world->getComponent<AgentRadius>(actor.entity)) {
			request.agentRadius = radius->radiusMeters;
		}
		request.memory = &actor.memory;
		request.reach = world->getComponent<SourceReachMemo>(actor.entity);
		if (const auto* traits = world->getComponent<Traits>(actor.entity)) {
			request.traits = traits->ids;
		}
		request.claims = claimReading(actor, doStepAfterGo(actor.task));
		request.sharedOnly = sharedGoodsOnly(actor.task.chain.entryKind);
		const assets::HaveStep*	  toolFetch = toolFetchOf(*chainWiring.library, actor.task.chain);
		const auto&				  registry = assets::AssetRegistry::Get();
		const ToolSearch		  search{*world, actor.entity, actor.inventory};
		// A work chain's queries read its goal: `goal` items, `<from goal>` rows, and a storage container's priority below its destination.
		const ChainGoal& goal = actor.task.chain.goal;
		const GoalTask*	 served = goal.goalId != 0 ? GoalTaskRegistry::Get().getGoal(goal.goalId) : nullptr;
		queries::QueryGoal queryGoal;
		if (served != nullptr) {
			queryGoal = queryGoalOf(*world, registry, constructionWorld, *served, goal.item, goal.refills);
			request.goal = &queryGoal;
		}
		const queries::QueryWorld queryWorld =
			chainQueryWorld(actor, chainWiring.evaluator->readsStorageContainers(request.query), rootTakenFor(actor.task));
		if (toolFetch == nullptr) {
			const queries::QueryResult	   result = chainWiring.evaluator->evaluate(request, queryWorld);
			const queries::QueryCandidate* pick = result.target();
			return pick != nullptr ? chainTargetOf(*pick) : ChainTarget{};
		}
		const std::string& toolType = toolFetched(actor.task.chain);
		request.alternates = kMostToolsWeighed;
		// The walk by way of a tool to what he cuts with it is held to the limit too, as when the work was offered.
		const auto serves = [&](const queries::QueryCandidate& tool) {
			return tool.distance + metersApart(tool.position, actor.task.chain.source.position) <= kWorkDistanceLimitMeters;
		};
		for (const ToolsLookedFor whose : toolLooks(*world, actor.entity, toolType, &actor.task.chain)) {
			askForTool(request, toolType, whose, search, kWorkDistanceLimitMeters);
			request.keepKey = toolInPack(queryWorld.ownPack, registry, toolType);
			const queries::QueryResult result = chainWiring.evaluator->evaluate(request, queryWorld);
			if (const auto pick = std::ranges::find_if(result.ranked, serves); pick != result.ranked.end()) {
				return chainTargetOf(*pick);
			}
			if (whose == ToolsLookedFor::His && (result.reserved.has_value() || ownToolToBeSetDown(*world, actor.entity, toolType))) {
				break;
			}
		}
		return {};
	}

	uint64_t ActionSystem::rootTakenFor(const Task& task) const {
		return toolFetchOf(*chainWiring.library, task.chain) != nullptr ? 0U : task.chain.goal.rootGoalId;
	}

	queries::ClaimReading ActionSystem::claimReading(const ChainActor& actor, const assets::DoStep* acting) const {
		const assets::DecisionRungs& rungs = assets::PriorityConfig::Get().decisionRungs();
		const bool					 meal = acting != nullptr && acting->amount == assets::StepAmount::Meal && actor.task.chain.needs != 0;
		const std::optional<assets::StepFill> fill = meal ? assets::mealFill(*chainWiring.library, actor.task.chain.frames[0].chain) : std::nullopt;
		const uint8_t				 tier = actor.task.rankedTier(rungs.idle);
		return {
			.kinds = acting != nullptr ? acting->claims : uint8_t{0},
			.needs = actor.task.chain.needs,
			.tier = tier,
			.bumps = assets::PriorityConfig::Get().bumps(tier),
			.wanted = std::max(actor.task.chain.goal.quantity, 1U),
			.mealShortfall = fill ? std::optional(mealShortfall(actor.needs, chainNeedSlots.slotOf(actor.needs, fill->need), fill->upTo)) : std::nullopt,
			.self = {.colonist = actor.entity},
		};
	}

	world::WorldPoint ActionSystem::livePlaceOf(const ChainTarget& target) const {
		return target.entity() != kInvalidEntity && world->isAlive(target.entity()) ? placeOf(*world, target.entity()) : world::WorldPoint{};
	}

	world::WorldPoint ActionSystem::standingAt(const ChainTarget& target) const {
		const world::WorldPoint live = livePlaceOf(target);
		return live.isSomewhere() ? live : target.position;
	}

	AIDecisionSystem* ActionSystem::decisionSystem() {
		if (aiDecisionSystem == nullptr) {
			aiDecisionSystem = world->tryGetSystem<AIDecisionSystem>();
		}
		return aiDecisionSystem;
	}

	ItemsClaimed ActionSystem::claimedItems() {
		auto* ai = decisionSystem();
		return {.index = ai != nullptr ? &ai->claimIndex() : nullptr, .self = {}};
	}

	bool ActionSystem::goTargetTaken(const ChainActor& actor, const ChainTarget& target) {
		const assets::DoStep* acting = doStepAfterGo(actor.task);
		auto*				  ai = decisionSystem();
		if (acting == nullptr || acting->claims == 0 || ai == nullptr || !target.resolved()) {
			return false;
		}
		if (usesSomebodyElses(actor, *acting, target)) {
			return true;
		}
		// Given a tool of his own on the way to a shared one, he goes for that instead.
		if (actor.task.chain.afterSharedTool && toolFetchOf(*chainWiring.library, actor.task.chain) != nullptr &&
			givenAnotherSince(*world, actor.entity, toolFetched(actor.task.chain), actor.task.chain)) {
			return true;
		}
		const queries::ClaimReading reading = claimReading(actor, acting);
		const bool					food = queries::isFood(assets::AssetRegistry::Get(), target.defNameId, target.item);
		const auto taker = [this, &reading, food](const ClaimHolder& holder) { return queries::takes(reading, holder, food, world); };
		if (target.uniqueItem != kInvalidEntity && ai->claimIndex().useHolder(ClaimTarget::entity(target.uniqueItem), reading.self).has_value()) {
			return true;
		}
		const std::optional<Claim> claim = claimOn(target, target.claimKind == assets::ClaimKind::SourceQuantity, 1);
		if (!claim.has_value()) {
			return false;
		}
		const ClaimTarget& on = claim->target();
		if (claim->kind() == ClaimKind::Use) {
			return (acting->claims & bit(assets::ClaimKind::Use)) != 0 && ai->claimIndex().useHolderWhere(on, reading.self, taker).has_value();
		}
		if ((acting->claims & bit(assets::ClaimKind::SourceQuantity)) == 0) {
			return false;
		}
		// A pile or a storage container is taken when the takers' shares leave nothing of what he may take from it.
		const bool					  work = actor.task.chain.entryKind == ChainEntryKind::Work;
		const bool					  keepsMinimum = leavesMinimum(*world, rootTakenFor(actor.task));
		const auto					  unitsLeft = [&](const ItemsClaimed& claimed) {
			   return takeableUnits(*world, m_loosePiles, assets::AssetRegistry::Get(), target, keepsMinimum, claimed);
		};
		const std::optional<uint32_t> live = unitsLeft(claimedItems());
		// So it is when every unit there is claimed by its id.
		if (live == 0U && unitsLeft({}).value_or(0U) > 0) {
			return true;
		}
		// Work's source storage container with nothing he may take is no source, whoever holds it.
		if (work && target.kind() == ChainTarget::Kind::StorageContainer && live == 0U &&
			world->getComponent<StorageConfiguration>(target.entity()) != nullptr) {
			return true;
		}
		const ClaimIndex::SourceShare share = ai->claimIndex().sourceClaimedWhere(on, target.item, reading.self, taker);
		if (live.has_value() && share.holder.has_value() && *live <= share.quantity) {
			return true;
		}
		// What the others' takes leave for the minimums is asked as the query that found the source asked it.
		if (!keepsMinimum || !live.has_value() || *live <= share.quantity || target.kind() != ChainTarget::Kind::StorageContainer ||
			target.uniqueItem != kInvalidEntity || ownerOf(*world, target.entity()) != kInvalidEntity) {
			return false;
		}
		const uint32_t free = *live - share.quantity;
		return heldBackByOthers(
				   *world, assets::AssetRegistry::Get(), ai->claimIndex(), target.entity(), target.item, free, share.quantity, reading.self
			   )
				   .units == free;
	}

	uint32_t ActionSystem::containerUnitsFor(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target, uint32_t item) {
		const auto& registry = assets::AssetRegistry::Get();
		const auto* stored = world->isAlive(target.entity()) ? world->getComponent<Inventory>(target.entity()) : nullptr;
		if (stored == nullptr) {
			return 0;
		}
		const uint32_t held = sharedQuantity(*world, *stored, registry.getDefName(item), claimedItems());
		auto*		   ai = decisionSystem();
		if (ai == nullptr) {
			return held;
		}
		const queries::ClaimReading reading = claimReading(actor, &step);
		const bool					food = queries::isFood(registry, target.defNameId, item);
		const auto taker = [this, &reading, food](const ClaimHolder& holder) { return queries::takes(reading, holder, food, world); };
		const ClaimTarget			  on = ClaimTarget::entity(target.entity());
		const ClaimIndex::SourceShare share = ai->claimIndex().sourceClaimedWhere(on, item, reading.self, taker);
		return held > share.quantity ? held - share.quantity : 0U;
	}

	bool ActionSystem::takeNextOfEvery(const ChainActor& actor, const assets::DoStep& step, uint32_t taken) {
		ChainTarget& walked = actor.task.chain.stepTarget;
		if (!step.every.has_value() || step.on.has_value() || walked.kind() != ChainTarget::Kind::StorageContainer) {
			return false;
		}
		const auto* stored = world->isAlive(walked.entity()) ? world->getComponent<Inventory>(walked.entity()) : nullptr;
		if (stored == nullptr) {
			return false;
		}
		const auto& registry = assets::AssetRegistry::Get();
		const auto	qualityOf = [&registry](uint32_t item) {
			const assets::AssetDefinition* def = registry.getDefinitionById(item);
			return def != nullptr && def->itemProperties.has_value() && def->itemProperties->edible.has_value() ? def->itemProperties->edible->quality : 0.0F;
		};
		// Best first: higher quality, then by name, so the order is the same at every step.
		const auto before = [&](uint32_t first, uint32_t second) {
			const float firstQuality = qualityOf(first);
			const float secondQuality = qualityOf(second);
			return firstQuality != secondQuality ? firstQuality > secondQuality : registry.getDefName(first) < registry.getDefName(second);
		};
		const float carriedKg = carriedCargoMassKg(actor.inventory, registry);
		uint32_t	next = 0;
		uint32_t	nextUnits = 0;
		for (const ItemStack& stack : stored->items) {
			const uint32_t				   item = registry.getDefNameId(stack.defName);
			const assets::AssetDefinition* def = registry.getDefinitionById(item);
			const bool					   kind = def != nullptr && (*step.every == assets::CapabilityType::Edible ? def->isEdible() : registry.hasCapability(item, *step.every));
			if (!kind || item == next || (taken != 0 && !before(taken, item)) || (next != 0 && !before(item, next))) {
				continue;
			}
			const uint32_t units = std::min(pickupUnitsThatFit(actor.inventory, registry, item, carriedKg), containerUnitsFor(actor, step, walked, item));
			if (units > 0) {
				next = item;
				nextUnits = units;
			}
		}
		if (next == 0) {
			return false;
		}
		actor.task.claims.eraseIf([&walked](const Claim& claim) { return claimsTarget(claim, walked); });
		walked.item = next;
		walked.uniqueItem = kInvalidEntity;
		walked.claimKind = assets::ClaimKind::SourceQuantity;
		walked.claimTarget.reset();
		walked.claimQuantity = nextUnits;
		fileClaims(actor);
		return takeStepClaims(actor, step, walked);
	}

	void ActionSystem::nameEpisodeTarget(const ChainActor& actor, const ChainTarget& walked, const ChainTarget& drawn) {
		// The first walk goes to the creature the pick named; a later one drawn to another names him from then on.
		if (actor.task.chain.entryKind != ChainEntryKind::LowMood || drawn.kind() != ChainTarget::Kind::Mover || !walked.resolved() ||
			walked.entity() == drawn.entity()) {
			return;
		}
		if (AIDecisionSystem* decisions = decisionSystem()) {
			if (std::optional<std::string> label = decisions->renameEpisodeTarget(actor.entity, drawn)) {
				actor.task.reason = std::move(*label);
			}
		}
	}

	float ActionSystem::burstWalkMeters(const ChainActor& actor, const assets::GoStep& go, const ChainTarget& walked) const {
		return world::distanceMeters(actor.position, go.follow ? standingAt(walked) : walked.goal);
	}

	void ActionSystem::startBurstWalk(const ChainActor& actor, const assets::GoStep& go, const ChainTarget& walked) {
		LowMoodEpisode* episode = burstsEpisodeOf(*world, actor.entity, actor.task.chain);
		if (episode == nullptr || !go.query.has_value() || walked.kind() != ChainTarget::Kind::Mover) {
			return;
		}
		episode->walkCheckedAt = clockSeconds();
		episode->walkCheckMeters = burstWalkMeters(actor, go, walked);
	}

	bool ActionSystem::checkBurstWalk(const ChainActor& actor, const assets::GoStep& go) {
		Task&			task = actor.task;
		ChainTarget&	walked = task.chain.stepTarget;
		LowMoodEpisode* episode = burstsEpisodeOf(*world, actor.entity, task.chain);
		if (episode == nullptr || !go.query.has_value() || walked.kind() != ChainTarget::Kind::Mover || !world->isAlive(walked.entity()) ||
			clockSeconds() - episode->walkCheckedAt < kBurstWalkCheckSeconds) {
			return true;
		}
		// Range is to where the colonist stands, as the query measures it.
		const float					off = burstWalkMeters(actor, go, walked);
		const bool					closing = episode->walkCheckMeters - off >= kBurstWalkClosingMeters;
		const std::optional<float>	range = rangeOf(chainWiring.library->queries[go.query->handle.index]);
		const world::WorldPoint		standing = placeOf(*world, walked.entity());
		const bool					inRange =
			!range.has_value() || (standing.isSomewhere() && world::distanceMeters(actor.position, standing) <= *range);
		if (inRange && closing) {
			episode->walkCheckedAt = clockSeconds();
			episode->walkCheckMeters = off;
			return true;
		}
		if (inRange && !episode->gaveUpOnColonist(walked.entity())) {
			episode->gaveUpOn.push_back(walked.entity());
		}
		const ChainTarget again = goTarget(actor, go);
		if (!again.resolved()) {
			endChain(actor, "nobody is left in range");
			return false;
		}
		if (again.kind() == walked.kind() && again.entity() == walked.entity()) {
			startBurstWalk(actor, go, walked);
			return true;
		}
		task.claims.eraseIf([&walked](const Claim& claim) { return claimsTarget(claim, walked); });
		fileClaims(actor);
		nameEpisodeTarget(actor, walked, again);
		walked = again;
		task.chain.targetAtStepStart = standingAt(again);
		if (!claimForGo(actor, again)) {
			endChain(actor, "a claim its steps name cannot be taken");
			return false;
		}
		startBurstWalk(actor, go, again);
		headToTarget(actor.entity, task, again);
		return true;
	}

	void ActionSystem::restartBurstRun(const ChainActor& actor) {
		Task& task = actor.task;
		if (const auto* acting = std::get_if<assets::DoStep>(&currentStep(task).step)) {
			actor.action.clear();
			releaseStepClaims(task, *acting);
			fileClaims(actor);
		}
		if (LowMoodEpisode* episode = burstsEpisodeOf(*world, actor.entity, task.chain)) {
			episode->runActed = false;
		}
		task.chain.depth = 1;
		task.chain.frames[0].step = 0;
		task.boundForSleep = sleepsAhead(task);
		runSteps(actor, nullptr);
	}

	bool ActionSystem::requeryGo(const ChainActor& actor, const assets::GoStep& go, const char* why) {
		Task&		 task = actor.task;
		ChainTarget& walked = task.chain.stepTarget;
		// Where a sower fetches from was picked by the trip on to his strip, which only the decision weighs, so he decides again.
		const bool		  fetchesForStrip = std::holds_alternative<fields::StripKey>(task.chain.source.identity);
		const ChainTarget again = go.query && !fetchesForStrip ? goTarget(actor, go) : ChainTarget{};
		// A place's identity is only its draw or spot index and it has no entity: a place is the same one within
		// kSameSpotMeters. A thing that has become his since is now asked for by its id.
		const bool same =
			again.resolved() && again.kind() == walked.kind() && again.uniqueItem == walked.uniqueItem &&
			(walked.kind() == ChainTarget::Kind::Place ? world::distanceMeters(again.position, walked.position) <= kSameSpotMeters
													   : again.identity == walked.identity);
		if (!again.resolved() || same) {
			endChain(actor, why);
			return false;
		}
		task.claims.eraseIf([&walked](const Claim& claim) { return claimsTarget(claim, walked); });
		fileClaims(actor);
		nameEpisodeTarget(actor, walked, again);
		walked = again;
		task.chain.targetAtStepStart = standingAt(again);
		if (!claimForGo(actor, again)) {
			endChain(actor, "a claim its steps name cannot be taken");
			return false;
		}
		startBurstWalk(actor, go, again);
		headToTarget(actor.entity, task, again);
		return true;
	}

	bool ActionSystem::keepsHaulBound(const ChainActor& actor) {
		ChainProgress& progress = actor.task.chain;
		ChainGoal&	   goal = progress.goal;
		const EntityID item = goal.uniqueItem;
		if (item == kInvalidEntity || !progress.carriesOff || !holdsItem(actor.inventory, item)) {
			return true;
		}
		const EntityID owner = ownerOf(*world, item);
		const EntityID bound = progress.destination.entity();
		const bool	   noWay = actor.task.navState == NavState::CantFindWayTo;
		if (!noWay && owner == goal.owner && containerTakes(*world, bound, item) && !nowhereToStand(*world, bound)) {
			return true;
		}
		if (owner == actor.entity && owner != goal.owner) {
			progress.takenItem = 0;
			progress.takenUniqueItem = kInvalidEntity;
			progress.takenQuantity = 0;
			endChain(actor, "what he hauls is his own now");
			return false;
		}
		auto* decisions = decisionSystem();
		const auto	hasWay = [&](EntityID container) {
			 if (noWay && container == bound) {
				 return false;
			 }
			 ChainTarget there;
			 there.identity = EntityKey{container};
			 there.position = world->getComponent<Location>(container)->point;
			 return decisions == nullptr || decisions->hasWayTo(actor.entity, there);
		};
		static const ClaimIndex	  kNoClaims;
		StorageContainerRoomCache rooms;
		OpenStorage				  open(
			  *world, assets::AssetRegistry::Get(), rooms, decisions != nullptr ? decisions->claimIndex() : kNoClaims, {.colonist = actor.entity}
		  );
		const std::vector<OpenStorage::Way> ways =
			open.waysFor(item, kInvalidEntity, storageFor(*world, item, kInvalidEntity, actor.position, kWorkDistanceLimitMeters));
		const auto next = std::ranges::find_if(ways, [&](const OpenStorage::Way& way) { return hasWay(way.choice.container); });
		if (next == ways.end()) {
			endChain(actor, "no storage container he can get to takes what he hauls any more");
			return false;
		}
		const GoalTask* root = next->root;
		const EntityID	container = next->choice.container;
		goal.owner = owner;
		if (container != bound) {
			for (Claim& claim : actor.task.claims) {
				if (claim.kind() == ClaimKind::Inbound) {
					claim = Claim::inbound(container, claim.itemDefNameId(), claim.quantity());
				} else if (claim.kind() == ClaimKind::InFlight) {
					claim = Claim::inFlight(root->id, claim.itemDefNameId(), claim.quantity());
				}
			}
			goal.refills = next->choice.isShort;
			goal.goalId = root->id;
			goal.rootGoalId = root->id;
			progress.destination.identity = EntityKey{container};
			progress.destination.defNameId = root->destinationDefNameId;
			progress.destination.position = root->destinationPosition;
			progress.destination.goal = root->destinationPosition;
			progress.stepTarget = progress.destination;
			progress.targetAtStepStart = standingAt(progress.stepTarget);
			headToTarget(actor.entity, actor.task, progress.stepTarget);
			actor.task.navState = NavState::AwaitingRoute;
			fileClaims(actor);
		}
		return true;
	}

	queries::QueryWorld ActionSystem::chainQueryWorld(const ChainActor& actor, bool readsStorageContainers, uint64_t rootGoalId) {
		queries::QueryWorld query;
		query.navigation = world->tryGetSystem<NavigationSystem>();
		query.ground = chainWiring.ground;
		if (auto* ai = decisionSystem()) {
			query.claims = &ai->claimIndex();
			if (readsStorageContainers) {
				query.storageContainers = ai->storageContainersFor(rootGoalId, query.storageContainersStamp);
			}
		}
		if (readsStorageContainers) {
			query.ownPackStamp = listOwnPack(*world, assets::AssetRegistry::Get(), actor.entity, ownPack);
			query.ownPack = ownPack;
			query.givenToolsStamp = listGivenTools(*world, assets::AssetRegistry::Get(), actor.entity, givenTools);
			query.givenTools = givenTools;
		}
		query.world = world;
		query.piles = &m_loosePiles;
		query.cutWork = &m_cutWork;
		if (const auto* items = world->tryGetSystem<PlacedItemSystem>()) {
			query.placedItems = &items->items();
		}
		query.regrowth = chainWiring.regrowth ? &chainWiring.regrowth : nullptr;
		query.now = clockSeconds();
		query.recentSightingGameMinutes = chainWiring.recentSightingGameMinutes;
		query.generator = actor.draws;
		query.builderStands = &builderStands;
		query.construction = constructionWorld;
		if (const auto* marks = world->tryGetSystem<MarkSystem>()) {
			query.marks = &marks->registry();
		}
		return query;
	}

	const assets::DoStep* ActionSystem::doStepAfterGo(const Task& task) const {
		const ChainFrame&		  frame = task.chain.frame();
		const assets::ChainEntry& chain = chainWiring.library->chains[frame.chain.index];
		if (static_cast<std::size_t>(frame.step) + 1 >= chain.steps.size()) {
			return nullptr;
		}
		const auto* next = std::get_if<assets::DoStep>(&chain.steps[frame.step + 1].step);
		return next != nullptr && !next->on ? next : nullptr;
	}

	const ChainTarget& ActionSystem::doTarget(const Task& task, const assets::DoStep& step) {
		return step.on ? optionTarget(task, *step.on) : task.chain.stepTarget;
	}

	bool ActionSystem::takeStepClaims(const ChainActor& actor, const assets::DoStep& step, const ChainTarget& target) {
		Task&	   task = actor.task;
		bool	   changed = false;
		bool	   fits = true;
		const auto take = [&](const Claim& wanted) {
			for (Claim& claim : task.claims) {
				if (claim.kind() == wanted.kind() && claim.target() == wanted.target() && claim.itemDefNameId() == wanted.itemDefNameId() &&
					claim.slotIndex() == wanted.slotIndex()) {
					if (wanted.quantity() > claim.quantity()) {
						claim.setQuantity(wanted.quantity());
						changed = true;
					}
					return;
				}
			}
			if (task.claims.size() >= ClaimList::kCapacity) {
				fits = false;
				return;
			}
			[[maybe_unused]] const bool pushed = task.claims.push(wanted);
			changed = true;
		};
		const ChainProgress& progress = task.chain;
		const ChainGoal&	 goal = progress.goal;
		const bool			 use = (step.claims & bit(assets::ClaimKind::Use)) != 0;
		const bool			 sourceQuantity = (step.claims & bit(assets::ClaimKind::SourceQuantity)) != 0;
		// A place (the ground where he stands) is nobody's to take, and a thing he carries is his already.
		const bool carried =
			target.entity() != kInvalidEntity && actor.inventory.carryingPackagedEntity == static_cast<uint64_t>(target.entity());
		if ((use || sourceQuantity) && target.resolved() && target.kind() != ChainTarget::Kind::Place && !carried) {
			// One item by its id is held whole, whichever of the two the step names: every count and take by name at its source
			// leaves it out, so it takes no share there. A step naming both holds the one its target fits.
			const bool	   fromSource = target.claimKind == assets::ClaimKind::SourceQuantity
											? sourceQuantity
											: sourceQuantity && (!use || target.kind() == ChainTarget::Kind::StorageContainer);
			const uint32_t quantity = target.claimQuantity > 0 ? target.claimQuantity : std::max(goal.quantity, 1U);
			const std::optional<Claim> claim =
				target.uniqueItem != kInvalidEntity ? std::optional(Claim::use(target.uniqueItem, target.item)) : claimOn(target, fromSource, quantity);
			if (claim.has_value()) {
				take(*claim);
			}
		}
		// A station's one slot for a craft; a foundation's numbered spot for a build, and no slot for a build with none.
		if ((step.claims & bit(assets::ClaimKind::Slot)) != 0) {
			const SpotIndex* spot =
				progress.source.claimKind == assets::ClaimKind::Slot ? std::get_if<SpotIndex>(&progress.source.identity) : nullptr;
			const EntityID site = progress.destination.entity() != kInvalidEntity ? progress.destination.entity() : target.entity();
			const assets::ActionEntry&					   named = chainWiring.library->actions[step.action.handle.index];
			const assets::EntryHandle<assets::ActionEntry> performed = named.group ? memberFor(named, target) : step.action.handle;
			if (!performed.valid() || !performsWork(actionEntries.of(performed)) || spot != nullptr) {
				if (site == kInvalidEntity) {
					LOG_ERROR(Engine, "[Chain] A slot claim has no station or site to be on");
					return false;
				}
				take(Claim::slot(static_cast<uint64_t>(site), spot != nullptr ? static_cast<uint16_t>(spot->value) : kAnySlot));
			}
		}
		if ((step.claims & bit(assets::ClaimKind::Inbound)) != 0) {
			const EntityID destination = progress.destination.entity();
			if (goal.rootGoalId == 0 || goal.item == 0 || destination == kInvalidEntity) {
				LOG_ERROR(Engine, "[Chain] An inbound claim needs the option's goal and destination");
				return false;
			}
			// Before a take of the goods, from the plan: a cut brings in its cargo and expects its yield, a haul brings its
			// cargo and the planned amount. After one, the claims follow what was lifted and are not sized again; a step
			// that names them with none held (a deposit no earlier claim covered) takes them at what the last take's
			// rewrite left, and none when that capped them to nothing.
			bool holdsGoods = false;
			for (const Claim& claim : task.claims) {
				holdsGoods = holdsGoods || ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) &&
											claim.itemDefNameId() == goal.item);
			}
			const bool	   cut = goal.expectedYield > 0;
			const uint32_t claimed = progress.goodsClaimed;
			const uint32_t inbound = progress.goodsTaken ? claimed : cut ? goal.cargo : goal.cargo + goal.quantity;
			const uint32_t inFlight = progress.goodsTaken ? claimed : cut ? goal.cargo + goal.expectedYield : goal.cargo + goal.quantity;
			if (!progress.goodsTaken || (!holdsGoods && claimed > 0)) {
				if (inbound > 0) {
					take(Claim::inbound(static_cast<uint64_t>(destination), goal.item, inbound));
				}
				if (inFlight > 0) {
					take(Claim::inFlight(goal.rootGoalId, goal.item, inFlight));
				}
			}
		}
		if (!fits) {
			LOG_ERROR(
				Engine, "[Chain] Entity %llu: its chain names more claims than a task holds", static_cast<unsigned long long>(actor.entity)
			);
			return false;
		}
		if (changed) {
			fileClaims(actor);
		}
		// On a rung that bumps, the claims are taken from the lower rungs that hold the target, at the selection and on every
		// later leg alike, so what the chain's reading took is what it holds alone.
		if ((use || sourceQuantity) && assets::PriorityConfig::Get().bumps(task.rankedTier(assets::PriorityConfig::Get().decisionRungs().idle))) {
			if (auto* ai = decisionSystem()) {
				ai->bumpLowerRungs(actor.entity, task, target);
			}
		}
		return true;
	}

	void ActionSystem::releaseStepClaims(Task& task, const assets::DoStep& step) const {
		const ChainTarget& target = doTarget(task, step);
		// A step that names either claim holds the one item its target names by a use.
		const uint8_t naming = bit(assets::ClaimKind::Use) | (target.uniqueItem != kInvalidEntity ? bit(assets::ClaimKind::SourceQuantity) : 0U);
		// What he hauls by its id stays his until it is put (cargoOnClaims).
		const bool hauled = task.chain.entryKind == ChainEntryKind::Work && target.uniqueItem != kInvalidEntity &&
							target.uniqueItem == task.chain.goal.uniqueItem;
		task.claims.eraseIf([&](const Claim& claim) {
			switch (claim.kind()) {
				case ClaimKind::Use:
					return (step.claims & naming) != 0 && !hauled && claimsTarget(claim, target);
				case ClaimKind::SourceQuantity:
					return (step.claims & bit(assets::ClaimKind::SourceQuantity)) != 0 && claimsTarget(claim, target);
				case ClaimKind::Slot:
					return (step.claims & bit(assets::ClaimKind::Slot)) != 0;
				case ClaimKind::Inbound:
				case ClaimKind::InFlight:
					return (step.claims & bit(assets::ClaimKind::Inbound)) != 0;
			}
			return false;
		});
	}

	bool ActionSystem::doStepDone(const ChainActor& actor, const assets::DoStep& step, ChainLift lifted, bool took) {
		Task&			 task = actor.task;
		ChainProgress&	 progress = task.chain;
		const ChainGoal& goal = progress.goal;
		const uint32_t	 item = lifted.item != 0 ? lifted.item : goal.item;
		const bool		 goods = goal.item != 0 && item == goal.item;
		const uint32_t	 handed = goods ? goal.cargo : 0U;
		// What it carried of the item before this take: the cargo it was handed and what the chain already took.
		const uint32_t cargo = handed + (progress.takenItem == item ? progress.takenQuantity : 0U);
		releaseStepClaims(task, step);
		if (!took) {
			fileClaims(actor);
			return true;
		}
		// A tool taken for the cut is equipment, and none of the goods the chain carries.
		if (toolFetchOf(*chainWiring.library, progress) != nullptr) {
			if (lifted.quantity == 0) {
				endChain(actor, "there was no tool to take");
				return false;
			}
			fileClaims(actor);
			return true;
		}
		if (progress.entryKind == ChainEntryKind::Change && lifted.quantity > 0) {
			const auto asked = [&](ClothesStep::Kind kind) { return clothesStepFor(*world, actor.entity, kind, lifted.uniqueItem) != nullptr; };
			if (asked(ClothesStep::Kind::PutOn)) {
				// It is his from the moment he has it, so nobody's work moves it meanwhile.
				noteTakenUp(*world, actor.entity, lifted.uniqueItem);
			} else if (!asked(ClothesStep::Kind::TakeBack)) {
				// Called off while he was taking it.
				fileAwayStep(*world, actor.entity, lifted.uniqueItem);
			}
		}
		const bool rewritten = progress.goodsTaken;
		// A tool or other good taken on the way leaves the goal's goods' claims to be sized from the plan.
		if (goods) {
			progress.goodsTaken = true;
		}
		auto* decisions = decisionSystem();
		const bool	leaves = decisions != nullptr && decisions->leavesItsGoods(task);
		const bool	pulled = decisions != nullptr && decisions->pulls(task);
		if (goods && lifted.quantity > 0 && (pulled || goal.refills)) {
			task.boundFor = progress.destination.entity();
			if (pulled) {
				task.pulledFrom = progress.source.entity();
			}
		}
		if (lifted.quantity == 0 && !leaves) {
			// A take that lifted nothing ends the task at the source, unless it carries cargo on to deliver.
			if (cargo == 0) {
				endChain(actor, "its take lifted nothing");
				return false;
			}
			// The goods' claims stay at what an earlier take's rewrite left, which the root's need may have capped.
			const uint32_t claimed = goods && rewritten ? progress.goodsClaimed : cargo;
			if (goods) {
				progress.goodsClaimed = claimed;
			}
			for (Claim& claim : task.claims) {
				if ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == item) {
					claim.setQuantity(claimed);
				}
			}
			task.claims.eraseIf([](const Claim& claim) { return claim.quantity() == 0; });
			fileClaims(actor);
			// A gathering's leg that lifted nothing walks in what it carries, after a decision that may find another source.
			if (goods && gathers(task)) {
				requestDecision(task, DecisionCause::GoodsLifted);
			}
			return true;
		}
		if (progress.takenItem != lifted.item || progress.takenUniqueItem != lifted.uniqueItem) {
			progress.takenQuantity = 0;
		}
		progress.takenItem = lifted.item;
		progress.takenUniqueItem = lifted.uniqueItem;
		progress.takenQuantity += lifted.quantity;
		if (auto* episode = progress.entryKind == ChainEntryKind::LowMood ? world->getComponent<LowMoodEpisode>(actor.entity) : nullptr;
			episode != nullptr && episode->behavior == progress.lowMood) {
			episode->takenItem = progress.takenItem;
			episode->takenQuantity = progress.takenQuantity;
		}
		// Goods left where they were cut go toward no goal: the drop after the take is the chain's end, whatever became of
		// the goal it was cut for. The cut's own are on the ground already (TakeSource::leavesGoods).
		if (leaves) {
			fileClaims(actor);
			return true;
		}
		// So does a load carried off.
		if (decisions != nullptr && decisions->carriesOff(task)) {
			progress.carriesOff = true;
			if (goal.uniqueItem == kInvalidEntity) {
				progress.goal.owner = ownerOf(*world, lifted.uniqueItem);
			}
			// Its owner doesn't go for it where it was.
			rememberOwnTool(*world, lifted.uniqueItem);
			fileClaims(actor);
			return true;
		}
		// Forbidden to carry them since he began the cut, he holds goods nothing claims, set down at his next decision.
		if (goods && decisions != nullptr && decisions->carryingForbiddenSince(actor.entity, task)) {
			endChain(actor, "he may no longer carry its goods in");
			return false;
		}
		// A work entry's `delivering` text is what the task reads from the take that lifts the goal's goods on.
		if (goods && progress.entryKind == ChainEntryKind::Work && progress.work.valid()) {
			const assets::WorkEntry& work = chainWiring.library->work[progress.work.index];
			if (!work.delivering.empty()) {
				task.reason = workEntryText(
					*world,
					work.delivering,
					{.source = doTarget(task, step).defNameId, .item = goal.item, .goalId = goal.goalId, .namesSource = work.source.has_value()}
				);
			}
		}
		if (goal.rootGoalId == 0) {
			fileClaims(actor);
			return true;
		}
		// What follows the goods is what was lifted, capped at what the root still needs with no other task bringing it.
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const GoalTask*			root = goals.getGoal(goal.rootGoalId);
		if (root == nullptr) {
			endChain(actor, "the goal it carries goods toward is gone");
			return false;
		}
		static const ClaimIndex kNoClaims;
		const auto				wants = [&](NeedBasis basis) {
			 return goals.needLeft(
				 *world, decisions != nullptr ? decisions->claimIndex() : kNoClaims, goal.rootGoalId, lifted.item, basis, {.colonist = actor.entity}
			 );
		};
		const uint32_t	   need = wants(harvestBasis(*root));
		const bool		   gathering = goods && gathers(task);
		const ChainTarget& source = doTarget(task, step);
		const bool		   cut = gathering && assets::AssetRegistry::Get().hasCapability(source.defNameId, assets::CapabilityType::Harvestable);
		// A withdraw of the goods from a storage container (a pull) is sized to its source and destination at selection, as a
		// gathering's pickup is, gathering or not.
		const bool withdraw = goods && source.kind() == ChainTarget::Kind::StorageContainer;
		uint32_t carried = std::min(handed + progress.takenQuantity, need + handed);
		// A gathering's landed cut commits the goods it holds (what it was handed and what it took, no more than he holds),
		// no more than the cut accepted at its start, and no more than the root still needs with nothing of his counted: a
		// root that needs none of it is no delivery. Food cut for a storage container all goes in, past its minimum and up to
		// its maximum and its room net of what others are bringing: any left unclaimed would be his own (carriedAsOwn), where
		// other goods find a storage container at his next decision.
		if (cut) {
			const bool allGoesIn = root->owner == GoalOwner::StorageGoalSystem &&
								   carriedAsOwn(assets::AssetRegistry::Get().getDefinitionById(lifted.item));
			uint32_t accepted = std::numeric_limits<uint32_t>::max();
			if (allGoesIn) {
				// Beside the slots the other goods of his load will fill, which it was cut to leave (offerWork).
				StorageContainerRoomCache	 rooms;
				const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
				const ClaimIndex&			 claims = decisions != nullptr ? decisions->claimIndex() : kNoClaims;
				const ClaimExclusion		 self{.colonist = actor.entity};
				accepted = rooms.roomNetOfInbound(
					*world, registry, claims, self, root->destinationEntity, lifted.item,
					rooms.slotsForOtherCargo(*world, registry, claims, self, root->destinationEntity, root->id, lifted.item, task)
				);
			}
			for (const Claim& claim : task.claims) {
				if (!allGoesIn && claim.kind() == ClaimKind::InFlight && claim.itemDefNameId() == lifted.item) {
					accepted = claim.quantity();
				}
			}
			carried = std::min(
				{handed + progress.takenQuantity, heldUnits(actor, lifted.item), accepted, allGoesIn ? wants(NeedBasis::Stock) : need}
			);
			if (carried == 0) {
				endChain(actor, "the root needs none of what its cut landed");
				return false;
			}
		} else if (gathering || withdraw) {
			// A gathering's pickup, and a withdraw, commits what it holds of the goods, no more than its claims named: the
			// root's need is not read again, as the source was sized to it.
			uint32_t named = std::numeric_limits<uint32_t>::max();
			for (const Claim& claim : task.claims) {
				if ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == lifted.item) {
					named = std::min(named, claim.quantity());
				}
			}
			carried = std::min({handed + progress.takenQuantity, heldUnits(actor, lifted.item), named});
		}
		if (goods) {
			progress.goodsClaimed = carried;
		}
		bool inFlight = false;
		bool inbound = false;
		for (Claim& claim : task.claims) {
			if ((claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == lifted.item) {
				claim.setQuantity(carried);
				inFlight = inFlight || claim.kind() == ClaimKind::InFlight;
				inbound = inbound || claim.kind() == ClaimKind::Inbound;
			}
		}
		// A cut that set out with no cargo claimed no inbound; the goods it lifted are now on their way to the destination.
		if (inFlight && !inbound && carried > 0 && progress.destination.entity() != kInvalidEntity) {
			if (task.claims.size() >= ClaimList::kCapacity) {
				LOG_ERROR(
					Engine,
					"[Chain] Entity %llu: no room for the inbound of what its cut lifted",
					static_cast<unsigned long long>(actor.entity)
				);
				endChain(actor, "its claims have no room for the goods it lifted");
				return false;
			}
			[[maybe_unused]] const bool pushed =
				task.claims.push(Claim::inbound(static_cast<uint64_t>(progress.destination.entity()), lifted.item, carried));
		}
		task.claims.eraseIf([](const Claim& claim) { return claim.quantity() == 0; });
		fileClaims(actor);
		// A leg of a gathering ends where its goods are lifted: a landed cut, or a pickup. He decides again at once, so a
		// further leg may come before the walk in, and the decision that keeps the walk chooses the delivery. A first pickup
		// that fills his hands or covers the need leaves nothing to decide.
		// For a storage container, other goods may come along while he has a slot and can bear more.
		const auto roomForMore = [&] {
			const auto& registry = assets::AssetRegistry::Get();
			const float	carriedKg = carriedCargoMassKg(actor.inventory, registry);
			const bool	forOthers = root->owner == GoalOwner::StorageGoalSystem && actor.inventory.freeSlots() > 0 &&
								   carriedKg < actor.inventory.carryCapacityKg;
			return forOthers || (wants(NeedBasis::Stock) > carried && pickupUnitsThatFit(actor.inventory, registry, lifted.item, carriedKg) > 0);
		};
		if (gathering && (cut || cargo > 0 || !task.load.empty() || roomForMore())) {
			requestDecision(task, DecisionCause::GoodsLifted);
		}
		return true;
	}

	bool ActionSystem::fetchesForAFullContainer(const Task& task) const {
		const ChainProgress& progress = task.chain;
		const ChainGoal&	 goal = progress.goal;
		if (progress.entryKind != ChainEntryKind::Work || goal.rootGoalId == 0 || goal.item == 0 || goal.uniqueItem != kInvalidEntity ||
			goal.cargo > 0 || progress.goodsTaken || progress.stepTarget.entity() == progress.destination.entity()) {
			return false;
		}
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		const GoalTask*			root = goals.getGoal(goal.rootGoalId);
		return root != nullptr && root->owner == GoalOwner::StorageGoalSystem &&
			   goals.remainingNeed(*world, goal.rootGoalId, goal.item, NeedBasis::Stock) == 0;
	}

	bool ActionSystem::gathers(const Task& task) {
		const AIDecisionSystem* ai = decisionSystem();
		return ai != nullptr && ai->runsGathering(task);
	}

	void ActionSystem::feelBedGone(const ChainActor& actor) const {
		const auto* doStep = std::get_if<assets::DoStep>(&currentStep(actor.task).step);
		if (doStep == nullptr || !actor.action.asleep() || world->tryGetSystem<PlacedItemSystem>() == nullptr) {
			return;
		}
		const ChainTarget& bed = doTarget(actor.task, *doStep);
		if (bed.kind() != ChainTarget::Kind::Thing || placedItemAt(bed) != kInvalidEntity) {
			return;
		}
		const auto* definition = assets::AssetRegistry::Get().getDefinition(assets::AssetRegistry::Get().getDefName(bed.defNameId));
		if (definition != nullptr && definition->parts != nullptr) {
			actor.memory.forgetWorldEntity(bed.position, bed.defNameId);
		}
	}

	bool ActionSystem::stepEndEvent(const ChainActor& actor, uint8_t ends) const {
		const ChainProgress&	 progress = actor.task.chain;
		const assets::ChainStep& step = currentStep(actor.task);
		const auto*				 doStep = std::get_if<assets::DoStep>(&step.step);
		const ChainTarget&		 target = doStep != nullptr ? doTarget(actor.task, *doStep) : progress.stepTarget;
		if (names(ends, assets::EndEvent::HeldGone) && progress.heldAtStart > 0 && heldUnits(actor, progress.heldItem) == 0) {
			return true;
		}
		const world::WorldPoint live = livePlaceOf(target);
		if (names(ends, assets::EndEvent::TargetGone)) {
			switch (target.kind()) {
				case ChainTarget::Kind::Thing:
					if (actor.memory.getWorldEntity(*target.thing()) == nullptr) {
						return true;
					}
					break;
				case ChainTarget::Kind::StorageContainer:
				case ChainTarget::Kind::Entity:
					if (!live.isSomewhere() || world::distanceMeters(live, progress.targetAtStepStart) > kSameSpotMeters) {
						return true;
					}
					break;
				case ChainTarget::Kind::Mover:
					if (!live.isSomewhere()) {
						return true;
					}
					break;
				case ChainTarget::Kind::Strip: // his work ends with its goal
				case ChainTarget::Kind::Place:
				case ChainTarget::Kind::None:
					break;
			}
		}
		if (names(ends, assets::EndEvent::TargetAsleep) && target.kind() == ChainTarget::Kind::Mover && live.isSomewhere()) {
			if (const auto* doing = world->getComponent<Action>(target.entity()); doing != nullptr && doing->asleep()) {
				return true;
			}
		}
		// A creature followed by a `go` has not left; one a `do` acts on has when it is no longer where the step began, or,
		// with `beyond`, once it is farther than that from him.
		if (!names(ends, assets::EndEvent::TargetLeft) || doStep == nullptr || target.kind() != ChainTarget::Kind::Mover ||
			!live.isSomewhere()) {
			return false;
		}
		return step.leftBeyond.has_value() ? world::distanceMeters(live, actor.position) > *step.leftBeyond
										   : world::distanceMeters(live, progress.targetAtStepStart) > kSameSpotMeters;
	}

	uint32_t ActionSystem::heldUnits(const ChainActor& actor, uint32_t item) {
		return item != 0 ? ecs::availableQuantity(actor.inventory, assets::AssetRegistry::Get().getDefName(item)) : 0U;
	}

	bool haveMet(
		World&					world,
		EntityID				holder,
		const Inventory&		inventory,
		const ChainTarget&		target,
		const ChainTarget&		source,
		const ChainGoal&		goal,
		const assets::HaveStep& step
	) {
		const auto& registry = assets::AssetRegistry::Get();
		const bool	isSeed = step.item && step.item->kind == assets::ItemArgument::Kind::Seed;
		if (isSeed && goal.quantity == 0) {
			return true; // the field's credit covers his strip, or he has what he was to bring
		}
		if (step.sourceTool) {
			return ecs::holdsOwnToolToCut(world, holder, inventory, *world.getComponent<Task>(holder), registry, registry.getDefinitionById(source.defNameId));
		}
		// A packaged target is had while it is carried, whether or not another has placed it since, or while it stands at
		// its placement, but for a mark's work, which is to carry it off from there.
		const EntityID packagedEntity = target.entity();
		if (packagedEntity != kInvalidEntity) {
			if (inventory.carryingPackagedEntity == static_cast<uint64_t>(packagedEntity)) {
				return true;
			}
			if (const auto* packaged = world.getComponent<Packaged>(packagedEntity)) {
				const auto*		at = world.getComponent<Location>(packagedEntity);
				const GoalTask* served = GoalTaskRegistry::Get().getGoal(goal.goalId);
				const bool		carriesOff = served != nullptr && served->type == GoalType::Marked;
				return !carriesOff && at != nullptr && packaged->isAtTarget(at->point);
			}
		}
		// What an episode he is in took to set down is the episode's, not his to have.
		const auto* episode = world.getComponent<LowMoodEpisode>(holder);
		uint32_t	held = 0;
		if (step.item && step.item->kind == assets::ItemArgument::Kind::Goal && goal.uniqueItem != kInvalidEntity) {
			return holdsItem(inventory, goal.uniqueItem);
		}
		if (step.item && step.item->kind != assets::ItemArgument::Kind::Capability) {
			const bool	   isForGoal = isSeed || step.item->kind == assets::ItemArgument::Kind::Goal;
			const uint32_t item = isForGoal ? goal.item : step.item->defNameId;
			// Goods for a goal are shared ones; anything else he holds is his to use.
			held = item == 0   ? 0U
				   : isForGoal ? sharedQuantity(world, inventory, registry.getDefName(item))
							   : ecs::availableQuantity(inventory, registry.getDefName(item));
			held -= std::min(held, setAsideUnits(episode, item));
		} else {
			const assets::CapabilityType capability = step.item ? step.item->capability : *step.capability;
			// Each stack counted as it is, one definition lookup a stack and nothing allocated. Food is an item's property, not
			// a capability of the thing.
			const auto countsDefinition = [&](const assets::AssetDefinition* def, const auto& defNameId) {
				return def != nullptr && (capability == assets::CapabilityType::Edible ? def->isEdible() : registry.hasCapability(defNameId(), capability));
			};
			held = unitsCarried(inventory, [&](const ItemStack& stack) {
				return countsDefinition(registry.getDefinition(stack.defName), [&] { return registry.getDefNameId(stack.defName); });
			});
			if (episode != nullptr && episode->takenItem != 0 &&
				countsDefinition(registry.getDefinitionById(episode->takenItem), [&] { return episode->takenItem; })) {
				held -= std::min(held, setAsideUnits(episode, episode->takenItem));
			}
		}
		// The planned amount beyond the cargo the chain was handed and whatever else of the item he held when it was offered
		// (his own food and tools, goods of other work): a fetch is met only by what it lifts.
		return held >= std::max(goal.quantity, 1U) + std::max(goal.cargo, goal.heldAtOffer);
	}

	void ActionSystem::giveThoughts(EntityID entity, const ChainTarget& target, assets::EntryHandle<assets::ChainEntry> chain) {
		const auto* position = world->getComponent<Location>(entity);
		if (chainWiring.library == nullptr || chainWiring.chains == nullptr || position == nullptr || !chain.valid()) {
			LOG_ERROR(
				Engine, "[Chain] Entity %llu: a chain's thoughts are not given: the chain runner is not wired, or he has no position",
				static_cast<unsigned long long>(entity)
			);
			return;
		}
		const assets::ChainEntry& entry = chainWiring.library->chains[chain.index];
		for (std::size_t step = 0; step < entry.steps.size(); ++step) {
			if (const auto* think = std::get_if<assets::ThinkStep>(&entry.steps[step].step)) {
				giveThought(entity, position->point, target, think->to, chainWiring.chains->of(chain, static_cast<uint8_t>(step)).thought, false);
			}
		}
	}

	bool ActionSystem::giveThought(
		EntityID entity, world::WorldPoint standing, const ChainTarget& target, assets::ThoughtRecipient to, ThoughtEventTypeId thought, bool bursts
	) {
		auto* thoughts = world->tryGetSystem<ThoughtSystem>();
		if (thoughts == nullptr) {
			LOG_WARNING(Engine, "[Chain] A <think> step with no ThoughtSystem in the world gives no thought");
			return false;
		}
		// A thought given to another about him; a burst's sized by the bursts its receiver has heard, this run's counted once
		// however many of its thoughts reach him, and counted on the episode only once it is given.
		const auto giveAbout = [&](EntityID receiver) {
			CreateThoughtArgs args{.colonist = receiver, .eventType = thought, .subject = ThoughtSubject::aboutEntity(entity)};
			const auto*		  episode = bursts ? world->getComponent<LowMoodEpisode>(entity) : nullptr;
			if (episode != nullptr) {
				args.burst = BurstShare{.heard = episode->heardBy(receiver) + (episode->heardThisRun(receiver) ? 0U : 1U), .count = episode->bursts};
			}
			if (thoughts->create(args).thought == 0) {
				return false;
			}
			if (auto* heard = episode != nullptr ? world->getComponent<LowMoodEpisode>(entity) : nullptr) {
				heard->hear(receiver);
			}
			return true;
		};
		switch (to) {
			case assets::ThoughtRecipient::Self: {
				const ThoughtSubject subject = target.entity() != kInvalidEntity ? ThoughtSubject::aboutEntity(target.entity())
											   : target.defNameId != 0			 ? ThoughtSubject::aboutKind(target.defNameId)
																				 : ThoughtSubject::aboutNothing();
				thoughts->create({.colonist = entity, .eventType = thought, .subject = subject});
				return false;
			}
			// A creature has thoughts when it has a mood, which they feed, whether or not it has had one before.
			case assets::ThoughtRecipient::Target:
				if (target.entity() == kInvalidEntity || !world->isAlive(target.entity()) ||
					world->getComponent<Mood>(target.entity()) == nullptr) {
					LOG_WARNING(Engine, "[Chain] A <think to=\"target\"> step whose target has no mood gives no thought");
					return false;
				}
				return giveAbout(target.entity());
			case assets::ThoughtRecipient::Witnesses: {
				const auto* vision = world->tryGetSystem<VisionSystem>();
				if (vision == nullptr) {
					LOG_WARNING(Engine, "[Chain] A <think to=\"witnesses\"> step with no VisionSystem has no witnesses");
					return false;
				}
				// Gathered before any is given, since a first thought adds its holder's record.
				std::vector<EntityID> witnesses;
				for (auto [witness, witnessAt, mood] : world->view<Location, Mood>()) {
					(void)mood;
					// A sleeper sees nothing.
					if (const auto* doing = world->getComponent<Action>(witness); doing != nullptr && doing->asleep()) {
						continue;
					}
					const auto sight = witness != entity ? vision->sightShape(witness) : std::nullopt;
					if (sight.has_value() && sight->holds(witnessAt.point, standing)) {
						witnesses.push_back(witness);
					}
				}
				bool given = false;
				for (const EntityID witness : witnesses) {
					given = giveAbout(witness) || given;
				}
				return given;
			}
		}
		return false;
	}

	void ActionSystem::dropTaken(const ChainActor& actor, bool toGround) {
		ChainProgress& progress = actor.task.chain;
		if (const EntityID crate = progress.target.entity();
			crate != kInvalidEntity && actor.inventory.carryingPackagedEntity == static_cast<uint64_t>(crate)) {
			setDownPackage(*world, actor.inventory, actor.position, onSetDownSpot);
			return;
		}
		if (progress.takenItem == 0 || progress.takenQuantity == 0) {
			return;
		}
		const DropResourceCallback& lay = progress.carriesOff ? m_onLayGearBy : m_onDropResource;
		if (progress.takenUniqueItem != kInvalidEntity) {
			// The very one he took goes, never another like it; with no drop callback it stays with him.
			if (lay && holdsItem(actor.inventory, progress.takenUniqueItem)) {
				Goods taken = takeItem(actor.inventory, progress.takenUniqueItem);
				if (toGround) {
					lay(std::move(taken), actor.position, actor.position);
				} else {
					ecs::storeOrDrop(*world, std::move(taken), actor.position, m_onDropResource);
				}
			}
		} else if (toGround) {
			dropOnGround(actor.entity, progress.takenItem, progress.takenQuantity, lay);
		} else {
			const std::string& name = assets::AssetRegistry::Get().getDefName(progress.takenItem);
			ecs::storeOrDrop(*world, removeShared(*world, actor.inventory, name, progress.takenQuantity), actor.position, m_onDropResource);
		}
		if (auto* episode = progress.entryKind == ChainEntryKind::LowMood ? world->getComponent<LowMoodEpisode>(actor.entity) : nullptr;
			episode != nullptr && episode->behavior == progress.lowMood) {
			episode->takenItem = 0;
			episode->takenQuantity = 0;
		}
		const uint32_t item = progress.takenItem;
		actor.task.claims.eraseIf([item](const Claim& claim) {
			return (claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight) && claim.itemDefNameId() == item;
		});
		// The goods set down, a later step's goods' claims are sized from the plan again until the next take.
		if (item == progress.goal.item) {
			progress.goodsTaken = false;
			progress.goodsClaimed = 0;
			actor.task.pulledFrom = kInvalidEntity;
			actor.task.boundFor = kInvalidEntity;
		}
		progress.takenItem = 0;
		progress.takenUniqueItem = kInvalidEntity;
		progress.takenQuantity = 0;
		fileClaims(actor);
	}

	uint32_t ActionSystem::dropOnGround(EntityID entity, uint32_t item, uint32_t quantity) {
		return dropOnGround(entity, item, quantity, m_onDropResource);
	}

	uint32_t ActionSystem::dropOnGround(EntityID entity, uint32_t item, uint32_t quantity, const DropResourceCallback& lay) {
		auto*		inventory = world->getComponent<Inventory>(entity);
		const auto* position = world->getComponent<Location>(entity);
		if (inventory == nullptr || position == nullptr || item == 0 || quantity == 0) {
			return 0;
		}
		const std::string& name = assets::AssetRegistry::Get().getDefName(item);
		// Taken from him only when it can land: with no drop callback the goods would leave the world.
		if (!lay) {
			LOG_WARNING(
				Engine, "[Chain] Entity %llu: no drop callback, so %u %s stay with him rather than landing on the ground",
				static_cast<unsigned long long>(entity), quantity, name.c_str()
			);
			return 0;
		}
		Goods		   goods = removeShared(*world, *inventory, name, quantity);
		const uint32_t removed = goods.quantity();
		if (removed > 0) {
			lay(std::move(goods), position->point, position->point);
		}
		return removed;
	}

} // namespace ecs
