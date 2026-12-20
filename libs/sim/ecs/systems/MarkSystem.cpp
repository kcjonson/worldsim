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
#include <assets/Entries.h>
#include <assets/placement/PlacementExecutor.h>
#include <cedar/utils/Log.h>
#include <world/coordinates/WorldGrid.h>

#include <utility>

namespace ecs {

	void MarkSystem::drawMarks() {
		// Unwired, the changes wait, so what was marked before the placement index arrived is drawn once it has.
		if (placementExecutor == nullptr || entries == nullptr) {
			return;
		}
		const std::vector<MarkRegistry::Change> changes = marks.takeChanges();
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const MarkRegistry::Change& change : changes) {
			const std::string_view kind = change.kind.valid() ? std::string_view(entries->marks[change.kind.index].id) : std::string_view{};
			placementExecutor->setMark(change.position, registry.getDefName(change.defNameId), kind);
		}
	}

	void MarkSystem::harvested(const PlaceKey& target, bool removed) {
		// A plant left standing to regrow is still on a region's ground: only the player's ask is done.
		const Mark* mark = marks.find(target);
		if (!removed && mark != nullptr && !mark->regions.empty()) {
			marks.unmark(target);
			return;
		}
		marks.settle(target);
	}

	assets::EntryHandle<assets::MarkEntry> MarkSystem::regionKindOf(uint32_t defNameId) {
		// A harvestable's order always names a kind (the load rejects one that doesn't), so only missing entries leave a
		// thing unmarked, and the site it stands on waits on it for good.
		if (entries == nullptr) {
			if (!warnedNoEntries) {
				LOG_WARNING(Engine, "[Mark] No entries wired: a region marks nothing, and its sites wait on what stands on them");
				warnedNoEntries = true;
			}
			return {};
		}
		const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinitionById(defNameId);
		if (definition == nullptr || !definition->capabilities.harvestable.has_value()) {
			return {};
		}
		return entries->findMark(definition->capabilities.harvestable->orderKind);
	}

	void MarkSystem::killed(const MoverKey& creature) {
		marks.settle(creature);
	}

	bool MarkSystem::targetGone(const Mark& mark) const {
		if (const MoverKey* creature = mark.creature()) {
			return !world->isAlive(creature->entity);
		}
		if (placementExecutor == nullptr) {
			return false;
		}
		const world::ChunkCoordinate coord = mark.position.chunk();
		const assets::SpatialIndex*  index = placementExecutor->getChunkIndex(coord);
		if (index == nullptr) {
			return false;
		}
		return !index->contains(
				   assets::metersInChunk(placementExecutor->placedGrid(), coord, mark.position),
				   assets::AssetRegistry::Get().getDefName(mark.defNameId)
			   ) &&
			   !spawned.holds(std::get<PlaceKey>(mark.target));
	}

	const SpawnedHarvestables& MarkSystem::spawnedHarvestables() {
		spawned.refresh(*world, assets::AssetRegistry::Get());
		return spawned;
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
		// A region's cut removes the thing whether it is ripe or not.
		if (mark.owner() == MarkOwner::Player && placementExecutor != nullptr && placementExecutor->regrowthEntryCount() > 0 &&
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
		drawMarks();
		if (marks.empty()) {
			return;
		}
		// A player's mark goes with its thing (a region's own scan keeps its marks to what stands on its ground, things
		// spawned outside the placement index included), and any mark with its goal when the goal registry was cleared under
		// it (a new game): goal ids start over then, so the goal under its id must be its own.
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		spawned.refresh(*world, assets::AssetRegistry::Get());
		std::vector<MarkTarget> gone;
		std::vector<MarkTarget> orphaned;
		for (const auto& [target, mark] : marks.all()) {
			const GoalTask* goal = goals.getGoal(mark.goalId);
			if (goal == nullptr || !goal->marked.has_value() || goal->marked->key != target) {
				orphaned.push_back(target);
			} else if (mark.owner() == MarkOwner::Player && targetGone(mark)) {
				gone.push_back(target);
			}
		}
		for (const MarkTarget& target : orphaned) {
			marks.forget(target);
		}
		for (const MarkTarget& target : gone) {
			marks.settle(target);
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
