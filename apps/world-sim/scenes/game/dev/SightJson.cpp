#include "scenes/game/dev/SightJson.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <visibility/ForestDepth.h>
#include <visibility/ForestShape.h>
#include <visibility/SightPolygon.h>

#include <algorithm>

namespace world_sim {

	namespace {
		std::string fromLanding(const world::WorldPoint& point) {
			const glm::dvec2 meters = devMetersFromLanding(point);
			return "{\"x\":" + jsonNumber(meters.x) + ",\"y\":" + jsonNumber(meters.y) + "}";
		}

		std::string bodyJson(const vision::SightBody& body, const world::Frame& eye) {
			const bool	placed = body.source == vision::SightBody::Source::Placed;
			std::string out	   = "{\"source\":\"" + std::string(placed ? "placed" : "wall") + "\",\"kind\":\"" +
							  std::string(body.kind == vision::BodyKind::Opaque ? "opaque" : "soft") + "\"";
			out += placed ? ",\"serial\":" + std::to_string(body.id) + ",\"defName\":\"" + jsonEscape(body.defName) + "\""
						  : ",\"wallBody\":" + std::to_string(body.id);
			out += ",\"diameterMm\":" + std::to_string(body.diameterMm) + ",\"centre\":" + fromLanding(eye.point(body.centre)) +
				   ",\"corners\":" + std::to_string(body.edges.size()) +
				   ",\"arrival\":" + jsonNumber(static_cast<double>(body.arrival) / static_cast<double>(geometry::kFractionOne)) + "}";
			return out;
		}
	} // namespace

	std::string sightBodiesJson(std::span<const ColonistSightBodies> colonists) {
		std::string out = "{\"colonists\":[";
		for (std::size_t index = 0; index < colonists.size(); ++index) {
			const ColonistSightBodies& colonist = colonists[index];
			out += (index == 0 ? "" : ",");
			out += "{\"id\":" + std::to_string(colonist.id) + ",\"name\":\"" + jsonEscape(colonist.name) + "\",\"eye\":" +
				   fromLanding(colonist.eye->point(geometry::Vec2i64{0, 0})) + ",\"leadMm\":" + std::to_string(colonist.leadMm) +
				   ",\"reachMm\":" + std::to_string(colonist.reachMm) + ",\"path\":\"" + jsonEscape(colonist.path) + "\",\"rangesMm\":[";
			if (colonist.ranges != nullptr) {
				for (std::size_t side = 0; side < colonist.ranges->size(); ++side) {
					out += (side == 0 ? "" : ",") + std::to_string((*colonist.ranges)[side]);
				}
			}
			// How far the forest shape's support along each side's normal falls short of its range times
			// cos(pi / kSightSides): what convexity takes (sight-softening.md 10, limit 7).
			out += "],\"convexityTakesMm\":[";
			if (colonist.ranges != nullptr) {
				const geometry::Ring forest = geometry::forestShape({0, 0}, *colonist.ranges);
				for (std::size_t side = 0; side < colonist.ranges->size(); ++side) {
					std::int64_t support = 0;
					for (std::size_t vertex = 0; vertex < forest.size(); ++vertex) {
						const std::int64_t along = geometry::kSightSideNormals[side][0] * forest[vertex].x + geometry::kSightSideNormals[side][1] * forest[vertex].y;
						support					 = vertex == 0 ? along : std::max(support, along);
					}
					const std::int64_t rim = (*colonist.ranges)[side] * geometry::kSightCosHalfSide / geometry::kSightDirectionScale;
					out += (side == 0 ? "" : ",") + std::to_string(rim - support / geometry::kSightSideNormalScale);
				}
			}
			out += "],\"rangeChangeMm\":" + std::to_string(colonist.rangeChangeMm) +
				   ",\"greatestRangeChangeMm\":" + std::to_string(colonist.greatestRangeChangeMm) + ",\"bodies\":[";
			if (colonist.bodies != nullptr) {
				for (std::size_t body = 0; body < colonist.bodies->size(); ++body) {
					out += (body == 0 ? "" : ",") + bodyJson((*colonist.bodies)[body], *colonist.eye);
				}
			}
			out += "],\"shadowEdges\":[";
			if (colonist.shadowEdges != nullptr) {
				for (std::size_t edge = 0; edge < colonist.shadowEdges->size(); ++edge) {
					const vision::ShadowEdge& shadow = (*colonist.shadowEdges)[edge];
					out += (edge == 0 ? "" : ",");
					out += "{\"body\":" + std::to_string(shadow.body) + ",\"corner\":" + std::to_string(shadow.corner) +
						   ",\"litTurn\":" + std::to_string(shadow.litTurn) + "}";
				}
			}
			out += "]}";
		}
		return out + "]}";
	}

	std::string sightTunablesJson(const vision::SightTunables& tunables) {
		const vision::SightTunables start;
		std::string					out = "{\"tunables\":[";
		bool						first = true;
		for (const vision::SightTunableRange& range : vision::sightTunableRanges()) {
			out += (first ? "" : ",");
			first = false;
			out += "{\"name\":\"" + std::string(range.name) + "\",\"value\":" + std::to_string(tunables.*range.field) +
				   ",\"least\":" + std::to_string(range.least) + ",\"most\":" + std::to_string(range.most) +
				   ",\"start\":" + std::to_string(start.*range.field) + "}";
		}
		return out + "]}";
	}

	bool setSightTunable(vision::SightTunables& tunables, const std::string& name, std::int64_t value) {
		for (const vision::SightTunableRange& range : vision::sightTunableRanges()) {
			if (name == range.name) {
				tunables.*range.field = value;
				return true;
			}
		}
		return false;
	}

} // namespace world_sim
