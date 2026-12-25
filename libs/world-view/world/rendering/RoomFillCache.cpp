#include "RoomFillCache.h"

#include <core/Vec2i64.h>

#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>

#include <glm/common.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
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
		const std::array<glm::vec2, 4> corners{fill.low, {fill.high.x, fill.low.y}, fill.high, {fill.low.x, fill.high.y}};
		glm::vec2					   low{std::numeric_limits<float>::max()};
		glm::vec2					   high{std::numeric_limits<float>::lowest()};
		const world::Footing footing = camera.ground().footing(fill.origin);
		for (const glm::vec2& corner : corners) {
			const glm::vec2 onScreen = camera.worldToScreen(footing, fill.placeOf(corner), viewportWidth, viewportHeight, pixelsPerMeter);
			low = glm::min(low, onScreen);
			high = glm::max(high, onScreen);
		}
		return high.x > 0.0F && low.x < static_cast<float>(viewportWidth) && high.y > 0.0F && low.y < static_cast<float>(viewportHeight);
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
		const world::Footing footing = camera.ground().footing(fill.origin);
		for (const cedar::Vec2& vertex : fill.mesh.vertices) {
			screen.push_back(camera.worldToScreen(footing, fill.placeOf(vertex), viewportWidth, viewportHeight, pixelsPerMeter));
		}
	}

	void RoomFillCache::sync(const std::vector<RoomRecord>& rooms) {
		for (const RoomRecord& room : rooms) {
			const auto [entry, added] = fills.try_emplace(room.roomId);
			RoomFill& fill = entry->second;
			if (added || !(fill.frame == room.frame) || fill.ring != room.ring || fill.holes != room.holes) {
				tessellate(room, fill);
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

	void RoomFillCache::tessellate(const RoomRecord& room, RoomFill& fill) {
		++tessellations;
		fill.frame = room.frame;
		fill.inFrame = glm::dvec2(static_cast<double>(room.ring.front().x), static_cast<double>(room.ring.front().y)) * 0.001;
		fill.origin = room.frame.point(room.ring.front());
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
