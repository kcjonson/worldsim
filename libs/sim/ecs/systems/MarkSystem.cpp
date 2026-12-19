#include "MarkSystem.h"

#include "TimeSystem.h"

#include "../ColonyMembership.h"
#include "../InventoryMass.h"
#include "../World.h"
#include "../components/Inventory.h"
#include "../components/Memory.h"
#include "../components/SourceReachMemo.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/coordinates/WorldGrid.h>

#include <vector>

namespace ecs {

	void MarkSystem::harvested(const PlaceKey& target) {
		m_registry.unmark(target);
	}

	bool MarkSystem::targetGone(const Mark& mark) const {
		if (m_placementExecutor == nullptr) {
			return false;
		}
		const assets::SpatialIndex* index = m_placementExecutor->getChunkIndex(world::heldChunkOf(mark.position));
		if (index == nullptr) {
			return false;
		}
		return !index->contains(mark.position, assets::AssetRegistry::Get().getDefName(mark.defNameId));
	}

	MarkWait MarkSystem::waitOf(const Mark& mark, double now) const {
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* definition = registry.getDefinitionById(mark.defNameId);
		const std::string*			   tool = definition != nullptr && definition->capabilities.harvestable.has_value() &&
										  !definition->capabilities.harvestable->requiredToolType.empty()
												  ? &definition->capabilities.harvestable->requiredToolType
												  : nullptr;
		bool						   known = false;
		bool						   toolHeld = tool == nullptr;
		bool						   wayKnown = false;
		for (auto [entity, memory, inventory] : world->view<Memory, Inventory>()) {
			if (!isColonyMember(*world, entity)) {
				continue;
			}
			toolHeld = toolHeld || inventoryHoldsToolType(inventory, registry, *tool);
			if (memory.getWorldEntity(mark.target) == nullptr) {
				continue;
			}
			known = true;
			const auto* reach = world->getComponent<SourceReachMemo>(entity);
			wayKnown = wayKnown || reach == nullptr || !reach->hasVerdict(mark.target);
		}
		if (!known) {
			return MarkWait::Unseen;
		}
		if (!toolHeld) {
			return MarkWait::NeedsTool;
		}
		if (m_placementExecutor != nullptr && m_placementExecutor->regrowthEntryCount() > 0 &&
			m_placementExecutor->regrowthReadyAt(mark.position, mark.defNameId, now).has_value()) {
			return MarkWait::NotRipe;
		}
		return wayKnown ? MarkWait::None : MarkWait::Unreachable;
	}

	void MarkSystem::update(float /*deltaTime*/) {
		if (m_registry.empty()) {
			return;
		}
		// A mark goes with its thing, and with its goal when the goal registry was cleared under it (a new game).
		const GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		std::vector<PlaceKey>	gone;
		std::vector<PlaceKey>	orphaned;
		for (const auto& [target, mark] : m_registry.all()) {
			if (goals.getGoal(mark.goalId) == nullptr) {
				orphaned.push_back(target);
			} else if (targetGone(mark)) {
				gone.push_back(target);
			}
		}
		for (const PlaceKey& target : orphaned) {
			m_registry.forget(target);
		}
		for (const PlaceKey& target : gone) {
			m_registry.unmark(target);
		}
		const uint64_t version = m_registry.version();
		if (++m_frames < kWaitInterval && version == m_waitsReadAt) {
			return;
		}
		m_frames = 0;
		m_waitsReadAt = version;
		const double							   now = simulationSeconds(*world);
		std::vector<std::pair<PlaceKey, MarkWait>> waits;
		for (const auto& [target, mark] : m_registry.all()) {
			waits.emplace_back(target, waitOf(mark, now));
		}
		for (const auto& [target, wait] : waits) {
			m_registry.setWait(target, wait);
		}
	}

} // namespace ecs
