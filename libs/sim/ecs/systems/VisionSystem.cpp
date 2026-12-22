#include "VisionSystem.h"

#include "NavigationSystem.h"
#include "TimeSystem.h"

#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/Knowledge.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Location.h"
#include "../components/Packaged.h"

#include <vision/SeenArea.h>
#include <vision/SightPoints.h>

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"
#include "assets/RecipeRegistry.h"
#include "assets/placement/PlacementExecutor.h"
#include "world/chunk/Chunk.h"
#include "world/chunk/ChunkManager.h"
#include "world/coordinates/Frame.h"
#include "world/coordinates/WorldGrid.h"

#include <predicates/Predicates.h>
#include <visibility/SightClip.h>
#include <visibility/SightPolygon.h>

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cmath>

namespace ecs {

	namespace {
		// Synthetic definition name for shore points, the land beside water where
		// colonists stand to drink
		constexpr const char* kShoreDefName = "Terrain_Shore";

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

		bool forestTakenFor(std::int64_t radiusMm) { return radiusMm > 0 && radiusMm <= kForestSightMostMm; }

		// The body moved east by `shiftMm`, the whole periods that take it to the copy nearest an eye.
		void shiftEast(vision::SightBody& body, std::int64_t shiftMm) {
			if (shiftMm == 0) {
				return;
			}
			for (geometry::OccluderSegment& edge : body.edges) {
				edge = vision::shiftedEast(edge, shiftMm);
			}
			for (vision::Face& face : body.faces) {
				face.from.x += shiftMm;
				face.to.x += shiftMm;
			}
			body.centre.x += shiftMm;
		}

		// The slope-limited forest depth round `eyeMm` of a sight of `radiusMm` from `bodies`.
		geometry::SightSideValues forestDepthOf(
			const geometry::Vec2i64& eyeMm, std::int64_t radiusMm, std::span<const geometry::ForestBody> bodies, const geometry::ForestTunables& forest
		) {
			const geometry::ForestTunables sightForest = geometry::clampedToRanges(forest, radiusMm);
			return geometry::forestLimitedDepth(geometry::forestRawDepth(eyeMm, radiusMm, bodies, sightForest), radiusMm, sightForest);
		}

		/// The recipe learning `newlyLearnedId` unlocks: one that is not innate, has it as an input, and whose
		/// inputs the colonist now all knows. None when there is none.
		const assets::RecipeDef* recipeUnlockedBy(
			const Knowledge& knowledge,
			uint32_t newlyLearnedId,
			const assets::AssetRegistry& registry,
			const assets::RecipeRegistry& recipeRegistry
		) {
			for (const auto& [defName, recipe] : recipeRegistry.allRecipes()) {
				if (recipe.innate) {
					continue;
				}
				bool hasNewInput = false;
				std::vector<uint32_t> inputIds;
				for (const auto& input : recipe.inputs) {
					uint32_t inputId = registry.getDefNameId(input.defName);
					inputIds.push_back(inputId);
					if (inputId == newlyLearnedId) {
						hasNewInput = true;
					}
				}
				if (hasNewInput && knowledge.knowsAll(inputIds)) {
					return &recipe;
				}
			}
			return nullptr;
		}
	} // namespace

	void VisionSystem::ensureTerrainDefinitionsRegistered() {
		if (m_terrainDefsRegistered) {
			return;
		}

		auto& registry = assets::AssetRegistry::Get();

		// Colonists drink and wash AT the shore
		m_shoreCapabilityMask = static_cast<uint16_t>(
			(1U << static_cast<size_t>(assets::CapabilityType::Drinkable)) | (1U << static_cast<size_t>(assets::CapabilityType::Washable))
		);

		// Register synthetic shore definition
		m_shoreDefNameId = registry.registerSyntheticDefinition(kShoreDefName, m_shoreCapabilityMask);

		m_terrainDefsRegistered = true;
	}

	void VisionSystem::setSightTunables(const vision::SightTunables& next) {
		const vision::SightTunables clamped = vision::clampedToRanges(next);
		// Only a tunable the sim's shape reads rebuilds shapes; the cover's are read where drawn.
		if (!vision::sameShapeTunables(clamped, tunables)) {
			++tunablesVersion;
		}
		tunables = clamped;
	}

	const vision::PlacedOccluderIndex* VisionSystem::placedIndex() const {
		const NavigationSystem* nav = world->tryGetSystem<NavigationSystem>();
		return nav != nullptr ? &nav->placedOccluders() : nullptr;
	}

	bool VisionSystem::opaqueOccluders(
		const geometry::Vec2i64&						  eye,
		std::int64_t									  reachMm,
		const std::vector<const vision::PlacedOccluder*>& placed,
		std::vector<geometry::OccluderSegment>&			  out
	) const {
		const bool		   backFacesHidden = m_geometry.queryFacingOccluders(eye, reachMm, out);
		const std::int64_t period		   = vision::periodMillimeters();
		// A placed ring goes in on both faces, in the eye's copy: the eye is never inside one.
		for (const vision::PlacedOccluder* ring : placed) {
			if (ring->kind != vision::BodyKind::Opaque) {
				continue;
			}
			const std::int64_t shift = geometry::liftShift(ring->centre.x, eye.x, period);
			for (std::size_t index = 0; index < ring->outline.size(); ++index) {
				out.push_back(vision::shiftedEast({ring->outline[index], ring->outline[(index + 1) % ring->outline.size()]}, shift));
			}
		}
		return backFacesHidden;
	}

	geometry::Ring VisionSystem::hardPolygon(const geometry::Vec2i64& centre, std::int64_t reachMm) const {
		std::vector<const vision::PlacedOccluder*> placed;
		if (const vision::PlacedOccluderIndex* index = placedIndex()) {
			index->within(centre, reachMm, placed);
		}
		std::vector<geometry::OccluderSegment> occluders;
		opaqueOccluders(centre, reachMm, placed, occluders);
		return geometry::computeVisibilityPolygon(centre, reachMm, occluders);
	}

	geometry::SightSideValues VisionSystem::forestRangesAt(const geometry::Vec2i64& centre, std::int64_t sightMm) const {
		if (!forestTakenFor(sightMm)) {
			geometry::SightSideValues every{};
			every.fill(sightMm);
			return every;
		}
		const std::int64_t			   clockMs = std::llround(world->getSystem<TimeSystem>().walkingSeconds() * 1000.0);
		const geometry::ForestTunables forest  = tunables.forest();
		std::vector<const vision::PlacedOccluder*> placed;
		if (const vision::PlacedOccluderIndex* index = placedIndex()) {
			index->within(centre, sightMm, placed);
		}
		std::vector<geometry::ForestBody> bodies;
		bodies.reserve(placed.size());
		const std::int64_t period = vision::periodMillimeters();
		for (const vision::PlacedOccluder* ring : placed) {
			bodies.push_back({
				.centre		 = geometry::lift(ring->centre, centre, period),
				.widthFactor = geometry::forestWidthFactor(ring->perimeterMm, forest),
				.arrival	 = geometry::forestArrivalFraction(clockMs, ring->arrivedMs, forest),
			});
		}
		return rangesFrom(sightMm, forestDepthOf(centre, sightMm, bodies, forest));
	}

	bool VisionSystem::SightShape::holds(world::WorldPoint standing, world::WorldPoint point) const {
		const glm::vec2 offset = world::offset(standing, point);
		if (offset.x * offset.x + offset.y * offset.y > radius * radius) {
			return false;
		}
		const geometry::Vec2i64 standingMm = vision::millimetersOf(standing);
		const geometry::Vec2i64 pointMm	   = vision::nearestCopy(vision::millimetersOf(point), standingMm);
		if (polygon != nullptr &&
			geometry::pointInPolygon(vision::nearestCopy(pointMm, vision::millimetersOf(center)), *polygon) == geometry::PointInPolygon::Outside) {
			return false;
		}
		return forest == nullptr || geometry::insideForestHalfPlanes(standingMm, *forest, pointMm);
	}

	VisionSystem::SightShape VisionSystem::shapeOf(const VisibilityCache& entry) {
		return SightShape{
			.center			 = entry.builtPoint,
			.radius			 = entry.radius,
			.path			 = entry.path,
			.polygon		 = entry.hasPolygon ? &entry.polygon : nullptr,
			.polygonRim		 = entry.hasPolygon && !entry.polygonRim.empty() ? &entry.polygonRim : nullptr,
			.polygonRevision = entry.polygonRevision,
			.buildRevision	 = entry.buildRevision,
			.ranges			 = &entry.ranges,
			.forest			 = entry.hasForest ? &entry.forest : nullptr,
			.segmentsSeen	 = &entry.segmentsSeen,
			.openingsSeen	 = &entry.openingsSeen,
			.placedSeen		 = &entry.placedSeen,
		};
	}

	std::optional<VisionSystem::SightShape> VisionSystem::sightShape(EntityID observer) const {
		const auto found = m_visibilityCache.find(observer);
		if (found == m_visibilityCache.end()) {
			return std::nullopt;
		}
		return shapeOf(found->second);
	}

	std::optional<VisionSystem::SightBodies> VisionSystem::sightBodies(EntityID observer) const {
		const auto found = m_visibilityCache.find(observer);
		if (found == m_visibilityCache.end() || !found->second.built) {
			return std::nullopt;
		}
		const VisibilityCache& entry = found->second;
		return SightBodies{
			.bodies		 = &entry.bodies,
			.shadowEdges = &entry.shadowEdges,
			.leadMm		 = entry.leadMm,
			.reachLeadMm = entry.reachLeadMm,
			.reachMm	 = entry.reachMm,
			.eyeCentre	 = entry.builtMm,
		};
	}

	void VisionSystem::update(float deltaTime) {
		// Throttle: only run every N frames to reduce CPU overhead
		// Colonists walk 2 m/s, so a pass every 5 frames (12 a second at 60 fps, 24 at 120) is plenty
		m_frameCounter++;
		if (m_frameCounter < m_updateInterval) {
			return;
		}
		m_frameCounter = 0;
		m_sightingTime.reset();
		const TimeSystem& time = world->getSystem<TimeSystem>();
		m_lastPassAt			= time.simulationSeconds();

		// The kind thresholds go to both indices first: the wall index rebuilds when its threshold
		// moved, the placed index re-decides its kinds.
		NavigationSystem* nav = world->tryGetSystem<NavigationSystem>();
		if (nav != nullptr) {
			nav->placedOccluders().setOpaqueLeastDiameterMm(tunables.placedOpaqueLeastDiameterMm);
		}
		m_geometry.setOpaqueLeastDiameterMm(tunables.wallOpaqueLeastDiameterMm);
		// Refresh the wall bodies before any observer reads them (version-gated, so this is a no-op
		// when the construction graph hasn't changed). With no construction world wired the index
		// stays empty.
		m_geometry.rebuildIfStale();
		const vision::PlacedOccluderIndex* placed = nav != nullptr ? &nav->placedOccluders() : nullptr;
		// What each build holds is in its eye's copy: every body is moved there whole.
		const std::int64_t period = vision::periodMillimeters();

		// Register terrain definitions on first update
		ensureTerrainDefinitionsRegistered();

		// The walking clock arrivals are read against, and how long until the next pass in walking time: the
		// measured frame interval times the interval's frames times the player's speed, never the clock rate.
		// While the game is paused an arriving ring keeps no build due, since the next build would be the same.
		const std::int64_t		 clockMs		 = std::llround(time.walkingSeconds() * 1000.0);
		const double			 timeScale		 = static_cast<double>(time.speedScale());
		const bool						clockRuns		= timeScale > 0.0;
		const double					intervalSeconds = static_cast<double>(deltaTime) * static_cast<double>(m_updateInterval) * timeScale;
		const geometry::ForestTunables forest			= tunables.forest();
		const auto						arrivalOf		= [&](const vision::PlacedOccluder& ring) {
			   return geometry::forestArrivalFraction(clockMs, ring.arrivedMs, forest);
		};

		// Scratch reused across observers to avoid per-observer allocation.
		std::vector<geometry::OccluderSegment>	   occluderScratch;
		std::vector<const vision::PlacedOccluder*> placedScratch;
		std::vector<std::uint64_t>				   serialScratch;
		std::vector<std::size_t>				   wallScratch;
		std::vector<geometry::ForestBody>		   forestScratch;

		gatherSeeables();
		for (auto [entity, location, memory] : world->view<Location, Memory>()) {
			// Get optional Knowledge component for permanent discovery tracking
			auto* knowledge = world->getComponent<Knowledge>(entity);

			// A point becomes sight's millimetres here, through vision::millimetersOf. `lead` is how far
			// he can be from his build eye before the next pass: the rebuild step plus the farthest he
			// walks until then.
			const std::int64_t		radiusMm   = std::llround(static_cast<double>(memory.sightRadius) * 1000.0);
			const geometry::Vec2i64 observerMm = vision::millimetersOf(location.point);
			// A still colonist walks nothing. `lead` is the pass's walk as it is, what the drawing widens
			// by. What the shape is built to takes the walk up to whole kLeadWalkStepMm, and a build stores
			// that with one kLeadWalkStepMm more, its reach lead, so a frame time jittering across one such
			// boundary at a steady walk never outgrows it, while a real speed-up does. Nothing older than
			// the pass that builds goes into what it stores.
			const auto*		   movement	  = world->getComponent<MovementTarget>(entity);
			const double	   speed	  = movement != nullptr && movement->active ? static_cast<double>(movement->speed) : 0.0;
			const double	   walkedMm	  = speed * intervalSeconds * 1000.0;
			const std::int64_t walkedWholeMm = std::llround(walkedMm);
			const std::int64_t leadMm		 = std::min(vision::kSightLeadMostMm, kSightRebuildStepMm + walkedWholeMm);
			const auto		   walkMm	  = static_cast<std::int64_t>(std::ceil(walkedMm / kLeadWalkStepMm)) * kLeadWalkStepMm;
			const std::int64_t passReachLeadMm = std::min(vision::kSightLeadMostMm, kSightRebuildStepMm + walkMm);
			const std::int64_t reachLeadMm	   = std::min(vision::kSightLeadMostMm, passReachLeadMm + kLeadWalkStepMm);
			const std::int64_t reachMm		   = radiusMm + reachLeadMm;
			VisibilityCache&   entry	  = m_visibilityCache[entity];
			entry.seenThisTick				= true;

			// Rebuild conditions (sight-softening.md 2.4), on the plain disc and the polygon path alike: no
			// build yet; he moved more than the rebuild step from the build; the walls, the shape's
			// tunables, or his sight changed; this pass's lead is longer than the build's, so its reach
			// falls short; the placed rings within the build's reach of its eye are not the ones it was
			// built with; or one recorded at the build was still arriving. On the plain disc, also the
			// first pass a body that puts him on the polygon path (a wall of any kind, an opaque placed
			// ring) lies within his reach of where he stands, so where he takes the polygon path
			// follows where he is, not where his last plain build fell. A stationary colonist hits none
			// of these and keeps his build, and so does one walking over ground with nothing on it.
			const geometry::Vec2i64 moved = vision::nearestCopy(observerMm, entry.builtMm) - entry.builtMm;
			bool due = !entry.built || geometry::dot(moved, moved) > geometry::Int128::product(kSightRebuildStepMm, kSightRebuildStepMm) ||
					   entry.builtVersion != m_geometry.generation() || entry.tunablesVersion != tunablesVersion ||
					   entry.radius != memory.sightRadius || passReachLeadMm > entry.reachLeadMm;
			if (!due && !entry.hasPolygon) {
				due = m_geometry.anyBodyWithin(observerMm, reachMm);
			}
			// A ring in sight of the build, so one that adds forest depth, recorded while still arriving
			// rebuilds each pass the clock runs, until the build that records it whole. One between sight
			// and reach weighs nothing and waits for a step.
			const geometry::Int128 sightSquared = geometry::Int128::product(radiusMm, radiusMm);
			due = due || (clockRuns && std::ranges::any_of(entry.bodies, [&](const vision::SightBody& body) {
							  const geometry::Vec2i64 offset = body.centre - entry.builtMm;
							  return body.arrival < geometry::kFractionOne && geometry::dot(offset, offset) < sightSquared;
						  }));
			if (!due && placed != nullptr) {
				// He is within the rebuild step of the build, so a step more holds every ring in his reach.
				const std::int64_t queryMm = entry.hasPolygon ? entry.reachMm : std::max(entry.reachMm, reachMm) + kSightRebuildStepMm;
				placed->within(entry.builtMm, queryMm, placedScratch);
				serialScratch.clear();
				for (const vision::PlacedOccluder* ring : placedScratch) {
					if (!entry.hasPolygon && ring->kind == vision::BodyKind::Opaque && ring->within(observerMm, reachMm, period)) {
						due = true;
					}
					if (!ring->within(entry.builtMm, entry.reachMm, period)) {
						continue;
					}
					serialScratch.push_back(ring->serial);
				}
				due = due || serialScratch != entry.placedSerials;
			}
			if (!due && !entry.hasPolygon) {
				// On the plain disc his sight is the circle round where he stands.
				entry.builtPoint = location.point;
			}
			// `lead` is the farthest he walks a pass since the build: a pass whose walk the reach lead's
			// margin absorbs keeps the build but lengthens the lead the drawing widens by.
			if (!due) {
				entry.leadMm = std::max(entry.leadMm, leadMm);
			}

			if (due) {
				++builds;
				placedScratch.clear();
				if (placed != nullptr) {
					placed->within(observerMm, reachMm, placedScratch);
				}
				m_geometry.bodiesWithin(observerMm, reachMm, wallScratch);
				entry.bodies.clear();
				entry.placedSerials.clear();
				forestScratch.clear();
				// Any wall in reach takes the polygon path, a stub too, so what a colonist sees of it joins
				// memory; so does an opaque placed ring.
				bool polygonPath  = !wallScratch.empty();
				bool ringsInSight = false;
				for (const std::size_t index : wallScratch) {
					const GeometryIndex::WallBody& wall = m_geometry.bodies()[index];
					vision::SightBody&			   body = entry.bodies.emplace_back(vision::SightBody{
						.source		  = vision::SightBody::Source::Wall,
						.kind		  = wall.kind,
						.id			  = index,
						.edges		  = wall.edges,
						.previousEdge = wall.previousEdge,
						.faces		  = wall.kind == vision::BodyKind::Opaque ? wall.faces : std::vector<vision::Face>{},
						.diameterMm	  = wall.diameterMm,
						.centre		  = wall.centre,
					});
					shiftEast(body, geometry::liftShift(wall.centre.x, observerMm.x, period));
				}
				for (const vision::PlacedOccluder* ring : placedScratch) {
					vision::SightBody& body = entry.bodies.emplace_back(vision::SightBody{
						.source		= vision::SightBody::Source::Placed,
						.kind		= ring->kind,
						.id			= ring->serial,
						.diameterMm = ring->diameterMm,
						.centre		= ring->centre,
						.defName	= ring->defName,
						.arrival	= arrivalOf(*ring),
					});
					const auto corners = static_cast<std::uint32_t>(ring->outline.size());
					for (std::uint32_t corner = 0; corner < corners; ++corner) {
						body.edges.push_back({ring->outline[corner], ring->outline[(corner + 1) % corners]});
						body.previousEdge.push_back((corner + corners - 1) % corners);
					}
					if (body.kind == vision::BodyKind::Opaque) {
						body.faces = vision::facesOf(body.edges, body.previousEdge);
					}
					shiftEast(body, geometry::liftShift(ring->centre.x, observerMm.x, period));
					entry.placedSerials.push_back(ring->serial);
					polygonPath = polygonPath || ring->kind == vision::BodyKind::Opaque;
					const geometry::Vec2i64 offset = body.centre - observerMm;
					ringsInSight = ringsInSight || geometry::dot(offset, offset) < geometry::Int128::product(radiusMm, radiusMm);
					forestScratch.push_back({
						.centre		 = body.centre,
						.widthFactor = geometry::forestWidthFactor(ring->perimeterMm, forest),
						.arrival	 = body.arrival,
					});
				}

				// Forest depth (sight-softening.md 4) from every placed ring in sight, opaque or soft.
				const bool						forestTaken = forestTakenFor(radiusMm);
				const geometry::SightSideValues depthMm		= forestTaken ? forestDepthOf(observerMm, radiusMm, forestScratch, forest)
																		  : geometry::SightSideValues{};
				entry.ranges	= rangesFrom(radiusMm, depthMm);
				entry.path		= polygonPath ? SightPath::Polygon : (ringsInSight ? SightPath::Leg : SightPath::Open);
				entry.hasForest = forestTaken;
				if (entry.hasForest) {
					entry.forest = geometry::forestHalfPlanes(entry.ranges);
				}

				if (!polygonPath) {
					if (entry.hasPolygon) {
						entry.polygon.clear();
						entry.segmentsSeen.clear();
						entry.openingsSeen.clear();
						entry.placedSeen.clear();
						entry.hasPolygon = false;
						++entry.polygonRevision;
					}
					entry.shadowEdges.clear();
				} else {
					// The hard polygon the opaque bodies leave, its shadow edges tagged before the forest
					// shape of his reach cuts it (3.1, 5.1).
					const bool backFacesHidden = opaqueOccluders(observerMm, reachMm, placedScratch, occluderScratch);
					geometry::Ring hard = geometry::computeVisibilityPolygon(observerMm, reachMm, occluderScratch);
					std::vector<vision::ShadowEdge> tagged = vision::tagShadowEdges(hard, observerMm, entry.bodies);
					entry.polygonRim.clear();
					if (forestTaken) {
						geometry::Ring	  rim = geometry::forestShape(observerMm, rangesFrom(reachMm, depthMm));
						vision::ForestCut cut = vision::cutByForest(hard, observerMm, rim, std::move(tagged), entry.bodies);
						if (cut.cut) {
							entry.polygonRim = std::move(rim);
						}
						if (!cut.cut && !clipFailureLogged) {
							clipFailureLogged = true;
							LOG_WARNING(
								Engine,
								"Vision: the forest clip could not cut the hard polygon at (%lld, %lld) mm; it serves uncut",
								static_cast<long long>(observerMm.x),
								static_cast<long long>(observerMm.y)
							);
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
					// generation and forces a rebuild here.
					rememberStructures(
						observerMm, radiusMm, entry.ranges, entry.polygon, backFacesHidden, memory, entry.segmentsSeen, entry.openingsSeen, entry.bodies, entry.placedSeen
					);
				}
				entry.builtMm		  = observerMm;
				entry.builtVersion	  = m_geometry.generation();
				entry.tunablesVersion = tunablesVersion;
				entry.radius		  = memory.sightRadius;
				entry.leadMm		  = leadMm;
				entry.reachLeadMm	  = reachLeadMm;
				entry.reachMm		  = reachMm;
				entry.built			  = true;
				++entry.buildRevision;
				entry.builtPoint	  = location.point;
			}

			const SightShape shape = shapeOf(entry);
			lookOver(entity, location.point, memory.sightRadius, &shape, memory, knowledge);
		}

		for (const Discovery& discovery : m_learnedScratch) {
			for (const DiscoveryObserver& listener : m_discoveryObservers) {
				listener(discovery);
			}
		}
		m_learnedScratch.clear();

		// Prune cache entries for observers not seen this tick (dead/despawned).
		// Mark-and-sweep keeps the map bounded.
		for (auto it = m_visibilityCache.begin(); it != m_visibilityCache.end();) {
			if (it->second.seenThisTick) {
				it->second.seenThisTick = false; // reset for next tick
				++it;
			} else {
				it = m_visibilityCache.erase(it);
			}
		}
	}

	void VisionSystem::rememberArea(EntityID observer, world::WorldPoint center, float radiusMeters) {
		auto* memory = world->getComponent<Memory>(observer);
		if (memory == nullptr) {
			return;
		}
		ensureTerrainDefinitionsRegistered();
		m_sightingTime.reset();
		gatherSeeables();
		lookOver(observer, center, radiusMeters, nullptr, *memory, world->getComponent<Knowledge>(observer));
		m_learnedScratch.clear();
	}

	void VisionSystem::gatherSeeables() {
		m_seeables.clear();
		m_seeableIndex.clear();
		for (auto [entity, location, appearance] : world->view<Location, Appearance>()) {
			m_seeableIndex.insert(m_seeables.size(), location.point);
			m_seeables.push_back({.entity = entity, .point = location.point, .appearance = &appearance});
		}
	}

	void VisionSystem::rememberStructures(
		geometry::Vec2i64					  centerMm,
		std::int64_t						  radiusMm,
		const geometry::SightSideValues&	  ranges,
		const geometry::Ring&				  builtPolygon,
		bool								  backFacesHidden,
		Memory&								  memory,
		std::vector<construction::SegmentId>& segments,
		std::vector<construction::OpeningId>& openings,
		std::span<const vision::SightBody>	  bodies,
		std::vector<geometry::Ring>&		  placedSeen
	) {
		segments.clear();
		openings.clear();
		placedSeen.clear();
		// The polygon may reach a rebuild step past sight; what is seen is the part within its rim, the forest
		// shape of his sight round the build that the seen record cuts it to (sight-softening.md 6.4).
		const geometry::Ring polygon = geometry::starClippedToConvex(builtPolygon, centerMm, vision::rimOf(centerMm, ranges));
		// Pass 0: structure-as-observable (vision-architecture D4). A wall or
		// opening that bounds or intersects the visibility polygon is seen, and
		// its stable construction id enters memory. Runs only for indoor
		// observers (a polygon exists here), over built structures radius-culled
		// to dozens; the per-edge crossing test is O(structures * ring edges) but
		// both are small. Deterministic: set inserts are order-independent.
		//
		// A wall is seen when one of its outline edges (the occluders) is, an
		// opening when the stretch of either wall face across it is: a transparent
		// opening's gap mouth, which a steep eye crosses though every ray then ends
		// on the far jamb, or an opaque opening's face. A span [p0,p1] is seen if either
		// endpoint lies in/on the polygon, or the span crosses a ring edge. The
		// crossing fallback matters because a wall's near face IS the polygon
		// boundary: a long wall facing the observer can have both corners out of
		// sight radius while its middle is the boundary seen along, which an
		// endpoint-only test would miss.
		const auto pointSeen = [&](geometry::Vec2i64 point) {
			return geometry::pointInPolygon(point, polygon) != geometry::PointInPolygon::Outside;
		};
		const auto structureSeen = [&](geometry::Vec2i64 p0, geometry::Vec2i64 p1) -> bool {
			if (pointSeen(p0) || pointSeen(p1)) {
				return true;
			}
			for (std::size_t i = 0; i < polygon.size(); ++i) {
				const geometry::Vec2i64& e0 = polygon[i];
				const geometry::Vec2i64& e1 = polygon[(i + 1) % polygon.size()];
				if (geometry::intersectSegments(p0, p1, e0, e1).relation != geometry::SegmentRelation::Disjoint) {
					return true;
				}
			}
			return false;
		};

		// From outside the solid a back face is hidden but for its ends (GeometryIndex.h),
		// which can touch the polygon where another wall's face meets it.
		// A wall's edges are listed together, so one already seen is the last one added.
		// Each structure is read in the polygon's copy, the centre's.
		const std::int64_t period = vision::periodMillimeters();
		for (const GeometryIndex::OccluderRecord& occluder : m_geometry.occluders()) {
			if ((!segments.empty() && segments.back() == occluder.source) ||
				!occluder.within(centerMm, radiusMm, period)) {
				continue;
			}
			const geometry::OccluderSegment edge = vision::shiftedEast(occluder.seg, geometry::liftShift(occluder.centre.x, centerMm.x, period));
			const bool						seen = backFacesHidden && GeometryIndex::facesAway(edge, centerMm) ? pointSeen(edge.a) || pointSeen(edge.b)
																								  : structureSeen(edge.a, edge.b);
			if (seen) {
				memory.rememberSegment(occluder.source);
				segments.push_back(occluder.source);
			}
		}

		for (const auto& op : m_geometry.builtOpenings()) {
			if (!op.within(centerMm, radiusMm, period)) {
				continue;
			}
			const std::int64_t				shift = geometry::liftShift(op.centre.x, centerMm.x, period);
			const geometry::OccluderSegment left  = vision::shiftedEast({op.leftFace.start, op.leftFace.end}, shift);
			const geometry::OccluderSegment right = vision::shiftedEast({op.rightFace.start, op.rightFace.end}, shift);
			if (structureSeen(left.a, left.b) || structureSeen(right.a, right.b)) {
				memory.rememberOpening(op.openingId);
				openings.push_back(op.openingId);
			}
		}

		// An opaque placed body is seen by a wall's test: one of its outline edges is. Its inside is
		// never in sight, so its footprint joins the seen record as a seen wall's does.
		for (const vision::SightBody& body : bodies) {
			if (body.source != vision::SightBody::Source::Placed || body.kind != vision::BodyKind::Opaque) {
				continue;
			}
			if (std::ranges::any_of(body.edges, [&](const geometry::OccluderSegment& edge) { return structureSeen(edge.a, edge.b); })) {
				geometry::Ring& outline = placedSeen.emplace_back();
				for (const geometry::OccluderSegment& edge : body.edges) {
					outline.push_back(edge.a);
				}
			}
		}
	}

	void VisionSystem::learn(EntityID observer, Knowledge& knowledge, uint32_t defNameId) {
		if (!knowledge.learn(defNameId)) {
			return;
		}
		auto& registry = assets::AssetRegistry::Get();
		m_learnedScratch.push_back({.colonist = observer, .kind = DiscoveryKind::NewKind, .definition = defNameId});
		const assets::RecipeDef* recipe = recipeUnlockedBy(knowledge, defNameId, registry, assets::RecipeRegistry::Get());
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
		EntityID			  observer,
		world::WorldPoint	  center,
		float				  radiusMeters,
		const SightShape*	  shape,
		Memory&				  memory,
		Knowledge*			  knowledge
	) {
		auto& registry = assets::AssetRegistry::Get();

		const float sightRadiusSq = radiusMeters * radiusMeters;
		const auto	inRadius	  = [&](world::WorldPoint candidate) {
			  const glm::vec2 offset = world::offset(center, candidate);
			  return offset.x * offset.x + offset.y * offset.y <= sightRadiusSq;
		};

		// A candidate already inside the sight radius is visible iff his sight shape holds it from where he
		// stands (on its boundary counts as seen). The plain disc holds everything in radius.
		auto visible = [&](world::WorldPoint candidate) -> bool { return shape == nullptr || shape->holds(center, candidate); };

		// Reconciliation (vision-architecture D4): a remembered entity whose position
		// the observer can see RIGHT NOW, but which is neither in the placement index
		// nor among the ECS entities pass 2 sees this tick, is stale -- forget it so
		// tasks fail gracefully and belief replans trigger. This is the continuous, look-and-correct corrector for
		// targets the colonist is away from; ActionSystem keeps its at-target
		// forgets (the synchronous backstop that closes the 0-5 frame throttle
		// window where AIDecision could re-select a just-failed phantom).
		//
		// Gate cheaply, in order: radius (squared distance, no sqrt) -> visible()
		// (the polygon test, indoors only) -> the index query (the costly step).
		// Only what's both in range AND not occluded gets verified: you can't
		// notice a bush is gone through a wall. The index check distinguishes
		// destructive harvest/pickup (removeEntity drops it from the index ->
		// forget) from a regrowth cooldown (entity stays in the index, only a
		// separate cooldown map flips -> keep). Shore entries are synthetic
		// terrain, not placement entities; they never disappear, so skip them.
		//
		// Entries absent from the index are only candidates: piles, storage containers, stations and
		// spawned flora live in the ECS alone, so pass 2 strikes off each one it sees,
		// and what is left after it is forgotten. An unchanged pile in view then costs
		// no memory write. Forgetting a SET of keys is order-independent (no LRU/
		// capability state read here depends on order), so this stays deterministic
		// regardless of unordered_map traversal order.
		//
		// Null placement data -> can't verify -> forget nothing (same guard as
		// pass 1). Cost: one pass over knownWorldEntities per observer per tick
		// (throttled to every m_updateInterval frames); a colonist's remembered
		// set is realistically dozens-to-hundreds, and most entries fail the cheap
		// radius/visible gate before ever touching the index.
		std::vector<StaleCandidate>& stale = m_staleScratch;
		stale.clear();
		if (m_placementExecutor != nullptr && m_chunkManager != nullptr) {
			for (const auto& [key, known] : memory.knownWorldEntities) {
				// Shore points are terrain, not placement entities -- never reconcile.
				if (known.defNameId == m_shoreDefNameId) {
					continue;
				}

				if (!inRadius(known.position)) {
					continue; // out of sight radius
				}
				if (!visible(known.position)) {
					continue; // occluded -- can't see whether it's gone
				}

				// Existence check: is a PlacedEntity of the same defName still in the
				// index near the remembered position? Query a tiny radius (the position
				// is the entity's own, quantized only by memory's 0.1 m cell), then
				// match by defName.
				const std::string& defName = registry.getDefName(known.defNameId);
				if (defName.empty()) {
					continue; // unknown id -> can't verify -> keep
				}

				const world::ChunkCoordinate coord = known.position.chunk();
				if (!m_chunkManager->placed(coord)) {
					continue; // chunk not placed -> can't verify -> keep
				}
				const auto* chunkIndex = m_placementExecutor->getChunkIndex(coord);
				if (chunkIndex == nullptr) {
					continue; // no index -> can't verify -> keep
				}

				constexpr float kPresenceEpsilon = 0.2F; // tiles; covers the 0.1m memory quantization
				// hasNearby is the allocation-free presence check (queryRadius would
				// build a vector just to test emptiness).
				if (!chunkIndex->hasNearby(assets::metersInChunk(m_placementExecutor->placedGrid(), coord, known.position), kPresenceEpsilon, defName)) {
					stale.push_back({key, known.position, known.defNameId, false});
				}
			}
			std::ranges::sort(stale, {}, &StaleCandidate::key);
		}

		// The chunks within sight, worked out once a look for pass 1 and pass 3.
		const bool readsPlaced = m_placementExecutor != nullptr && m_chunkManager != nullptr;
		const bool readsShore  = m_chunkManager != nullptr && m_shoreDefNameId != 0;
		std::vector<world::ChunkCoordinate>& chunksInSight = chunksInSightScratch;
		chunksInSight.clear();
		if (readsPlaced || readsShore) {
			world::WorldGrid::active().chunksNear(center, radiusMeters, chunksInSight);
		}

		// Pass 1: placed entities from world generation (needs placement data wired).
		if (readsPlaced) {
			for (const world::ChunkCoordinate coord : chunksInSight) {
				// Only query placed chunks for placed entities
				if (!m_chunkManager->placed(coord)) {
					continue;
				}

				const auto* chunkIndex = m_placementExecutor->getChunkIndex(coord);
				if (chunkIndex == nullptr) {
					continue;
				}

				// Remember each discovered entity
				for (const auto* placedEntity : chunkIndex->queryRadius(assets::metersInChunk(m_placementExecutor->placedGrid(), coord, center), radiusMeters)) {
					const world::WorldPoint placedAt = placedEntity->point(m_placementExecutor->placedGrid(), coord);
					// Occlusion gate: skip entities a wall hides.
					if (!visible(placedAt)) {
						continue;
					}

					// Get defNameId and capability mask for registry notification
					uint32_t defNameId = registry.getDefNameId(placedEntity->defName);
					if (defNameId == 0) {
						continue;
					}
					uint16_t capabilityMask = registry.getCapabilityMask(defNameId);

					// Remember in colonist's memory (returns true only for NEW discoveries)
					bool isNewDiscovery = memory.rememberWorldEntity(placedAt, defNameId, capabilityMask);

					if (isNewDiscovery && knowledge != nullptr) {
						learn(observer, *knowledge, defNameId);
					}
				}
			}
		}

		// Pass 2: ECS entities with Appearance (e.g., bio piles created by ActionSystem).
		// These are runtime-spawned entities, as opposed to those placed during world generation, movers
		// (other colonists) among them.
		// The index finds a candidate by float distance; the margin keeps every one inRadius takes.
		constexpr float kSeeableMarginMeters = 1.0F;
		m_nearSeeables.clear();
		m_seeableIndex.within(center, radiusMeters + kSeeableMarginMeters, m_nearSeeables);
		std::ranges::sort(m_nearSeeables);
		for (const uint64_t seeableIndex : m_nearSeeables) {
			const auto& [otherEntity, otherAt, appearancePointer] = m_seeables[seeableIndex];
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
				memory.rememberDynamicEntity(otherEntity, defNameId, otherAt, *m_sightingTime);
				continue;
			}
			// A crated item is used for nothing until it is set up: a crated bed is no bed. Not counted as
			// seen either, so an item the player re-crates where it stood is forgotten.
			if (world->hasComponent<Packaged>(otherEntity)) {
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
				bool isNewDiscovery = memory.rememberWorldEntity(otherAt, defNameId, capabilityMask);

				if (isNewDiscovery && knowledge != nullptr) {
					learn(observer, *knowledge, defNameId);
				}
			}
		}

		for (const StaleCandidate& candidate : stale) {
			if (!candidate.seen) {
				memory.forgetWorldEntity(candidate.position, candidate.defNameId);
			}
		}

		// Pass 3: shore points, sampled along each chunk's water rings when the
		// chunk was generated (terrain polygons D11), in the chunk's own frame.
		if (readsShore) {
			for (const world::ChunkCoordinate coord : chunksInSight) {
				const auto* chunk = m_chunkManager->getChunk(coord);
				if (chunk == nullptr) {
					continue;
				}

				// A shore point a box round him in the chunk's frame leaves out is past his sight; the metre of margin covers
				// the float inRadius measures in.
				const world::Frame		chunkFrame(coord);
				const geometry::Vec2i64 centerMillimeters = chunkFrame.millimeters(center);
				const std::int64_t		reachMillimeters  = std::llround(static_cast<double>(radiusMeters) * 1000.0) + 1000;
				for (const geometry::Vec2i64& shoreMillimeters : chunk->terrainPolygons().shorePoints) {
					if (std::abs(shoreMillimeters.x - centerMillimeters.x) > reachMillimeters ||
						std::abs(shoreMillimeters.y - centerMillimeters.y) > reachMillimeters) {
						continue;
					}
					const world::WorldPoint shoreAt = chunkFrame.point(shoreMillimeters);
					if (!inRadius(shoreAt)) {
						continue;
					}
					// Occlusion gate: skip shore a wall hides.
					if (!visible(shoreAt)) {
						continue;
					}

					memory.rememberWorldEntity(shoreAt, m_shoreDefNameId, m_shoreCapabilityMask);

					if (knowledge != nullptr) {
						learn(observer, *knowledge, m_shoreDefNameId);
					}
				}
			}
		}
	}

} // namespace ecs
