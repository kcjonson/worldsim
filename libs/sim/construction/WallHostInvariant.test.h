#pragma once

// Test-only: the invariant every Modify commit keeps. Each hosted wall segment's full-thickness band lies
// inside its host foundation's outline, and each opening sits on a wall segment that exists. A freestanding
// wall (no host) has nothing to lie inside, as the wall tool's own containment check has it.

#include "ConstructionValidator.h"
#include "ConstructionPoints.test.h"
#include "ConstructionWorld.h"
#include "OpeningGeometry.h"

#include <gtest/gtest.h>

namespace construction::wall_host_test {

	inline ::testing::AssertionResult wallsInsideHostsAndOpeningsOnWalls(const ConstructionWorld& world) {
		for (const WallSegment& wall : world.segments()) {
			if (wall.hostFoundation == kInvalidFoundation) {
				continue;
			}
			const Foundation* host = world.get(wall.hostFoundation);
			const Vertex*	  v0 = world.getVertex(wall.v0);
			const Vertex*	  v1 = world.getVertex(wall.v1);
			if (host == nullptr || v0 == nullptr || v1 == nullptr) {
				return ::testing::AssertionFailure() << "wall " << wall.id << " has a missing host foundation or end";
			}
			if (!bandContainedInRing(construction::test::millimeters(v0->point), construction::test::millimeters(v1->point), halfThicknessMm(wall), construction::test::millimeters(host->ring))) {
				return ::testing::AssertionFailure() << "wall " << wall.id << " reaches outside foundation " << host->id;
			}
		}
		for (const Opening& opening : world.openings()) {
			if (world.getSegment(opening.segment) == nullptr) {
				return ::testing::AssertionFailure() << "opening " << opening.id << " is on wall " << opening.segment << ", which is gone";
			}
		}
		return ::testing::AssertionSuccess();
	}

} // namespace construction::wall_host_test
