#pragma once

// A place in the 2D world: a sheet and two whole numbers of nanometres on it.
// docs/technical/world-coordinates.md section 3 is the design.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Sheet.h"

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace world {

	class WorldGrid;
	class Frame;
	class WorldPoint;

	glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);
	WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters);
	WorldPoint lerp(WorldPoint a, WorldPoint b, double t);

	// A point is native when it is on the sheet whose side of the join line it stands on, and everything stored is, except
	// a structure's points. Those are all in its home sheet's numbers, which can run past the line: home form
	// (WorldGrid::native makes one the other). Until the line opens (section 13, step 19t) what is built or moved from a
	// place in the main sheet's rows stops just inside the last of them, so home form there starts from Frame::atHome.
	class WorldPoint {
	  public:
		WorldPoint();
		WorldPoint(ChunkCoordinate chunk, glm::dvec2 metersInChunk);
		// The same place reduced on `grid`, for a reader that names the grid it was given rather than the active one.
		WorldPoint(const WorldGrid& grid, ChunkCoordinate chunk, glm::dvec2 metersInChunk);
		static WorldPoint fromMillimeters(Sheet sheet, geometry::Vec2i64 sheetMillimeters);

		Sheet			  sheet() const;
		ChunkCoordinate	  chunk() const; // of a native point: no chunk of its sheet lies under one past the edge
		glm::dvec2		  metersInChunk() const;
		geometry::Vec2i64 millimeters() const;
		bool			  onMillimeterLattice() const;

		bool operator==(const WorldPoint&) const = default;

	  private:
		friend class WorldGrid;
		friend class Frame;
		friend struct std::hash<WorldPoint>;
		friend glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);
		friend WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters);
		friend WorldPoint lerp(WorldPoint a, WorldPoint b, double t);

		struct Nanometers {
			std::int64_t x = 0;
			std::int64_t y = 0;
		};

		// x and y in nanometres on the sheet, x reduced where the sheet wraps, and kept within `pastEdgeNanometers` of the
		// sheet's extent.
		static WorldPoint onSheet(const WorldGrid& grid, Sheet sheet, Nanometers place, std::int64_t pastEdgeNanometers);
		// to less from, both on one sheet, the x difference brought the short way round where it wraps.
		static Nanometers difference(const WorldGrid& grid, WorldPoint from, WorldPoint to);
		Nanometers		  nanometers() const;
		WorldPoint		  shifted(const WorldGrid& grid, Nanometers step, std::int64_t pastEdgeNanometers) const;
		// The offset added and rounded; the point unchanged for a non-finite one, which is asserted.
		WorldPoint plus(const WorldGrid& grid, glm::dvec2 offsetMeters, std::int64_t pastEdgeNanometers) const;

		std::int64_t xNanometers = 0;
		std::int64_t yNanometers = 0;
	};

	using PointRing = std::vector<WorldPoint>; // a closed ring of points on the millimetre lattice

	// Between points on two sheets an offset is in the axes of `from`'s, and is for near things: past 16 km it is refused,
	// asserted and in a release build infinitely long. distanceMeters answers at any distance.
	glm::vec2  offset(WorldPoint from, WorldPoint to);
	glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);
	double	   distanceMeters(WorldPoint a, WorldPoint b);
	WorldPoint operator+(WorldPoint point, glm::vec2 offsetMeters);
	WorldPoint operator+(WorldPoint point, glm::dvec2 offsetMeters);
	WorldPoint lerp(WorldPoint a, WorldPoint b, double t);

} // namespace world

namespace std {
	template <>
	struct hash<world::WorldPoint> {
		size_t operator()(const world::WorldPoint& point) const noexcept;
	};
} // namespace std
