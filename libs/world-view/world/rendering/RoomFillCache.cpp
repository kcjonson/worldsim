#include "RoomFillCache.h"

#include <core/Vec2i64.h>

#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <unordered_set>

namespace worldview {

	double fillAreaSquareMeters(const RoomFill& fill) {
		double area = 0.0;
		for (std::size_t corner = 0; corner + 2 < fill.mesh.indices.size(); corner += 3) {
			const glm::dvec2 first = fill.mesh.vertices[fill.mesh.indices[corner]];
			const glm::dvec2 toSecond = glm::dvec2(fill.mesh.vertices[fill.mesh.indices[corner + 1]]) - first;
			const glm::dvec2 toThird = glm::dvec2(fill.mesh.vertices[fill.mesh.indices[corner + 2]]) - first;
			area += std::abs((toSecond.x * toThird.y) - (toSecond.y * toThird.x)) * 0.5;
		}
		return area;
	}

	bool fillInView(const RoomFill& fill, const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter) {
		if (fill.mesh.indices.empty()) {
			return false;
		}
		const cedar::Vec2 first = camera.worldToScreen(fill.origin + fill.low, viewportWidth, viewportHeight, pixelsPerMeter);
		const cedar::Vec2 second = camera.worldToScreen(fill.origin + fill.high, viewportWidth, viewportHeight, pixelsPerMeter);
		return std::max(first.x, second.x) > 0.0F && std::min(first.x, second.x) < static_cast<float>(viewportWidth) &&
			   std::max(first.y, second.y) > 0.0F && std::min(first.y, second.y) < static_cast<float>(viewportHeight);
	}

	void projectFill(
		const RoomFill&			  fill,
		const world::WorldCamera& camera,
		int						  viewportWidth,
		int						  viewportHeight,
		float					  pixelsPerMeter,
		std::vector<cedar::Vec2>& screen
	) {
		screen.clear();
		screen.reserve(fill.mesh.vertices.size());
		for (const cedar::Vec2& vertex : fill.mesh.vertices) {
			screen.push_back(camera.worldToScreen(fill.origin + vertex, viewportWidth, viewportHeight, pixelsPerMeter));
		}
	}

	void RoomFillCache::sync(const std::vector<RoomRecord>& rooms) {
		for (const RoomRecord& room : rooms) {
			const world::WorldPoint origin = room.frame.point(room.ring.front());
			const auto [entry, added] = fills.try_emplace(room.roomId);
			RoomFill& fill = entry->second;
			if (added || fill.origin != origin || fill.ring != room.ring || fill.holes != room.holes) {
				tessellate(room, origin, fill);
			}
		}
		if (fills.size() > rooms.size()) {
			std::unordered_set<std::uint64_t> live;
			for (const RoomRecord& room : rooms) {
				live.insert(room.roomId);
			}
			std::erase_if(fills, [&live](const auto& entry) { return !live.contains(entry.first); });
		}
	}

	const RoomFill* RoomFillCache::find(std::uint64_t roomId) const {
		const auto entry = fills.find(roomId);
		return entry == fills.end() ? nullptr : &entry->second;
	}

	void RoomFillCache::tessellate(const RoomRecord& room, const world::WorldPoint& origin, RoomFill& fill) {
		++tessellations;
		fill.origin = origin;
		fill.ring = room.ring;
		fill.holes = room.holes;
		fill.mesh.clear();
		fill.low = glm::vec2{0.0F};
		fill.high = glm::vec2{0.0F};

		// The ring is CCW and every hole CW, so the nonzero rule cuts the holes out.
		const auto toPath = [&room](const geometry::Ring& loop) {
			cedar::VectorPath path;
			path.vertices.reserve(loop.size());
			for (const geometry::Vec2i64& vertex : loop) {
				path.addVertex(geometry::dequantize(vertex - room.ring.front()));
			}
			return path;
		};
		std::vector<cedar::VectorPath> contours;
		contours.reserve(1 + room.holes.size());
		contours.push_back(toPath(room.ring));
		for (const geometry::Ring& hole : room.holes) {
			contours.push_back(toPath(hole));
		}
		cedar::Tessellator tessellator;
		if (!tessellator.Tessellate(contours, fill.mesh)) {
			fill.mesh.clear();
			LOG_DEBUG(Game, "Room #%llu failed to tessellate, not filled", static_cast<unsigned long long>(room.roomId));
			return;
		}
		for (const cedar::Vec2& vertex : fill.mesh.vertices) {
			fill.low = glm::min(fill.low, glm::vec2(vertex));
			fill.high = glm::max(fill.high, glm::vec2(vertex));
		}
	}

} // namespace worldview
