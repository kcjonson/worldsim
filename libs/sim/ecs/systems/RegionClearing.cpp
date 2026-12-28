#include "RegionClearing.h"

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "ConstructionSystem.h"
#include "DoorSystem.h"
#include "Doorway.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../ClothesChange.h"
#include "../EntityPosition.h"
#include "../GroundOffSites.h"
#include "../Ownership.h"
#include "../WhereItGoes.h"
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
#include <fields/FieldStore.h>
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
		constexpr float		   kRoundingMeters = static_cast<float>(kRoundingMillimeters) / geometry::kMillimetersPerMeter;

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

	std::vector<FootprintBounds> fieldFootprints(const fields::FieldStore& fieldStore) {
		std::vector<FootprintBounds> footprints;
		for (const fields::Field& field : fieldStore.all()) {
			footprints.emplace_back(field.outline);
		}
		return footprints;
	}

	std::vector<FootprintBounds>
	groundKeptClear(const construction::ConstructionWorld& constructionWorld, const fields::FieldStore* fieldStore) {
		std::vector<FootprintBounds> grounds = constructionSiteFootprints(constructionWorld);
		std::ranges::move(builtDoorways(constructionWorld), std::back_inserter(grounds));
		if (fieldStore != nullptr) {
			std::ranges::move(fieldFootprints(*fieldStore), std::back_inserter(grounds));
		}
		return grounds;
	}

	RegionClearing::SpotTriggers RegionClearing::triggersNow(World& world) const {
		const auto* navigation = world.tryGetSystem<NavigationSystem>();
		return {
			.structures = constructionWorld != nullptr ? constructionWorld->version() : 0,
			.fields = fieldStore != nullptr ? fieldStore->outlinesVersion() : 0,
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
		read(world, region);
		return {.nothingStanding = region.standing.empty() && region.isPlaced, .nothingLoose = region.loose.empty()};
	}

	void RegionClearing::followField(World& world, EntityID owner, const world::PointRing& outline) {
		auto field = regions.find(owner);
		if (field == regions.end() || field->second.outline.ring != outline) {
			Region fresh{.owner = owner, .outline = FootprintBounds{outline}, .purpose = MarkedFor::Field, .standing = {}, .loose = {}};
			field = regions.insert_or_assign(owner, std::move(fresh)).first;
		}
		read(world, field->second);
	}

	FieldLeft RegionClearing::leftOn(EntityID owner) const {
		const auto field = regions.find(owner);
		return field != regions.end() ? leftOf(field->second) : FieldLeft{};
	}

	FieldLeft RegionClearing::wouldClear(World& world, const world::PointRing& outline) {
		Region region{.outline = FootprintBounds{outline}, .purpose = MarkedFor::Field, .standing = {}, .loose = {}};
		read(world, region);
		return leftOf(region);
	}

	FieldLeft RegionClearing::leftOf(const Region& region) {
		FieldLeft left{.standing = {}, .loose = static_cast<uint32_t>(region.loose.size()) + region.leftLying, .isKnown = region.isPlaced};
		for (const OnRegion& thing : region.standing) {
			auto kind = std::ranges::find(left.standing, thing.defNameId, &FieldLeft::Kind::defNameId);
			if (kind == left.standing.end()) {
				kind = left.standing.insert(kind, {.defNameId = thing.defNameId});
			}
			++kind->count;
		}
		return left;
	}

	void RegionClearing::read(World& world, Region& region) {
		region.standing.clear();
		region.loose.clear();
		region.leftLying = 0;
		if (!region.outline.ring.empty()) {
			std::vector<geometry::globe::Place> corners;
			corners.reserve(region.outline.ring.size());
			std::ranges::transform(region.outline.ring, std::back_inserter(corners), [](const world::WorldPoint& corner) {
				return corner.place();
			});
			const auto around = geometry::globe::boxRound(world::WorldGrid::active().planet(), corners).grown(kRoundingMillimeters);
			findLoose(world, [&](const Lying& each) {
				return each.box.meets(around) && region.outline.contains(each.point) ? &region : nullptr;
			});
		}
		const bool holdsPlaced = region.purpose == MarkedFor::BuildSite || region.purpose == MarkedFor::Field;
		region.isPlaced = !holdsPlaced || findPlaced(world, region);
	}

	void RegionClearing::lookAtLoose(World& world) {
		if (hasLooked) {
			return;
		}
		hasLooked = isPassing;
		piles.clear();
		crates.clear();
		storageByKind.clear();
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

	bool RegionClearing::isSeenToByOthers(
		const World& world, const ResourceStack& stack, uint32_t defNameId, const world::WorldPoint& at
	) {
		if (stack.uniqueItem != kInvalidEntity && isLaidBy(world, stack.uniqueItem)) {
			return true;
		}
		if (!mayTake(world, kInvalidEntity, stack.uniqueItem)) {
			return !storageFor(world, stack.uniqueItem, kInvalidEntity, at, kWorkDistanceLimitMeters).empty();
		}
		return isTakenToStorage(world, defNameId, at);
	}

	bool RegionClearing::isTakenToStorage(const World& world, uint32_t defNameId, const world::WorldPoint& at) {
		auto taking = storageByKind.find(defNameId);
		if (taking == storageByKind.end()) {
			taking = storageByKind.emplace(defNameId, storageTaking(world, defNameId)).first;
		}
		return std::ranges::any_of(taking->second, [&at](const world::WorldPoint& container) {
			return metersApart(at, container) <= kWorkDistanceLimitMeters;
		});
	}

	void RegionClearing::findPile(World& world, Region& region, const Lying& pile) {
		const auto* stack = world.getComponent<ResourceStack>(pile.thing);
		const auto* appearance = world.getComponent<Appearance>(pile.thing);
		if (stack == nullptr || appearance == nullptr || stack->quantity == 0) {
			return;
		}
		const uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(appearance->defName);
		if (region.purpose == MarkedFor::Field &&
			(isSeenToByOthers(world, *stack, defNameId, pile.point) || doorwayClearedOf(world, pile.thing).has_value())) {
			++region.leftLying;
			return;
		}
		// Somebody's own thing is no material, and stays his where it is set down.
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
		if (region.purpose == MarkedFor::Field && doorwayClearedOf(world, crate.thing).has_value()) {
			++region.leftLying;
			return;
		}
		region.loose.push_back({.defNameId = defNameId, .position = crate.point, .crate = crate.thing});
	}

	std::optional<RegionClearing::ClearedDoorway> RegionClearing::doorwayClearedOf(const World& world, EntityID thing) const {
		const auto*									 doors = world.tryGetSystem<DoorSystem>();
		const std::optional<construction::OpeningId> door = doors != nullptr ? doors->doorwayReachedBy(thing) : std::nullopt;
		const auto* opening = door.has_value() && constructionWorld != nullptr ? constructionWorld->getOpening(*door) : nullptr;
		if (opening == nullptr) {
			return std::nullopt;
		}
		const auto*					 blueprint = world.getComponent<StructureBlueprint>(opening->entity);
		const std::optional<Doorway> doorway = Doorway::of(*constructionWorld, *opening);
		if (blueprint == nullptr || blueprint->demolishing || !doorway.has_value()) {
			return std::nullopt;
		}
		return ClearedDoorway{.door = opening->entity, .corners = doorway->corners};
	}

	bool RegionClearing::findPlaced(World& world, Region& region) {
		const auto&				  assetRegistry = assets::AssetRegistry::Get();
		const StructureBlueprint* blueprint = blueprintOf(world, region.owner, region.purpose);
		const bool				  isField = region.purpose == MarkedFor::Field;
		const auto				  isWanted = [&](uint32_t defNameId) {
			   return blueprint != nullptr && blueprint->remaining(assetRegistry.getDefName(defNameId)) > 0;
		};
		// On a field by where it stands; on a site inside the ring, or with a body reaching over its edge from outside.
		const auto check = [&](uint32_t defNameId, world::WorldPoint at, const assets::PlacedEntity& placed) {
			const bool stands = assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable);
			if ((stands || (canBeCarriedOff(world, defNameId) && !isWanted(defNameId))) &&
				(isField ? region.outline.contains(at) : region.outline.overlappedBy(assetRegistry, at, placed))) {
				if (isField && !stands && isTakenToStorage(world, defNameId, at)) {
					++region.leftLying;
					return;
				}
				(stands ? region.standing : region.loose).push_back({.defNameId = defNameId, .position = at});
			}
		};

		spawnedHarvestables.refresh(world, assetRegistry);
		for (const SpawnedHarvestables::Entry& spawned : spawnedHarvestables.all()) {
			check(spawned.defNameId, spawned.point, spawned.placed);
		}

		if (placementExecutor == nullptr || ground == nullptr) {
			return true;
		}
		// Grass outnumbers all else and is never cleared: its name is looked up once a run of it, and its point, most of
		// the cost of a read, never made.
		const std::string*	   lastLeft = nullptr;
		bool				   isPlaced = true;
		const world::PointRing corners = siteCorners(region.outline, isField ? kRoundingMeters : siteScanReachMeters());
		const world::CornerBox box = world::boxRound(corners);
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
			// A chunk whose flora isn't placed yet may hold a blocker: not known clear, so the site waits.
			const assets::SpatialIndex* index = placementExecutor->getChunkIndex(coord);
			if (!ground->isPlaced(coord, world::globe::GroundScope::Simulation) || index == nullptr) {
				isPlaced = false;
				continue;
			}
			const world::BoxInChunk inChunk = world::WorldGrid::active().boxInChunk(coord, box.low, glm::vec2(box.size));
			for (const assets::PlacedEntity* placed : index->queryBox(inChunk.low, glm::vec2(inChunk.high - inChunk.low))) {
				const std::string& name = placed->defName;
				if (lastLeft != nullptr && name == *lastLeft) {
					continue;
				}
				const uint32_t defNameId = assetRegistry.getDefNameId(name);
				if (assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) || canBeCarriedOff(world, defNameId)) {
					check(defNameId, placed->point(coord), *placed);
				} else {
					lastLeft = &name;
				}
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
		const bool		   groundChanged = now.structures != spotsFoundAt.structures || now.fields != spotsFoundAt.fields ||
								   now.closedDoors != spotsFoundAt.closedDoors;
		const bool		   meshChanged = now.meshEpoch != spotsFoundAt.meshEpoch;
		std::optional<GroundOffSites> offSites;
		for (const OnRegion& thing : region.loose) {
			const Mark*						 mark = marks->registry().find(placeKey(thing.position, thing.defNameId));
			std::optional<world::WorldPoint> setDownAt = mark != nullptr && !groundChanged ? mark->setDownAt : std::nullopt;
			const bool						 foundNone =
				mark != nullptr && !groundChanged && !meshChanged && std::ranges::find(mark->regions, owner) != mark->regions.end();
			if (!setDownAt.has_value() && !foundNone) {
				++setDownSearchCount;
				if (!offSites.has_value()) {
					// A doorway is mostly indoors: the floor beside it will do.
					const bool offFloors = region.purpose != MarkedFor::Doorway;
					offSites.emplace(groundKeptClear(*constructionWorld, fieldStore), *constructionWorld, kSetDownMarginMeters, offFloors);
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
				const std::optional<ClearedDoorway> doorway = doorwayClearedOf(world, each.thing);
				if (!doorway.has_value()) {
					return nullptr;
				}
				return &regions
							.try_emplace(
								doorway->door,
								Region{
									.owner = doorway->door,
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
