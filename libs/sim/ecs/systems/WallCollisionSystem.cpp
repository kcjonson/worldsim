#include "WallCollisionSystem.h"

#include "DoorSystem.h"
#include "FarAnimalSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"
#include "../components/WildAnimal.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
#include <construction/OpeningGeometry.h>
#include <construction/WallSides.h>

#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ecs {

namespace {

	namespace cons = construction;

	// The [from, to] share of the centreline a built door leaves open.
	struct DoorSpan {
		float				 from = 0.0F;
		float				 to = 0.0F;
		const cons::Opening* door = nullptr;
	};

	// One built wall's band (construction::wallBand, the footprint a wall also waits on to be clear
	// before it completes), its ends as points, read exactly from the construction world's millimetres,
	// and its precomputed door-gap spans. All resolved once per update() so the per-agent inner loop stays
	// cheap -- no registry lookups and no rescan of every opening per agent.
	struct SolidWall {
		cons::WallBand		  band;
		world::WorldPoint	  start;
		world::WorldPoint	  end;
		std::vector<DoorSpan> doorSpans;
	};

	constexpr float kMillimetersPerMeter = 1000.0F;

	// The walls a frame reaches, their bands in its metres.
	std::vector<SolidWall> inFrame(const std::vector<SolidWall>& walls, const world::Frame& frame) {
		std::vector<SolidWall> reached;
		for (const SolidWall& wall : walls) {
			if (!frame.reaches(wall.start) || !frame.reaches(wall.end)) {
				continue;
			}
			SolidWall local = wall;
			local.band.start = frame.meters(wall.start);
			local.band.end	 = frame.meters(wall.end);
			reached.push_back(std::move(local));
		}
		return reached;
	}

	// The centreline span [from, to], in shares of the wall's length, an opening of `type` leaves open: the same clear
	// width NavInputBuilder cuts the band at, so the collision gap matches the navmesh gap the path was solved against.
	std::pair<float, float> openSpan(const cons::Opening& opening, const assets::OpeningTypeDef& type, float wallLengthMm) {
		const float halfExtent = (static_cast<float>(type.widthMm) * 0.5F) / wallLengthMm;
		return {std::clamp(opening.t - halfExtent, 0.0F, 1.0F), std::clamp(opening.t + halfExtent, 0.0F, 1.0F)};
	}

	// A door `doors` doesn't hold yet was solid wall until this tick, with nobody in it.
	bool letsIn(const DoorSystem* doors, const cons::Opening& door, bool isAnimal) {
		std::optional<DoorSystem::Passage> passage;
		if (doors != nullptr) {
			passage = doors->passageOf(door.id);
		}
		if (!passage.has_value()) {
			passage = DoorSystem::Passage{
				.people = door.setting != cons::DoorSetting::LockedClosed, .animals = door.setting == cons::DoorSetting::AlwaysOpen
			};
		}
		return isAnimal ? passage->animals : passage->people;
	}

} // namespace

BuiltWallsTouched builtWallsTouched(const cons::ConstructionWorld& world, world::WorldPoint point, float radiusMeters) {
	BuiltWallsTouched	touched;
	const world::Frame	frame = world::Frame::at(point);
	const glm::vec2		at = frame.meters(point);
	for (const cons::WallSegment& wall : world.segments()) {
		if (wall.state != cons::FoundationState::Built) {
			continue;
		}
		const std::optional<cons::WallBand> band = cons::wallBand(world, frame, wall);
		if (!band.has_value() || !band->overlaps(at, radiusMeters)) {
			continue;
		}
		touched.walls.push_back(wall.id);
		const glm::vec2 run = band->end - band->start;
		const float		lengthMm = glm::length(run) * kMillimetersPerMeter;
		for (const cons::Opening& opening : world.openings()) {
			const auto* type = assets::ConstructionRegistry::Get().getOpeningType(opening.type);
			if (opening.segment != wall.id || opening.state != cons::FoundationState::Built || type == nullptr || lengthMm <= 0.0F) {
				continue;
			}
			const auto [from, to] = openSpan(opening, *type, lengthMm);
			const cons::WallBand gap{band->start + run * from, band->start + run * to, band->halfThicknessMeters, true, true};
			if (gap.overlaps(at, radiusMeters)) {
				touched.openings.push_back(opening.id);
			}
		}
	}
	return touched;
}

void WallCollisionSystem::update(float /*deltaTime*/) {
	if (m_construction == nullptr) {
		return; // not wired (e.g. headless tests, early init): nothing to collide with
	}

	const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();

	// Gather the BUILT wall bands once. A blueprint wall is not physical, so it
	// never collides (mirrors extractWalls' Built-only gate). A zero/unknown
	// thickness preset contributes no band.
	std::vector<SolidWall> bands;
	bands.reserve(m_construction->segments().size());
	for (const cons::WallSegment& seg : m_construction->segments()) {
		if (seg.state != cons::FoundationState::Built) {
			continue;
		}
		const cons::Vertex* first = m_construction->getVertex(seg.v0);
		const cons::Vertex* second = m_construction->getVertex(seg.v1);
		if (first == nullptr || second == nullptr) {
			continue;
		}
		// Its ends are read into each mover's frame below; the band here gives its thickness and its free ends.
		const std::optional<cons::WallBand> wallBand = cons::wallBand(*m_construction, world::Frame::at(first->point), seg);
		if (!wallBand.has_value()) {
			continue;
		}

		SolidWall band{.band = *wallBand, .start = first->point, .end = second->point, .doorSpans = {}};

		// Precompute this segment's door gaps ONCE here, not per agent: the
		// centerline span of every BUILT door. Windows and blueprint openings
		// leave the band solid.
		const float segLengthMm = metersApart(band.start, band.end) * kMillimetersPerMeter;
		if (segLengthMm > 0.0F) {
			for (const cons::Opening& op : m_construction->openings()) {
				if (op.segment != seg.id || op.state != cons::FoundationState::Built || !cons::isDoor(op)) {
					continue;
				}
				const auto [from, to] = openSpan(op, *registry.getOpeningType(op.type), segLengthMm);
				band.doorSpans.push_back({.from = from, .to = to, .door = &op});
			}
		}
		bands.push_back(std::move(band));
	}

	if (bands.empty()) {
		return; // no built walls: no-op (and no per-agent work)
	}

	// Two relaxation iterations so an agent wedged into a corner between two
	// perpendicular walls settles against BOTH: iteration 1 clears the wall it
	// penetrates deepest, iteration 2 (re-projecting against the moved position)
	// clears the other. Same pattern as CollisionSystem.
	// Each agent is pushed in its chunk's own frame (world-coordinates.md section 4), into which the bands are read
	// once.
	std::unordered_map<world::ChunkCoordinate, std::vector<SolidWall>> bandsByFrame;
	const DoorSystem*												   doors = world->tryGetSystem<DoorSystem>();
	// One who met no wall in the first meets none in the second.
	std::vector<EntityID> pushed; // in the view's order
	for (int iter = 0; iter < 2; ++iter) {
		auto next = pushed.cbegin();
		for (auto [entity, location, radius] : world->view<Location, AgentRadius>()) {
			if (iter > 0) {
				if (next == pushed.cend()) {
					break;
				}
				if (entity != *next) {
					continue;
				}
				++next;
			}
			if (isFarAnimal(*world, entity)) {
				continue;
			}
			const world::ChunkCoordinate chunk = location.point.chunk();
			const world::Frame			 frame(chunk);
			auto						 cached = bandsByFrame.find(chunk);
			if (cached == bandsByFrame.end()) {
				cached = bandsByFrame.emplace(chunk, inFrame(bands, frame)).first;
			}
			const glm::vec2 start = frame.meters(location.point);
			glm::vec2		p = start;
			const float r = radius.radiusMeters;

			for (const SolidWall& band : cached->second) {
				const glm::vec2 d  = band.band.end - band.band.start;
				const float		len2 = glm::dot(d, d);
				if (len2 <= 1e-12F) {
					continue; // degenerate segment (should not happen: ZeroLength is rejected)
				}

				if (!band.band.overlaps(p, r)) {
					continue;
				}
				const float tProj = glm::dot(band.band.closestPoint(p) - band.band.start, d) / len2;

				// Door-gap exemption: if the projection lands in one of this band's
				// precomputed door spans, the wall has a real gap there, and the agent
				// may pass through it if the door lets them in.
				bool inDoorGap = false;
				for (const DoorSpan& span : band.doorSpans) {
					if (tProj >= span.from && tProj <= span.to) {
						inDoorGap = letsIn(doors, *span.door, world->hasComponent<WildAnimal>(entity));
						break;
					}
				}
				if (inDoorGap) {
					continue;
				}

				p += band.band.offsetClear(p, r);
			}

			if (p != start) {
				setPosition(*world, entity, frame.point(p));
				if (iter == 0) {
					pushed.push_back(entity);
				}
			}
		}
	}
}

} // namespace ecs
