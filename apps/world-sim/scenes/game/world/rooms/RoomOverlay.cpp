#include "RoomOverlay.h"

#include <construction/RoomHitTest.h>
#include <construction/SnapEngine.h>
#include <core/Vec2i64.h>
#include <ecs/EntityPosition.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/Tessellator.h>

#include <cstdint>
#include <string>
#include <vector>

namespace world_sim {

	namespace {
		// Tint applied to a room's interior; deliberately faint so foundation/floor
		// detail reads through.
		constexpr cedar::Color kTint{0.35F, 0.75F, 1.0F, 0.2F};
		constexpr cedar::Color kOutline{0.5F, 0.85F, 1.0F, 0.8F};
		constexpr cedar::Color kLabel{1.0F, 1.0F, 1.0F, 0.95F};

		// Selected room: brighter fill + a gold outline (matches the gold the
		// SelectionSystem indicators use for foundations/walls/openings).
		constexpr cedar::Color kSelectedTint{0.35F, 0.75F, 1.0F, 0.38F};
		constexpr cedar::Color kSelectedOutline{1.0F, 0.85F, 0.0F, 0.95F};

		// Overlays draw in the post-entity world pass, a separate flush domain
		// from committed construction (which flushes before the entity pass), so
		// these z values only order overlay primitives against OTHER post-entity
		// world draws, so a toggled overlay always paints over construction.
		constexpr int kZFill = 56;
		constexpr int kZOutline = 57;
		constexpr int kZLabel = 58;
		constexpr int kZSelected = 100; // gold highlight, matches SelectionSystem indicators
	} // namespace

	RoomOverlay::RoomOverlay(const Args& args)
		: camera(args.camera),
		  roomDetection(args.roomDetection) {}

	std::optional<std::uint64_t> RoomOverlay::handleClick(float screenX, float screenY, int viewportW, int viewportH) const {
		if (camera == nullptr || roomDetection == nullptr) {
			return std::nullopt;
		}

		// Each room's rings are in its structure's frame, and rooms of two structures never share ground: the pick is
		// made among the rooms of each frame in turn, the pointer read in it, where it reaches.
		const world::WorldPoint						click = camera->screenToWorld(screenX, screenY, viewportW, viewportH, kPixelsPerMeter);
		const auto&									rooms = roomDetection->rooms();
		std::vector<bool>							asked(rooms.size(), false);
		std::vector<construction::RoomHitCandidate> candidates;
		for (std::size_t first = 0; first < rooms.size(); ++first) {
			if (asked[first]) {
				continue;
			}
			const world::Frame& frame = rooms[first].frame;
			candidates.clear();
			for (std::size_t index = first; index < rooms.size(); ++index) {
				if (!asked[index] && rooms[index].frame == frame) {
					asked[index] = true;
					candidates.push_back(construction::RoomHitCandidate{rooms[index].roomId, &rooms[index].ring, &rooms[index].holes});
				}
			}
			if (!frame.reaches(click)) {
				continue;
			}
			if (const std::optional<std::uint64_t> picked = construction::roomAtPoint(frame.millimeters(click), candidates)) {
				return picked;
			}
		}
		return std::nullopt;
	}

	void RoomOverlay::syncFills() {
		const auto& rooms = roomDetection->rooms();
		fills.resize(rooms.size());
		cedar::Tessellator tessellator;
		for (std::size_t i = 0; i < rooms.size(); ++i) {
			const auto& room = rooms[i];
			RoomFill&	fill = fills[i];
			if (fill.roomId == room.roomId && fill.ring == room.ring && fill.holes == room.holes) {
				continue;
			}
			fill.roomId = room.roomId;
			fill.ring = room.ring;
			fill.holes = room.holes;
			fill.mesh.clear();
			if (room.ring.size() < 3) {
				continue;
			}

			// Relative to the ring's first vertex, which keeps the tessellator's input small and
			// the mesh in a frame at that vertex, where it is projected. The ring is CCW and
			// every hole CW, so the nonzero rule cuts the holes out; the camera projection
			// is affine, so the triangles stay valid on screen.
			fill.origin = room.ring.front();
			const auto toPath = [&fill](const geometry::Ring& loop) {
				cedar::VectorPath path;
				path.vertices.reserve(loop.size());
				for (const auto& vertex : loop) {
					path.addVertex(geometry::dequantize(vertex - fill.origin));
				}
				return path;
			};
			std::vector<cedar::VectorPath> contours;
			contours.reserve(1 + room.holes.size());
			contours.push_back(toPath(room.ring));
			for (const auto& hole : room.holes) {
				contours.push_back(toPath(hole));
			}
			if (!tessellator.Tessellate(contours, fill.mesh)) {
				fill.mesh.clear();
				LOG_DEBUG(Game, "Room #%llu failed to tessellate, not tinted", static_cast<unsigned long long>(room.roomId));
			}
		}
	}

	void RoomOverlay::render(int viewportW, int viewportH, float uiScale) {
		if (!active || camera == nullptr || roomDetection == nullptr) {
			return;
		}

		syncFills();

		const auto& rooms = roomDetection->rooms();
		for (std::size_t roomIndex = 0; roomIndex < rooms.size(); ++roomIndex) {
			const auto&			room = rooms[roomIndex];
			const RoomFill&		fill = fills[roomIndex];
			const world::Frame& frame = room.frame;
			const auto			project = [&](const geometry::Vec2i64& point) {
				 return camera->worldToScreen(frame.point(point), viewportW, viewportH, kPixelsPerMeter);
			};
			if (room.ring.size() < 3) {
				continue;
			}

			// Stable per-room primitive ids: the Primitives API takes a const char*, so
			// build the id strings here and keep them alive for the duration of the call.
			// roomId is monotonic, so this never aliases a retired room.
			const bool		  selected = (selectedRoomId != 0 && room.roomId == selectedRoomId);
			const std::string idSuffix = std::to_string(room.roomId);
			const std::string fillId = "room_fill_" + idSuffix;
			const std::string edgeId = "room_edge_" + idSuffix;
			const std::string labelId = "room_label_" + idSuffix;

			// The selected room gets a brighter tint at a higher z so it reads as picked.
			if (fill.mesh.indices.size() >= 3) {
				const cedar::Vec2 origin = construction::metersFloatOf(fill.origin);
				screenPoints.clear();
				screenPoints.reserve(fill.mesh.vertices.size());
				for (const auto& vertex : fill.mesh.vertices) {
					screenPoints.push_back(camera->worldToScreen(
						frame.point(glm::vec2{origin.x + vertex.x, origin.y + vertex.y}), viewportW, viewportH, kPixelsPerMeter
					));
				}
				cedar::Primitives::drawTriangles(
					cedar::Primitives::TrianglesArgs{
						.vertices = screenPoints.data(),
						.indices = fill.mesh.indices.data(),
						.vertexCount = screenPoints.size(),
						.indexCount = fill.mesh.indices.size(),
						.color = selected ? kSelectedTint : kTint,
						.id = fillId.c_str(),
						.key = selected ? kZSelected : kZFill,
					}
				);
			}

			// Outline: the outer ring and every hole, per edge. Selected room uses the
			// gold ring at z 100, mirroring the SelectionSystem indicators.
			const cedar::Color edgeColor = selected ? kSelectedOutline : kOutline;
			const float				edgeWidth = selected ? 3.0F : 2.0F;
			const int				edgeZ = selected ? kZSelected : kZOutline;
			const auto				outline = [&](const geometry::Ring& loop) {
				const std::size_t count = loop.size();
				for (std::size_t i = 0; i < count; ++i) {
					cedar::Primitives::drawLine(
						cedar::Primitives::LineArgs{
							.start = project(loop[i]),
							.end = project(loop[(i + 1) % count]),
							.style =
								cedar::LineStyle{
									.color = edgeColor,
									.width = edgeWidth,
								},
							.id = edgeId.c_str(),
							.key = edgeZ,
						}
					);
				}
			};
			outline(room.ring);
			for (const auto& hole : room.holes) {
				outline(hole);
			}

			// Name label at the room's representative point, which lies outside every
			// hole, so it never lands in a room inside this one.
			if (!room.name.empty()) {
				cedar::Primitives::drawText(
					cedar::Primitives::TextArgs{
						.text = room.name,
						.position = camera->worldToScreen(room.rep, viewportW, viewportH, kPixelsPerMeter),
						.scale = uiScale,
						.color = kLabel,
						.id = labelId.c_str(),
						.key = kZLabel,
					}
				);
			}
		}
	}

} // namespace world_sim
