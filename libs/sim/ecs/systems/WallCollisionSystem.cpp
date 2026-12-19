#include "WallCollisionSystem.h"

#include "../EntityPosition.h"
#include "../World.h"
#include "../components/AgentRadius.h"
#include "../components/Location.h"

#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionWorld.h>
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

	// One built wall's band (construction::wallBand, the footprint a wall also waits on to be clear
	// before it completes), its ends as points, read exactly from the construction world's millimetres,
	// and its precomputed door-gap spans (the [t0,t1] centerline ranges of built pathable openings). All
	// resolved once per update() so the per-agent inner loop stays cheap -- no registry lookups and no
	// rescan of every opening per agent.
	struct SolidWall {
		cons::WallBand						 band;
		world::WorldPoint					 start;
		world::WorldPoint					 end;
		std::vector<std::pair<float, float>> doorSpans;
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

} // namespace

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
		// centerline span [t0,t1] of every BUILT, PATHABLE opening. Windows
		// (non-pathable) and blueprint openings leave the band solid. The span uses
		// the same clear-width formula NavInputBuilder cuts the band at, so the
		// collision gap matches the navmesh gap the path was solved against.
		const float segLengthMm = glm::length(world::offset(band.start, band.end)) * kMillimetersPerMeter;
		if (segLengthMm > 0.0F) {
			for (const cons::Opening& op : m_construction->openings()) {
				if (op.segment != seg.id || op.state != cons::FoundationState::Built) {
					continue;
				}
				const auto* type = registry.getOpeningType(op.type);
				if (type == nullptr || !type->pathable) {
					continue;
				}
				const float halfExtent = (static_cast<float>(type->widthMm) * 0.5F) / segLengthMm;
				band.doorSpans.emplace_back(std::clamp(op.t - halfExtent, 0.0F, 1.0F),
											std::clamp(op.t + halfExtent, 0.0F, 1.0F));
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
	// Each agent is pushed in a frame at its chunk (world-coordinates.md section 4); the bands are read into each
	// chunk's frame once.
	std::unordered_map<world::ChunkCoordinate, std::vector<SolidWall>> bandsByFrame;
	for (int iter = 0; iter < 2; ++iter) {
		for (auto [entity, location, radius] : world->view<Location, AgentRadius>()) {
			const world::Frame frame = world::Frame::at(location.point);
			auto			   cached = bandsByFrame.find(location.point.chunk());
			if (cached == bandsByFrame.end()) {
				cached = bandsByFrame.emplace(location.point.chunk(), inFrame(bands, frame)).first;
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
				// precomputed pathable-opening spans, the wall has a real gap there
				// and the agent may pass through it.
				bool inDoorGap = false;
				for (const std::pair<float, float>& span : band.doorSpans) {
					if (tProj >= span.first && tProj <= span.second) {
						inDoorGap = true;
						break;
					}
				}
				if (inDoorGap) {
					continue;
				}

				p += band.band.offsetClear(p, r);
			}

			if (p != start) {
				setPosition(*world, entity, location.point + (p - start));
			}
		}
	}
}

} // namespace ecs
