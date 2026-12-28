#include "RegionClearing.h"

#include "ActionSystem.h"
#include "ConstructionSystem.h"
#include "DoorSystem.h"
#include "Doorway.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../GroundOffSites.h"
#include "../Ownership.h"
#include "../World.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"

#include "nav/NavInputBuilder.h"

#include <construction/ConstructionWorld.h>

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/CornerBox.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundKeeper.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace ecs {

	namespace {

		/// How far outside its corners a footprint can still hold a point, for both are rounded in its frame.
		constexpr std::int64_t kRoundingMillimeters = 10;

		/// Whether a mark could have a thing of `defNameId` carried off; one nobody can lift never holds a site.
		bool canBeCarriedOff(World& world, uint32_t defNameId) {
			const auto& assetRegistry = assets::AssetRegistry::Get();
			auto*		marks = world.tryGetSystem<MarkSystem>();
			return !assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) &&
				   assetRegistry.hasCapability(defNameId, assets::CapabilityType::Carryable) && marks != nullptr &&
				   marks->regionKindOf(defNameId).valid();
		}

		/// Whether whoever carries `crate` is taking it somewhere for another goal than `goalId`.
		bool carriedElsewhere(World& world, EntityID crate, uint64_t goalId) {
			for (const auto& [colonist, inventory, task] : world.view<Inventory, Task>()) {
				if (inventory.carryingPackagedEntity == static_cast<uint64_t>(crate)) {
					return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.target.entity() == crate &&
						   task.chain.goal.goalId != goalId;
				}
			}
			return true;
		}

		/// The blueprint whose materials stay on the ground of `owner`; null for any but a building site.
		const StructureBlueprint* blueprintOf(World& world, EntityID owner, MarkedFor purpose) {
			return purpose == MarkedFor::BuildSite ? world.getComponent<StructureBlueprint>(owner) : nullptr;
		}

	} // namespace

	float siteScanReachMeters() {
		return nav::placedObstacleReachMeters(assets::AssetRegistry::Get());
	}

	world::PointRing siteCorners(const FootprintBounds& site, float reach) {
		const auto widening = static_cast<std::int64_t>(std::ceil(reach * static_cast<float>(geometry::kMillimetersPerMeter)));
		const auto low = site.lowest - geometry::Vec2i64{widening, widening};
		const auto high = site.highest + geometry::Vec2i64{widening, widening};
		return site.frame.ring({low, {high.x, low.y}, high, {low.x, high.y}});
	}

	std::vector<FootprintBounds> groundKeptClear(const construction::ConstructionWorld& constructionWorld) {
		std::vector<FootprintBounds> grounds = constructionSiteFootprints(constructionWorld);
		std::ranges::move(builtDoorways(constructionWorld), std::back_inserter(grounds));
		return grounds;
	}

	RegionClearing::SpotTriggers RegionClearing::triggersNow(World& world) const {
		const auto* navigation = world.tryGetSystem<NavigationSystem>();
		return {
			.structures = constructionWorld != nullptr ? constructionWorld->version() : 0,
			.closedDoors = navigation != nullptr ? navigation->closedDoorsRevision() : 0,
			.meshEpoch = navigation != nullptr ? navigation->navMesh().epoch() : 0,
		};
	}

	void RegionClearing::beginPass(World& world) {
		passBeganAt = triggersNow(world);
		isPassing = true;
		hasLooked = false;
	}

	void RegionClearing::endPass() {
		spotsFoundAt = passBeganAt;
		isPassing = false;
		hasLooked = false;
	}

	RegionClearing::Left RegionClearing::follow(World& world, EntityID owner, const FootprintBounds& outline, MarkedFor purpose) {
		Region& region =
			regions.insert_or_assign(
					   owner, Region{.owner = owner, .outline = outline, .purpose = purpose, .standing = {}, .loose = {}}
			).first->second;
		if (!outline.ring.empty()) {
			std::vector<geometry::globe::Place> corners;
			corners.reserve(outline.ring.size());
			std::ranges::transform(outline.ring, std::back_inserter(corners), [](const world::WorldPoint& corner) {
				return corner.place();
			});
			const auto around = geometry::globe::boxRound(world::WorldGrid::active().planet(), corners).grown(kRoundingMillimeters);
			findLoose(world, [&](const Lying& each) {
				return each.box.meets(around) && region.outline.contains(each.point) ? &region : nullptr;
			});
		}
		const bool isPlaced = purpose != MarkedFor::BuildSite || findPlaced(world, region);
		return {.nothingStanding = region.standing.empty() && isPlaced, .nothingLoose = region.loose.empty()};
	}

	void RegionClearing::lookAtLoose(World& world) {
		if (hasLooked) {
			return;
		}
		hasLooked = isPassing;
		piles.clear();
		crates.clear();
		const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
		const auto					   lyingAt = [&planet](EntityID thing, const world::WorldPoint& point) {
			const geometry::globe::SpaceBox box = geometry::globe::boxAt(planet, geometry::globe::directionOf(point.place()));
			return Lying{.thing = thing, .point = point, .box = box};
		};
		for (const auto& [pile, stack, location, appearance] : world.view<ResourceStack, Location, Appearance>()) {
			piles.push_back(lyingAt(pile, location.point));
		}
		for (const auto& [crate, packaged, location, appearance] : world.view<Packaged, Location, Appearance>()) {
			crates.push_back(lyingAt(crate, location.point));
		}
	}

	template <typename RegionOf>
	void RegionClearing::findLoose(World& world, const RegionOf& regionOf) {
		lookAtLoose(world);
		for (const Lying& pile : piles) {
			if (Region* region = regionOf(pile)) {
				findPile(world, *region, pile);
			}
		}
		for (const Lying& crate : crates) {
			if (Region* region = regionOf(crate)) {
				findCrate(world, *region, crate);
			}
		}
	}

	void RegionClearing::findPile(World& world, Region& region, const Lying& pile) const {
		const auto* stack = world.getComponent<ResourceStack>(pile.thing);
		const auto* appearance = world.getComponent<Appearance>(pile.thing);
		if (stack == nullptr || appearance == nullptr || stack->quantity == 0) {
			return;
		}
		// Somebody's own thing is no material, and stays his where it is set down.
		const uint32_t			  defNameId = assets::AssetRegistry::Get().getDefNameId(appearance->defName);
		const bool				  shared = mayTake(world, kInvalidEntity, stack->uniqueItem);
		const StructureBlueprint* blueprint = blueprintOf(world, region.owner, region.purpose);
		if (canBeCarriedOff(world, defNameId) && !(shared && blueprint != nullptr && blueprint->remaining(appearance->defName) > 0)) {
			region.loose.push_back({.defNameId = defNameId, .position = pile.point});
		}
	}

	void RegionClearing::findCrate(World& world, Region& region, const Lying& crate) const {
		const auto* marks = world.tryGetSystem<MarkSystem>();
		const auto* packaged = world.getComponent<Packaged>(crate.thing);
		const auto* appearance = world.getComponent<Appearance>(crate.thing);
		if (marks == nullptr || !marks->crateKind().valid() || packaged == nullptr || appearance == nullptr) {
			return;
		}
		// A crate this near its placement counts as there already (haveMet), so nobody would lift it.
		if (const auto& bound = packaged->targetPosition;
			bound.has_value() &&
			(region.outline.contains(*bound) || world::distanceMeters(*bound, crate.point) <= ActionSystem::kSameSpotMeters)) {
			return;
		}
		const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(appearance->defName);
		if (packaged->beingCarried) {
			const Mark* mark = marks->registry().find(placeKey(crate.point, defNameId));
			if (mark == nullptr || mark->crate != crate.thing || carriedElsewhere(world, crate.thing, mark->goalId)) {
				return;
			}
		}
		region.loose.push_back({.defNameId = defNameId, .position = crate.point, .crate = crate.thing});
	}

	bool RegionClearing::findPlaced(World& world, Region& site) {
		const auto&				  assetRegistry = assets::AssetRegistry::Get();
		const StructureBlueprint* blueprint = blueprintOf(world, site.owner, site.purpose);
		const auto				  isWanted = [&](uint32_t defNameId) {
			   return blueprint != nullptr && blueprint->remaining(assetRegistry.getDefName(defNameId)) > 0;
		};
		// Inside the ring, or with a body reaching over its edge from outside.
		const auto check = [&](uint32_t defNameId, world::WorldPoint at, const assets::PlacedEntity& placed) {
			const bool stands = assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable);
			if ((stands || (canBeCarriedOff(world, defNameId) && !isWanted(defNameId))) &&
				site.outline.overlappedBy(assetRegistry, at, placed)) {
				(stands ? site.standing : site.loose).push_back({.defNameId = defNameId, .position = at});
			}
		};

		spawnedHarvestables.refresh(world, assetRegistry);
		for (const SpawnedHarvestables::Entry& spawned : spawnedHarvestables.all()) {
			check(spawned.defNameId, spawned.point, spawned.placed);
		}

		if (placementExecutor == nullptr || ground == nullptr) {
			return true;
		}
		bool				   isPlaced = true;
		const world::PointRing corners = siteCorners(site.outline, siteScanReachMeters());
		const world::CornerBox box = world::boxRound(corners);
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
			// A chunk whose flora isn't placed yet may hold a blocker: not known clear, so the site waits.
			if (!ground->isPlaced(coord, world::globe::GroundScope::Simulation) || placementExecutor->getChunkIndex(coord) == nullptr) {
				isPlaced = false;
				continue;
			}
			for (const assets::PlacementExecutor::PlacedHit& hit : placementExecutor->placedIn(coord, box.low, glm::vec2(box.size))) {
				check(assetRegistry.getDefNameId(hit.entity->defName), hit.point, *hit.entity);
			}
		}
		return isPlaced;
	}

	void RegionClearing::mark(World& world, EntityID owner, std::optional<uint64_t> rootGoalId) {
		auto* marks = world.tryGetSystem<MarkSystem>();
		if (marks == nullptr) {
			// What stands on the site still holds it, so with no mark system nothing would ever clear it.
			if (!warnedNoMarks) {
				LOG_WARNING(Engine, "[Construction] No mark system: a site's ground is never marked for clearing");
				warnedNoMarks = true;
			}
			return;
		}
		const Region&			 region = regions.at(owner);
		std::vector<RegionThing> things;
		things.reserve(region.standing.size() + region.loose.size());
		for (const OnRegion& thing : region.standing) {
			things.push_back({.kind = marks->regionKindOf(thing.defNameId), .defNameId = thing.defNameId, .position = thing.position});
		}
		const SpotTriggers now = triggersNow(world);
		const bool		   structuresChanged = now.structures != spotsFoundAt.structures || now.closedDoors != spotsFoundAt.closedDoors;
		const bool		   meshChanged = now.meshEpoch != spotsFoundAt.meshEpoch;
		std::optional<GroundOffSites> offSites;
		for (const OnRegion& thing : region.loose) {
			const Mark*						 mark = marks->registry().find(placeKey(thing.position, thing.defNameId));
			std::optional<world::WorldPoint> setDownAt = mark != nullptr && !structuresChanged ? mark->setDownAt : std::nullopt;
			const bool						 foundNone =
				mark != nullptr && !structuresChanged && !meshChanged && std::ranges::find(mark->regions, owner) != mark->regions.end();
			if (!setDownAt.has_value() && !foundNone) {
				++setDownSearchCount;
				if (!offSites.has_value()) {
					// A doorway is mostly indoors: the floor beside it will do.
					const bool offFloors = region.purpose != MarkedFor::Doorway;
					offSites.emplace(groundKeptClear(*constructionWorld), *constructionWorld, kSetDownMarginMeters, offFloors);
				}
				setDownAt = offSites->nearest(thing.position, world.tryGetSystem<NavigationSystem>());
			}
			things.push_back({
				.kind = thing.crate != kInvalidEntity ? marks->crateKind() : marks->regionKindOf(thing.defNameId),
				.defNameId = thing.defNameId,
				.position = thing.position,
				.setDownAt = setDownAt,
				.crate = thing.crate,
			});
		}
		marks->registry().keepRegion(
			MarkRegion{.owner = owner, .rootGoalId = rootGoalId, .footprint = region.outline}, things, simulationSeconds(world)
		);
	}

	void RegionClearing::drop(World& world, EntityID owner) {
		regions.erase(owner);
		if (auto* marks = world.tryGetSystem<MarkSystem>()) {
			marks->registry().dropRegion(owner);
		}
	}

	void RegionClearing::clearDoorways(World& world) {
		const auto* doors = world.tryGetSystem<DoorSystem>();
		if (doors == nullptr || constructionWorld == nullptr) {
			return;
		}
		std::vector<EntityID> before;
		std::erase_if(regions, [&before](const auto& each) {
			const bool isDoorway = each.second.purpose == MarkedFor::Doorway;
			if (isDoorway) {
				before.push_back(each.first);
			}
			return isDoorway;
		});
		if (doors->isAnyDoorwayReached()) {
			findLoose(world, [&](const Lying& each) -> Region* {
				const std::optional<construction::OpeningId> door = doors->doorwayReachedBy(each.thing);
				const auto*									 opening = door.has_value() ? constructionWorld->getOpening(*door) : nullptr;
				if (opening == nullptr) {
					return nullptr;
				}
				const auto*					 blueprint = world.getComponent<StructureBlueprint>(opening->entity);
				const std::optional<Doorway> doorway = Doorway::of(*constructionWorld, *opening);
				if (blueprint == nullptr || blueprint->demolishing || !doorway.has_value()) {
					return nullptr;
				}
				return &regions
							.try_emplace(
								opening->entity,
								Region{
									.owner = opening->entity,
									.outline = FootprintBounds{doorway->corners},
									.purpose = MarkedFor::Doorway,
									.standing = {},
									.loose = {}
								}
							)
							.first->second;
			});
		}
		for (const EntityID door : before) {
			if (const auto found = regions.find(door); found == regions.end() || found->second.loose.empty()) {
				drop(world, door);
			}
		}
		for (const auto& [owner, region] : regions) {
			if (region.purpose == MarkedFor::Doorway && !region.loose.empty()) {
				mark(world, owner, std::nullopt);
			}
		}
	}

} // namespace ecs
