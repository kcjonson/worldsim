#pragma once

// A dev coordinate: an anchor plus an offset in metres east and south of it (world-coordinates.md section 10).
//
//     12,8                       12 m east and 8 m south of the landing
//     12,8@chunk:4603,3752       from the middle of chunk 3752 of band 4603
//     0,5@entity:42              5 m south of entity 42
//     entity:42                  the entity itself; an anchor alone has no offset
//     landing                    the landing point
//     latlon:<latitude>,<longitude>  that spot, in degrees north and east
//
// A list (pts=) is coordinates separated by ';'. Offsets parse and print as doubles. The landing is the game's landing point.

#include <ecs/EntityID.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ecs {
	class World;
}

namespace world_sim {

	struct DevAnchor {
		enum class Kind : std::uint8_t { Landing, Chunk, LatLon, Entity };
		Kind				   kind = Kind::Landing;
		std::int32_t		   band = 0;		// Chunk (ChunkCoordinate::band)
		std::int32_t		   number = 0;		// Chunk
		double				   latitude = 0.0;	// LatLon, degrees
		double				   longitude = 0.0; // LatLon, degrees
		ecs::EntityID		   entity = ecs::kInvalidEntity;

		bool operator==(const DevAnchor&) const = default;
	};

	struct DevCoordinate {
		DevAnchor  anchor;
		glm::dvec2 offsetMeters{0.0};

		bool operator==(const DevCoordinate&) const = default;
	};

	/// A coordinate, or the 400's message saying why the text is not one.
	struct DevCoordinateParse {
		std::optional<DevCoordinate> coordinate;
		std::string					 error;
	};
	DevCoordinateParse parseDevCoordinate(std::string_view text);

	/// The chunk anchor that names `chunk`: chunk:<band>,<number>.
	std::string devChunkText(world::ChunkCoordinate chunk);

	/// The text that parses back to the coordinate: the offset (omitted when zero on a named anchor) and the anchor
	/// (omitted when it is the landing).
	std::string devCoordinateText(const DevCoordinate& coordinate);

	/// Where an entity is; none when there is no such entity or it has no place.
	using EntityPlace = std::function<std::optional<world::WorldPoint>(ecs::EntityID)>;

	/// Each live entity's Location, as an entity: anchor names it.
	EntityPlace entityLocations(const ecs::World& world);

	struct DevPoint {
		std::optional<world::WorldPoint> point;
		std::string						 error;
	};
	struct DevPoints {
		std::vector<world::WorldPoint> points;
		std::string					   error;
	};

	/// The point a coordinate names on the active grid. Refused: a chunk the world has none of, an entity with no place, and an
	/// offset an eighth of the way round the planet or more.
	DevPoint resolveDevCoordinate(const DevCoordinate& coordinate, const EntityPlace& entityPlace);
	DevPoint parseDevPoint(std::string_view text, const EntityPlace& entityPlace);
	/// Every coordinate of a ';' list, in order; empty items are skipped, and any item that is not a coordinate
	/// refuses the whole list.
	DevPoints parseDevPoints(std::string_view text, const EntityPlace& entityPlace);

	/// An upright rectangle, `x0,y0,x1,y1`, in metres from the landing or from the anchor after an @ (12,8,20,16@entity:42). Its
	/// corners go round from the north west; its sides and area are true only by the anchor, and the corners anywhere.
	struct DevRect {
		glm::dvec2					  low{0.0};
		glm::dvec2					  high{0.0};
		std::vector<world::WorldPoint> corners; // none when it is refused
		std::string					  error;
	};
	DevRect parseDevRect(std::string_view text, const EntityPlace& entityPlace);

	/// The landing point, every dev coordinate's anchor when none is named: the one the newest DevLanding living holds,
	/// nowhere while none does.
	world::WorldPoint devLandingPoint();

	/// Makes `landing` devLandingPoint() while it lives; the game scene holds one for its session. Ends in the reverse
	/// order they began, as world::WorldGrid::Scope does.
	class DevLanding {
	  public:
		explicit DevLanding(world::WorldPoint landing);
		~DevLanding();
		DevLanding(const DevLanding&) = delete;
		DevLanding& operator=(const DevLanding&) = delete;
		DevLanding(DevLanding&&) = delete;
		DevLanding& operator=(DevLanding&&) = delete;

	  private:
		friend world::WorldPoint devLandingPoint();

		world::WorldPoint landing;
		const DevLanding* previous;
	};
	/// The point that many metres east and south of the landing, and a point's metres from the landing: how the dev
	/// API reads and prints its landing offsets (x,y fields and plain at=x,y).
	world::WorldPoint devPointFromLanding(glm::dvec2 eastSouthMeters);
	glm::dvec2		  devMetersFromLanding(world::WorldPoint point);

	/// A point's metres from the landing for a state view, `[east,south]`; `null` for one that is nowhere.
	std::string devMetersJson(world::WorldPoint point);

	/// A point for a state view: {"chunk":[band,number], the chunk the point lies in (point.chunk()),
	/// "fromChunkMiddle":[east,south] to the millimetre, "fromLanding":[east,south] to the nanometre}.
	std::string devPointJson(world::WorldPoint point);

	/// Empty when `got` reaches `least`; otherwise the message naming the verb and how many points it needs.
	std::string pointCountRefusal(const std::string& verb, std::size_t least, std::size_t got);

} // namespace world_sim
