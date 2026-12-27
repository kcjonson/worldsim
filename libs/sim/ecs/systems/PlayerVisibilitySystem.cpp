#include "PlayerVisibilitySystem.h"

#include "DoorSystem.h"
#include "TimeSystem.h"
#include "VisionSystem.h"

#include "../ColonyMembership.h"
#include "../World.h"
#include "../components/Location.h"
#include "../components/Memory.h"

#include "nav/NavInputBuilder.h"

#include <assets/ConstructionRegistry.h>
#include <globe/SeenCells.h>
#include <predicates/Predicates.h>
#include <silhouette/Silhouette.h>
#include <visibility/ForestShape.h>
#include <vision/globe/SightTurn.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>
#include <visibility/Visibility.h>
#include <world/coordinates/WorldGrid.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>

namespace ecs {

	using geometry::Vec2i64;

	namespace {

		// A thing is drawn a little past its collider: the Polar Rock's edge by up to 70 mm.
		constexpr std::int64_t kLitBodyMarginMm = 80;

		// Whether an opaque wall body was in reach of his last build: only then does the polygon path
		// sweep (sight-softening.md 6.6).
		bool opaqueWallInReach(const VisionSystem& vision, EntityID colonist) {
			const std::optional<VisionSystem::SightBodies> bodies = vision.sightBodies(colonist);
			return bodies.has_value() && std::ranges::any_of(*bodies->bodies, [](const vision::SightBody& body) {
					   return body.source == vision::SightBody::Source::Wall && body.kind == vision::BodyKind::Opaque;
				   });
		}

	} // namespace

	PlayerVisibilitySystem::PlayerVisibilitySystem()
		: seen(world::WorldGrid::active().planet()) {}

	void PlayerVisibilitySystem::revealLanding(world::WorldPoint drop, float radiusMeters) {
		seen.commitNow(world::Frame::at(drop).globe(), geometry::sightPolygon({0, 0}, std::llround(static_cast<double>(radiusMeters) * 1000.0)));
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
		for (const construction::StructureGroup& structure : constructionWorld->structures()) {
			nav::extractWalls(*constructionWorld, structure, assets::ConstructionRegistry::Get(), rings, portals, &junctions);
			for (std::size_t index = footprints.size(); index < rings.size(); ++index) {
				Footprint& footprint = footprints.emplace_back();
				std::ranges::transform(rings[index].ring, std::back_inserter(footprint), [&](const Vec2i64& corner) {
					return structure.frame.globe().toPlace(corner);
				});
			}
		}
		// A junction joins the record once any wall meeting at it is seen, not only the one it is tagged with.
		std::unordered_map<std::size_t, const std::vector<construction::SegmentId>*> junctionWalls;
		for (const nav::WallJunction& junction : junctions) {
			junctionWalls[junction.polygon] = &junction.walls;
		}
		for (std::size_t index = 0; index < rings.size(); ++index) {
			const geometry::nav::NavInputPolygon& ring	   = rings[index];
			const auto							  junction = junctionWalls.find(index);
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
		}
	}

	// A footprint goes in once, as it is now: a wall rebuilt the same is not queued again, a changed
	// one is. It is told from the mean of its corners, round which a band, a junction, or a placed body's
	// convex ring winds once.
	void PlayerVisibilitySystem::enterFootprint(const Footprint& ring) {
		if (ring.size() < 3 || !enteredFootprints.insert(ring).second) {
			return;
		}
		const geometry::globe::Frame there(seen.globe(), ring.front());
		Vec2i64						 sum{0, 0};
		for (const geometry::globe::Place& corner : ring) {
			sum = sum + there.toMillimeters(corner);
		}
		const geometry::globe::Frame middle(seen.globe(), there.toPlace(vision::meanOf(sum, static_cast<std::int64_t>(ring.size()))));
		geometry::Ring				 outline;
		std::ranges::transform(ring, std::back_inserter(outline), [&](const geometry::globe::Place& corner) { return middle.toMillimeters(corner); });
		if (geometry::simpleAround(outline, {0, 0})) {
			seen.queue(middle, std::move(outline));
		}
	}

	void PlayerVisibilitySystem::enterStructures(const VisionSystem::SightShape& shape) {
		if (shape.placedSeen != nullptr) {
			for (const Footprint& outline : *shape.placedSeen) {
				enterFootprint(outline);
			}
		}
		if (shape.segmentsSeen == nullptr || (shape.segmentsSeen->empty() && shape.openingsSeen->empty())) {
			return;
		}
		refreshFootprints();
		const auto enter = [this](const auto& ids, const auto& footprintsById) {
			for (const auto id : ids) {
				if (const auto found = footprintsById.find(id); found != footprintsById.end()) {
					for (const std::size_t index : found->second) {
						enterFootprint(footprints[index]);
					}
				}
			}
		};
		enter(*shape.segmentsSeen, footprintsBySegment);
		enter(*shape.openingsSeen, footprintsByOpening);
	}

	std::vector<construction::SegmentId> PlayerVisibilitySystem::wallsSeen(const VisionSystem::SightShape& shape) const {
		std::vector<construction::SegmentId> walls = *shape.segmentsSeen;
		for (const construction::OpeningId id : *shape.openingsSeen) {
			if (const construction::Opening* opening = constructionWorld != nullptr ? constructionWorld->getOpening(id) : nullptr) {
				walls.push_back(opening->segment);
			}
		}
		std::ranges::sort(walls);
		walls.erase(std::unique(walls.begin(), walls.end()), walls.end());
		return walls;
	}

	// A door that stops sight shut is taken as the look saw it, once: when it moves he looks again, and by then what he saw it
	// through may have shut. Sight passes any other either way, so nobody looks again, and it is read as it stands.
	void PlayerVisibilitySystem::seeDoors(const VisionSystem::SightShape& shape, bool isNewLook, const DoorSystem& doors) {
		if (shape.openingsSeen == nullptr) {
			return;
		}
		for (const construction::OpeningId opening : *shape.openingsSeen) {
			const std::optional<DoorSystem::DoorState> state = doors.stateOf(opening);
			if (!state.has_value()) {
				continue;
			}
			const bool sawOpen = std::ranges::binary_search(*shape.openDoors, opening);
			if (!sawOpen && !std::ranges::binary_search(*shape.shutDoors, opening)) {
				doorsSeen.see(opening, state->isOpen);
			} else if (isNewLook) {
				doorsSeen.see(opening, sawOpen);
			}
		}
	}

	void PlayerVisibilitySystem::update(float /*deltaTime*/) {
		const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
		if (vision != nullptr && sweepVision != vision) {
			sweepVision = vision;
			seen.setSightBuilder([vision](
									 const geometry::globe::Frame&			  eye,
									 std::int64_t							  sightRadiusMm,
									 const vision::SightRanges&				  rimRanges,
									 std::span<const construction::OpeningId> openDoors
								 ) {
				const vision::SightRanges		    own = vision->forestRangesAt(eye, sightRadiusMm);
				vision::globe::SeenArea::BuiltSight built;
				for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
					built.rimRanges[side] = std::max(geometry::kForestShapeLeastRangeMm, std::min(own[side], rimRanges[side]));
				}
				// The visibility polygon is cut to its own sight polygon already, which is the rim when
				// every range is equal.
				built.shape = vision->hardPolygon(eye, std::ranges::max(built.rimRanges), openDoors);
				if (!vision::allEqual(built.rimRanges)) {
					built.shape = geometry::starClippedToConvex(built.shape, {0, 0}, vision::rimOf({0, 0}, built.rimRanges));
				}
				return built;
			});
		}
		const DoorSystem* doors = world->tryGetSystem<DoorSystem>();
		const bool		  doorsMoved = doors != nullptr && doorsVersion != doors->stateVersion();
		if (vision != nullptr) {
			// The player's speed alone, as walking.
			const double	   timeScale = static_cast<double>(world->getSystem<TimeSystem>().speedScale());
			const std::int64_t rimEaseMm = vision->sightTunables().rimEaseMm;
			for (auto [entity, member, location, memory] : world->view<ColonyMember, Location, Memory>()) {
				Observer& observer = observers[entity];
				observer.present   = true;
				const std::optional<VisionSystem::SightShape> shape = vision->sightShape(entity);
				if (!shape.has_value()) {
					continue;
				}
				const bool isNewLook = observer.doorsBuild != shape->buildRevision;
				if (doors != nullptr && (doorsMoved || isNewLook)) {
					seeDoors(*shape, isNewLook, *doors);
					observer.doorsBuild = shape->buildRevision;
				}
				const std::int64_t sightMm = std::llround(static_cast<double>(shape->radius) * 1000.0);
				if (sightMm - vision::kSeenSlackMm < vision::kSeenLeastRadiusMm) {
					observer.feed.stop(seen, entity);
					continue;
				}
				const vision::globe::SightBuild build{
					.buildRevision	   = shape->buildRevision,
					.polygonRevision   = shape->polygonRevision,
					.eye			   = &shape->eye->globe(),
					.sightMm		   = sightMm,
					.ranges			   = shape->ranges,
					.forest			   = shape->forest != nullptr,
					.polygon		   = shape->polygon,
					.opaqueWallInReach = shape->polygon != nullptr && opaqueWallInReach(*vision, entity),
					.openDoors		   = *shape->openDoors,
				};
				const std::int64_t tolerance =
					vision::legToleranceMm(vision->sightTunables().softLegToleranceMm, static_cast<double>(shape->walkMetersPerSecond) * timeScale);
				if (observer.feed.follow(seen, entity, world::Frame::at(location.point).globe(), build, tolerance, rimEaseMm)) {
					enterStructures(*shape);
				}
			}
		}
		if (doorsMoved) {
			if (!doorsVersion.has_value() || !doors->changedSince(*doorsVersion).has_value()) {
				doorsSeen.forgetGone(*doors);
			}
			doorsVersion = doors->stateVersion();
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

	bool PlayerVisibilitySystem::showsDoorOpen(World& world, construction::OpeningId door) {
		if (const PlayerVisibilitySystem* visibility = gate(world)) {
			return visibility->isDoorSeenOpen(door);
		}
		const DoorSystem* doors = world.tryGetSystem<DoorSystem>();
		return doors != nullptr && doors->stateOf(door).value_or(DoorSystem::DoorState{}).isOpen;
	}

	std::unordered_set<construction::OpeningId> PlayerVisibilitySystem::doorsShownOpen(World& world) {
		if (const PlayerVisibilitySystem* visibility = gate(world)) {
			return visibility->doorsSeen.openDoors();
		}
		const DoorSystem* doors = world.tryGetSystem<DoorSystem>();
		return doors != nullptr ? doors->openOnes() : std::unordered_set<construction::OpeningId>{};
	}

	const vision::globe::SightFeed* PlayerVisibilitySystem::feedOf(EntityID colonist) const {
		const auto found = observers.find(colonist);
		return found != observers.end() ? &found->second.feed : nullptr;
	}

	bool PlayerVisibilitySystem::isSeen(world::WorldPoint point) const { return seen.isSeen(point.place()); }

	void PlayerVisibilitySystem::appendSeenEdges(
		const world::Frame& around, double reachMeters, std::vector<std::pair<Vec2i64, Vec2i64>>& out
	) const {
		geometry::globe::appendSeenEdges(seen.record(), around.globe(), static_cast<std::int64_t>(std::ceil(reachMeters * 1000.0)), out);
	}

	bool PlayerVisibilitySystem::isVisible(world::WorldPoint point) const {
		const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
		if (vision == nullptr) {
			return false;
		}
		for (auto [entity, member, location, memory] : world->view<ColonyMember, Location, Memory>()) {
			const std::optional<VisionSystem::SightShape> shape = vision->sightShape(entity);
			if (shape.has_value() && shape->holds(location.point, point)) {
				return true;
			}
		}
		return false;
	}

	// Off the polygon path the eased shape lies in his leg's ring (sight-softening.md 6.2); on it, it
	// cuts vision's polygon, round the polygon's build.
	const PlayerVisibilitySystem::DrawnShape* PlayerVisibilitySystem::drawnVisible(EntityID colonist, world::WorldPoint standing) const {
		const VisionSystem* vision = world->tryGetSystem<VisionSystem>();
		if (vision == nullptr) {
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
		const std::int64_t drawnMm = vision::drawnVisibleRadiusMm(sightMm);
		// With something in his way it is drawn in the frame at the build's eye, as that is what the polygon is in.
		const bool		   hasPolygon = shape->polygon != nullptr;
		const world::Frame frame	  = hasPolygon ? *shape->eye : world::Frame::at(standing);
		// The same build, place, eased rim, and tunables draw the same shape: a colonist standing still, or
		// asked twice in a frame, costs nothing here.
		const std::optional<vision::SideOffsets> drawnOffsets = observer->second.feed.drawnOffsets();
		DrawnCache&								 cache		  = drawnCaches[colonist];
		const DrawnKey							 key{
								  .buildRevision   = shape->buildRevision,
								  .polygonRevision = shape->polygonRevision,
								  .holdsPolygon	   = observer->second.feed.holdsPolygon(shape->polygonRevision),
								  .standing		   = standing,
								  .offsets		   = drawnOffsets.value_or(vision::SideOffsets{}),
								  .hasOffsets	   = drawnOffsets.has_value(),
								  .sightMm		   = sightMm,
								  .rimEaseMm	   = vision->sightTunables().rimEaseMm
		};
		if (cache.valid && cache.key == key) {
			return cache.drawn ? &cache.shape : nullptr;
		}
		cache.valid		  = true;
		cache.key		  = key;
		cache.drawn		  = false;
		cache.shape.frame = frame;
		cache.shape.bodies.clear();
		// The polygon he holds is dropped when he jumps, and the next is built where he went, maybe out of reach of where he
		// is still drawn.
		if (hasPolygon && (!key.holdsPolygon || !frame.reaches(standing))) {
			return nullptr;
		}
		const Vec2i64 standingMm = hasPolygon ? frame.millimeters(standing) : Vec2i64{0, 0};
		// A sight too long for forest depth has no ranges to ease: its rim is the sight polygon drawn in
		// by the ease's inset.
		std::vector<Vec2i64> eased;
		if (shape->forest == nullptr) {
			eased = geometry::sightPolygon(standingMm, drawnMm - vision->sightTunables().rimEaseMm);
		} else if (drawnOffsets.has_value()) {
			// Told by the sides of the build's eye, which near a pole face other ways than those where he is drawn.
			const geometry::Ring forest = vision::globe::SightTurn(shape->eye->globe(), frame.globe()).ring(drawnForestFor(colonist, *drawnOffsets));
			eased.resize(forest.size());
			std::ranges::transform(forest, eased.begin(), [&](const Vec2i64& vertex) { return vertex + standingMm; });
		} else {
			return nullptr;
		}
		if (shape->polygon == nullptr) {
			if (!cache.shape.walls.empty()) {
				cache.shape.walls.clear();
				++cache.shape.wallsRevision;
			}
			cache.wallsPolygon.reset();
			cache.shape.outline = std::move(eased);
			cache.shape.rim.assign(cache.shape.outline.size(), true);
			cache.drawn = true;
			return &cache.shape;
		}
		const geometry::Ring disc = geometry::sightPolygon(standingMm, drawnMm);
		geometry::Ring		 cut  = geometry::starClippedToConvex(*shape->polygon, {0, 0}, disc);
		if (!cut.empty()) {
			cut = geometry::starClippedToConvex(cut, {0, 0}, eased);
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
		for (const Footprint& body : *shape->placedSeen) {
			geometry::Ring ring;
			std::ranges::transform(body, std::back_inserter(ring), [&](const geometry::globe::Place& corner) {
				return frame.globe().toMillimeters(corner);
			});
			if (std::ranges::all_of(ring, [&](const Vec2i64& corner) {
					return geometry::pointInPolygon(corner, eased) != geometry::PointInPolygon::Outside;
				})) {
				drawn.bodies.push_back(geometry::dilateConvex(ring, kLitBodyMarginMm));
			}
		}
		if (cache.wallsPolygon != shape->polygonRevision) {
			cache.wallsPolygon = shape->polygonRevision;
			++drawn.wallsRevision;
			drawn.walls = wallsSeen(*shape);
		}
		vision::tagRimSides(
			drawn.outline, {0, 0}, bodies.has_value() ? std::span<const vision::SightBody>(*bodies->bodies) : std::span<const vision::SightBody>{}, rings, drawn.rim
		);
		cache.drawn = true;
		return &drawn;
	}

	// The eased forest shape round zero, built when the drawn offsets change: every frame of an
	// ease, then not again until the next build.
	const geometry::Ring& PlayerVisibilitySystem::drawnForestFor(EntityID colonist, const vision::SideOffsets& offsets) const {
		DrawnForest& drawn = drawnForests[colonist];
		if (drawn.forest.empty() || drawn.offsets != offsets) {
			drawn.offsets = offsets;
			drawn.forest  = geometry::forestShape({0, 0}, vision::rangesOfOffsets(offsets));
			++drawnForestBuilds;
		}
		return drawn.forest;
	}

	bool PlayerVisibilitySystem::covers(const std::vector<world::WorldPoint>& outline) const {
		std::vector<geometry::globe::Place> places;
		places.reserve(outline.size());
		std::ranges::transform(outline, std::back_inserter(places), &world::WorldPoint::place);
		return seen.covers(places);
	}

	std::optional<world::WorldPoint> PlayerVisibilitySystem::lastSeenToward(world::WorldPoint from, world::WorldPoint to) const {
		const std::optional<geometry::globe::Place> last = seen.lastSeenToward(from.place(), to.place());
		return last.has_value() ? std::optional<world::WorldPoint>(*last) : std::nullopt;
	}

} // namespace ecs
