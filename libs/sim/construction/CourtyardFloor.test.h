#pragma once

// Test-only floors round a courtyard: one the store merges from four, and one drawn in the plane in millimetres, turned,
// moved, and put down in any frame.

#include "ConstructionPoints.test.h"
#include "ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <polygon/Region.h>
#include <world/coordinates/Frame.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <vector>

namespace construction::test {

	[[nodiscard]] inline geometry::Ring boxRing(geometry::Vec2i64 low, geometry::Vec2i64 high) {
		return {low, {high.x, low.y}, high, {low.x, high.y}};
	}

	// Its outline and hole in the frame's millimetres: 12 m square, open from 4 to 8 m each way.
	inline const geometry::Ring kCourtyardOutline = boxRing({0, 0}, {12000, 12000});
	inline const geometry::Ring kCourtyardOpen{{4000, 4000}, {4000, 8000}, {8000, 8000}, {8000, 4000}};

	/// Four Wood floors built round a courtyard and merged into one.
	inline FoundationId floorRoundACourtyard(ConstructionWorld& store, const world::Frame& frame) {
		for (const geometry::Ring& ring :
			 {boxRing({0, 0}, {12000, 4000}),
			  boxRing({0, 8000}, {12000, 12000}),
			  boxRing({0, 4000}, {4000, 8000}),
			  boxRing({8000, 4000}, {12000, 8000})}) {
			const CommitResult part = store.commitFoundation(frame, ring, "Wood");
			EXPECT_TRUE(part.ok());
			store.setState(part.id, FoundationState::Built);
		}
		(void)store.mergeTouching({});
		EXPECT_EQ(store.foundations().size(), 1U);
		EXPECT_EQ(store.foundations().front().holes.size(), 1U);
		return store.foundations().front().id;
	}

	// How a plan is turned about its origin and where that origin goes.
	struct Lay {
		double			degrees = 0.0;
		geometry::Vec2d offset{0.0, 0.0};

		[[nodiscard]] geometry::Vec2d unrounded(double x, double y) const {
			const double radians = degrees * std::numbers::pi / 180.0;
			return {
				offset.x + x * std::cos(radians) - y * std::sin(radians),
				offset.y + x * std::sin(radians) + y * std::cos(radians),
			};
		}
		[[nodiscard]] geometry::Vec2i64 point(double x, double y) const {
			const geometry::Vec2d at = unrounded(x, y);
			return {geometry::roundHalfUp(at.x), geometry::roundHalfUp(at.y)};
		}
		[[nodiscard]] geometry::Ring chain(std::initializer_list<geometry::Vec2d> corners) const {
			geometry::Ring ring;
			for (const geometry::Vec2d& corner : corners) {
				ring.push_back(point(corner.x, corner.y));
			}
			return ring;
		}
		[[nodiscard]] geometry::Ring rectangle(double lowX, double lowY, double highX, double highY) const {
			return chain({{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}});
		}
	};

	inline const std::vector<Lay> kLays{{}, {.degrees = 17.3, .offset = {321.0, -5000.0}}, {.degrees = -61.9, .offset = {-8123.0, 44.0}}};

	// 12 m by 14 m round a courtyard of 4 m by 6 m, from (4, 4) to (8, 10): 144 square metres of floor.
	[[nodiscard]] inline geometry::RegionPolygon courtyardFloor(const Lay& lay = {}) {
		geometry::RegionPolygon floor{lay.rectangle(0, 0, 12000, 14000), {lay.rectangle(4000, 4000, 8000, 10000)}};
		std::ranges::reverse(floor.holes[0]);
		return floor;
	}

	inline FoundationId placeFloor(
		ConstructionWorld&			   store,
		const world::Frame&			   frame,
		const geometry::RegionPolygon& floor,
		FoundationState				   state = FoundationState::Blueprint
	) {
		const CommitResult placed = store.commitFoundation(frame, floor.outer, "Wood");
		EXPECT_TRUE(placed.ok()) << static_cast<int>(placed.status);
		EXPECT_EQ(store.reshapeFoundation(placed.id, frame, floor), CommitStatus::Ok);
		store.setState(placed.id, state);
		return placed.id;
	}

} // namespace construction::test
