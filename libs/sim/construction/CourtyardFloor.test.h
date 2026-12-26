#pragma once

// Test-only: a built floor with a hole in it, as the store makes one.

#include "ConstructionWorld.h"

#include <core/Vec2i64.h>
#include <polygon/Polygon.h>
#include <world/coordinates/Frame.h>

#include <gtest/gtest.h>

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

} // namespace construction::test
