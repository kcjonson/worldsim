#pragma once

#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <array>
#include <memory>
#include <vector>

// A wall segment's band and the sides a builder stands on to work it, in meters (building-construction:
// Walls / Lifecycle). Plain values; WallSides.h works them out from the topology store.

namespace construction {

	// The point of the segment from `start` to `end` nearest `position`; `start` for a segment of no length.
	[[nodiscard]] glm::vec2 closestOnSegment(glm::vec2 position, glm::vec2 start, glm::vec2 end);

	// A wall segment's band: its centreline and half its thickness. WallCollisionSystem pushes colonists out
	// of it once the wall is built, and the wall does not complete while a colonist the player controls
	// overlaps it.
	//
	// A free end (no other built wall at its vertex) is the band's flat cap, as the navmesh meshes it and the
	// wall is drawn. A joined end is round about its vertex, at this wall's own half thickness.
	struct WallBand {
		glm::vec2 start{0.0F, 0.0F};
		glm::vec2 end{0.0F, 0.0F};
		float	  halfThicknessMeters = 0.0F;
		bool	  freeStart			  = false;
		bool	  freeEnd			  = false;

		// The point on the centreline nearest `position`.
		[[nodiscard]] glm::vec2 closestPoint(glm::vec2 position) const;
		// Whether a disc of `radiusMeters` at `position` overlaps the band.
		[[nodiscard]] bool overlaps(glm::vec2 position, float radiusMeters) const;
		// The offset that moves `position` straight out of the band until a disc of `radiusMeters` there clears
		// it; zero when it already does.
		[[nodiscard]] glm::vec2 offsetClear(glm::vec2 position, float radiusMeters) const;
		// Where a disc of `radiusMeters` at `position` stands just clear of the band toward `outward` (a unit
		// normal of the segment), level with where it was along the wall.
		[[nodiscard]] glm::vec2 stepOut(glm::vec2 position, float radiusMeters, glm::vec2 outward) const;

	  private:
		// Where the band's body is nearest `position`, measured as a point and how far the body reaches past
		// it: past a free end, the point on the flat cap and no depth; elsewhere the point on the centreline and
		// half the thickness. `outwardOnBody` is the way out for a position on that point itself: along the wall
		// off a cap, a fixed side of the centreline elsewhere so the push repeats.
		struct Nearest {
			glm::vec2 point{0.0F, 0.0F};
			float	  depth = 0.0F;
			glm::vec2 outwardOnBody{1.0F, 0.0F};
		};
		[[nodiscard]] Nearest nearestOfBody(glm::vec2 position) const;
	};

	// One room of the region a closing wall would shut in (construction::RoomFace's ring and holes).
	struct ShutRoom {
		geometry::Ring				ring;
		std::vector<geometry::Ring> holes;
	};

	// The rooms a closing wall would shut in, in the millimetres of `frame`.
	struct ShutRegion {
		world::Frame		  frame;
		std::vector<ShutRoom> rooms;
	};

	// One side of a wall segment a builder may stand on, beside its midpoint; `outward` is the unit normal
	// pointing to that side.
	struct WallStand {
		world::WorldPoint midpoint;
		glm::vec2		  outward{0.0F, 0.0F};
		float	  halfThicknessMeters = 0.0F;
		float	  halfLengthMeters = 0.0F;
		// The rooms completing the wall would shut in, when it closes one with no way out; no stand point lies
		// in them. Shared, not copied, by every copy of the stand. Null otherwise.
		std::shared_ptr<const ShutRegion> shutRegion;

		// How far off the centreline a builder of `agentRadiusMeters` stands: half the wall's thickness, his
		// radius, and kStandMarginMeters.
		[[nodiscard]] float standOffset(float agentRadiusMeters) const;
		// Where a builder of `agentRadiusMeters` stands, standOffset off the centreline at `alongMeters` from
		// the midpoint toward one end.
		[[nodiscard]] world::WorldPoint standPoint(float agentRadiusMeters, float alongMeters = 0.0F) const;
		// The stand points a builder tries, in order: the middle, then toward each end (kProbeFractions of
		// halfLengthMeters, held to standOffset short of either end, so a short segment's are all its middle).
		[[nodiscard]] std::array<world::WorldPoint, 5> standPoints(float agentRadiusMeters) const;
		// Whether `position` lies on this side of the centreline's line.
		[[nodiscard]] bool onSide(const world::WorldPoint& position) const;
		// Whether `point` lies in shutRegion.
		[[nodiscard]] bool shutIn(const world::WorldPoint& point) const;
		// Whether `point`, where the mesh puts a builder of `agentRadiusMeters` for the stand point `stand`,
		// serves this side: on it, no farther from `stand` than standOffset, level with the segment (not past
		// either end), and not in the region the wall would shut in.
		[[nodiscard]] bool serves(const world::WorldPoint& point, const world::WorldPoint& stand, float agentRadiusMeters) const;

		static constexpr float				  kStandMarginMeters = 0.1F;
		static constexpr std::array<float, 5> kProbeFractions{0.0F, -0.5F, 0.5F, -0.85F, 0.85F};
	};

} // namespace construction
