#include "RegionClearing.h"

#include "AIDecisionSystem.h"
#include "ConstructionSystem.h"
#include "DoorSystem.h"
#include "Doorway.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "PlacedItemSystem.h"
#include "TimeSystem.h"
#include "UseRoom.h"

#include "../ClothesChange.h"
#include "../ColliderEntityIndex.h"
#include "../ColonyMembership.h"
#include "../EntityPosition.h"
#include "../GoalTaskRegistry.h"
#include "../Ownership.h"
#include "../WhereItGoes.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/WorkPriorities.h"

#include "nav/NavInputBuilder.h"

#include <construction/ConstructionWorld.h>
#include <construction/ItemClearance.h>

#include <assets/AssetRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <core/BoxTree.h>
#include <fields/FieldStore.h>
#include <fields/WorkedGround.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/CornerBox.h>
#include <world/coordinates/WorldGrid.h>
#include <world/globe/GroundKeeper.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ecs {

	namespace {

		/// How far outside its corners a footprint can still hold a point, for both are rounded in its frame.
		constexpr std::int64_t kRoundingMillimeters = 10;
		constexpr float		   kRoundingMeters = static_cast<float>(kRoundingMillimeters) / geometry::kMillimetersPerMeter;

		/// No more than one tile is read and marked in one update: 400 m2 in thick growth, all of it marked for the first time, is to
		/// stay under half a millisecond (BM_FieldClearing).
		constexpr std::int64_t kTileMillimeters = 20'000;
		/// What the last tile of a row may be longer by: a box comes out a little off the lengths drawn, being laid in the
		/// frame of its outline's first corner, and a tile for that alone would cost an update.
		constexpr std::int64_t kLongerMillimeters = 1'000;

		// More than any pile or crate reaches from its point.
		constexpr float kThingReachMeters = 3.0F;

		// Ground set down flush with a placement is not on it.
		constexpr float kFlushMeters = static_cast<float>(construction::kFlushToleranceMm) * 1e-3F + 1e-3F;

		// Off a placement's rectangle by this, a crate's point leaves all of the crate off it, whichever side it is on.
		constexpr float kPlacementRoomMeters = 0.75F;

		/// The rectangle with these corners, in `frame`.
		GroundBox boxWith(const world::Frame& frame, const world::PointRing& corners) {
			const glm::vec2 first = frame.meters(corners[0]);
			const glm::vec2 second = frame.meters(corners[1]);
			const glm::vec2 third = frame.meters(corners[2]);
			return {
				.center = (first + third) * 0.5F,
				.half = glm::vec2(glm::distance(first, second), glm::distance(second, third)) * 0.5F,
				.along = glm::normalize(second - first),
			};
		}

		std::int64_t tilesAlong(std::int64_t millimeters) {
			return std::max<std::int64_t>((millimeters - kLongerMillimeters + kTileMillimeters - 1) / kTileMillimeters, 1);
		}

		/// The corners of the box from `low` to `high`, widened by `reach` metres on every side.
		world::PointRing boxCorners(const world::Frame& frame, geometry::Vec2i64 low, geometry::Vec2i64 high, float reach) {
			const auto widening = static_cast<std::int64_t>(std::ceil(reach * static_cast<float>(geometry::kMillimetersPerMeter)));
			low = low - geometry::Vec2i64{widening, widening};
			high = high + geometry::Vec2i64{widening, widening};
			return frame.ring({low, {high.x, low.y}, high, {low.x, high.y}});
		}

		/// The corners of the ground that what is placed on the tile from `low` to `end` is looked for on: as far as a body
		/// could lean in from.
		world::PointRing tileCorners(const world::Frame& frame, geometry::Vec2i64 low, geometry::Vec2i64 end) {
			return boxCorners(frame, low, end, siteScanReachMeters());
		}

		/// The box round what has these corners.
		geometry::globe::SpaceBox boxOf(const world::PointRing& ring) {
			std::vector<geometry::globe::Place> corners;
			corners.reserve(ring.size());
			std::ranges::transform(ring, std::back_inserter(corners), [](const world::WorldPoint& corner) { return corner.place(); });
			return geometry::globe::boxRound(world::WorldGrid::active().planet(), corners).grown(kRoundingMillimeters);
		}

		/// `box`, and `meters` all round it.
		geometry::globe::SpaceBox widened(const geometry::globe::SpaceBox& box, float meters) {
			return box.grown(std::llround(meters * static_cast<float>(geometry::kMillimetersPerMeter)) + 1);
		}

		/// Whether what is placed of `defNameId` is cleared off a site or a field: cut, or carried off.
		bool isCleared(const assets::AssetRegistry& assetRegistry, uint32_t defNameId) {
			return assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) ||
				   assetRegistry.hasCapability(defNameId, assets::CapabilityType::Carryable);
		}

		/// Whether a read of a field looks at anything placed of `defName`: not at grass.
		bool isReadOnTiles(const assets::AssetRegistry& assetRegistry, uint32_t defNameId, const std::string& defName) {
			return isCleared(assetRegistry, defNameId) || collidesAtAnyAge(assetRegistry.getDefinition(defName));
		}

		/// Whether a mark could have a thing of `defNameId` carried off; one nobody can lift never holds a site.
		bool canBeCarriedOff(World& world, uint32_t defNameId) {
			const auto& assetRegistry = assets::AssetRegistry::Get();
			auto*		marks = world.tryGetSystem<MarkSystem>();
			return !assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) &&
				   assetRegistry.hasCapability(defNameId, assets::CapabilityType::Carryable) && marks != nullptr &&
				   marks->regionKindOf(defNameId).valid();
		}

		/// Whether the player lets anybody put goods of `defNameId` in storage; with nobody in the colony, yes.
		bool mayAnybodyStock(const World& world, uint32_t defNameId) {
			const auto* decisions = world.tryGetSystem<AIDecisionSystem>();
			if (decisions == nullptr) {
				return true;
			}
			GoalTask stocking; // as every storage container's goal is, to the work table
			stocking.type = GoalType::Haul;
			stocking.owner = GoalOwner::StorageGoalSystem;
			bool isAllowed = true;
			world.visitEach<ColonyMember>([&](EntityID colonist, const ColonyMember&) {
				isAllowed = !decisions->carryingForbidden(world.getComponent<WorkPriorities>(colonist), stocking, defNameId);
				return !isAllowed;
			});
			return isAllowed;
		}

		/// Whether the nav mesh joins the ground `from` lies on to a spot `container`, which stands at `at`, is used from. It
		/// reads walls as open. True while the ground at `from` isn't meshed: nobody can say yet.
		bool isJoinedToStorage(const World& world, const world::WorldPoint& from, EntityID container, const world::WorldPoint& at) {
			const auto* navigation = world.tryGetSystem<NavigationSystem>();
			if (navigation == nullptr || !navigation->hasMesh()) {
				return true;
			}
			// A stone in its own body lies on the ground beside it.
			const std::optional<world::WorldPoint> beside =
				navigation->isValidPosition(from) ? std::optional(from) : navigation->nearestPathablePoint(from);
			const geometry::nav::ComponentLabel label = beside.has_value() ? navigation->componentAt(*beside) : geometry::nav::kNoComponent;
			if (label == geometry::nav::kNoComponent) {
				return true;
			}
			const auto*					  items = world.tryGetSystem<PlacedItemSystem>();
			const PlacedItemIndex::Entry* item = items != nullptr ? items->items().find(container) : nullptr;
			if (item != nullptr && !item->pending && !item->world.useAreas.empty()) {
				return !item->judged || standPointIn(*navigation, item->frame, item->standing, from, label).has_value();
			}
			return navigation->hasStandPointOn(label, at, AgentRadius{}.radiusMeters);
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
		return boxCorners(site.frame, site.lowest, site.highest, reach);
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
			.placements = placementsVersion,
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
		const bool isPlacement = purpose == MarkedFor::Placement;
		if (const auto known = regions.find(owner); isPlacement && (known == regions.end() || !known->second.outline.sameOutline(outline))) {
			++placementsVersion;
		}
		Region& region =
			regions.insert_or_assign(
					   owner, Region{.owner = owner, .outline = outline, .purpose = purpose, .standing = {}, .loose = {}}
			).first->second;
		if (isPlacement) {
			region.spot = boxWith(outline.frame, outline.ring);
		}
		read(world, region, lookAtLoose(world));
		return {.nothingStanding = region.standing.empty() && region.isPlaced, .nothingLoose = region.loose.empty()};
	}

	bool RegionClearing::Region::holds(const world::WorldPoint& point) const {
		if (tile.has_value()) {
			if (!outline.frame.reaches(point)) {
				return false;
			}
			const geometry::Vec2i64 at = outline.frame.millimeters(point);
			if (at.x < tile->low.x || at.x >= tile->end.x || at.y < tile->low.y || at.y >= tile->end.y) {
				return false;
			}
		}
		return outline.contains(point);
	}

	bool RegionClearing::Region::isCoveredBy(const world::WorldPoint& point, const GroundBox& covered) const {
		return spot.has_value() && outline.frame.reaches(point) &&
			   groundBoxesMeet({0.0F, 0.0F}, *spot, outline.frame.meters(point), covered, -kFlushMeters);
	}

	void RegionClearing::beginFieldRound(World& world) {
		roundLoose = lookAtLoose(world);
	}

	bool RegionClearing::followField(World& world, EntityID owner, const world::PointRing& outline, uint64_t rootGoalId) {
		if (const auto known = followedFields.find(owner); known != followedFields.end() && known->second.region.outline.ring != outline) {
			drop(world, owner);
		}
		passOverRemovals();
		auto followed = followedFields.find(owner);
		if (followed == followedFields.end()) {
			Region fresh{.owner = owner, .outline = FootprintBounds{outline}, .purpose = MarkedFor::Field, .standing = {}, .loose = {}};
			FollowedField unread{.region = std::move(fresh), .leftSoFar = {}, .left = {}, .tiles = {}, .kept = {}};
			followed = followedFields.emplace(owner, std::move(unread)).first;
		}
		FollowedField&			field = followed->second;
		const geometry::Vec2i64 lowest = field.region.outline.lowest;
		const geometry::Vec2i64 highest = field.region.outline.highest;
		const std::int64_t		columns = tilesAlong(highest.x - lowest.x);
		const std::int64_t		rows = tilesAlong(highest.y - lowest.y);
		const auto				tileCount = static_cast<std::size_t>(columns * rows);
		// The last tile of a row or a column takes in the box's far edge.
		const auto tileAt = [&](std::size_t index) {
			const std::int64_t		column = static_cast<std::int64_t>(index) % columns;
			const std::int64_t		row = static_cast<std::int64_t>(index) / columns;
			const geometry::Vec2i64 low = lowest + geometry::Vec2i64{column * kTileMillimeters, row * kTileMillimeters};
			return Tile{
				.low = low,
				.end = {
					column + 1 == columns ? highest.x + 1 : low.x + kTileMillimeters,
					row + 1 == rows ? highest.y + 1 : low.y + kTileMillimeters,
				},
			};
		};
		if (field.tiles.empty()) {
			field.kept.resize(tileCount);
			for (std::size_t index = 0; index < tileCount; ++index) {
				const Tile tile = tileAt(index);
				field.tiles.push_back({.corners = boxCorners(field.region.outline.frame, tile.low, tile.end, 0.0F), .taken = {}});
			}
		}
		field.region.tile = tileAt(field.nextTile);
		KeptTile& kept = field.kept[field.nextTile];
		findUnkept(world, field.region, roundLoose);
		std::ranges::sort(field.region.taken);
		bool isOtherwiseTaken = field.region.taken != kept.takenBesides;
		if (ReadFrom now = readFrom(world, field.region, kept.from); kept.from != now) {
			Placed placed = findPlaced(world, field.region);
			++placedReadCount;
			// The index gives things in no lasting order, and what is kept must not tell when it was read.
			std::ranges::sort(placed.taken);
			for (std::vector<OnRegion>* things : {&placed.standing, &placed.carryable, &placed.fixed}) {
				std::ranges::sort(*things, [](const OnRegion& left, const OnRegion& right) {
					return std::tie(left.position, left.defNameId) < std::tie(right.position, right.defNameId);
				});
			}
			isOtherwiseTaken = isOtherwiseTaken || placed.taken != kept.placed.taken;
			kept.placed = std::move(placed);
			kept.from = std::move(now);
			// noteTaken goes by a body's box in the field's frame, so one off a tile's corner counts from up to a reach away along both
			// of the frame's axes, which one of the planet's can run between.
			kept.reached = widened(
				boxOf(boxCorners(field.region.outline.frame, field.region.tile->low, field.region.tile->end, 0.0F)),
				std::numbers::sqrt2_v<float> * siteScanReachMeters()
			);
		}
		addPlaced(world, field.region, kept.placed);
		if (field.nextTile == 0) {
			field.leftSoFar = {.standing = {}, .isKnown = true};
		}
		addLeft(field.leftSoFar, field.region);

		TileGround& tile = field.tiles[field.nextTile];
		tile.known = kept.placed.isTakenKnown;
		if (isOtherwiseTaken) {
			kept.takenBesides = field.region.taken;
			tile.taken = kept.placed.taken;
			std::ranges::copy(kept.takenBesides, std::back_inserter(tile.taken));
			++tile.revision;
		}

		const SpotTriggers now = triggersNow(world);
		if (!now.isSameGround(offFieldsAt)) {
			offFields.reset();
			offFieldsAt = now;
		}
		if (MarkSystem* marks = marksOf(world)) {
			MarkRegistry& registry = marks->registry();
			Matched		  matched;
			matched.things = thingsToMark(world, *marks, field.region, kept.spotsFoundAt, offFields);
			matched.rootGoalId = rootGoalId;
			matched.marks = registry.version();
			matched.otherTiles = field.changes;
			if (kept.matched != matched) {
				if (!kept.matched.has_value() || kept.matched->things != matched.things) {
					matched.otherTiles = ++field.changes;
				}
				registry.keepRegion(
					MarkRegion{.owner = owner, .rootGoalId = rootGoalId, .footprint = field.region.outline},
					matched.things,
					simulationSeconds(world),
					field.nextTile
				);
				matched.marks = registry.version();
				kept.matched = std::move(matched);
			}
		}
		kept.spotsFoundAt = now;

		if (++field.nextTile < tileCount) {
			return false;
		}
		field.nextTile = 0;
		field.left = std::exchange(field.leftSoFar, {});
		return true;
	}

	void RegionClearing::passOverRemovals() {
		if (placementExecutor == nullptr) {
			return;
		}
		if (!removals) {
			removals = placementExecutor->followRemovals();
			return;
		}
		struct Removed {
			world::ChunkCoordinate					 coord;
			std::uint64_t							 before = 0;
			std::uint64_t							 after = 0;
			std::optional<geometry::globe::SpaceBox> box; // none for a run of what no tile reads
		};
		std::vector<Removed> removed;
		const auto&			 assetRegistry = assets::AssetRegistry::Get();
		placementExecutor->readRemovals(removals, [&](const assets::PlacementExecutor::RemovedEntity& each) {
			if (isReadOnTiles(assetRegistry, assetRegistry.getDefNameId(each.defName), each.defName)) {
				const auto box = geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(each.point.place()));
				removed.push_back({.coord = each.coord, .before = each.indexBefore, .after = each.indexAfter, .box = box});
			} else if (!removed.empty() && !removed.back().box.has_value() && removed.back().after == each.indexBefore) {
				removed.back().after = each.indexAfter; // grass goes by the hundred where a floor is laid
			} else {
				removed.push_back({.coord = each.coord, .before = each.indexBefore, .after = each.indexAfter, .box = std::nullopt});
			}
		});
		if (removed.empty()) {
			return;
		}
		for (auto& [owner, field] : followedFields) {
			for (KeptTile& tile : field.kept) {
				if (!tile.from.has_value()) {
					continue;
				}
				for (const Removed& each : removed) {
					const auto chunk = std::ranges::find(tile.from->chunks, each.coord, &ReadFrom::Chunk::coord);
					if (chunk != tile.from->chunks.end() && chunk->index == each.before &&
						!(each.box.has_value() && each.box->meets(tile.reached))) {
						chunk->index = each.after;
					}
				}
			}
		}
	}

	FieldLeft RegionClearing::leftOn(EntityID owner) const {
		const auto field = followedFields.find(owner);
		return field != followedFields.end() ? field->second.left : FieldLeft{};
	}

	bool RegionClearing::isClear(EntityID owner) const {
		const auto field = followedFields.find(owner);
		return field != followedFields.end() && field->second.left.isClear();
	}

	std::span<const TileGround> RegionClearing::groundTaken(EntityID owner) const {
		const auto field = followedFields.find(owner);
		return field != followedFields.end() ? std::span<const TileGround>(field->second.tiles) : std::span<const TileGround>{};
	}

	std::vector<GroundTaken> RegionClearing::takenNow(World& world, EntityID owner, const world::PointRing& about) {
		const auto field = followedFields.find(owner);
		if (field == followedFields.end()) {
			return {};
		}
		const FootprintBounds&	outline = field->second.region.outline;
		const geometry::TreeBox box = fields::boxOf(outline.frame.millimeters(about));
		const Tile tile{
			.low = {std::llround(box.lowX), std::llround(box.lowY)}, .end = {std::llround(box.highX) + 1, std::llround(box.highY) + 1}
		};
		Region region{
							 .owner = owner,
							 .outline = outline,
							 .purpose = MarkedFor::Field,
							 .tile = tile,
							 .standing = {},
							 .loose = {}
		 };
		const geometry::globe::SpaceBox around = boxOf(boxCorners(outline.frame, tile.low, tile.end, 0.0F));
		const geometry::globe::Planet&	planet = world::WorldGrid::active().planet();
		const auto						holds = [&](const world::WorldPoint& point) {
			 return geometry::globe::boxAt(planet, geometry::globe::directionOf(point.place())).meets(around) && region.holds(point);
		};
		// Not by findLoose: whoever is to carry a thing off, it is in the way.
		for (const auto& [pile, stack, location, appearance] : world.view<ResourceStack, Location, Appearance>()) {
			if (stack.quantity > 0 && holds(location.point)) {
				region.taken.push_back({.position = location.point, .outline = {}});
			}
		}
		for (const auto& [crate, packaged, location, appearance] : world.view<Packaged, Location, Appearance>()) {
			if (!packaged.beingCarried && holds(location.point)) {
				region.taken.push_back({.position = location.point, .outline = {}});
			}
		}
		findSpawned(world, region, around);
		std::ranges::move(findPlaced(world, region).taken, std::back_inserter(region.taken));
		return std::move(region.taken);
	}

	void RegionClearing::turnUnder(const world::PointRing& about, const std::function<bool(const world::WorldPoint&)>& isWorked) {
		if (placementExecutor == nullptr) {
			return;
		}
		struct Growing {
			world::ChunkCoordinate chunk;
			world::WorldPoint	   point;
			std::string			   defName;
		};
		// Copied out first: a removal moves the entities the query points at.
		std::vector<Growing>   growing;
		const auto&			   assetRegistry = assets::AssetRegistry::Get();
		const world::CornerBox box = world::boxRound(about);
		for (const assets::PlacementExecutor::PlacedHit& hit : placementExecutor->placedIn(box.low, glm::vec2(box.size))) {
			const assets::AssetDefinition* const definition = assetRegistry.getDefinition(hit.entity->defName);
			if (definition != nullptr && definition->role == assets::AssetRole::Groundcover && isWorked(hit.point)) {
				growing.push_back({.chunk = hit.chunk, .point = hit.point, .defName = hit.entity->defName});
			}
		}
		for (const Growing& each : growing) {
			placementExecutor->removeEntity(each.chunk, each.point, each.defName);
		}
	}

	FieldLeft RegionClearing::wouldClear(World& world, const world::PointRing& outline) {
		Region region{.outline = FootprintBounds{outline}, .purpose = MarkedFor::Field, .standing = {}, .loose = {}};
		read(world, region, lookAtLoose(world));
		FieldLeft left{.standing = {}, .isKnown = true};
		addLeft(left, region);
		return left;
	}

	void RegionClearing::addLeft(FieldLeft& left, const Region& region) {
		left.loose += static_cast<uint32_t>(region.loose.size()) + region.leftLying;
		left.isKnown = left.isKnown && region.isPlaced;
		for (const std::vector<OnRegion>* things : {&region.standing, &region.fixed}) {
			for (const OnRegion& thing : *things) {
				auto kind = std::ranges::find(left.standing, thing.defNameId, &FieldLeft::Kind::defNameId);
				if (kind == left.standing.end()) {
					kind = left.standing.insert(kind, {.defNameId = thing.defNameId});
				}
				++kind->count;
			}
		}
	}

	void RegionClearing::read(World& world, Region& region, const LooseThings& looseThings) {
		findUnkept(world, region, looseThings);
		const bool isPlacement = region.purpose == MarkedFor::Placement;
		const bool holdsPlaced = isPlacement || region.purpose == MarkedFor::BuildSite || region.purpose == MarkedFor::Field;
		Placed	   placed = holdsPlaced ? findPlaced(world, region) : Placed{};
		if (isPlacement) {
			placed.standing.clear(); // the player was let place it over what grows there
		}
		addPlaced(world, region, placed);
	}

	void RegionClearing::findUnkept(World& world, Region& region, const LooseThings& looseThings) {
		storageByKind.clear();
		region.standing.clear();
		region.loose.clear();
		region.fixed.clear();
		region.leftLying = 0;
		region.taken.clear();
		geometry::globe::SpaceBox around{};
		if (!region.outline.ring.empty()) {
			const world::PointRing ring = region.tile.has_value()
											  ? boxCorners(region.outline.frame, region.tile->low, region.tile->end, 0.0F)
											  : region.outline.ring;
			around = boxOf(ring);
			const bool						isPlacement = region.purpose == MarkedFor::Placement;
			const geometry::globe::SpaceBox reached = isPlacement ? widened(around, kThingReachMeters) : around;
			findLoose(world, looseThings, [&](const Lying& each) -> Region* {
				if (!each.box.meets(reached) ||
					!(isPlacement ? region.isCoveredBy(each.point, groundOf(each.thing)) : region.holds(each.point))) {
					return nullptr;
				}
				const auto* location = world.getComponent<Location>(each.thing);
				return location != nullptr && location->point == each.point ? &region : nullptr;
			});
		}
		if (region.purpose == MarkedFor::BuildSite || region.purpose == MarkedFor::Field) {
			findSpawned(world, region, around);
		}
	}

	const RegionClearing::LooseThings& RegionClearing::lookAtLoose(World& world) {
		if (hasLooked) {
			return passLoose;
		}
		hasLooked = isPassing;
		passLoose.piles.clear();
		passLoose.crates.clear();
		const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
		const auto					   lyingAt = [&planet](EntityID thing, const world::WorldPoint& point) {
			const geometry::globe::SpaceBox box = geometry::globe::boxAt(planet, geometry::globe::directionOf(point.place()));
			return Lying{.thing = thing, .point = point, .box = box};
		};
		for (const auto& [pile, stack, location, appearance] : world.view<ResourceStack, Location, Appearance>()) {
			passLoose.piles.push_back(lyingAt(pile, location.point));
		}
		for (const auto& [crate, packaged, location, appearance] : world.view<Packaged, Location, Appearance>()) {
			passLoose.crates.push_back(lyingAt(crate, location.point));
		}
		return passLoose;
	}

	template <typename RegionOf>
	void RegionClearing::findLoose(World& world, const LooseThings& looseThings, const RegionOf& regionOf) {
		for (const Lying& pile : looseThings.piles) {
			if (Region* region = regionOf(pile)) {
				findPile(world, *region, pile);
			}
		}
		for (const Lying& crate : looseThings.crates) {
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
			return mayAnybodyStock(world, defNameId) && std::ranges::any_of(
				storageFor(world, stack.uniqueItem, kInvalidEntity, at, kWorkDistanceLimitMeters),
				[&](const StorageChoice& choice) {
					const auto* stands = world.getComponent<Location>(choice.container);
					return isInHaulingReach(choice.meters, choice.isShort) && stands != nullptr &&
						   isJoinedToStorage(world, at, choice.container, stands->point);
				}
			);
		}
		return isTakenToStorage(world, defNameId, at, isAwaitedInStorage(world, stack, defNameId));
	}

	bool RegionClearing::isTakenToStorage(const World& world, uint32_t defNameId, const world::WorldPoint& at, bool isAwaited) {
		auto taking = storageByKind.find(defNameId);
		if (taking == storageByKind.end()) {
			taking =
				storageByKind.emplace(defNameId, mayAnybodyStock(world, defNameId) ? storageTaking(world, defNameId) : std::vector<StorageTaking>{})
					.first;
		}
		return std::ranges::any_of(taking->second, [&](const StorageTaking& storage) {
			return isInHaulingReach(metersApart(at, storage.at), storage.isShort || isAwaited) &&
				   isJoinedToStorage(world, at, storage.container, storage.at);
		});
	}

	void RegionClearing::findPile(World& world, Region& region, const Lying& pile) {
		const auto* stack = world.getComponent<ResourceStack>(pile.thing);
		const auto* appearance = world.getComponent<Appearance>(pile.thing);
		if (stack == nullptr || appearance == nullptr || stack->quantity == 0) {
			return;
		}
		if (region.tile.has_value()) {
			region.taken.push_back({.position = pile.point, .outline = {}});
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
		if (region.tile.has_value() && packaged != nullptr && !packaged->beingCarried) {
			region.taken.push_back({.position = crate.point, .outline = {}});
		}
		if (marks == nullptr || !marks->crateKind().valid() || packaged == nullptr || appearance == nullptr) {
			return;
		}
		const auto& bound = packaged->targetPosition;
		// One that lies just where it goes is set up there, and leaves other ground then. A crate can cover more than what is in
		// it, so off another's spot it goes all the same.
		const bool isLeft = region.purpose == MarkedFor::Placement
								? crate.thing == region.owner
								: packaged->isAtTarget(crate.point) || (bound.has_value() && region.outline.contains(*bound));
		if (isLeft) {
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

	void RegionClearing::noteTaken(
		const Region& region, const world::WorldPoint& at, const assets::PlacedEntity& placed, std::vector<GroundTaken>& taken
	) {
		const auto&					   assetRegistry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = assetRegistry.getDefinition(placed.defName);
		if (def == nullptr || !region.outline.frame.reaches(at)) {
			return;
		}
		const auto colliders = nav::placedObstacleColliders(*def, placed.traits.ageClass);
		if (colliders.empty()) {
			if (region.holds(at)) {
				taken.push_back({.position = at, .outline = {}});
			}
			return;
		}
		const geometry::TreeBox tile = fields::boxOf({region.tile->low, region.tile->end});
		const geometry::Vec2i64 middle = region.outline.frame.millimeters(at);
		std::optional<bool>		isOnField; // the dear question, asked once an outline is on the tile
		for (const assets::CollisionShape& collider : colliders) {
			const auto reach =
				std::llround(nav::placedObstacleLocalReachMeters(collider) * std::abs(placed.scale) * static_cast<float>(geometry::kMillimetersPerMeter)) + 1;
			const geometry::Vec2i64 corner{reach, reach};
			if (!fields::boxOf({middle - corner, middle + corner}).meets(tile)) {
				continue;
			}
			world::PointRing outline = nav::placedObstacleRing(at, placed, collider);
			if (outline.empty() || !fields::boxOf(region.outline.frame.millimeters(outline)).meets(tile)) {
				continue;
			}
			if (!isOnField.has_value()) {
				isOnField = region.outline.overlappedBy(assetRegistry, at, placed);
			}
			if (*isOnField) {
				taken.push_back({.position = at, .outline = std::move(outline)});
			}
		}
	}

	void RegionClearing::noteInstalled(World& world, const Region& region, std::vector<GroundTaken>& taken) {
		const auto* navigation = world.tryGetSystem<NavigationSystem>();
		if (navigation == nullptr) {
			return;
		}
		const auto&				   assetRegistry = assets::AssetRegistry::Get();
		const ColliderEntityIndex& entities = navigation->colliderEntities();
		const geometry::Vec2i64	   across = region.tile->end - region.tile->low;
		const world::WorldPoint	   middle = region.outline.frame.point(region.tile->low + geometry::Vec2i64{across.x / 2, across.y / 2});
		const double			   halfAcross = std::hypot(across.x, across.y) / (2.0 * geometry::kMillimetersPerMeter);
		std::vector<const ColliderEntityIndex::Entry*> nearby;
		entities.queryNear(middle, static_cast<float>(halfAcross) + siteScanReachMeters(), nearby);
		for (const auto& [entity, flat] : entities.placedParts()) {
			if (entities.find(entity) == nullptr && region.holds(flat.point)) {
				nearby.push_back(&flat);
			}
		}
		for (const ColliderEntityIndex::Entry* entry : nearby) {
			const uint32_t defNameId = assetRegistry.getDefNameId(entry->placed.defName);
			if (!assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable) && !world.hasComponent<ResourceStack>(entry->entity)) {
				noteTaken(region, entry->point, entry->placed, taken);
			}
		}
	}

	void RegionClearing::findSpawned(World& world, Region& region, const geometry::globe::SpaceBox& around) {
		const auto& assetRegistry = assets::AssetRegistry::Get();
		const bool	isField = region.purpose == MarkedFor::Field;
		const bool	isTile = region.tile.has_value();
		// What leans over a field's tile from outside takes ground there, though it isn't the field's to clear.
		const geometry::globe::SpaceBox reached = isTile ? widened(around, siteScanReachMeters()) : around;
		spawnedHarvestables.refresh(world, assetRegistry);
		for (const SpawnedHarvestables::Entry& spawned : spawnedHarvestables.all()) {
			// A body reaches onto a site from outside its box.
			if (isField && !spawned.box.meets(reached)) {
				continue;
			}
			// The list doesn't see one change in place, as a plant that grows would: what it looks like now is asked of it.
			const auto* appearance = world.getComponent<Appearance>(spawned.entity);
			if (appearance == nullptr) {
				continue;
			}
			const assets::PlacedEntity now = spawnedPlacement(world, spawned.entity, spawned.point, *appearance);
			// A site is the player's own plan, as a placed item is, so it stays with its order.
			const assets::AssetDefinition* definition = assetRegistry.getDefinitionById(spawned.defNameId);
			const bool					   isSite = definition != nullptr && definition->isSite();
			if (!isSite && (isField ? region.holds(spawned.point) : region.outline.overlappedBy(assetRegistry, spawned.point, now))) {
				region.standing.push_back({.defNameId = spawned.defNameId, .position = spawned.point});
			}
			if (isTile) {
				noteTaken(region, spawned.point, now, region.taken);
			}
		}
	}

	void RegionClearing::addPlaced(World& world, Region& region, const Placed& placed) {
		const StructureBlueprint* blueprint = blueprintOf(world, region.owner, region.purpose);
		region.isPlaced = placed.isPlaced;
		std::ranges::copy(placed.standing, std::back_inserter(region.standing));
		std::ranges::copy(placed.fixed, std::back_inserter(region.fixed));
		for (const OnRegion& thing : placed.carryable) {
			if (!canBeCarriedOff(world, thing.defNameId) ||
				(blueprint != nullptr && blueprint->remaining(assets::AssetRegistry::Get().getDefName(thing.defNameId)) > 0)) {
				continue;
			}
			if (region.purpose == MarkedFor::Field && isTakenToStorage(world, thing.defNameId, thing.position, false)) {
				++region.leftLying;
				continue;
			}
			region.loose.push_back(thing);
		}
	}

	RegionClearing::ReadFrom
	RegionClearing::readFrom(const World& world, const Region& region, const std::optional<ReadFrom>& last) const {
		ReadFrom now{.chunks = {}, .definitions = assets::AssetRegistry::Get().generation()};
		if (const auto* navigation = world.tryGetSystem<NavigationSystem>()) {
			now.installed = navigation->colliderEntities().revision();
			now.installedParts = navigation->colliderEntities().partsRevision();
		}
		if (placementExecutor == nullptr || ground == nullptr) {
			return now;
		}
		// Which chunks they are changes only with how far a body can reach.
		if (last.has_value() && !last->chunks.empty() && last->definitions == now.definitions) {
			now.chunks = last->chunks;
		} else {
			const world::PointRing corners = tileCorners(region.outline.frame, region.tile->low, region.tile->end);
			for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
				now.chunks.push_back({.coord = coord});
			}
		}
		for (ReadFrom::Chunk& chunk : now.chunks) {
			const assets::SpatialIndex* index = placementExecutor->getChunkIndex(chunk.coord);
			chunk.isPlaced = index != nullptr && ground->isPlaced(chunk.coord, world::globe::GroundScope::Simulation);
			chunk.index = chunk.isPlaced ? index->membershipVersion() : 0;
		}
		return now;
	}

	RegionClearing::Placed RegionClearing::findPlaced(World& world, const Region& region) const {
		const auto& assetRegistry = assets::AssetRegistry::Get();
		const bool	isField = region.purpose == MarkedFor::Field;
		const bool	isTile = region.tile.has_value();
		Placed		found;
		if (isTile) {
			noteInstalled(world, region, found.taken);
		}
		if (placementExecutor == nullptr || ground == nullptr) {
			return found;
		}
		// Grass outnumbers all else, is never cleared, and is turned under where a field is worked: its name is looked up
		// once a run of it, and its point, most of the cost of a read, never made.
		const std::string*	   lastLeft = nullptr;
		const world::PointRing corners = isTile ? tileCorners(region.outline.frame, region.tile->low, region.tile->end)
												: siteCorners(region.outline, isField ? kRoundingMeters : siteScanReachMeters());
		const auto isUnderTile = [&region](const world::ChunkCoordinate& coord) {
			const auto under =
				world::WorldGrid::active().chunksCovering(boxCorners(region.outline.frame, region.tile->low, region.tile->end, kRoundingMeters));
			return std::ranges::find(under, coord) != under.end();
		};
		const world::CornerBox box = world::boxRound(corners);
		for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
			// A chunk whose flora isn't placed yet may hold a blocker: not known clear, so the site waits.
			const assets::SpatialIndex* index = placementExecutor->getChunkIndex(coord);
			if (!ground->isPlaced(coord, world::globe::GroundScope::Simulation) || index == nullptr) {
				found.isTakenKnown = false;
				found.isPlaced = found.isPlaced && isTile && !isUnderTile(coord);
				continue;
			}
			const world::BoxInChunk inChunk = world::WorldGrid::active().boxInChunk(coord, box.low, glm::vec2(box.size));
			for (const assets::PlacedEntity* placed : index->queryBox(inChunk.low, glm::vec2(inChunk.high - inChunk.low))) {
				const std::string& name = placed->defName;
				if (lastLeft != nullptr && name == *lastLeft) {
					continue;
				}
				const uint32_t defNameId = assetRegistry.getDefNameId(name);
				if (isField ? isReadOnTiles(assetRegistry, defNameId, name) : isCleared(assetRegistry, defNameId)) {
					const world::WorldPoint at = placed->point(coord);
					const bool				canBeCleared = isCleared(assetRegistry, defNameId);
					// On a field by where it stands; on a site inside the ring, or with a body reaching over its edge from outside.
					if (canBeCleared &&
						(isField ? region.holds(at) : region.outline.overlappedBy(assetRegistry, at, *placed))) {
						const bool stands = assetRegistry.hasCapability(defNameId, assets::CapabilityType::Harvestable);
						(stands ? found.standing : found.carryable).push_back({.defNameId = defNameId, .position = at});
					}
					if (isField && !canBeCleared && region.holds(at)) {
						found.fixed.push_back({.defNameId = defNameId, .position = at});
					}
					if (isTile) {
						noteTaken(region, at, *placed, found.taken);
					}
				} else {
					lastLeft = &name;
				}
			}
		}
		return found;
	}

	void RegionClearing::mark(World& world, EntityID owner, std::optional<uint64_t> rootGoalId) {
		MarkSystem* marks = marksOf(world);
		if (marks == nullptr) {
			return;
		}
		const Region&				   region = regions.at(owner);
		std::optional<GroundOffSites>  offSites;
		const std::vector<RegionThing> things = thingsToMark(world, *marks, region, spotsFoundAt, offSites);
		marks->registry().keepRegion(
			MarkRegion{.owner = owner, .rootGoalId = rootGoalId, .footprint = region.outline}, things, simulationSeconds(world)
		);
	}

	MarkSystem* RegionClearing::marksOf(World& world) {
		auto* marks = world.tryGetSystem<MarkSystem>();
		// What stands on the site still holds it, so with no mark system nothing would ever clear it.
		if (marks == nullptr && !warnedNoMarks) {
			LOG_WARNING(Engine, "[Construction] No mark system: a site's ground is never marked for clearing");
			warnedNoMarks = true;
		}
		return marks;
	}

	std::vector<RegionThing> RegionClearing::thingsToMark(
		World& world, MarkSystem& marks, const Region& region, const SpotTriggers& foundAt, std::optional<GroundOffSites>& offSites
	) {
		std::vector<RegionThing> things;
		things.reserve(region.standing.size() + region.loose.size());
		for (const OnRegion& thing : region.standing) {
			things.push_back({.kind = marks.regionKindOf(thing.defNameId), .defNameId = thing.defNameId, .position = thing.position});
		}
		const SpotTriggers now = triggersNow(world);
		const bool		   groundChanged = !now.isSameGround(foundAt);
		const bool		   meshChanged = now.meshEpoch != foundAt.meshEpoch;
		for (const OnRegion& thing : region.loose) {
			const Mark*						 mark = marks.registry().find(placeKey(thing.position, thing.defNameId));
			std::optional<world::WorldPoint> setDownAt = mark != nullptr && !groundChanged ? mark->setDownAt : std::nullopt;
			// Where it lands goes by what lies about, which nothing tells of, so it is asked at every look.
			const bool landsSomewhere =
				region.purpose == MarkedFor::Placement && thing.crate != kInvalidEntity && packagedSetDown != nullptr;
			const bool foundNone =
				!landsSomewhere && mark != nullptr && !groundChanged && !meshChanged && std::ranges::find(mark->regions, region.owner) != mark->regions.end();
			if (!setDownAt.has_value() && !foundNone) {
				++setDownSearchCount;
				if (!offSites.has_value()) {
					// A doorway or a placement is mostly indoors: the floor beside it will do.
					const bool offFloors = region.purpose != MarkedFor::Doorway && region.purpose != MarkedFor::Placement;
					std::vector<FootprintBounds> keptClear = groundKeptClear(*constructionWorld, fieldStore);
					for (const auto& [owner, other] : regions) {
						if (other.purpose == MarkedFor::Placement) {
							keptClear.emplace_back(siteCorners(other.outline, kPlacementRoomMeters));
						}
					}
					offSites.emplace(keptClear, *constructionWorld, kSetDownMarginMeters, offFloors);
				}
				setDownAt = offSites->nearest(thing.position, world.tryGetSystem<NavigationSystem>());
			}
			// Carried there it would only have to be carried off again, for good: it waits until there is room for it.
			if (landsSomewhere && setDownAt.has_value() && !world.getComponent<Packaged>(thing.crate)->beingCarried &&
				landsOnAPlacement(thing.crate, *setDownAt)) {
				setDownAt.reset();
			}
			things.push_back({
				.kind = thing.crate != kInvalidEntity ? marks.crateKind() : marks.regionKindOf(thing.defNameId),
				.defNameId = thing.defNameId,
				.position = thing.position,
				.setDownAt = setDownAt,
				.crate = thing.crate,
			});
		}
		return things;
	}

	bool RegionClearing::landsOnAPlacement(EntityID crate, const world::WorldPoint& at) const {
		const world::WorldPoint lands = packagedSetDown(at);
		const GroundBox			covered = groundOf(crate);
		return std::ranges::any_of(regions, [&](const auto& each) {
			return each.first != crate && each.second.isCoveredBy(lands, covered);
		});
	}

	void RegionClearing::drop(World& world, EntityID owner) {
		if (const auto known = regions.find(owner); known != regions.end()) {
			if (known->second.purpose == MarkedFor::Placement) {
				++placementsVersion;
			}
			regions.erase(known);
		}
		followedFields.erase(owner);
		if (followedFields.empty()) {
			removals = {};
		}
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
			findLoose(world, lookAtLoose(world), [&](const Lying& each) -> Region* {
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
