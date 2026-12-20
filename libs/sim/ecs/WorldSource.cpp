#include "WorldSource.h"

#include "ColliderEntityIndex.h"
#include "World.h"
#include "components/AgentRadius.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Packaged.h"
#include "components/ResourceStack.h"
#include "components/Transform.h"
#include "systems/TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>

namespace ecs {

	std::optional<double> worldSourceRegrowingUntil(assets::PlacementExecutor& placement, uint32_t defNameId, world::WorldPoint at, double now) {
		return placement.regrowthReadyAt(at, defNameId, now);
	}

	void makeLoosePile(World& world, EntityID entity, uint32_t defNameId, world::WorldPoint position, uint32_t quantity) {
		world.addComponent<ResourceStack>(entity, ResourceStack{quantity});
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->loosePiles().add(entity, defNameId, position);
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
		world::WorldPoint		   at,
		ActionSystem::SourceTake   take,
		float					   regrowthSeconds
	) {
		using State = ActionSystem::SourceState;
		using Take = ActionSystem::SourceTake;
		const auto	coord = world::heldChunkOf(at);
		const auto* index = placement.getChunkIndex(coord);
		const bool	placed = index != nullptr && index->contains(at, defName);

		EntityID spawned = kInvalidEntity;
		if (!placed) {
			constexpr float kSpawnedMatchEps = 0.25F;
			for (auto [entity, location, appearance] : world.view<Location, Appearance>()) {
				// A loose pile is found only through LoosePileIndex: one missing from it is gone, and
				// taking a neighbouring pile here would remove it whole for one pickup's pay.
				if (world.getComponent<ResourceStack>(entity) != nullptr) {
					continue;
				}
				const glm::vec2 d = world::offset(at, location.point);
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

	bool isSpawnedHarvestable(const World& world, EntityID entity, const Appearance& appearance, const assets::AssetRegistry& registry) {
		if (world.hasComponent<ResourceStack>(entity) || world.hasComponent<AgentRadius>(entity) || world.hasComponent<Packaged>(entity)) {
			return false;
		}
		const assets::AssetDefinition* def = registry.getDefinition(appearance.defName);
		return def != nullptr && def->capabilities.harvestable.has_value();
	}

	void spawnedHarvestablesIn(
		const World& world, const assets::AssetRegistry& registry, world::WorldPoint low, glm::dvec2 size, std::vector<SpawnedHarvestable>& out
	) {
		world.visitEach<Appearance>([&](EntityID entity, const Appearance& appearance) {
			const Location* location = world.getComponent<Location>(entity);
			if (location == nullptr || !isSpawnedHarvestable(world, entity, appearance, registry)) {
				return true;
			}
			const glm::dvec2 from = world::offsetExact(low, location->point);
			if (from.x >= 0.0 && from.y >= 0.0 && from.x <= size.x && from.y <= size.y) {
				out.push_back({.entity = entity, .placed = spawnedPlacement(world, entity, location->point, appearance)});
			}
			return true;
		});
	}

	bool spawnedHarvestableAt(const World& world, const assets::AssetRegistry& registry, const PlaceKey& target) {
		const std::string& defName = registry.getDefName(target.defNameId);
		bool			   found = false;
		world.visitEach<Appearance>([&](EntityID entity, const Appearance& appearance) {
			if (appearance.defName != defName) {
				return true;
			}
			const Location* location = world.getComponent<Location>(entity);
			found = location != nullptr && placeKey(location->point, target.defNameId) == target &&
					isSpawnedHarvestable(world, entity, appearance, registry);
			return !found;
		});
		return found;
	}

} // namespace ecs
