#include "VisionSystem.h"

#include "ColonyStock.h"
#include "DoorSystem.h"
#include "FarAnimalSystem.h"
#include "MovementSystem.h"
#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../EntityPosition.h"
#include "../KeptPlaces.h"
#include "../MoverNames.h"
#include "../StateHash.h"
#include "../World.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Knowledge.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/NavPath.h"
#include "../components/Packaged.h"

#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <construction/StructureFrame.h>
#include <vision/SeenRules.h>
#include <vision/SightHeight.h>
#include <vision/globe/StructureOutline.h>

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"
#include "assets/placement/PlacementExecutor.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"
#include "world/globe/GroundKeeper.h"

#include <predicates/Predicates.h>
#include <visibility/ForestDepth.h>
#include <visibility/SightClip.h>
#include <visibility/Visibility.h>

#include <cedar/utils/Log.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>

namespace ecs {

	namespace {
		// The longest sight forest depth is taken for: its reach, sight plus the longest lead, stays
		// under the bound its integers hold to (sight-softening.md 4.4). A colonist's is 30 m; a longer
		// sight takes no forest depth and its polygon path no forest clip.
		constexpr std::int64_t kForestSightMostMm = geometry::kForestRadiusLimitMm - vision::kSightLeadMostMm - 1;

		// Each side's range from `radiusMm` less its forest depth, never under the least the forest
		// shape takes (a floor that low comes only from a sight of a few metres at the lowest floor).
		geometry::SightSideValues rangesFrom(std::int64_t radiusMm, const geometry::SightSideValues& depthMm) {
			geometry::SightSideValues rangeMm{};
			for (std::size_t side = 0; side < geometry::kSightSides; ++side) {
				rangeMm[side] = std::max(geometry::kForestShapeLeastRangeMm, radiusMm - depthMm[side]);
			}
			return rangeMm;
		}

		bool isAsleep(const World& world, EntityID observer) {
			const auto* doing = world.getComponent<Action>(observer);
			return doing != nullptr && doing->asleep();
		}

		bool forestTakenFor(std::int64_t radiusMm) { return radiusMm > 0 && radiusMm <= kForestSightMostMm; }

		// The slope-limited forest depth of a sight of `radiusMm` from `bodies`, whose centres are measured from the eye.
		geometry::SightSideValues
		forestDepthOf(std::int64_t radiusMm, std::span<const geometry::ForestBody> bodies, const geometry::ForestTunables& forest) {
			const geometry::ForestTunables sightForest = geometry::clampedToRanges(forest, radiusMm);
			return geometry::forestLimitedDepth(geometry::forestRawDepth({0, 0}, radiusMm, bodies, sightForest), radiusMm, sightForest);
		}

		std::int64_t walkingMilliseconds(World& world) {
			return std::llround(world.getSystem<TimeSystem>().walkingSeconds() * 1000.0);
		}

		bool isPast(const world::Frame& frame, const world::WorldPoint& point, std::int64_t millimeters) {
			if (!frame.reaches(point)) {
				return true;
			}
			const geometry::Vec2i64 offset = frame.millimeters(point);
			return geometry::dot(offset, offset) > geometry::Int128::product(millimeters, millimeters);
		}

		// Where a mover standing at `from` is after `meters` more of his route.
		world::WorldPoint aheadOnRoute(World& world, EntityID mover, const world::WorldPoint& from, const MovementTarget& target, float meters) {
			const auto*								 path = world.getComponent<NavPath>(mover);
			const std::span<const world::WorldPoint> stops =
				path != nullptr && !path->done() ? std::span(path->waypoints).subspan(path->current) : std::span(&target.target, 1);
			const world::Frame frame = world::Frame::at(from);
			glm::vec2		   at{0.0F};
			for (const world::WorldPoint& stop : stops) {
				if (!frame.reaches(stop)) {
					break;
				}
				const glm::vec2 leg	   = frame.meters(stop) - at;
				const float		length = glm::length(leg);
				if (length >= meters) {
					return length > 0.0F ? frame.point(at + leg * (meters / length)) : from;
				}
				meters -= length;
				at += leg;
			}
			return frame.point(at);
		}

		// The fastest a walking mover goes in the next `seconds`, in metres a second: the ground where he stands or where he
		// will be by then, whichever is quicker, so that stepping onto a floor on the way doesn't outrun it. Never less than his
		// own speed, so that patches of slow ground don't change it from pass to pass.
		float walkMetersPerSecond(
			World& world, const MovementSystem* movement, EntityID mover, const world::WorldPoint& from, const MovementTarget& target, double seconds
		) {
			if (movement == nullptr) {
				return target.speed;
			}
			const float			    here  = target.speed * std::max(1.0F, movement->groundSpeedScale(from));
			const world::WorldPoint ahead = aheadOnRoute(world, mover, from, target, here * static_cast<float>(seconds));
			return std::max(here, target.speed * movement->groundSpeedScale(ahead));
		}

		/// The recipe learning `newlyLearnedId` unlocks: one that is not innate, has an input he knew nothing for until now, and
		/// whose inputs the colonist now all knows, a group by any one of its items. None when there is none.
		const assets::RecipeDef* recipeUnlockedBy(
			const Knowledge& knowledge,
			uint32_t newlyLearnedId,
			const assets::RecipeRegistry& recipeRegistry
		) {
			for (const auto& [defName, recipe] : recipeRegistry.allRecipes()) {
				if (recipe.innate) {
					continue;
				}
				const auto knows = [&](uint32_t item) { return knowledge.knows(item); };
				if (recipe.isUnlockedBy(newlyLearnedId, knows)) {
					return &recipe;
				}
			}
			return nullptr;
		}
		// How near the view's outline has to run to an edge to be that edge: a hit is rounded to the millimetre,
		// 0.71 mm, and the clip to the rim steps it on by a millimetre or so.
		constexpr double kOnEdgeMm = 2.0;
		// How wide a stretch has to look from the eye to be a face in sight. A side of the outline that runs out along a ray,
		// past a corner with an edge a hair behind it, looks no wider than its two ends are off.
		constexpr double kFaceAcrossMm = 2.0 * kOnEdgeMm;

		// Whether the side of a view's outline from `from` to `to` runs along `edge`, as it does where the edge is what stops
		// sight. The eye is at {0, 0}.
		bool stopsSightAlong(const geometry::OccluderSegment& edge, const geometry::Vec2i64& from, const geometry::Vec2i64& to) {
			const auto		 toDouble = [](const geometry::Vec2i64& point) {
				  return glm::dvec2{static_cast<double>(point.x), static_cast<double>(point.y)};
			};
			const auto crossOf = [](const glm::dvec2& first, const glm::dvec2& second) { return first.x * second.y - first.y * second.x; };
			if (edge.a == edge.b) {
				return false;
			}
			const glm::dvec2 start = toDouble(edge.a);
			const double	 length = glm::length(toDouble(edge.b) - start);
			const glm::dvec2 along = (toDouble(edge.b) - start) / length;
			// Each end by how far along the edge's line it is, and how far off it.
			const auto onEdge = [&](const geometry::Vec2i64& corner) {
				return glm::dvec2{glm::dot(toDouble(corner) - start, along), crossOf(along, toDouble(corner) - start)};
			};
			glm::dvec2 low = onEdge(from);
			glm::dvec2 high = onEdge(to);
			if (low.x > high.x) {
				std::swap(low, high);
			}
			const double first = std::max(low.x, 0.0);
			const double last = std::min(high.x, length);
			if (first >= last) {
				return false;
			}
			const auto isOnEdge = [&](double reach) {
				return std::abs(low.y + (high.y - low.y) * (reach - low.x) / (high.x - low.x)) <= kOnEdgeMm;
			};
			const double farthest = std::max(glm::length(start + along * first), glm::length(start + along * last));
			return isOnEdge(first) && isOnEdge(last) && std::abs(crossOf(along, start)) * (last - first) >= kFaceAcrossMm * farthest;
		}

		// What is seen of a view, by its outline round an eye at {0, 0}. An edge is seen if either end lies in or on the outline,
		// or it crosses a side of it. The crossing matters because a wall's near face is the outline: a long wall facing the
		// observer can have both corners out of sight while its middle is what stops them. The hits along it are rounded, so the
		// outline can stop short of the face all the way: a side that runs along it counts too.
		class OutlineView {
		  public:
			explicit OutlineView(const geometry::Ring& outline)
				: outline(outline) {}

			[[nodiscard]] bool holds(const geometry::Vec2i64& point) const {
				return geometry::pointInPolygon(point, outline) != geometry::PointInPolygon::Outside;
			}

			[[nodiscard]] bool sees(const geometry::OccluderSegment& edge) {
				if ((unseenEnd != edge.a && holds(edge.a)) || holds(edge.b)) {
					return true;
				}
				unseenEnd = edge.b;
				constexpr geometry::Vec2i64 kNear{static_cast<std::int64_t>(kOnEdgeMm), static_cast<std::int64_t>(kOnEdgeMm)};
				const geometry::Vec2i64		low = geometry::Vec2i64{std::min(edge.a.x, edge.b.x), std::min(edge.a.y, edge.b.y)} - kNear;
				const geometry::Vec2i64		high = geometry::Vec2i64{std::max(edge.a.x, edge.b.x), std::max(edge.a.y, edge.b.y)} + kNear;
				const bool					facesEye = !geometry::globe::SightBodies::facesAway(edge);
				for (std::size_t i = 0; i < outline.size(); ++i) {
					const geometry::Vec2i64& from = outline[i];
					const geometry::Vec2i64& to = outline[(i + 1) % outline.size()];
					// Most sides are nowhere near.
					if ((from.x < low.x && to.x < low.x) || (from.x > high.x && to.x > high.x) || (from.y < low.y && to.y < low.y) ||
						(from.y > high.y && to.y > high.y)) {
						continue;
					}
					if (geometry::intersectSegments(edge.a, edge.b, from, to).relation != geometry::SegmentRelation::Disjoint ||
						(facesEye && stopsSightAlong(edge, from, to))) {
						return true;
					}
				}
				return false;
			}

		  private:
			const geometry::Ring& outline;
			// Most edges start where the one before ends, and then neither saw it.
			std::optional<geometry::Vec2i64> unseenEnd;
		};
	} // namespace

	VisionSystem::VisionSystem()
		: occluders(world::WorldGrid::active().planet()),
		  wallSight(world::WorldGrid::active().planet(), occluders),
		  placedSight(world::WorldGrid::active().planet(), occluders) {}

	void VisionSystem::findShoreDefinition() {
		if (m_shoreDefNameId == 0) {
			auto& registry = assets::AssetRegistry::Get();
			m_shoreDefNameId = registry.shoreDefNameId();
			m_shoreCapabilityMask = registry.getCapabilityMask(m_shoreDefNameId);
		}
	}

	void VisionSystem::setSightTunables(const vision::SightTunables& next) {
		const vision::SightTunables clamped = vision::clampedToRanges(next);
		// Only a tunable the sim's shape reads rebuilds shapes; the cover's are read where drawn.
		if (!vision::sameShapeTunables(clamped, tunables)) {
			++tunablesVersion;
		}
		tunables = clamped;
	}

	void VisionSystem::setConstructionWorld(const construction::ConstructionWorld* world) {
		constructionWorld = world;
		wallsVersion	  = ~std::uint64_t{0};
	}

	void VisionSystem::setPlacementData(assets::PlacementExecutor* executor) {
		m_placementExecutor = executor;
		removals = executor != nullptr ? executor->followRemovals() : assets::RemovalCursor{};
		dropLists();
	}

	void VisionSystem::setGround(const world::globe::GroundKeeper* chunkGround) {
		ground = chunkGround;
		dropLists();
	}

	void VisionSystem::dropLists() {
		for (VisibilityCache& entry : m_visibilityCache | std::views::values) {
			entry.list = {};
		}
	}

	void VisionSystem::takeRemovals() {
		if (m_placementExecutor == nullptr) {
			return;
		}
		m_placementExecutor->readRemovals(removals, [&](const assets::PlacementExecutor::RemovedEntity& removed) {
			const PlaceKey key = placeKey(removed.point, assets::AssetRegistry::Get().getDefNameId(removed.defName));
			for (auto& [observer, entry] : m_visibilityCache) {
				if (const auto* memory = world->getComponent<Memory>(observer)) {
					entry.list.takeRemoval(removed, key, *memory);
				}
			}
		});
	}

	void VisionSystem::refreshWalls() {
		const std::uint64_t version = constructionWorld != nullptr ? constructionWorld->version() : 0;
		if (version == wallsVersion) {
			return;
		}
		wallsVersion = version;
		auto gone = std::exchange(structuresStanding, {});
		if (constructionWorld != nullptr) {
			const auto builtOpenings = construction::openingGapsBySegment(*constructionWorld, {.builtOnly = true});
			const auto allOpenings	 = construction::openingGapsBySegment(*constructionWorld, {});
			std::vector<vision::globe::BuiltWall> builtWalls;
			for (const construction::StructureGroup& structure : constructionWorld->structures()) {
				builtWalls.clear();
				for (const construction::SegmentId id : structure.walls) {
					const construction::WallSegment& wall = *constructionWorld->getSegment(id);
					if (!construction::isBuilt(wall)) {
						continue;
					}
					if (const auto line = construction::inFrame(structure.frame, *constructionWorld, wall)) {
						builtWalls.push_back({id, line->start, line->end});
					}
				}
				if (builtWalls.empty()) {
					continue;
				}
				const geometry::globe::Frame& frame = structure.frame.globe();
				auto						  was = gone.extract(structure.id);
				vision::globe::WallGraphOutlines& graphs =
					was.empty() ? structuresStanding[structure.id] : structuresStanding.insert(std::move(was)).position->second;
				wallSight.set(
					structure.id,
					frame,
					vision::globe::structureOutline(
						world::WorldGrid::active().planet(), frame, *constructionWorld, builtWalls, builtOpenings, allOpenings, graphs
					)
				);
			}
		}
		for (const construction::StructureId id : gone | std::views::keys) {
			wallSight.remove(id);
		}
	}

	void VisionSystem::refreshDoors() {
		const DoorSystem* doors = world->tryGetSystem<DoorSystem>();
		const std::pair	  now{doors != nullptr ? doors->stateVersion() : std::uint64_t{0}, wallSight.generation()};
		if (doorsTaken == now) {
			return;
		}
		const auto changed = doors != nullptr && doorsTaken.has_value() && doorsTaken->second == now.second
								 ? doors->changedSince(doorsTaken->first)
								 : std::nullopt;
		doorsTaken = now;
		if (changed.has_value()) {
			for (const construction::OpeningId door : *changed) {
				const DoorSystem::DoorState state = doors->stateOf(door).value_or(DoorSystem::DoorState{});
				doorRevisions[door] = state.revision;
				wallSight.setDoorOpen(door, state.isOpen);
			}
			return;
		}
		doorRevisions.clear();
		wallSight.setOpenDoors([&](construction::OpeningId door) {
			const DoorSystem::DoorState state =
				doors != nullptr ? doors->stateOf(door).value_or(DoorSystem::DoorState{}) : DoorSystem::DoorState{};
			doorRevisions.emplace(door, state.revision);
			return state.isOpen;
		});
	}

	std::uint64_t VisionSystem::doorRevision(construction::OpeningId door) const {
		const auto found = doorRevisions.find(door);
		return found != doorRevisions.end() ? found->second : 0;
	}

	void VisionSystem::meetDoors(const geometry::Ring& hard, std::int64_t reachMm, VisibilityCache& entry) const {
		entry.doorsMet.clear();
		entry.openDoors.clear();
		entry.shutDoors.clear();
		OutlineView view(hard);
		for (const vision::globe::WallSight::OpeningSeen& opening : wallSight.openingsWithin(entry.eye.globe(), reachMm)) {
			if (!opening.hasLeaf || !(view.sees(opening.left) || view.sees(opening.right))) {
				continue;
			}
			(opening.isShut ? entry.shutDoors : entry.openDoors).push_back(opening.id);
			const geometry::Vec2i64 middle = vision::meanOf(opening.left.a + opening.left.b, 2);
			entry.doorsMet.push_back(
				{.id = opening.id,
				 .revision = doorRevision(opening.id),
				 .distanceMm = vision::wholeSquareRoot(geometry::dot(middle, middle))}
			);
		}
	}

	std::optional<std::int64_t> VisionSystem::nearestMovedDoorMm(const VisibilityCache& entry) const {
		std::optional<std::int64_t> nearest;
		for (const VisibilityCache::DoorMet& door : entry.doorsMet) {
			if (door.revision != doorRevision(door.id)) {
				nearest = std::min(nearest.value_or(door.distanceMm), door.distanceMm);
			}
		}
		return nearest;
	}

	void VisionSystem::takeSolids(std::span<const NavigationSystem::SolidChange> solids, std::int64_t arrivedMs) {
		for (const NavigationSystem::SolidChange& change : solids) {
			// A body lower than a colonist's eye blocks walking, never sight (sight-softening.md 2.2).
			const assets::AssetDefinition* def = change.isIn ? assets::AssetRegistry::Get().getDefinition(change.defName) : nullptr;
			if (def != nullptr && vision::reachesEyeHeight(*def)) {
				placedSight.add(change.key, change.outlines, change.defName, arrivedMs);
			} else {
				placedSight.remove(change.key);
			}
		}
	}

	geometry::Ring VisionSystem::hardPolygon(
		const geometry::globe::Frame& eye, std::int64_t reachMm, std::span<const construction::OpeningId> openDoors
	) const {
		return geometry::computeVisibilityPolygon({0, 0}, reachMm, occluders.facing(eye, reachMm, wallSight.leavesOf(openDoors)).edges);
	}

	geometry::SightSideValues VisionSystem::forestRangesAt(const geometry::globe::Frame& eye, std::int64_t sightMm) const {
		if (!forestTakenFor(sightMm)) {
			return vision::equalRanges(sightMm);
		}
		const std::int64_t						   clockMs = walkingMilliseconds(*world);
		const geometry::ForestTunables			   forest  = tunables.forest();
		std::vector<vision::globe::RingInReach>	   placed;
		placedSight.within(eye, sightMm, placed);
		std::vector<geometry::ForestBody> bodies;
		bodies.reserve(placed.size());
		for (const vision::globe::RingInReach& found : placed) {
			const std::int64_t arrival = geometry::forestArrivalFraction(clockMs, placedSight.ring(found.slot).arrivedMs, forest);
			bodies.push_back(placedSight.forestBody(found, arrival, forest));
		}
		return rangesFrom(sightMm, forestDepthOf(sightMm, bodies, forest));
	}

	bool VisionSystem::SightShape::holds(const world::WorldPoint& standing, const world::WorldPoint& point) const {
		if (metersApart(standing, point) > radius) {
			return false;
		}
		// Both are read in the eye's frame, by whose axes the ranges are told. He is a step or two from there, until a jump.
		if (!eye->reaches(standing) || !eye->reaches(point)) {
			return false;
		}
		const geometry::Vec2i64 at = eye->millimeters(point);
		if (polygon != nullptr && geometry::pointInPolygon(at, *polygon) == geometry::PointInPolygon::Outside) {
			return false;
		}
		return forest == nullptr || geometry::insideForestHalfPlanes(eye->millimeters(standing), *forest, at);
	}

	VisionSystem::SightShape VisionSystem::shapeOf(const VisibilityCache& entry) {
		return SightShape{
			.eye			 = &entry.eye,
			.center			 = entry.center,
			.radius			 = entry.radius,
			.path			 = entry.path,
			.walkMetersPerSecond = entry.walkMetersPerSecond,
			.polygon		 = entry.hasPolygon ? &entry.polygon : nullptr,
			.inSight		 = entry.hasPolygon ? &entry.inSight : nullptr,
			.polygonRim		 = entry.hasPolygon && !entry.polygonRim.empty() ? &entry.polygonRim : nullptr,
			.polygonRevision = entry.polygonRevision,
			.buildRevision	 = entry.buildRevision,
			.ranges			 = &entry.ranges,
			.forest			 = entry.hasForest ? &entry.forest : nullptr,
			.segmentsSeen	 = &entry.segmentsSeen,
			.openingsSeen	 = &entry.openingsSeen,
			.placedSeen		 = &entry.placedSeen,
			.openDoors		 = &entry.openDoors,
			.shutDoors		 = &entry.shutDoors,
		};
	}

	std::optional<VisionSystem::SightShape> VisionSystem::sightShape(EntityID observer) const {
		const auto found = m_visibilityCache.find(observer);
		return found != m_visibilityCache.end() && found->second.built ? std::optional(shapeOf(found->second)) : std::nullopt;
	}

	std::optional<VisionSystem::SightBodies> VisionSystem::sightBodies(EntityID observer) const {
		const auto found = m_visibilityCache.find(observer);
		if (found == m_visibilityCache.end() || !found->second.built) {
			return std::nullopt;
		}
		const VisibilityCache& entry = found->second;
		return SightBodies{
			.bodies		 = &entry.bodies,
			.softRings	 = &entry.softRings,
			.shadowEdges = &entry.shadowEdges,
			.leadMm		 = entry.leadMm,
			.reachLeadMm = entry.reachLeadMm,
			.reachMm	 = entry.reachMm,
			.eye		 = &entry.eye,
			.placed		 = &placedSight,
		};
	}

	std::vector<vision::SightBody> VisionSystem::SightBodies::all() const {
		std::vector<vision::SightBody> every = *bodies;
		for (const vision::SoftRing& ring : *softRings) {
			outlineOf(ring, every.emplace_back());
		}
		return every;
	}

	void VisionSystem::update(float deltaTime) {
		const bool isCounted = world->timesMovers();
		SightClock clock(isCounted ? &counts : nullptr);
		// Each pass or none, so that what lands arrives when it does.
		if (NavigationSystem* nav = world->tryGetSystem<NavigationSystem>(); nav != nullptr) {
			takeSolids(nav->takeSolidChanges(), walkingMilliseconds(*world));
		}
		clock.charge(SightPart::Walls);

		turnNow = (turnNow + 1) % m_updateInterval;
		m_sightingTime.reset();
		isReadyForLooks = false;
		const double now = world->getSystem<TimeSystem>().simulationSeconds();

		// The walking clock arrivals are read against, and how long until his next turn.
		const PassTerms terms{
			.clockMs		 = walkingMilliseconds(*world),
			.intervalSeconds = static_cast<double>(deltaTime) * static_cast<double>(m_updateInterval),
			.forest			 = tunables.forest(),
			.movementSystem	 = world->tryGetSystem<MovementSystem>(),
		};

		PassTerms farTerms = terms;
		farTerms.intervalSeconds = static_cast<double>(deltaTime) * FarAnimalSystem::kTurnUpdates;

		counts.passes += isCounted && turnNow == 0 ? 1 : 0;
		placedSight.setOpaqueLeastDiameterMm(tunables.placedOpaqueLeastDiameterMm);
		wallSight.setOpaqueLeastDiameterMm(tunables.wallOpaqueLeastDiameterMm);
		refreshWalls();
		refreshDoors();
		findShoreDefinition();
		clock.charge(SightPart::Walls);
		takeRemovals();
		clock.charge(SightPart::Remembered);

		waitersLooking.clear();
		for (auto [entity, location, memory] : world->view<Location, Memory>()) {
			VisibilityCache& entry = m_visibilityCache[entity];
			entry.seenThisTick	   = true;
			const float step = stepOf(*world, entity, deltaTime);
			if (step == 0.0F) {
				continue;
			}
			const bool isFar = isFarAnimal(*world, entity);
			const bool looksNow = std::exchange(entry.isInTurns, isFar) || isFar;
			if (isAsleep(*world, entity)) {
				// Nothing holds him to what his last build met, which may be gone when he wakes.
				entry.built = false;
				entry.turn.reset();
				continue;
			}
			if (!entry.turn.has_value()) {
				entry.turn = emptiestTurn();
			} else if (!looksNow && *entry.turn % m_updateInterval != turnNow) {
				continue;
			}
			const MoverTimer timer = world->moverTimer(entity);
			readyForLooks(clock);
			const auto	 waiting = std::ranges::find(waitingLooks, entity, &WaitingLook::observer);
			const Stride stride	 = strideOf(entity, location.point, memory.sightRadius, isFar ? farTerms : terms, entry);
			if (isDue(location.point, memory.sightRadius, stride, terms, entry)) {
				buildSight(location.point, stride, terms, memory, entry);
			} else {
				if (!entry.hasPolygon) {
					entry.center = location.point;
				}
				// `lead` is the farthest he walks from one turn to the next since the build: a walk the reach lead's
				// margin absorbs keeps the build but lengthens the lead the drawing widens by.
				entry.leadMm = std::max(entry.leadMm, stride.leadMm);
				if (const std::optional<std::int64_t> doorMm = nearestMovedDoorMm(entry); doorMm.has_value()) {
					if (waiting == waitingLooks.end()) {
						waitingLooks.push_back({.observer = entity, .doorMm = *doorMm, .askedAt = now});
					}
					waitersLooking.push_back(entity);
					continue;
				}
			}
			if (waiting != waitingLooks.end()) {
				waitingLooks.erase(waiting);
			}
			entry.shapeAt = now;
			takeLook(entity, location.point, memory, entry, clock);
			entry.lookedAt = now;
			entry.sawAllAt = now;
		}
		std::ranges::sort(waitingLooks, {}, [](const WaitingLook& look) { return std::tuple(look.askedAt, look.doorMm, look.observer); });

		// Prune cache entries for observers not seen this tick (dead/despawned).
		// Mark-and-sweep keeps the map bounded.
		std::erase_if(m_visibilityCache, [](auto& entry) { return !std::exchange(entry.second.seenThisTick, false); });
		takeWaitingLooks(terms, now, clock);
		m_lastPassAt = now;
		// Whoever had a ring since gone in reach builds again without it at his next turn.
		std::uint64_t placedSeenTo = placedSight.version();
		for (const auto& [observer, entry] : m_visibilityCache) {
			if (entry.turn.has_value()) {
				// What a far animal sees is nothing anybody waits for.
				m_lastPassAt = entry.isInTurns ? *m_lastPassAt : std::min(*m_lastPassAt, entry.sawAllAt);
				placedSeenTo = std::min(placedSeenTo, entry.placedVersion);
			}
		}
		placedSight.forgetGone(placedSeenTo);

		for (const Discovery& discovery : m_learnedScratch) {
			for (const DiscoveryObserver& listener : m_discoveryObservers) {
				listener(discovery);
			}
		}
		m_learnedScratch.clear();
	}

	std::optional<double> VisionSystem::lastLookAt(EntityID observer) const {
		const auto found = m_visibilityCache.find(observer);
		return found != m_visibilityCache.end() && found->second.turn.has_value() ? std::optional(found->second.lookedAt) : std::nullopt;
	}

	std::uint32_t VisionSystem::emptiestTurn() {
		turnScratch.assign(m_updateInterval, 0);
		for (const auto& [observer, entry] : m_visibilityCache) {
			if (entry.turn.has_value()) {
				++turnScratch[*entry.turn % m_updateInterval];
			}
		}
		std::uint32_t emptiest = turnNow;
		for (std::uint32_t later = 1; later < m_updateInterval; ++later) {
			const std::uint32_t turn = (turnNow + later) % m_updateInterval;
			emptiest = turnScratch[turn] < turnScratch[emptiest] ? turn : emptiest;
		}
		return emptiest;
	}

	void VisionSystem::readyForLooks(SightClock& clock) {
		if (!std::exchange(isReadyForLooks, true)) {
			placesInUse.emplace(*world);
			gatherSeeables();
			clock.charge(SightPart::Index);
		}
	}

	void VisionSystem::takeWaitingLooks(const PassTerms& terms, double now, SightClock& clock) {
		const auto taken = waitingLooks.begin() + static_cast<std::ptrdiff_t>(std::min(kDoorLooksPerUpdate, waitingLooks.size()));
		for (const WaitingLook& look : std::ranges::subrange(waitingLooks.begin(), taken)) {
			const auto* location = world->getComponent<Location>(look.observer);
			auto*		memory	 = world->getComponent<Memory>(look.observer);
			const auto	found	 = m_visibilityCache.find(look.observer);
			// Gone since he was told to wait, or asleep.
			if (location == nullptr || memory == nullptr || found == m_visibilityCache.end() || !found->second.turn.has_value()) {
				continue;
			}
			const MoverTimer timer = world->moverTimer(look.observer);
			VisibilityCache& entry = found->second;
			buildSight(location->point, strideOf(look.observer, location->point, memory->sightRadius, terms, entry), terms, *memory, entry);
			entry.shapeAt = now;
		}
		clock.charge(SightPart::Shapes);
		// Those waiting whose turn it is: one just built by his new sight, the others by the one they have.
		for (const EntityID observer : waitersLooking) {
			VisibilityCache& entry = m_visibilityCache.at(observer);
			takeLook(observer, world->getComponent<Location>(observer)->point, *world->getComponent<Memory>(observer), entry, clock);
			entry.lookedAt = now;
			entry.sawAllAt = entry.shapeAt;
		}
		waitingLooks.erase(waitingLooks.begin(), taken);
	}

	void VisionSystem::takeLook(
		EntityID observer, const world::WorldPoint& standing, Memory& memory, VisibilityCache& entry, SightClock& clock
	) {
		clock.charge(SightPart::Shapes);
		const SightShape	shape = shapeOf(entry);
		const std::uint64_t memoryBefore = memory.worldEntityChanges.version();
		// The Knowledge component is optional, for permanent discovery tracking.
		lookOver(
			observer, standing, memory.sightRadius, &shape, entry.list, kGatherStepMeters, memory, world->getComponent<Knowledge>(observer), clock
		);
		if (!world->timesMovers()) {
			entry.lastLook.reset();
			return;
		}
		VisibilityCache::LookRead now{
			.standing = standing,
			.radius = memory.sightRadius,
			.buildRevision = entry.buildRevision,
			.memoryVersion = memoryBefore,
			.listChanges = entry.list.changes(),
			.things = thingsInReach(observer, standing, memory.sightRadius)
		};
		++counts.looks;
		counts.stoodStill += entry.lastLook.has_value() && entry.lastLook->standing == standing ? 1 : 0;
		const std::uint64_t memoryAfter = memory.worldEntityChanges.version();
		counts.unchanged += entry.lastLook == now && memoryAfter == memoryBefore ? 1 : 0;
		now.memoryVersion = memoryAfter;
		entry.lastLook = now;
		clock.chargeCounting();
	}

	std::uint64_t VisionSystem::thingsInReach(EntityID observer, const world::WorldPoint& center, float radiusMeters) const {
		std::uint64_t sum = 0;
		for (const std::uint64_t nearIndex : nearSeeables) {
			const Seeable& thing = seeables[nearIndex];
			if (thing.entity == observer || world->hasComponent<AgentRadius>(thing.entity) || metersApart(center, thing.point) > radiusMeters) {
				continue;
			}
			const auto* packaged = world->getComponent<Packaged>(thing.entity);
			if (packaged != nullptr && packaged->beingCarried) {
				continue;
			}
			StateHash hash(thing.entity);
			hash.addAll(thing.point, assets::AssetRegistry::Get().getDefNameId(thing.appearance->defName), packaged != nullptr);
			sum += hash.value();
		}
		return sum;
	}

	// `lead` is how far he can be from his build eye before the next pass: the rebuild step plus the
	// farthest he walks until then. A still colonist walks nothing. `lead` is the pass's walk as it is, what the
	// drawing widens by. What the shape is built to takes the walk up to whole kLeadWalkStepMm, and a build stores
	// that with one kLeadWalkStepMm more, its reach lead, so a pace wavering across one such
	// boundary never outgrows it, while a real speed-up does. Nothing older than
	// the pass that builds goes into what it stores.
	VisionSystem::Stride VisionSystem::strideOf(
		EntityID observer, const world::WorldPoint& standing, float sightRadius, const PassTerms& terms, VisibilityCache& entry
	) const {
		const auto* movement  = world->getComponent<MovementTarget>(observer);
		const bool	isWalking = movement != nullptr && movement->active;
		if (isWalking) {
			entry.walkMetersPerSecond = walkMetersPerSecond(*world, terms.movementSystem, observer, standing, *movement, terms.intervalSeconds);
		}
		const double	   walkedMm		 = isWalking ? static_cast<double>(entry.walkMetersPerSecond) * terms.intervalSeconds * 1000.0 : 0.0;
		const std::int64_t walkedWholeMm = std::llround(walkedMm);
		const auto		   walkMm		 = static_cast<std::int64_t>(std::ceil(walkedMm / kLeadWalkStepMm)) * kLeadWalkStepMm;
		Stride			   stride;
		stride.radiusMm		   = std::llround(static_cast<double>(sightRadius) * 1000.0);
		stride.leadMm		   = std::min(vision::kSightLeadMostMm, kSightRebuildStepMm + walkedWholeMm);
		stride.passReachLeadMm = std::min(vision::kSightLeadMostMm, kSightRebuildStepMm + walkMm);
		stride.reachLeadMm	   = std::min(vision::kSightLeadMostMm, stride.passReachLeadMm + kLeadWalkStepMm);
		stride.reachMm		   = stride.radiusMm + stride.reachLeadMm;
		return stride;
	}

	bool VisionSystem::isDue(
		const world::WorldPoint& standing, float sightRadius, const Stride& stride, const PassTerms& terms, VisibilityCache& entry
	) {
		const world::Frame at = world::Frame::at(standing);
		// Rebuild conditions (sight-softening.md 2.4), on the plain disc and the polygon path alike: no
		// build yet; he moved more than the rebuild step from the build; the walls, the shape's
		// tunables, or his sight changed; this pass's lead is longer than the build's, so its reach
		// falls short; the placed rings within the build's reach of its eye are not the ones it was
		// built with; or one recorded at the build was still arriving. On the plain disc, also the
		// first pass a body that puts him on the polygon path (a wall of any kind, an opaque placed
		// ring) lies within his reach of where he stands, so where he takes the polygon path
		// follows where he is, not where his last plain build fell. A stationary colonist hits none
		// of these and keeps his build, and so does one walking over ground with nothing on it.
		bool due = !entry.built || isPast(entry.eye, standing, kSightRebuildStepMm) || entry.builtVersion != wallSight.generation() ||
				   entry.tunablesVersion != tunablesVersion || entry.radius != sightRadius || stride.passReachLeadMm > entry.reachLeadMm;
		if (!due && !entry.hasPolygon) {
			due = !wallSight.within(at.globe(), stride.reachMm).empty();
		}
		// A ring in sight of the build, so one that adds forest depth, recorded while still arriving
		// rebuilds each pass, until the build that records it whole. One between sight
		// and reach weighs nothing and waits for a step.
		due = due || entry.isArriving;
		if (!due) {
			// He is within the rebuild step of the build, so a step more holds every ring in his reach.
			const std::int64_t queryMm = entry.hasPolygon ? entry.reachMm : std::max(entry.reachMm, stride.reachMm) + kSightRebuildStepMm;
			if (entry.placedVersion != placedSight.version() || entry.placedSearchedMm < queryMm) {
				placedSight.within(entry.eye.globe(), queryMm, placedScratch);
				serialScratch.clear();
				entry.opaqueSlots.clear();
				for (const vision::globe::RingInReach& found : placedScratch) {
					if (placedSight.ring(found.slot).kind == vision::BodyKind::Opaque) {
						entry.opaqueSlots.push_back(found.slot);
					}
					if (placedSight.isWithin(found, entry.eye.globe(), entry.reachMm)) {
						serialScratch.push_back(found.serial);
					}
				}
				entry.placedVersion = placedSight.version();
				entry.placedSearchedMm = queryMm;
				due = serialScratch != entry.placedSerials;
			}
			due = due || (!entry.hasPolygon && std::ranges::any_of(entry.opaqueSlots, [&](std::int32_t slot) {
				return placedSight.isWithin(slot, at.globe(), stride.reachMm);
			}));
		}
		return due;
	}

	void VisionSystem::buildSight(
		const world::WorldPoint& standing, const Stride& stride, const PassTerms& terms, Memory& memory, VisibilityCache& entry
	) {
		const world::Frame				at			 = world::Frame::at(standing);
		const std::int64_t				radiusMm	 = stride.radiusMm;
		const std::int64_t				reachMm		 = stride.reachMm;
		const geometry::Int128			sightSquared = geometry::Int128::product(radiusMm, radiusMm);
		const geometry::ForestTunables& forest		 = terms.forest;
		++builds;
		placedSight.within(at.globe(), reachMm, placedScratch);
		entry.eye = at;
		entry.bodies.clear();
		entry.softRings.clear();
		entry.isArriving = false;
		entry.placedSerials.clear();
		entry.placedVersion = placedSight.version();
		entry.placedSearchedMm = reachMm;
		entry.opaqueSlots.clear();
		forestScratch.clear();
		opaqueRingScratch.clear();
		for (const std::int32_t body : wallSight.within(at.globe(), reachMm)) {
			entry.bodies.push_back(wallSight.sightBody(body, at.globe()));
		}
		// Any wall in reach takes the polygon path, a stub too, so what a colonist sees of it joins
		// memory; so does an opaque placed ring.
		bool polygonPath  = !entry.bodies.empty();
		bool ringsInSight = false;
		for (const vision::globe::RingInReach& found : placedScratch) {
			const vision::globe::PlacedRing& ring	 = placedSight.ring(found.slot);
			const std::int64_t				 arrival = geometry::forestArrivalFraction(terms.clockMs, ring.arrivedMs, forest);
			if (ring.kind == vision::BodyKind::Opaque) {
				polygonPath = true;
				entry.bodies.push_back(placedSight.sightBody(found, at.globe(), arrival));
				opaqueRingScratch.push_back(found);
				entry.opaqueSlots.push_back(found.slot);
			} else {
				entry.softRings.push_back(
					{.serial = found.serial, .slot = found.slot, .centre = found.centre, .diameterMm = ring.diameterMm, .arrival = arrival}
				);
			}
			entry.placedSerials.push_back(found.serial);
			const bool isInSight = geometry::dot(found.centre, found.centre) < sightSquared;
			ringsInSight		 = ringsInSight || isInSight;
			entry.isArriving	 = entry.isArriving || (isInSight && arrival < geometry::kFractionOne);
			forestScratch.push_back(placedSight.forestBody(found, arrival, forest));
		}

		// Forest depth (sight-softening.md 4) from every placed ring in sight, opaque or soft.
		const bool						forestTaken = forestTakenFor(radiusMm);
		const geometry::SightSideValues depthMm		= forestTaken ? forestDepthOf(radiusMm, forestScratch, forest) : geometry::SightSideValues{};
		entry.ranges	= rangesFrom(radiusMm, depthMm);
		entry.path		= polygonPath ? SightPath::Polygon : (ringsInSight ? SightPath::Leg : SightPath::Open);
		entry.hasForest = forestTaken;
		if (entry.hasForest) {
			entry.forest = geometry::forestHalfPlanes(entry.ranges);
		}

		if (!polygonPath) {
			if (entry.hasPolygon) {
				entry.polygon.clear();
				entry.inSight.clear();
				entry.segmentsSeen.clear();
				entry.openingsSeen.clear();
				entry.placedSeen.clear();
				entry.doorsMet.clear();
				entry.openDoors.clear();
				entry.shutDoors.clear();
				entry.hasPolygon = false;
				++entry.polygonRevision;
			}
			entry.shadowEdges.clear();
		} else {
			// The hard polygon the opaque bodies leave, its shadow edges tagged before the forest
			// shape of his reach cuts it (3.1, 5.1).
			opaqueScratch.clear();
			const std::size_t firstPlaced = entry.bodies.size() - opaqueRingScratch.size();
			for (std::size_t index = 0; index < entry.bodies.size(); ++index) {
				const vision::SightBody& body = entry.bodies[index];
				if (body.kind == vision::BodyKind::Opaque) {
					opaqueScratch.push_back(
						{index < firstPlaced ? static_cast<std::int32_t>(body.id) : placedSight.shape(opaqueRingScratch[index - firstPlaced].slot).body,
						 body.edges}
					);
				}
			}
			const geometry::globe::SightBodies::Occluders facing = occluders.facing(at.globe(), reachMm, opaqueScratch);
			geometry::Ring					hard   = geometry::computeVisibilityPolygon({0, 0}, reachMm, facing.edges);
			meetDoors(hard, reachMm, entry);
			std::vector<vision::ShadowEdge> tagged = vision::tagShadowEdges(hard, {0, 0}, entry.bodies);
			entry.polygonRim.clear();
			if (forestTaken) {
				geometry::Ring	  rim = geometry::forestShape({0, 0}, rangesFrom(reachMm, depthMm));
				vision::ForestCut cut = vision::cutByForest(hard, {0, 0}, rim, std::move(tagged), entry.bodies);
				if (cut.cut) {
					entry.polygonRim = std::move(rim);
				}
				if (!cut.cut && !clipFailureLogged) {
					clipFailureLogged = true;
					LOG_WARNING(Engine, "Vision: the forest clip could not cut a hard polygon; it serves uncut");
				}
				entry.polygon	  = std::move(cut.polygon);
				entry.shadowEdges = std::move(cut.shadowEdges);
			} else {
				entry.polygon	  = std::move(hard);
				entry.shadowEdges = std::move(tagged);
			}
			entry.hasPolygon = true;
			++entry.polygonRevision;
			++m_polygonBuildCount;

			// Only when the polygon was (re)built this pass: a reused polygon sees the
			// same structures, already in memory, so re-scanning every pass is wasted.
			// New structures appear only via a geometry change, which bumps the
			// generation, or a door that moves, and either forces a rebuild here.
			rememberStructures(radiusMm, facing.backsHidden, opaqueRingScratch, memory, entry);
		}
		entry.builtVersion	  = wallSight.generation();
		entry.tunablesVersion = tunablesVersion;
		entry.radius		  = memory.sightRadius;
		entry.leadMm		  = stride.leadMm;
		entry.reachLeadMm	  = stride.reachLeadMm;
		entry.reachMm		  = reachMm;
		entry.built			  = true;
		++entry.buildRevision;
		entry.center		  = standing;
	}

	void VisionSystem::rememberArea(EntityID observer, world::WorldPoint center, float radiusMeters) {
		auto* memory = world->getComponent<Memory>(observer);
		if (memory == nullptr) {
			return;
		}
		findShoreDefinition();
		m_sightingTime.reset();
		placesInUse.emplace(*world);
		gatherSeeables();
		SightClock uncounted(nullptr);
		LookList   list;
		lookOver(observer, center, radiusMeters, nullptr, list, 0.0F, *memory, world->getComponent<Knowledge>(observer), uncounted);
		m_learnedScratch.clear();
	}

	void VisionSystem::gatherSeeables() {
		seeables.clear();
		seeableIndex.clear();
		for (auto [entity, location, appearance] : world->view<Location, Appearance>()) {
			seeableIndex.insert(seeables.size(), location.point);
			seeables.push_back({.entity = entity, .point = location.point, .appearance = &appearance});
		}
	}

	void VisionSystem::rememberStructures(
		std::int64_t											 radiusMm,
		bool													 backsHidden,
		std::span<const vision::globe::RingInReach>				 opaqueNear,
		Memory&													 memory,
		VisibilityCache&										 entry
	) const {
		entry.segmentsSeen.clear();
		entry.openingsSeen.clear();
		entry.placedSeen.clear();
		// The polygon may reach a rebuild step past sight; what is seen is the part within its rim, the forest
		// shape of his sight round the build that the seen record cuts it to (sight-softening.md 6.4).
		entry.inSight = geometry::starClippedToConvex(entry.polygon, {0, 0}, vision::rimOf({0, 0}, entry.ranges));
		// Pass 0: structure-as-observable (vision-architecture D4). A wall or
		// opening that bounds or intersects the visibility polygon is seen, and
		// its stable construction id enters memory. Runs only for indoor
		// observers (a polygon exists here), over built structures radius-culled
		// to dozens; the per-edge crossing test is O(structures * ring edges) but
		// both are small. Deterministic: set inserts are order-independent.
		//
		// A wall is seen when one of its outline edges (the occluders) is, an
		// opening when the stretch of either wall face across it is: a transparent
		// opening's or an open door's gap mouth, which a steep eye crosses though every ray then ends
		// on the far jamb, or an opaque opening's or a shut door's face.
		OutlineView view(entry.inSight);

		// From outside the solid a back face is hidden but for its ends (SightBodies.h),
		// which can touch the polygon where another wall's face meets it.
		// A wall's edges are listed together, so one already seen is the last one added.
		for (const auto& [wall, edge] : wallSight.wallEdges(entry.bodies, radiusMm)) {
			if (!entry.segmentsSeen.empty() && entry.segmentsSeen.back() == wall) {
				continue;
			}
			const bool seen = backsHidden && geometry::globe::SightBodies::facesAway(edge) ? view.holds(edge.a) || view.holds(edge.b) : view.sees(edge);
			if (seen) {
				memory.rememberSegment(wall);
				entry.segmentsSeen.push_back(wall);
			}
		}

		for (const vision::globe::WallSight::OpeningSeen& opening : wallSight.openingsWithin(entry.eye.globe(), radiusMm)) {
			if (view.sees(opening.left) || view.sees(opening.right)) {
				memory.rememberOpening(opening.id);
				entry.openingsSeen.push_back(opening.id);
			}
		}

		// An opaque placed body is seen by a wall's test: one of its outline edges is. Its inside is
		// never in sight, so its footprint joins the seen record as a seen wall's does.
		const std::size_t firstPlaced = entry.bodies.size() - opaqueNear.size();
		for (std::size_t index = 0; index < opaqueNear.size(); ++index) {
			if (std::ranges::any_of(entry.bodies[firstPlaced + index].edges, [&view](const geometry::OccluderSegment& edge) { return view.sees(edge); })) {
				entry.placedSeen.push_back(placedSight.shape(opaqueNear[index].slot).outline);
			}
		}
	}

	void VisionSystem::learn(EntityID observer, Knowledge& knowledge, uint32_t defNameId) {
		if (!knowledge.learn(defNameId)) {
			return;
		}
		auto& registry = assets::AssetRegistry::Get();
		m_learnedScratch.push_back({.colonist = observer, .kind = DiscoveryKind::NewKind, .definition = defNameId});
		const assets::RecipeDef* recipe = recipeUnlockedBy(knowledge, defNameId, assets::RecipeRegistry::Get());
		if (recipe == nullptr) {
			return;
		}
		m_learnedScratch.push_back({
			.colonist = observer,
			.kind = DiscoveryKind::Recipe,
			.definition = recipe->outputs.empty() ? 0U : registry.getDefNameId(recipe->outputs.front().defName),
			.recipeLabel = recipe->label,
		});
	}

	void VisionSystem::lookOver(
		EntityID		  observer,
		world::WorldPoint center,
		float			  radiusMeters,
		const SightShape* shape,
		LookList&		  list,
		float			  gatherStepMeters,
		Memory&			  memory,
		Knowledge*		  knowledge,
		SightClock&		  clock
	) {
		auto& registry = assets::AssetRegistry::Get();

		const auto inRadius = [&](world::WorldPoint candidate) { return metersApart(center, candidate) <= radiusMeters; };

		// A candidate already inside the sight radius is visible iff his sight shape holds it from where he
		// stands (on its boundary counts as seen). The plain disc holds everything in radius.
		const auto visible = [&](world::WorldPoint candidate) { return shape == nullptr || shape->holds(center, candidate); };

		// Reconciliation (vision-architecture D4): a remembered entity whose position
		// the observer can see RIGHT NOW, but which is neither in the placement index
		// nor among the ECS entities pass 2 sees this tick, is stale -- forget it so
		// tasks fail gracefully and belief replans trigger. This is the continuous, look-and-correct corrector for
		// targets the colonist is away from; ActionSystem keeps its at-target
		// forgets (the synchronous backstop that closes the 0-3 update throttle
		// window where AIDecision could re-select a just-failed phantom).
		//
		// Only what's both in range AND not occluded gets verified: you can't
		// notice a bush is gone through a wall. The index check distinguishes
		// destructive harvest/pickup (removeEntity drops it from the index ->
		// forget) from a regrowth cooldown (entity stays in the index, only a
		// separate cooldown map flips -> keep). Shore entries are synthetic
		// terrain, not placement entities; they never disappear, so skip them.
		//
		// His list keeps apart the remembered things no placed one answers for, and only those are asked about: every
		// other stands in the index until a removal or a new index says otherwise.
		//
		// Entries absent from the index are only candidates: piles, storage containers, stations and
		// spawned flora live in the ECS alone, so pass 2 strikes off each one it sees,
		// and what is left after it is forgotten. An unchanged pile in view then costs
		// no memory write.
		//
		// Null placement data -> can't verify -> forget nothing (same guard as pass 1), and so in a chunk that isn't placed.
		//
		// Looked for in its own chunk alone: another like it may stand as near just over the line.
		list.refresh(
			{
				.placement = m_placementExecutor,
				.ground = ground,
				.shoreDefNameId = m_shoreDefNameId,
				.center = center,
				.radiusMeters = radiusMeters,
				.stepMeters = gatherStepMeters,
				.learnsShore = knowledge != nullptr && !knowledge->knows(m_shoreDefNameId),
			},
			memory,
			clock
		);
		std::vector<StaleCandidate>& stale = m_staleScratch;
		stale.clear();
		for (const auto& [key, thing] : list.unplaced()) {
			const LookList::Chunk* chunk = list.chunkAt(thing.chunk);
			if (chunk == nullptr || chunk->index == nullptr || !inRadius(thing.point) || !visible(thing.point)) {
				continue;
			}
			const std::string& defName = registry.getDefName(key.defNameId);
			if (defName.empty()) {
				continue; // unknown id -> can't verify -> keep
			}
			constexpr float kPresenceEpsilon = 0.2F; // metres; covers memory's 0.1 m cell
			if (!chunk->index->hasNearby(world::WorldGrid::active().metersFromMiddle(thing.chunk, thing.point), kPresenceEpsilon, defName)) {
				stale.push_back({key, thing.point, key.defNameId, false});
			}
		}
		std::ranges::sort(stale, {}, &StaleCandidate::key);

		// At the cap, nothing in sight goes before something out of sight.
		KeptPlaces kept(*world, observer, *placesInUse);
		const auto keepingOf = [&](const PlaceKey& key, const KnownWorldEntity& known) {
			if (kept.contains(key)) {
				return Keeping::Always;
			}
			return inRadius(known.position) && visible(known.position) ? Keeping::InSight : Keeping::None;
		};
		clock.charge(SightPart::Remembered);

		// Pass 1: the placed entities near him that he doesn't know. One he comes to know leaves the list.
		glm::dvec2	centerFromMiddle{0.0};
		std::size_t chunkMeasured = list.chunks().size();
		std::size_t plantsLeft = 0;
		for (const LookList::Plant& plant : list.plants) {
			if (plant.chunk != chunkMeasured) {
				chunkMeasured = plant.chunk;
				centerFromMiddle = world::WorldGrid::active().metersFromMiddle(list.chunks()[plant.chunk].coordinate, center);
			}
			// As SpatialIndex::queryRadius measures.
			const glm::vec2 apart(plant.metersFromMiddle - centerFromMiddle);
			if (apart.x * apart.x + apart.y * apart.y > radiusMeters * radiusMeters || !visible(plant.point)) {
				list.plants[plantsLeft++] = plant;
				continue;
			}
			if (memory.rememberWorldEntity(plant.point, plant.defNameId, plant.capabilityMask, keepingOf) && knowledge != nullptr) {
				learn(observer, *knowledge, plant.defNameId);
			}
		}
		list.plants.resize(plantsLeft);

		clock.charge(SightPart::Plants);

		// Pass 2: ECS entities with Appearance (e.g., bio piles created by ActionSystem).
		// These are runtime-spawned entities, as opposed to those placed during world generation, movers
		// (other colonists) among them.
		// The index finds a candidate by float distance; the margin keeps every one inRadius takes.
		constexpr float kSeeableMarginMeters = 1.0F;
		std::erase_if(memory.knownCrates, [this](const auto& known) {
			return !world->isAlive(known.first) || !world->hasComponent<Packaged>(known.first);
		});
		clock.charge(SightPart::Remembered);
		nearSeeables.clear();
		seeableIndex.within(center, radiusMeters + kSeeableMarginMeters, nearSeeables);
		std::ranges::sort(nearSeeables);
		for (const std::uint64_t nearIndex : nearSeeables) {
			const auto& [otherEntity, otherAt, appearancePointer] = seeables[nearIndex];
			const Appearance& appearance = *appearancePointer;
			// Don't "see" yourself
			if (otherEntity == observer) {
				continue;
			}

			if (!inRadius(otherAt)) {
				continue;
			}
			// Occlusion gate: skip entities a wall hides.
			if (!visible(otherAt)) {
				continue;
			}

			// Get defNameId and capability mask from registry
			uint32_t defNameId = registry.getDefNameId(appearance.defName);
			if (defNameId != 0 && world->hasComponent<AgentRadius>(otherEntity)) {
				// A mover (a Location and an AgentRadius): remembered where and when it was seen,
				// its kind the def it appears as. Never a world entity, which is keyed by where it stands.
				if (!m_sightingTime.has_value()) {
					m_sightingTime = simulationSeconds(*world);
				}
				memory.rememberDynamicEntity(moverNameOf(*world, otherEntity), defNameId, otherAt, *m_sightingTime);
				continue;
			}
			// A crated item is used for nothing until it is set up: a crated bed is no bed. Not counted as
			// seen either, so an item the player re-crates where it stood is forgotten. He knows it as a crate, for whoever has
			// it to carry off; one in somebody's arms is not where its Location says.
			if (const auto* packaged = world->getComponent<Packaged>(otherEntity)) {
				if (!packaged->beingCarried) {
					memory.rememberCrate(otherEntity, placeKey(otherAt, defNameId));
				}
				continue;
			}
			if (defNameId != 0) {
				if (!stale.empty()) {
					const PlaceKey key = placeKey(otherAt, defNameId);
					const auto	   it  = std::ranges::lower_bound(stale, key, {}, &StaleCandidate::key);
					if (it != stale.end() && it->key == key) {
						it->seen = true; // here in the ECS, so not gone
					}
				}

				uint16_t capabilityMask = registry.getCapabilityMask(defNameId);

				// Remember in colonist's memory (returns true only for NEW discoveries)
				bool isNewDiscovery = memory.rememberWorldEntity(otherAt, defNameId, capabilityMask, keepingOf);

				if (isNewDiscovery && knowledge != nullptr) {
					learn(observer, *knowledge, defNameId);
				}
			}
		}

		clock.charge(SightPart::Things);

		for (const StaleCandidate& candidate : stale) {
			if (!candidate.seen) {
				forgetGone(*world, memory, candidate.position, candidate.defNameId);
			}
		}

		clock.charge(SightPart::Remembered);

		// Pass 3: the places at the shore one can drink from, that he doesn't know.
		std::erase_if(list.shorePoints, [&](const world::WorldPoint& shoreAt) {
			// Occlusion gate: skip shore a wall hides.
			if (!inRadius(shoreAt) || !visible(shoreAt)) {
				return false;
			}
			memory.rememberWorldEntity(shoreAt, m_shoreDefNameId, m_shoreCapabilityMask, keepingOf);
			if (knowledge != nullptr) {
				learn(observer, *knowledge, m_shoreDefNameId);
			}
			return true;
		});
		clock.charge(SightPart::Shore);
	}

} // namespace ecs
