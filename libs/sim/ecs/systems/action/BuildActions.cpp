#include "../ActionSystem.h"
#include "../ConstructionSystem.h"

#include "../../ChainEntries.h"
#include "../../ChunkHolding.h"
#include "../../EntityPosition.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/AgentRadius.h"
#include "../../components/Location.h"
#include "../../components/Packaged.h"
#include "../../components/PlayerControlled.h"
#include "../../components/Structure.h"
#include "../../components/StructureBlueprint.h"
#include "../../components/Task.h"
#include "../../components/Transform.h"

#include "../../GoalTaskRegistry.h"
#include "../../PointText.h"

#include <assets/ConstructionRegistry.h>
#include <construction/BuilderSpots.h>
#include <construction/ConstructionWorld.h>
#include <construction/WallSides.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ecs {

	bool ActionSystem::completeWork(const WorkRow& row, const Action& action) {
		if (!action.hasWorkedBlueprint()) {
			return refuseWithoutTarget(action, "work");
		}
		const auto& worked = action.workedBlueprint();
		auto		blueprintEntity = static_cast<EntityID>(worked.targetEntityId);

		if (row.down) {
			LOG_INFO(
				Engine,
				"[Action] Deconstruct complete on blueprint %llu - signaling removal/refund",
				static_cast<unsigned long long>(worked.targetEntityId)
			);
			if (m_onStructureDeconstructed) {
				m_onStructureDeconstructed(blueprintEntity);
			} else {
				LOG_WARNING(Engine, "[Action] No structure-deconstructed callback set - removal/refund skipped");
			}
		} else {
			LOG_INFO(
				Engine,
				"[Action] Build complete on blueprint %llu - signaling structure built",
				static_cast<unsigned long long>(worked.targetEntityId)
			);
			if (m_onStructureCompleted) {
				m_onStructureCompleted(blueprintEntity);
			} else {
				LOG_WARNING(Engine, "[Action] No structure-completed callback set - structure state not flipped");
			}
			if (auto* sites = world->tryGetSystem<ConstructionSystem>()) {
				sites->structureBuilt();
			}
		}
		return true;
	}

	bool ActionSystem::builderSpotLeft(World& world, const construction::ConstructionWorld* topology, const Task& task) {
		const ChainTarget& spot = task.chain.source;
		const SpotIndex*   index = std::get_if<SpotIndex>(&spot.identity);
		if (!task.chain.active() || index == nullptr || spot.claimKind != assets::ClaimKind::Slot) {
			return false;
		}
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(task.chain.goal.goalId);
		if (goal == nullptr || goal->builderSpots.empty()) {
			return false;
		}
		const EntityID blueprint = task.chain.destination.entity();
		const auto*	   structure = blueprint != kInvalidEntity && world.isAlive(blueprint) ? world.getComponent<Structure>(blueprint) : nullptr;
		const auto*	   foundation = topology != nullptr && structure != nullptr ? topology->get(structure->graphId) : nullptr;
		return !construction::standServesBuilderSpot(
			goal->builderSpots,
			index->value,
			spot.goal,
			foundation != nullptr ? &foundation->ring : nullptr,
			assets::ConstructionRegistry::Get().constraints().builderSpotMinSpacingMeters,
			foundation != nullptr ? std::span<const world::PointRing>(foundation->holes) : std::span<const world::PointRing>{}
		);
	}

	bool ActionSystem::workMayStart(const WorkRow& row, const StructureBlueprint& blueprint) {
		if (row.down) {
			return blueprint.demolishing && blueprint.workDone > 0.0F;
		}
		return blueprint.phase == StructureBlueprint::BuildPhase::UnderConstruction && !blueprint.demolishing;
	}

	bool ActionSystem::advanceWork(float deltaTime, const WorkRow& row, Action& action, EntityID worker) {
		// Transition Starting -> InProgress on the first tick, mirroring processAction.
		if (action.state == ActionState::Starting) {
			action.state = ActionState::InProgress;
		}
		if (!action.hasWorkedBlueprint()) {
			refuseWithoutTarget(action, "work");
			action.clear();
			return false;
		}

		const auto& worked = action.workedBlueprint();
		auto		blueprintEntity = static_cast<EntityID>(worked.targetEntityId);
		auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
		if (blueprint == nullptr) {
			// Blueprint vanished mid-work (e.g. cancelled). Abandon the action; the task will
			// re-evaluate next tick. Don't fire a completion callback for a target that's gone.
			LOG_WARNING(
				Engine,
				"[Action] Construction target %llu vanished mid-work - abandoning action",
				static_cast<unsigned long long>(worked.targetEntityId)
			);
			action.clear();
			return false;
		}

		// Redundant-builder guard: completion is gated on the actual phase/work-bound transition,
		// not just on the work bound being reached. With multiple concurrent builders, a second
		// builder still arriving after the structure already flipped Complete (or a deconstruct
		// already at 0) would otherwise re-set its action to Complete every tick and re-fire the
		// completion callback (duplicate toast + redundant world version bump). Treat such a
		// builder as redundant: clear its action and return without firing. A site ordered
		// demolished takes no more build work from that tick on, and never completes.
		if (row.down) {
			// An order withdrawn before its teardown started leaves nothing to take down.
			if (blueprint->workDone <= 0.0F || !blueprint->demolishing) {
				action.clear();
				return false;
			}
		} else {
			if (blueprint->phase == StructureBlueprint::BuildPhase::Complete || blueprint->demolishing) {
				action.clear();
				return false;
			}
			// The spot he works from has left where he stands (a cut made the floor smaller): the start refuses it
			// next tick, ending his chain, and he decides again.
			if (const auto* task = world->getComponent<Task>(worker); task != nullptr && builderSpotLeft(*world, constructionWorld, *task)) {
				action.clear();
				return false;
			}
		}

		const float delta = constructionWorkRate(worked.skillLevel) * deltaTime;

		if (row.down) {
			blueprint->workDone -= delta;
			// Begun means work came off: a tick in a paused game starts the action but takes nothing down.
			if (delta > 0.0F) {
				blueprint->teardownBegun = true;
			}
			if (blueprint->workDone <= 0.0F) {
				blueprint->workDone = 0.0F;
				action.state = ActionState::Complete;
				return true;
			}
		} else {
			blueprint->workDone += delta;
			if (blueprint->workDone >= blueprint->workTotal) {
				blueprint->workDone = blueprint->workTotal;
				// A wall's work can be done while the wall is not: it waits there until nothing holds it, and
				// nothing completes or moves on a tick in which no time passes (a paused game).
				const auto* structure = world->getComponent<Structure>(blueprintEntity);
				const bool	isWall = structure != nullptr && structure->kind == StructureKind::Wall;
				if (!isWall || (deltaTime > 0.0F && clearWallToComplete(blueprintEntity))) {
					blueprint->phase = StructureBlueprint::BuildPhase::Complete;
					holdAsBuilt(*world, blueprintEntity);
					action.state = ActionState::Complete;
					forgetWall(blueprintEntity);
					return true;
				}
				// Waiting is no work to commit to: the builder may be taken away like from interruptable work.
				action.interruptable = true;
			}
		}

		return false;
	}

	namespace {
		// Whether `task` is taking a colonist out of the room `closure` would close: it is under way (its
		// route not found wanting), and the point it walks to, or a later leg's (a delivery's deposit, a
		// placement's spot), is not shut in.
		bool leaving(const World& world, const Task& task, const construction::WallClosure& closure) {
			if (!task.isActive() || task.navState == NavState::CantFindWayTo) {
				return false;
			}
			if (!closure.shutsIn(task.targetPosition)) {
				return true;
			}
			if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Work || !task.chain.destination.resolved()) {
				return false;
			}
			// A delivery of goods: a pickup, a pull, or a carry-in, whose deposit is a later leg, or a cut once its goods
			// are lifted; a cut walking to its source has not set out with goods yet.
			const ChainGoal& goal = task.chain.goal;
			const bool		 delivers = goal.item != 0 && (goal.expectedYield == 0 || task.chain.goodsTaken);
			// A placement: work on a packaged thing, whose destination is its spot.
			const EntityID thing = task.chain.target.entity();
			const bool	   places = thing != kInvalidEntity && world.hasComponent<Packaged>(thing);
			return (delivers || places) && !closure.shutsIn(task.chain.destination.position);
		}
	} // namespace

	namespace {
		// Whether he has just ended one task, building the wall beside this one in the same tick, say, and picks his next
		// at his next decision, which may take him out.
		bool decidesNext(const Task& task) { return !task.isActive() && !task.decideAtInterval; }
	} // namespace

	EntityID ActionSystem::raisedBy(const Task& task) const {
		const assets::EntryLibrary* library = chainWiring.library;
		const assets::EntryHandle<assets::WorkEntry> work = task.chain.work;
		if (!task.chain.active() || task.chain.entryKind != ChainEntryKind::Work || library == nullptr ||
			!work.valid() || work.index >= library->work.size()) {
			return kInvalidEntity;
		}
		const std::optional<ActingStep> acting = actingStepOf(*library, library->work[work.index].chain.handle);
		if (!acting.has_value() || !acting->on.has_value()) {
			return kInvalidEntity;
		}
		const ActionValues& values = actionEntries.of(acting->action);
		if (values.bound != ActionBound::Work || std::get<WorkRow>(values.effects[values.boundRow]).down) {
			return kInvalidEntity;
		}
		switch (*acting->on) {
			case assets::StepTarget::Source:
				return task.chain.source.entity();
			case assets::StepTarget::Destination:
				return task.chain.destination.entity();
			case assets::StepTarget::Target:
				break;
		}
		return task.chain.target.entity();
	}

	bool ActionSystem::raisesAWall(const Task& task) const {
		const EntityID raised = raisedBy(task);
		const auto*	   structure = raised != kInvalidEntity ? world->getComponent<Structure>(raised) : nullptr;
		return structure != nullptr && structure->kind == StructureKind::Wall;
	}

	const construction::WallClosure& ActionSystem::wallClosure(EntityID blueprintEntity, construction::SegmentId segment) {
		auto cached = wallClosures.find(blueprintEntity);
		if (cached == wallClosures.end() || cached->second.segment != segment || cached->second.version != constructionWorld->version() ||
			cached->second.doorSettingVersion != constructionWorld->doorSettingVersion()) {
			cached = wallClosures
						 .insert_or_assign(
							 blueprintEntity, CachedClosure{.segment = segment,
															.version = constructionWorld->version(),
															.doorSettingVersion = constructionWorld->doorSettingVersion(),
															.closure = std::make_shared<const construction::WallClosure>(*constructionWorld, segment)}
						 )
						 .first;
		}
		return *cached->second.closure;
	}

	void ActionSystem::forgetWall(EntityID blueprintEntity) {
		wallsHeldByControlled.erase(blueprintEntity);
		wallClosures.erase(blueprintEntity);
	}

	void ActionSystem::forgetGoneWalls() {
		const auto gone = [this](EntityID blueprintEntity) {
			const auto* blueprint = world->getComponent<StructureBlueprint>(blueprintEntity);
			return blueprint == nullptr || blueprint->phase == StructureBlueprint::BuildPhase::Complete;
		};
		std::erase_if(wallsHeldByControlled, gone);
		std::erase_if(wallClosures, [&gone](const auto& entry) { return gone(entry.first); });
	}

	bool ActionSystem::clearWallToComplete(EntityID blueprintEntity) {
		const auto*						 structure = world->getComponent<Structure>(blueprintEntity);
		const construction::WallSegment* segment = constructionWorld != nullptr && structure != nullptr && structure->kind == StructureKind::Wall
													   ? constructionWorld->getSegment(structure->graphId)
													   : nullptr;
		const construction::StructureGroup* structureOf = segment != nullptr ? constructionWorld->structureOfWall(segment->id) : nullptr;
		if (structureOf == nullptr) {
			return true;
		}
		// The wall's own structure's frame: whoever stands in its band is within a few metres of it.
		const world::Frame							frame = structureOf->frame;
		const std::optional<construction::WallBand> band = construction::wallBand(*constructionWorld, frame, *segment);
		if (!band.has_value()) {
			return true;
		}

		// What holds the wall, moving nobody: a builder of it it would shut in, whose whole chain ends so he decides
		// again and goes to a side it allows; anyone else not under the player's control it would shut in who
		// is building another wall (waited for until that work ends, its route not found wanting), is on
		// the way out (leaving), or has yet to pick what he does next;
		// and a colonist the player controls in its band. Someone whose task keeps them inside is not waited
		// for.
		const construction::WallClosure& closure = wallClosure(blueprintEntity, segment->id);
		bool							 shutsInSomeone = false;
		for (auto [colonist, location, task] : world->view<Location, Task>()) {
			if (!closure.shutsIn(location.point)) {
				continue;
			}
			if (raisedBy(task) == blueprintEntity) {
				shutsInSomeone = true;
				// At work, not on his way out: his whole chain ends, which would else start the work again where he stands.
				if (task.state == TaskState::Arrived) {
					endChainOf(colonist, "the wall would shut him in");
				}
			} else if (world->getComponent<PlayerControlled>(colonist) == nullptr &&
					   ((task.navState != NavState::CantFindWayTo && raisesAWall(task)) || leaving(*world, task, closure) ||
						decidesNext(task))) {
				shutsInSomeone = true;
			}
		}
		EntityID controlledInBand = kInvalidEntity;
		for (auto [agent, location, radius] : world->view<Location, AgentRadius>()) {
			if (controlledInBand == kInvalidEntity && world->getComponent<PlayerControlled>(agent) != nullptr &&
				frame.reaches(location.point) && band->overlaps(frame.meters(location.point), radius.radiusMeters)) {
				controlledInBand = agent;
			}
		}
		if (controlledInBand != kInvalidEntity) {
			if (wallsHeldByControlled.insert(blueprintEntity).second && onWallHeld) {
				onWallHeld(blueprintEntity, controlledInBand);
			}
		} else {
			wallsHeldByControlled.erase(blueprintEntity);
		}
		if (shutsInSomeone || controlledInBand != kInvalidEntity) {
			return false;
		}

		const std::vector<construction::WallStand>& sides = closure.stands();
		for (auto [agent, location, radius] : world->view<Location, AgentRadius>()) {
			if (!frame.reaches(location.point)) {
				continue;
			}
			const glm::vec2 standing = frame.meters(location.point);
			if (!band->overlaps(standing, radius.radiusMeters)) {
				continue;
			}
			const auto side = std::find_if(sides.begin(), sides.end(), [&](const construction::WallStand& stand) { return stand.onSide(location.point); });
			const glm::vec2 outward = side != sides.end() ? side->outward : sides.front().outward;
			const glm::vec2 steppedOut = band->stepOut(standing, radius.radiusMeters, outward);
			setPosition(*world, agent, frame.point(steppedOut));
			LOG_DEBUG(
				Engine, "[Action] Entity %llu stepped out of wall %llu as it completes, to %s", static_cast<unsigned long long>(agent),
				static_cast<unsigned long long>(segment->id), pointText(frame.point(steppedOut)).c_str()
			);
		}
		return true;
	}

} // namespace ecs
