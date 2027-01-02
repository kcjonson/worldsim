#include "WorldSource.h"

#include "ColonyClothing.h"
#include "ColonyMembership.h"
#include "KeptPlaces.h"
#include "EntityPosition.h"
#include "SpawnedThings.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/Appearance.h"
#include "components/Location.h"
#include "components/Memory.h"
#include "components/ResourceStack.h"
#include "components/Transform.h"
#include "systems/TimeSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>

#include <algorithm>
#include <utility>

namespace ecs {

	std::optional<double> worldSourceRegrowingUntil(assets::PlacementExecutor& placement, uint32_t defNameId, world::WorldPoint at, double now) {
		return placement.regrowthReadyAt(at, defNameId, now);
	}

	void makeLoosePile(World& world, EntityID entity, world::WorldPoint position, Goods goods) {
		const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(goods.defName());
		const auto*	   clock = world.tryGetSystem<TimeSystem>();
		ResourceStack& pile = world.addComponent<ResourceStack>(entity, ResourceStack{});
		pile.waitingSince = clock != nullptr ? std::optional(clock->simulationSeconds()) : std::nullopt;
		layOnPile(pile, std::move(goods));
		garmentMoved(world, world.getComponent<ResourceStack>(entity)->uniqueItem);
		rememberOwnTool(world, world.getComponent<ResourceStack>(entity)->uniqueItem);
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->loosePiles().add(entity, defNameId, position);
		}
	}

	Goods liftFromPile(ResourceStack& pile, const std::string& defName, uint32_t quantity) {
		const uint32_t lifted = std::min(quantity, pile.quantity);
		pile.quantity -= lifted;
		if (lifted == 0 || pile.uniqueItem == kInvalidEntity) {
			Goods goods{defName, lifted};
			goods.askedFor = pile.askedFor;
			return goods;
		}
		Goods goods{defName, lifted, {std::exchange(pile.uniqueItem, kInvalidEntity)}};
		goods.askedFor = pile.askedFor;
		return goods;
	}

	void layOnPile(ResourceStack& pile, Goods goods) {
		if (goods.empty()) {
			return;
		}
		if (!goods.uniqueItems().empty() && pile.quantity > 0) {
			return; // it needs a pile of its own; the goods log what is lost
		}
		if (goods.boundFor != kInvalidEntity) {
			pile.boundFor = goods.boundFor;
		}
		pile.askedFor = pile.askedFor || goods.askedFor;
		const HandedOver laid = goods.handOver(goods.quantity());
		pile.quantity += laid.quantity;
		pile.uniqueItem = laid.uniqueItem;
	}

	void rememberLandedPile(World& world, uint32_t defNameId, world::WorldPoint position, world::WorldPoint droppedFrom) {
		constexpr float kArmsReachMeters = 2.0F; // the step he may have taken since he let go of it
		const uint16_t	capabilities = assets::AssetRegistry::Get().getCapabilityMask(defNameId);
		for (auto [colonist, memory, member, location] : world.view<Memory, ColonyMember, Location>()) {
			if (world::distanceMeters(location.point, droppedFrom) <= kArmsReachMeters) {
				memory.rememberWorldEntity(position, defNameId, capabilities, KeptPlaces(world, colonist));
			}
		}
	}

	void forgetCutWork(World& world, const PlaceKey& thing) {
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->cutWork().forget(thing);
		}
	}

	void destroyWorldEntity(World& world, EntityID entity) {
		if (auto* actions = world.tryGetSystem<ActionSystem>()) {
			actions->loosePiles().remove(entity);
		}
		const auto* appearance = world.getComponent<Appearance>(entity);
		const auto* location = world.getComponent<Location>(entity);
		if (appearance != nullptr && location != nullptr) {
			forgetCutWork(world, placeKey(location->point, assets::AssetRegistry::Get().getDefNameId(appearance->defName)));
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
		const auto	coord = at.chunk();
		const auto* index = placement.getChunkIndex(coord);
		const bool	placed = index != nullptr && index->contains(world::WorldGrid::active().metersFromMiddle(coord, at), defName);

		EntityID spawned = kInvalidEntity;
		if (!placed) {
			constexpr float kSpawnedMatchEps = 0.25F;
			// A loose pile is no spawned thing: it is found only through LoosePileIndex, and one missing from it is gone, so
			// taking a neighbouring pile here would remove it whole for one pickup's pay.
			forEachSpawnedThing(world, [&](EntityID entity, world::WorldPoint point, const Appearance& appearance) {
				if (appearance.defName == defName && metersApart(at, point) <= kSpawnedMatchEps &&
					std::ranges::find(pendingRemoval, entity) == pendingRemoval.end()) {
					spawned = entity;
					return false;
				}
				return true;
			});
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
