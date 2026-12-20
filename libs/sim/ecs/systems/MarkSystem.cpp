#include "MarkSystem.h"

#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/SourceReachMemo.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <utility>

namespace ecs {

	void MarkSystem::completed(const MarkTarget& target) {
		marks.unmark(target);
	}

	bool MarkSystem::targetGone(const Mark& mark) const {
		if (const MoverKey* creature = mark.creature()) {
			return !world->isAlive(creature->entity);
		}
		if (placementExecutor == nullptr) {
			return false;
		}
		const assets::SpatialIndex* index = placementExecutor->getChunkIndex(world::heldChunkOf(mark.position));
		if (index == nullptr) {
			return false;
		}
		return !index->contains(mark.position, assets::AssetRegistry::Get().getDefName(mark.defNameId));
	}

	void MarkSystem::gatherColony(Colony& colony) const {
		for (auto [entity, memory, inventory] : world->view<Memory, Inventory>()) {
			if (isColonyMember(*world, entity)) {
				colony.members.push_back(
					{.memory = &memory, .inventory = &inventory, .reach = world->getComponent<SourceReachMemo>(entity)}
				);
			}
		}
	}

	// Each wait is the decision's own gate, asked of the colony as a whole: the tool gate (holdsToolToCut's toolToCut),
	// regrowth (worldSourceRegrowingUntil), and the reach verdict (SourceReachMemo::hasVerdict). A creature waits to be
	// seen and for a way to it, its verdict under its own key (creatureVerdictKey); no tool hunts it yet, and it regrows
	// nothing.
	MarkWait MarkSystem::waitOf(const Mark& mark, Colony& colony, double now) const {
		if (const MoverKey* creature = mark.creature()) {
			const PlaceKey verdict = creatureVerdictKey(creature->entity);
			bool		   seen = false;
			bool		   wayKnown = false;
			for (const Colony::Member& member : colony.members) {
				if (member.memory->knowsDynamicEntity(creature->entity)) {
					seen = true;
					wayKnown = wayKnown || member.reach == nullptr || !member.reach->hasVerdict(verdict);
				}
			}
			return !seen ? MarkWait::Unseen : wayKnown ? MarkWait::None : MarkWait::Unreachable;
		}
		const PlaceKey&				 target = std::get<PlaceKey>(mark.target);
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		bool						 known = false;
		bool						 wayKnown = false;
		for (const Colony::Member& member : colony.members) {
			if (member.memory->getWorldEntity(target) == nullptr) {
				continue;
			}
			known = true;
			wayKnown = wayKnown || member.reach == nullptr || !member.reach->hasVerdict(target);
		}
		if (!known) {
			return MarkWait::Unseen;
		}
		const std::string& tool = toolToCut(registry.getDefinitionById(mark.defNameId));
		if (!tool.empty()) {
			auto [held, asked] = colony.toolHeld.try_emplace(tool, false);
			if (asked) {
				for (const Colony::Member& member : colony.members) {
					if (inventoryHoldsToolType(*member.inventory, registry, tool)) {
						held->second = true;
						break;
					}
				}
			}
			if (!held->second) {
				return MarkWait::NeedsTool;
			}
		}
		if (placementExecutor != nullptr && placementExecutor->regrowthEntryCount() > 0 &&
			worldSourceRegrowingUntil(*placementExecutor, mark.defNameId, mark.position, now).has_value()) {
			return MarkWait::NotRipe;
		}
		return wayKnown ? MarkWait::None : MarkWait::Unreachable;
	}

	void MarkSystem::readWaits(bool unreadOnly) {
		Colony										 colony;
		bool										 gathered = false;
		const double								 now = simulationSeconds(*world);
		std::vector<std::pair<MarkTarget, MarkWait>> waits;
		for (const auto& [target, mark] : marks.all()) {
			if (unreadOnly && mark.waitRead) {
				continue;
			}
			if (!gathered) {
				gatherColony(colony);
				gathered = true;
			}
			waits.emplace_back(target, waitOf(mark, colony, now));
		}
		for (const auto& [target, wait] : waits) {
			marks.setWait(target, wait);
		}
	}

	void MarkSystem::update(float /*deltaTime*/) {
		if (marks.empty()) {
			return;
		}
		// A mark goes with its thing, and with its goal when the goal registry was cleared under it (a new game): goal ids
		// start over then, so the goal under its id must be its own.
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		std::vector<MarkTarget> gone;
		std::vector<MarkTarget> orphaned;
		for (const auto& [target, mark] : marks.all()) {
			const GoalTask* goal = goals.getGoal(mark.goalId);
			if (goal == nullptr || !goal->marked.has_value() || goal->marked->key != target) {
				orphaned.push_back(target);
			} else if (targetGone(mark)) {
				gone.push_back(target);
			}
		}
		for (const MarkTarget& target : orphaned) {
			marks.forget(target);
		}
		for (const MarkTarget& target : gone) {
			marks.unmark(target);
		}
		const uint64_t version = marks.version();
		if (++frames >= kWaitInterval) {
			frames = 0;
			waitsReadAt = version;
			readWaits(false);
		} else if (version != waitsReadAt) {
			waitsReadAt = version;
			readWaits(true);
		}
	}

} // namespace ecs
