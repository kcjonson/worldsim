#pragma once

// A place in the 2D world: a sheet and two whole numbers of nanometres on it.
// docs/technical/world-coordinates.md section 3 is the design.

#include "world/chunk/ChunkCoordinate.h"
#include "world/coordinates/Sheet.h"

#include <core/Vec2i64.h>

#include <glm/vec2.hpp>

#include <compare>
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

	class WorldPoint {
	  public:
		// Nowhere, until it is given a place: compared and hashed as any other, and never measured.
		WorldPoint();
		WorldPoint(ChunkCoordinate chunk, glm::dvec2 metersFromCorner); // fromCorner, as construction's tests still spell it
		// The place so many metres east and south of a chunk's north-west corner, on the active grid, or on `grid` for a
		// reader that names the grid it was given.
		static WorldPoint fromCorner(ChunkCoordinate chunk, glm::dvec2 meters = glm::dvec2(0.0));
		static WorldPoint fromCorner(const WorldGrid& grid, ChunkCoordinate chunk, glm::dvec2 meters = glm::dvec2(0.0));
		static WorldPoint fromMillimeters(Sheet sheet, geometry::Vec2i64 sheetMillimeters);

		bool			  isSomewhere() const;
		Sheet			  sheet() const;
		ChunkCoordinate	  chunk() const;
		glm::dvec2		  metersFromCorner() const; // east and south of its chunk's north-west corner
		geometry::Vec2i64 millimeters() const;
		bool			  onMillimeterLattice() const;

		bool operator==(const WorldPoint&) const = default;

		// Some fixed order, for sorting and grouping: it says nothing of where the places lie.
		std::strong_ordering operator<=>(const WorldPoint&) const = default;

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

		// x and y in nanometres on the sheet, not yet reduced or kept inside it, on the active grid or `grid`.
		static WorldPoint onSheet(Sheet sheet, Nanometers place);
		static WorldPoint onSheet(const WorldGrid& grid, Sheet sheet, Nanometers place);
		// to less from, the x difference brought the short way round on a sheet that wraps.
		static Nanometers difference(WorldPoint from, WorldPoint to);
		static Nanometers difference(const WorldGrid& grid, WorldPoint from, WorldPoint to);
		Nanometers		  nanometers() const;
		WorldPoint		  shifted(Nanometers step) const;

		std::int64_t xNanometers = 0;
		std::int64_t yNanometers = 0;
	};

	using PointRing = std::vector<WorldPoint>; // a closed ring of points on the millimetre lattice

	glm::vec2  offset(WorldPoint from, WorldPoint to);
	glm::dvec2 offsetExact(WorldPoint from, WorldPoint to);
	double	   distanceMeters(WorldPoint a, WorldPoint b);
	// The way to set off for `to`, however far: a unit vector in metres east and south, or none where they are one place.
	glm::dvec2 directionTo(WorldPoint from, WorldPoint to);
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
