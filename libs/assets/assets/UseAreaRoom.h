#pragma once

// Room in a use area (docs/technical/rendering/rotatable-placed-items.md 4.2, 12). A use area has room when one
// colonist fits in it: its standing region, the area less the ground no one may stand on, eroded by the colonist's
// radius, is not empty. One test, asked at validation (the def's own collider, no world), at placement, and afterwards
// (the nav mesh's open ground and the obstacles it doesn't hold). Exact vector geometry: the erosion is the area less
// every boundary edge and every obstacle swept by a disc, by the geometry library's booleans, in micrometres.

#include "assets/PartsAsset.h"

#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <utility>
#include <vector>

namespace assets {

	using GroundEdge = std::pair<geometry::Vec2i64, geometry::Vec2i64>;

	/// The ground round a use area, in millimetres (the nav mesh's unit), as standingRegion reads it.
	struct OpenGround {
		/// Faces a colonist may stand on.
		std::vector<geometry::Ring> faces;
		/// Faces no one may stand on: water, walls, placed obstacles.
		std::vector<geometry::Ring> blocked;
		/// Where the open faces end against blocked ones.
		std::vector<GroundEdge> edges;
		/// Where the open faces end against ground not meshed.
		std::vector<GroundEdge> meshEdges;
		/// Where seen ground ends against unseen ground, seen on the left.
		std::vector<GroundEdge> seenEdges;
	};

	/// How standingRegion reads the ground: only the open faces, seen and meshed, as a colonist would stand (Explored);
	/// or as if every unmeshed and unseen place were open, the blocked faces alone taken out (Whole), which tells "Use
	/// area unexplored" from blocked.
	enum class GroundReading : uint8_t { Explored, Whole };

	/// Where a colonist may stand to use an item, in micrometres: disjoint pieces, each with its holes.
	struct StandingRegion {
		std::vector<geometry::RegionPolygon> pieces;

		[[nodiscard]] bool empty() const { return pieces.empty(); }
	};

	/// `area` (metres) less the `obstacles` (rings in metres, either winding) and, with `ground`, less what is off it as
	/// `reading` says, eroded by `radiusMeters`. The disc that erodes it is a polygon turned with the item (`turnRadians`,
	/// its turn), so an item's room is the same at every turn. Without `ground` all ground is open (validation).
	[[nodiscard]] StandingRegion standingRegion(
		const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, GroundReading reading,
		float radiusMeters, float turnRadians
	);

	/// How many edges standingRegion sweeps for `area` and all of `obstacles`: what its time grows with, up to their square.
	[[nodiscard]] std::size_t sweptEdges(const std::vector<AreaPolygon>& area, const std::vector<std::vector<glm::vec2>>& obstacles);

	/// `area` eroded on its own, in its item's frame at turn 0: what does not change as the item is placed, worked out
	/// once a def and put in the world by placedRegion.
	[[nodiscard]] StandingRegion erodedArea(const std::vector<AreaPolygon>& area, float radiusMeters);

	/// standingRegion from an area already eroded on its own and put in the world (`eroded`): the same region, with
	/// only the obstacles and the ground left to subtract.
	[[nodiscard]] StandingRegion standingRegion(
		const StandingRegion& eroded, const std::vector<std::vector<glm::vec2>>& obstacles, const OpenGround* ground, GroundReading reading,
		float radiusMeters, float turnRadians
	);

	/// `region` (in an item's frame) turned by `turnRadians` and moved to `position`, as InstanceTransform puts the
	/// item's outlines.
	[[nodiscard]] StandingRegion placedRegion(const StandingRegion& region, glm::vec2 position, float turnRadians);

	/// The point of `piece` nearest `from`, in metres: `from` itself when it lies inside, else the nearest boundary point
	/// taken `insetMeters` in where the piece is wide enough for that, and left on the boundary where it is not.
	[[nodiscard]] glm::vec2 nearestPointIn(const geometry::RegionPolygon& piece, glm::vec2 from, float insetMeters);

	/// A point inside `piece`, in metres.
	[[nodiscard]] glm::vec2 pointInside(const geometry::RegionPolygon& piece);

	/// Whether `meters` lies inside `piece`.
	[[nodiscard]] bool pieceHolds(const geometry::RegionPolygon& piece, glm::vec2 meters);

} // namespace assets
