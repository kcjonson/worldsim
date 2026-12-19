#include "WorldSource.h"

#include "EntityPosition.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/ResourceStack.h"
#include "components/Transform.h"
#include "systems/TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>

#include <algorithm>
#include <ecs/components/Location.h>

namespace ecs {

	std::optional<double> worldSourceRegrowingUntil(assets::PlacementExecutor& placement, uint32_t defNameId, glm::vec2 at, double now) {
		return placement.regrowthReadyAt(at, defNameId, now);
	}

	void makeLoosePile(World& world, EntityID entity, uint32_t defNameId, glm::vec2 position, uint32_t quantity) {
		world.addComponent<ResourceStack>(entity, ResourceStack{quantity});
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->loosePiles().add(entity, defNameId, playFramePoint(position));
		}
	}

	void destroyWorldEntity(World& world, EntityID entity) {
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->loosePiles().remove(entity);
		}
		world.destroyEntity(entity);
	}

	ActionSystem::SourceState takeWorldSource(
		assets::PlacementExecutor& placement,
		World&					   world,
		std::vector<EntityID>&	   pendingRemoval,
		const std::string&		   defName,
		glm::vec2				   at,
		ActionSystem::SourceTake   take,
		float					   regrowthSeconds
	) {
		using State = ActionSystem::SourceState;
		using Take = ActionSystem::SourceTake;
		const auto	coord = playFramePoint(at).chunk();
		const auto* index = placement.getChunkIndex(coord);
		const bool	placed = index != nullptr && index->contains(at, defName);

		EntityID spawned = kInvalidEntity;
		if (!placed) {
			constexpr float kSpawnedMatchEps = 0.25F;
			for (auto [entity, positionLocation, appearance] : world.view<Location, Appearance>()) {
				const glm::vec2 position = ecs::playFrameMeters(positionLocation.point);
				// A loose pile is found only through LoosePileIndex: one missing from it is gone, and
				// taking a neighbouring pile here would remove it whole for one pickup's pay.
				if (world.getComponent<ResourceStack>(entity) != nullptr) {
					continue;
				}
				const glm::vec2 d = position - at;
				if (appearance.defName == defName && d.x * d.x + d.y * d.y <= kSpawnedMatchEps * kSpawnedMatchEps &&
					std::ranges::find(pendingRemoval, entity) == pendingRemoval.end()) {
					spawned = entity;
					break;
				}
			}
		}
		if (!placed && spawned == kInvalidEntity) {
			return State::Gone;
		}

		const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(defName);
		// With nothing regrowing there is nothing to read, and no clock is asked for.
		const bool regrowing =
			placement.regrowthEntryCount() > 0 && worldSourceRegrowingUntil(placement, defNameId, at, simulationSeconds(world)).has_value();
		if (take == Take::Remove) {
			if (placed) {
				placement.removeEntity(coord, at, defName);
			} else {
				pendingRemoval.push_back(spawned);
				placement.forgetEntityState(at, defName);
			}
		} else if (take == Take::Regrow && !regrowing) {
			placement.startRegrowth(at, defNameId, simulationSeconds(world), regrowthSeconds);
		}
		return regrowing ? State::OnCooldown : State::Ready;
	}

} // namespace ecs
