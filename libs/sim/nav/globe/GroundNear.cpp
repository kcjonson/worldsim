#include "GroundNear.h"

#include "../NavInputBuilder.h"

#include <algorithm>
#include <array>
#include <unordered_set>

namespace nav::globe {

	using geometry::Vec2i64;
	using geometry::globe::PatchableMesh;
	using geometry::globe::Place;
	using geometry::nav::FaceTags;
	using geometry::nav::NavTriangle;
	using geometry::nav::RingId;

	namespace {

		NavTriangle taggedWithout(const PatchableMesh& mesh, std::int32_t triangle, const std::function<bool(RingId)>& isLeftOut) {
			NavTriangle	   face = mesh.triangles()[static_cast<std::size_t>(triangle)];
			const FaceTags tags = mesh.tagsWithout(triangle, isLeftOut);
			face.faceBlocker = tags.blocker;
			face.faceOpening = tags.opening;
			return face;
		}

	} // namespace

	NavTriangle groundBeneath(const PatchableMesh& mesh, std::int32_t triangle) {
		return taggedWithout(mesh, triangle, [&mesh](RingId ring) { return mesh.outline(ring).provenanceId == kProvenancePlaced; });
	}

	GroundNear groundNear(const PatchableMesh& mesh, const GroundNearAsk& ask) {
		const auto isOpen = [&](std::int32_t triangle) {
			return isCrossed(taggedWithout(mesh, triangle, ask.isLeftOut), ask.closedDoors);
		};
		const auto meetsBox = [&ask](std::span<const Vec2i64> corners) {
			glm::dvec2 low(static_cast<double>(corners.front().x), static_cast<double>(corners.front().y));
			glm::dvec2 high = low;
			for (const Vec2i64& corner : corners) {
				const glm::dvec2 at(static_cast<double>(corner.x), static_cast<double>(corner.y));
				low = glm::min(low, at);
				high = glm::max(high, at);
			}
			constexpr auto	 kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);
			const glm::dvec2 boxLow = ask.lowMeters * kMillimeters;
			const glm::dvec2 boxHigh = ask.highMeters * kMillimeters;
			return low.x <= boxHigh.x && boxLow.x <= high.x && low.y <= boxHigh.y && boxLow.y <= high.y;
		};
		// The frame is seen from above with y south, so the mesh's triangles run clockwise in it. Turned round here, edge i goes
		// from corner i + 1 to corner i of the mesh's.
		const auto cornersOf = [&](std::int32_t triangle) {
			const auto&			   v = mesh.triangles()[static_cast<std::size_t>(triangle)].v;
			std::array<Vec2i64, 3> corners;
			std::ranges::transform(v, corners.begin(), [&](std::uint32_t at) { return ask.frame.toMillimeters(mesh.vertices()[at]); });
			return corners;
		};

		GroundNear						 found;
		std::vector<std::int32_t>		 pending;
		std::unordered_set<std::int32_t> reached;
		for (const Place& seed : ask.seeds) {
			const std::int32_t triangle = mesh.locate(seed);
			if (triangle < 0) {
				found.reachesUnmeshed = true;
			} else if (reached.insert(triangle).second) {
				pending.push_back(triangle);
			}
		}
		while (!pending.empty()) {
			const std::int32_t triangle = pending.back();
			pending.pop_back();
			const std::array<Vec2i64, 3> corners = cornersOf(triangle);
			const bool					 isStandable = isOpen(triangle);
			(isStandable ? found.open : found.blocked).push_back({corners[0], corners[2], corners[1]});
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const std::int32_t	   across = mesh.triangles()[static_cast<std::size_t>(triangle)].neighbor[edge];
				const GroundNear::Edge side{corners[(edge + 1) % 3], corners[edge]};
				if (across < 0) {
					found.reachesUnmeshed = found.reachesUnmeshed || meetsBox(std::array{side.first, side.second});
					if (isStandable) {
						found.meshEdges.push_back(side);
					}
					continue;
				}
				if (isStandable && !isOpen(across)) {
					found.blockedEdges.push_back(side);
				}
				if (!reached.contains(across) && meetsBox(cornersOf(across))) {
					reached.insert(across);
					pending.push_back(across);
				}
			}
		}
		return found;
	}

} // namespace nav::globe
