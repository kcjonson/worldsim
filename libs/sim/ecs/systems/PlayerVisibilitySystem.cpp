#include "PlayerVisibilitySystem.h"

#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Memory.h"

#include "nav/NavInputBuilder.h"

#include <assets/ConstructionRegistry.h>
#include <visibility/ForestShape.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>
#include <vision/SightPoints.h>
#include <visibility/Visibility.h>
#include <world/chunk/ChunkCoordinate.h>

#include <algorithm>
#include <cmath>

namespace ecs {

	using geometry::Vec2i64;

	namespace {

		// Whether an opaque wall body was in reach of his last build: only then does the polygon path
		// sweep (sight-softening.md 6.6).
		bool opaqueWallInReach(const VisionSystem& vision, EntityID colonist) {
			const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(colonist);
			return bodies.has_value() && std::ranges::any_of(*bodies->bodies, [](const vision::SightBody& body) {
					   return body.source == vision::SightBody::Source::Wall && body.kind == vision::BodyKind::Opaque;
				   });
		}

		static_assert(
			vision::kSeenBoxCellMm == static_cast<std::int64_t>(world::kChunkWorldSize) * geometry::kMillimetersPerMeter,
			"a seen-box cell is a chunk"
		);

		// A query box in sight's millimetres rounded outward, so it holds every millimetre of the box from `low`, `size`
		// metres east and north.
		struct MillimeterBox {
			Vec2i64 low;
			Vec2i64 high;
		};

		MillimeterBox boxOf(world::WorldPoint low, glm::dvec2 size) {
			const Vec2i64 lowMm = vision::millimetersBelow(low);
			return {.low = lowMm, .high = vision::nearestCopy(vision::millimetersAbove(low + size), lowMm)};
		}

	} // namespace

	void PlayerVisibilitySystem::revealLanding(world::WorldPoint drop, float radiusMeters) {
		const Vec2i64 centre = vision::millimetersOf(drop);
		seen.commitNow(geometry::sightPolygon(centre, std::llround(static_cast<double>(radiusMeters) * 1000.0)), centre);
	}

	void PlayerVisibilitySystem::refreshFootprints() {
		if (constructionWorld == nullptr || constructionWorld->version() == footprintVersion) {
			return;
		}
		footprintVersion = constructionWorld->version();
		footprints.clear();
		footprintsBySegment.clear();
		footprintsByOpening.clear();
		std::vector<geometry::nav::NavInputPolygon> rings;
		std::vector<geometry::nav::DoorPortal>		portals;
		std::vector<nav::WallJunction>				junctions;
		// Each structure's walls in its own frame, moved into sight's millimetres by the frame's corner.
		for (const construction::StructureGroup& structure : constructionWorld->structures()) {
			const std::size_t firstRing = rings.size();
			const std::size_t firstDoor = portals.size();
			nav::extractWalls(*constructionWorld, structure, assets::ConstructionRegistry::Get(), rings, portals, &junctions);
			nav::shiftWalls(rings, firstRing, portals, firstDoor, vision::millimetersOf(structure.frame.point(Vec2i64{0, 0})));
		}
		// A junction joins the record once any wall meeting at it is seen, not only the one it is tagged with.
		std::unordered_map<std::size_t, const std::vector<construction::SegmentId>*> junctionWalls;
		for (const nav::WallJunction& junction : junctions) {
			junctionWalls[junction.polygon] = &junction.walls;
		}
		for (geometry::nav::NavInputPolygon& ring : rings) {
			const std::size_t index	   = footprints.size();
			const auto		  junction = junctionWalls.find(index);
			if (junction != junctionWalls.end()) {
				for (const construction::SegmentId wall : *junction->second) {
					footprintsBySegment[wall].push_back(index);
				}
			} else if (ring.provenanceId > 0) {
				footprintsBySegment[static_cast<construction::SegmentId>(ring.provenanceId)].push_back(index);
			}
			if (ring.openingId >= 0) {
				footprintsByOpening[static_cast<construction::OpeningId>(ring.openingId)].push_back(index);
			}
			footprints.push_back(std::move(ring.ring));
		}
	}

	// A footprint goes in once, as it is now: a wall rebuilt the same is not queued again, a changed
	// one is. Its centre is the mean of its corners, round which a band, a junction, or a placed body's
	// convex ring winds once.
	void PlayerVisibilitySystem::enterFootprint(const std::vector<Vec2i64>& ring) {
		if (ring.size() < 3 || !enteredFootprints.insert(ring).second) {
			return;
		}
		Vec2i64 sum{0, 0};
		for (const Vec2i64& corner : ring) {
			sum = sum + corner;
		}
		const auto	  count = static_cast<std::int64_t>(ring.size());
		const Vec2i64 centre = vision::meanOf(sum, count);
		if (geometry::simpleAround(ring, centre)) {
			seen.queue(ring, centre);
		}
	}

	void PlayerVisibilitySystem::enterStructures(const VisionSystem::SightShape& shape) {
		if (shape.placedSeen != nullptr) {
			for (const geometry::Ring& outline : *shape.placedSeen) {
				enterFootprint(outline);
			}
		}
		if (shape.segmentsSeen == nullptr || (shape.segmentsSeen->empty() && shape.openingsSeen->empty())) {
			return;
		}
		refreshFootprints();
		for (const construction::SegmentId segment : *shape.segmentsSeen) {
			const auto found = footprintsBySegment.find(segment);
			if (found != footprintsBySegment.end()) {
				for (const std::size_t index : found->second) {
					enterFootprint(footprints[index]);
				}
			}
		}
		for (const construction::OpeningId opening : *shape.openingsSeen) {
			const auto found = footprintsByOpening.find(opening);
			if (found != footprintsByOpening.end()) {
				for (const std::size_t index : found->second) {
					enterFootprint(footprints[index]);
				}
			}
		}
	}

	void PlayerVisibilitySystem::update(float /*deltaTime*/) {
		const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
		if (vision != nullptr && sweepVision != vision) {
			sweepVision = vision;
			seen.setSightBuilder([vision](const Vec2i64& centre, std::int64_t sightRadiusMm, const vision::SightRanges& rimRanges) {
				const vision::SightRanges	 own = vision->forestRangesAt(centre, sightRadiusMm);
				vision::SeenArea::BuiltSight built;
				for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
					built.rimRanges[side] = std::max(geometry::kForestShapeLeastRangeMm, std::min(own[side], rimRanges[side]));
				}
				const std::int64_t most = *std::max_element(built.rimRanges.begin(), built.rimRanges.end());
				// The visibility polygon is cut to its own sight polygon already, which is the rim when
				// every range is equal.
				built.shape			= vision->hardPolygon(centre, most);
				const bool plainRim = std::ranges::all_of(built.rimRanges, [most](std::int64_t range) { return range == most; });
				if (!plainRim) {
					built.shape = geometry::starClippedToConvex(built.shape, centre, vision::rimOf(centre, built.rimRanges));
				}
				return built;
			});
		}
		if (vision != nullptr) {
			// The player's speed alone, as walking.
			const double	   timeScale = static_cast<double>(world->getSystem<TimeSystem>().speedScale());
			const std::int64_t tolerance = vision::SightFeed::legToleranceMm(vision->sightTunables().softLegToleranceMm, timeScale);
			const std::int64_t rimEaseMm = vision->sightTunables().rimEaseMm;
			for (auto [entity, location, member, memory] : world->view<Location, ColonyMember, Memory>()) {
				Observer& observer = observers[entity];
				observer.present   = true;
				const std::optional<VisionSystem::SightShape> shape = vision->sightShape(entity);
				if (!shape.has_value()) {
					continue;
				}
				const std::int64_t sightMm = std::llround(static_cast<double>(shape->radius) * 1000.0);
				if (sightMm - vision::kSeenSlackMm < vision::kSeenLeastRadiusMm) {
					observer.feed.stop(seen, entity);
					continue;
				}
				const vision::SightBuild build{
					.buildRevision	   = shape->buildRevision,
					.polygonRevision   = shape->polygonRevision,
					.eye			   = vision::millimetersOf(shape->center),
					.sightMm		   = sightMm,
					.ranges			   = shape->ranges,
					.forest			   = shape->forest != nullptr,
					.polygon		   = shape->polygon,
					.opaqueWallInReach = shape->polygon != nullptr && opaqueWallInReach(*vision, entity),
				};
				if (observer.feed.follow(seen, entity, vision::millimetersOf(location.point), build, tolerance, rimEaseMm)) {
					enterStructures(*shape);
				}
			}
		}
		for (auto it = observers.begin(); it != observers.end();) {
			if (it->second.present) {
				it->second.present = false;
				++it;
			} else {
				it->second.feed.leave(seen, it->first);
				drawnForests.erase(it->first);
				drawnCaches.erase(it->first);
				it = observers.erase(it);
			}
		}
		seen.update();
	}

	const PlayerVisibilitySystem* PlayerVisibilitySystem::gate(World& world) {
		const PlayerVisibilitySystem* visibility = world.tryGetSystem<PlayerVisibilitySystem>();
		return visibility != nullptr && !visibility->revealed() ? visibility : nullptr;
	}

	const vision::SightFeed* PlayerVisibilitySystem::feedOf(EntityID colonist) const {
		const auto found = observers.find(colonist);
		return found != observers.end() ? &found->second.feed : nullptr;
	}

	bool PlayerVisibilitySystem::isSeen(world::WorldPoint point) const { return seen.isSeen(vision::millimetersOf(point)); }

	void PlayerVisibilitySystem::appendSeenEdges(world::WorldPoint low, glm::dvec2 size, std::vector<std::pair<Vec2i64, Vec2i64>>& out) const {
		const MillimeterBox box = boxOf(low, size);
		seen.appendEdges(box.low, box.high, out);
	}

	void PlayerVisibilitySystem::appendSeenBoxes(world::WorldPoint low, glm::dvec2 size, std::vector<SeenBox>& out) const {
		const MillimeterBox				   query = boxOf(low, size);
		std::vector<vision::SeenArea::Box> boxes;
		seen.appendSeenBoxes(query.low, query.high, boxes);
		for (const vision::SeenArea::Box& box : boxes) {
			constexpr double kPerMeter = static_cast<double>(geometry::kMillimetersPerMeter);
			out.push_back({
				.low  = vision::pointOf(box.low),
				.size = {static_cast<double>(box.high.x - box.low.x) / kPerMeter, static_cast<double>(box.high.y - box.low.y) / kPerMeter},
			});
		}
	}

	bool PlayerVisibilitySystem::anySeenBox(world::WorldPoint low, glm::dvec2 size) const {
		const MillimeterBox box = boxOf(low, size);
		return seen.anySeenBox(box.low, box.high);
	}

	bool PlayerVisibilitySystem::isVisible(world::WorldPoint point) const {
		const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
		if (vision == nullptr) {
			return false;
		}
		for (auto [entity, location, member, memory] : world->view<Location, ColonyMember, Memory>()) {
			const std::optional<VisionSystem::SightShape> shape = vision->sightShape(entity);
			if (shape.has_value() && shape->holds(location.point, point)) {
				return true;
			}
		}
		return false;
	}

	// Off the polygon path the eased shape lies in his leg's ring (sight-softening.md 6.2); on it, it
	// cuts vision's polygon, round the polygon's build.
	const PlayerVisibilitySystem::DrawnShape* PlayerVisibilitySystem::drawnVisible(EntityID colonist) const {
		const VisionSystem* vision	 = world->tryGetSystem<VisionSystem>();
		const Location*		location = world->getComponent<Location>(colonist);
		if (vision == nullptr || location == nullptr) {
			return nullptr;
		}
		const std::optional<VisionSystem::SightShape> shape = vision->sightShape(colonist);
		if (!shape.has_value()) {
			return nullptr;
		}
		const std::int64_t sightMm = std::llround(static_cast<double>(shape->radius) * 1000.0);
		if (sightMm - vision::kSeenSlackMm < vision::kSeenLeastRadiusMm) {
			return nullptr;
		}
		const auto observer = observers.find(colonist);
		if (observer == observers.end()) {
			return nullptr;
		}
		const Vec2i64	   standing = vision::millimetersOf(location->point);
		const std::int64_t drawnMm	= vision::drawnVisibleRadiusMm(sightMm);
		// The same build, place, eased rim, and tunables draw the same shape: a colonist standing still, or
		// asked twice in a frame, costs nothing here.
		const std::optional<vision::SightFeed::SideOffsets> drawnOffsets = observer->second.feed.drawnOffsets();
		DrawnCache&											cache		 = drawnCaches[colonist];
		const DrawnKey											key{
				   .buildRevision	= shape->buildRevision,
				   .polygonRevision = shape->polygonRevision,
				   .holdsPolygon	= observer->second.feed.holdsPolygon(shape->polygonRevision),
				   .standing		= standing,
				   .offsets			= drawnOffsets.value_or(vision::SightFeed::SideOffsets{}),
				   .hasOffsets		= drawnOffsets.has_value(),
				   .sightMm			= sightMm,
				   .rimEaseMm		= vision->sightTunables().rimEaseMm
		};
		if (cache.valid && cache.key == key) {
			return cache.drawn ? &cache.shape : nullptr;
		}
		cache.valid = true;
		cache.key	= key;
		cache.drawn = false;
		// A sight too long for forest depth has no ranges to ease: its rim is the sight polygon drawn in
		// by the ease's inset.
		std::vector<Vec2i64> eased;
		if (shape->forest == nullptr) {
			eased = geometry::sightPolygon(standing, drawnMm - vision->sightTunables().rimEaseMm);
		} else if (drawnOffsets.has_value()) {
			const geometry::Ring& forest = drawnForestFor(colonist, *drawnOffsets);
			eased.resize(forest.size());
			std::ranges::transform(forest, eased.begin(), [&](const Vec2i64& vertex) { return vertex + standing; });
		} else {
			return nullptr;
		}
		if (shape->polygon == nullptr) {
			cache.shape.outline = std::move(eased);
			cache.shape.rim.assign(cache.shape.outline.size(), true);
			cache.drawn = true;
			return &cache.shape;
		}
		if (!observer->second.feed.holdsPolygon(shape->polygonRevision)) {
			return nullptr;
		}
		// The polygon, its rim, and the bodies are in the build eye's copy, so the cut is made there and moved back to where
		// he stands whole.
		const Vec2i64	   build   = vision::millimetersOf(shape->center);
		const std::int64_t toBuild = geometry::liftShift(standing.x, build.x, vision::periodMillimeters());
		for (Vec2i64& vertex : eased) {
			vertex.x += toBuild;
		}
		const std::vector<Vec2i64> disc = geometry::sightPolygon({standing.x + toBuild, standing.y}, drawnMm);
		std::vector<Vec2i64> cut   = geometry::starClippedToConvex(*shape->polygon, build, disc);
		if (!cut.empty()) {
			cut = geometry::starClippedToConvex(cut, build, eased);
		}
		if (cut.empty()) {
			return nullptr;
		}
		// Every side is rim but a shadow side and a body face: whatever ring cut the rest (the disc, the
		// eased shape, or vision's own forest rim where the ease reaches past it), it bounds his sight.
		const std::optional<VisionSystem::SightBodies> bodies = vision->sightBodies(colonist);
		std::vector<std::span<const Vec2i64>>		   rings  = {disc, eased};
		if (shape->polygonRim != nullptr) {
			rings.emplace_back(*shape->polygonRim);
		}
		DrawnShape& drawn = cache.shape;
		drawn.outline	  = std::move(cut);
		vision::tagRimSides(
			drawn.outline, build, bodies.has_value() ? std::span<const vision::SightBody>(*bodies->bodies) : std::span<const vision::SightBody>{}, rings, drawn.rim
		);
		for (Vec2i64& vertex : drawn.outline) {
			vertex.x -= toBuild;
		}
		cache.drawn = true;
		return &drawn;
	}

	// The eased forest shape round the origin, built when the drawn offsets change: every frame of an
	// ease, then not again until the next build. It is built in offsets from its centre, so moving it by
	// where he stands gives what building it there would.
	const geometry::Ring& PlayerVisibilitySystem::drawnForestFor(EntityID colonist, const vision::SightFeed::SideOffsets& offsets) const {
		DrawnForest& drawn = drawnForests[colonist];
		if (drawn.forest.empty() || drawn.offsets != offsets) {
			drawn.offsets = offsets;
			drawn.forest  = geometry::forestShape({0, 0}, vision::SightFeed::rangesOfOffsets(offsets));
			++drawnForestBuilds;
		}
		return drawn.forest;
	}

	bool PlayerVisibilitySystem::covers(const std::vector<world::WorldPoint>& outline) const {
		if (outline.empty()) {
			return seen.covers({});
		}
		std::vector<Vec2i64> millimeters;
		millimeters.reserve(outline.size());
		const Vec2i64 first = vision::millimetersOf(outline.front());
		for (const world::WorldPoint point : outline) {
			millimeters.push_back(vision::nearestCopy(vision::millimetersOf(point), first));
		}
		return seen.covers(millimeters);
	}

	std::optional<world::WorldPoint> PlayerVisibilitySystem::lastSeenToward(world::WorldPoint from, world::WorldPoint to) const {
		const Vec2i64				 fromMm = vision::millimetersOf(from);
		const std::optional<Vec2i64> point	= seen.lastSeenToward(fromMm, vision::nearestCopy(vision::millimetersOf(to), fromMm));
		if (!point.has_value()) {
			return std::nullopt;
		}
		return vision::pointOf(*point);
	}

} // namespace ecs
