#pragma once

// Construction tests write their shapes in millimetres east and south of the landing, in the frame there: readable
// literals. What is committed in landingFrame() is stored as those very numbers, as a tool's are, which works in the
// frame of the building it draws on; what is handed over as points is rounded on the way.

#include "construction/BuildableGround.h"
#include "construction/ConstructionWorld.h"
#include "construction/StructureFrame.h"

#include <ecs/LandingPoints.test.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include <core/Vec2i64.h>
#include <globe/Place.h>
#include <polygon/Polygon.h>
#include <worldgen/globe/LandingRules.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace construction::test {

	// A test place, or where it is nearer to a pole than anything is built, the place 53 km from the pole on its
	// longitude, with room for a building on every side.
	[[nodiscard]] inline world::WorldPoint buildableAt(const world::test::TestPlace& place) {
		const geometry::globe::Planet& planet = world::WorldGrid::active().planet();
		constexpr double			   kFromPoleMeters = worldgen::kUnbuildablePoleMeters + 3000.0;
		const double				   farthest = 90.0 - kFromPoleMeters * 1000.0 / static_cast<double>(planet.radiusMillimeters()) * 180.0 / std::numbers::pi;
		return geometry::globe::placeAtLatitudeLongitude(planet, std::clamp(place.latitude, -farthest, farthest), place.longitude);
	}

	// The frame at the landing, whose millimetres are the tests' literals.
	[[nodiscard]] inline const world::Frame& landingFrame() {
		static const world::Frame frame = world::Frame::at(ecs::test::kLanding);
		return frame;
	}

	[[nodiscard]] inline world::WorldPoint at(const geometry::Vec2i64& millimeters) {
		return landingFrame().point(millimeters);
	}

	[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) {
		return at(geometry::Vec2i64{x, y});
	}

	[[nodiscard]] inline world::PointRing points(const geometry::Ring& millimeters) {
		world::PointRing ring;
		ring.reserve(millimeters.size());
		for (const geometry::Vec2i64& point : millimeters) {
			ring.push_back(at(point));
		}
		return ring;
	}

	// Metres from the landing, each to its nearest millimetre, as the tools place them.
	[[nodiscard]] inline geometry::Ring millimetersAt(const std::vector<glm::vec2>& meters) {
		geometry::Ring ring;
		ring.reserve(meters.size());
		for (const glm::vec2 point : meters) {
			ring.push_back(geometry::quantize(point));
		}
		return ring;
	}

	[[nodiscard]] inline world::PointRing pointsAtMeters(const std::vector<glm::vec2>& meters) { return points(millimetersAt(meters)); }

	[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) {
		return landingFrame().millimeters(point);
	}

	[[nodiscard]] inline geometry::Ring millimeters(const world::PointRing& ring) {
		geometry::Ring out;
		out.reserve(ring.size());
		for (const world::WorldPoint& point : ring) {
			out.push_back(millimeters(point));
		}
		return out;
	}

	// A shape given as places, in the frame at its first, as a dev verb hands one over: a floor beside no other begins a
	// structure there, and one beside another is fitted to it.
	struct ShapeInItsFrame {
		world::Frame   frame;
		geometry::Ring ring;

		explicit ShapeInItsFrame(const world::PointRing& places)
			: frame(ringFrame(places)),
			  ring(frame.millimeters(places)) {}
	};

	inline CommitResult commitFoundation(ConstructionWorld& store, const world::PointRing& places, std::string material) {
		const ShapeInItsFrame shape(places);
		return store.commitFoundation(shape.frame, store.fitted(shape.frame, shape.ring), std::move(material));
	}

	inline CommitStatus reshapeFoundation(ConstructionWorld& store, FoundationId floor, const world::PointRing& places) {
		const ShapeInItsFrame shape(places);
		return store.reshapeFoundation(floor, shape.frame, store.fitted(shape.frame, shape.ring, floor));
	}

	inline CommitResult commitExtension(ConstructionWorld& store, FoundationId target, const world::PointRing& places) {
		const ShapeInItsFrame shape(places);
		return store.commitExtension(target, shape.frame, store.fitted(shape.frame, shape.ring, target));
	}

	inline RemovalCommitResult
	commitRemoval(ConstructionWorld& store, FoundationId target, const world::PointRing& piece, const world::PointRing& outline) {
		const ShapeInItsFrame shape(piece);
		return store.commitRemoval(target, shape.frame, shape.ring, shape.frame.millimeters(outline));
	}

	// The ends of the line a wall was drawn as.
	[[nodiscard]] inline std::array<geometry::Vec2i64, 2> drawnLine(const ConstructionWorld& store, const WallSegment& wall) {
		const world::Frame& frame = store.structureFrame(wall.structure);
		return {millimeters(frame.point(wall.lineStart)), millimeters(frame.point(wall.lineEnd))};
	}

	// For tests of drawing, which nobody does near a pole: the same, standing where the landing is, or with the landing too
	// close to a pole, 53 km from it (buildableAt).
	namespace drawing {

		[[nodiscard]] inline const world::Frame& landingFrame() {
			static const world::Frame frame =
				tooCloseToPole(ecs::test::kLanding) ? world::Frame::at(buildableAt(world::test::testPlace())) : test::landingFrame();
			return frame;
		}

		[[nodiscard]] inline world::WorldPoint at(const geometry::Vec2i64& millimeters) { return landingFrame().point(millimeters); }
		[[nodiscard]] inline world::WorldPoint at(std::int64_t x, std::int64_t y) { return at(geometry::Vec2i64{x, y}); }
		[[nodiscard]] inline world::PointRing  points(const geometry::Ring& millimeters) { return landingFrame().ring(millimeters); }
		[[nodiscard]] inline geometry::Vec2i64 millimeters(const world::WorldPoint& point) { return landingFrame().millimeters(point); }
		[[nodiscard]] inline geometry::Ring	   millimeters(const world::PointRing& ring) { return landingFrame().millimeters(ring); }
		using test::millimetersAt;

	} // namespace drawing

} // namespace construction::test
