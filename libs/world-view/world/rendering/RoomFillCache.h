#pragma once

// The detected rooms' areas as triangles (building-construction-architecture.md, "Enclosed shade"): one fill a room, its
// ring with its holes cut out, tessellated when the room's geometry changes. The rooms overlay's tint and the enclosed
// shade both draw from it.

#include <ecs/systems/RoomDetectionSystem.h>
#include <polygon/Polygon.h>
#include <world/camera/WorldCamera.h>
#include <world/coordinates/WorldPoint.h>

#include <cedar/math/Types.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace worldview {

	struct RoomFill {
		// The ring's first vertex, which the mesh and its box are measured from, in metres.
		world::WorldPoint	   origin;
		cedar::TessellatedMesh mesh; // empty for a room that failed to tessellate
		glm::vec2			   low{0.0F};
		glm::vec2			   high{0.0F};
		// What the mesh was built from.
		geometry::Ring				ring;
		std::vector<geometry::Ring> holes;
	};

	/// The summed area of the fill's triangles.
	[[nodiscard]] double fillAreaSquareMeters(const RoomFill& fill);

	/// Whether the fill's box reaches into the viewport; never for a fill with no mesh.
	[[nodiscard]] bool
	fillInView(const RoomFill& fill, const world::WorldCamera& camera, int viewportWidth, int viewportHeight, float pixelsPerMeter);

	/// The mesh's vertices on the screen, in `screen`, replacing what it held.
	void projectFill(
		const RoomFill&			  fill,
		const world::WorldCamera& camera,
		int						  viewportWidth,
		int						  viewportHeight,
		float					  pixelsPerMeter,
		std::vector<cedar::Vec2>& screen
	);

	class RoomFillCache {
	  public:
		using RoomRecord = ecs::RoomDetectionSystem::RoomRecord;

		/// Brings the fills in line with `rooms`: tessellates those whose geometry is not what their fill was built from,
		/// and drops the fills of rooms that are gone.
		void sync(const std::vector<RoomRecord>& rooms);

		/// The room's fill; null for a room the last sync did not see.
		[[nodiscard]] const RoomFill* find(std::uint64_t roomId) const;

		/// How many tessellations have run.
		[[nodiscard]] std::uint64_t tessellationCount() const { return tessellations; }

	  private:
		void tessellate(const RoomRecord& room, const world::WorldPoint& origin, RoomFill& fill);

		std::unordered_map<std::uint64_t, RoomFill> fills; // by roomId
		std::uint64_t								tessellations = 0;
	};

} // namespace worldview
